// A minimal inline hook for pinned builds only. The target's first bytes are known per pin, so the hook copies a
// known count of whole, position-independent instructions; nothing is decoded. Installing and removing write
// with every other thread of the process suspended, and only if none of them stands inside the patched bytes.
// Nothing between suspend and resume allocates, logs or loads.
#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <cstdint>
#include <cstring>

namespace lg_dwm {

struct InlineHook {
    unsigned char* target{};
    unsigned char saved[24]{};
    unsigned stolen{};          // whole instructions copied to the trampoline, 14..24 bytes
    unsigned char* trampoline{};
    bool installed{};
};

namespace hook_detail {

inline void write_abs_jump(unsigned char* at, const void* to) {
    at[0] = 0xFF; at[1] = 0x25; at[2] = at[3] = at[4] = at[5] = 0;   // jmp qword ptr [rip+0]
    std::uint64_t a = reinterpret_cast<std::uint64_t>(to);
    std::memcpy(at + 6, &a, 8);
}

struct Suspended {
    HANDLE threads[512]; unsigned count = 0; bool overflow = false;
};

// Opens every other thread of this process (allocation happens here, before anything is suspended). A thread that
// cannot be opened, other than one that has just ended, fails the whole call (code review D3, 2026-12-03): an
// unchecked thread could stand in the patch or in the adapter's code.
inline bool open_threads(Suspended& s) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 e{}; e.dwSize = sizeof e;
    DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
    bool unknown = false;
    for (BOOL ok = Thread32First(snap, &e); ok; ok = Thread32Next(snap, &e)) {
        if (e.th32OwnerProcessID != pid || e.th32ThreadID == self) continue;
        if (s.count == 512) { s.overflow = true; break; }
        HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, e.th32ThreadID);
        if (t) s.threads[s.count++] = t;
        else if (GetLastError() != ERROR_INVALID_PARAMETER) { unknown = true; break; }   // ended: gone from the process
    }
    CloseHandle(snap);
    return !s.overflow && !unknown;
}

// Whether a thread whose context could not be read has ended (then it stands nowhere).
inline bool ended(HANDLE t) { DWORD code = 0; return GetExitCodeThread(t, &code) && code != STILL_ACTIVE; }

inline void close_threads(Suspended& s) { for (unsigned i = 0; i < s.count; ++i) CloseHandle(s.threads[i]); s.count = 0; }

// Suspends all, then checks that no thread's instruction pointer lies in [lo, hi). Returns false (all resumed) if one does.
inline bool suspend_clear_of(Suspended& s, std::uintptr_t lo, std::uintptr_t hi, std::uintptr_t lo2, std::uintptr_t hi2) {
    unsigned done = 0; bool clear = true;
    for (; done < s.count; ++done) if (SuspendThread(s.threads[done]) == static_cast<DWORD>(-1)) break;
    for (unsigned i = 0; i < done && clear; ++i) {
        CONTEXT c{}; c.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(s.threads[i], &c)) { if (!ended(s.threads[i])) clear = false; continue; }   // not read: not clear
        if ((c.Rip >= lo && c.Rip < hi) || (c.Rip >= lo2 && c.Rip < hi2)) clear = false;
    }
    if (!clear || done < s.count) { for (unsigned i = 0; i < done; ++i) ResumeThread(s.threads[i]); return false; }
    return true;
}

inline void resume_all(Suspended& s) { for (unsigned i = 0; i < s.count; ++i) ResumeThread(s.threads[i]); }

} // namespace hook_detail

// Checks `expected` at the target, builds the trampoline and patches. Returns a short reason on failure, else nullptr.
// `original` receives the trampoline before the patch is written, so the detour never sees it unset.
inline const char* install(InlineHook& h, void* target, const unsigned char* expected, unsigned stolen, const void* detour,
                           void* volatile* original) {
    using namespace hook_detail;
    if (h.installed) return "already installed";
    if (stolen < 14 || stolen > 24) return "bad stolen length";
    auto t = static_cast<unsigned char*>(target);
    if (std::memcmp(t, expected, stolen) != 0) return "target bytes differ from the pin";
    auto tr = static_cast<unsigned char*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!tr) return "trampoline allocation failed";
    std::memcpy(tr, t, stolen);
    write_abs_jump(tr + stolen, t + stolen);
    DWORD old;
    if (!VirtualProtect(tr, 64, PAGE_EXECUTE_READ, &old)) { VirtualFree(tr, 0, MEM_RELEASE); return "trampoline protect failed"; }
    *original = tr;
    MemoryBarrier();
    unsigned char patch[24];
    write_abs_jump(patch, detour);
    for (unsigned i = 14; i < 24; ++i) patch[i] = 0xCC;   // never reached: the jump leaves first
    Suspended s;
    if (!open_threads(s)) { close_threads(s); VirtualFree(tr, 0, MEM_RELEASE); return "too many threads"; }
    const char* why = "a thread stood in the target 20 times";
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (!suspend_clear_of(s, reinterpret_cast<std::uintptr_t>(t), reinterpret_cast<std::uintptr_t>(t) + stolen, 0, 0)) { Sleep(2); continue; }
        DWORD prot; bool ok = VirtualProtect(t, stolen, PAGE_EXECUTE_READWRITE, &prot);
        if (ok) { std::memcpy(h.saved, t, stolen); std::memcpy(t, patch, stolen); VirtualProtect(t, stolen, prot, &prot); FlushInstructionCache(GetCurrentProcess(), t, stolen); }
        resume_all(s);
        why = ok ? nullptr : "target protect failed";
        break;
    }
    close_threads(s);
    if (why) { *original = nullptr; VirtualFree(tr, 0, MEM_RELEASE); return why; }
    h.target = t; h.stolen = stolen; h.trampoline = tr; h.installed = true;
    return nullptr;
}

// Restores the original bytes. The trampoline is kept (a thread may still be in it); the caller waits for its own
// detour's in-flight count to reach zero before unloading. [code_lo, code_hi): the adapter's own image. A thread
// standing in it may have entered a detour before counting itself in (code review D3), so the patch is not removed
// while one does.
inline const char* remove(InlineHook& h, std::uintptr_t code_lo = 0, std::uintptr_t code_hi = 0) {
    using namespace hook_detail;
    if (!h.installed) return nullptr;
    Suspended s;
    if (!open_threads(s)) { close_threads(s); return "threads not all opened"; }
    const char* why = "a thread stood in the patch or the adapter's code 50 times";
    for (int attempt = 0; attempt < 50; ++attempt) {
        if (!suspend_clear_of(s, reinterpret_cast<std::uintptr_t>(h.target), reinterpret_cast<std::uintptr_t>(h.target) + h.stolen, code_lo, code_hi)) { Sleep(2); continue; }
        DWORD prot; bool ok = VirtualProtect(h.target, h.stolen, PAGE_EXECUTE_READWRITE, &prot);
        if (ok) { std::memcpy(h.target, h.saved, h.stolen); VirtualProtect(h.target, h.stolen, prot, &prot); FlushInstructionCache(GetCurrentProcess(), h.target, h.stolen); }
        resume_all(s);
        why = ok ? nullptr : "target protect failed";
        break;
    }
    close_threads(s);
    if (!why) h.installed = false;
    return why;
}

// After every hook is removed and the detours' in-flight count is zero: true when, with every other thread suspended
// once, none stands in [code_lo, code_hi) (the adapter's image). A thread that counted itself out may still be on its
// way out of a detour; a sleep cannot show that it has left (code review D3). False: keep the module loaded.
inline bool quiet(std::uintptr_t code_lo, std::uintptr_t code_hi) {
    using namespace hook_detail;
    Suspended s;
    if (!open_threads(s)) { close_threads(s); return false; }
    bool clear = false;
    for (int attempt = 0; attempt < 50 && !clear; ++attempt) {
        clear = suspend_clear_of(s, code_lo, code_hi, 0, 0);
        if (clear) resume_all(s); else Sleep(2);
    }
    close_threads(s);
    return clear;
}

} // namespace lg_dwm
