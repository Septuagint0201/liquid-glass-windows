// Crash record (2026-11-17). Explorer ended four times with a stowed exception (0xC000027B,
// HRESULT 0x8000FFFF) in Windows.UI.Xaml.dll while a session ran. That is how XAML ends the
// process when an error escapes a callback; Windows' own report of it is readable only by an
// administrator. This handler writes the stowed errors' origin stacks (module + offset) to
// %TEMP%\LiquidGlass-crash.txt and lets the crash continue as before: it changes nothing else.
// Callback guards in the runtime note the faults they catch in the same file.
#pragma once
#include <windows.h>
#include <cwchar>
#include <string>
#include <algorithm>
#include <iterator>

namespace lg_crash {
struct StowedHeader { ULONG size; ULONG signature; };
struct StowedV2 {
    StowedHeader header; HRESULT result;
    ULONG form:2; ULONG thread:30;
    union { struct { void* address; ULONG word_size; ULONG words; void* stack; } trace; wchar_t* text; };
    ULONG nested_type; void* nested;
};
inline void write(wchar_t const* text) {
    wchar_t path[MAX_PATH]{}; GetTempPathW(MAX_PATH,path); wcscat_s(path,L"LiquidGlass-crash.txt");
    HANDLE file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{}; GetFileSizeEx(file,&size);
    if(size.QuadPart<(1LL<<20)) { DWORD written{}; WriteFile(file,text,DWORD(wcslen(text)*sizeof(wchar_t)),&written,nullptr); }
    CloseHandle(file);
    OutputDebugStringW(text);
}
inline void stamp(wchar_t* out,size_t count) {
    SYSTEMTIME t{}; GetLocalTime(&t);
    swprintf_s(out,count,L"%04u-%02u-%02u %02u:%02u:%02u.%03u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
}
// "module+0xoffset" for a code address.
inline void where(void* address,wchar_t* out,size_t count) {
    HMODULE module{}; wchar_t name[MAX_PATH]{L"?"};
    if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,static_cast<LPCWSTR>(address),&module) && module)
        GetModuleFileNameW(module,name,MAX_PATH);
    wchar_t const* leaf=wcsrchr(name,L'\\'); leaf=leaf ? leaf+1 : name;
    swprintf_s(out,count,L"%s+0x%llx",leaf,static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address)-reinterpret_cast<uintptr_t>(module)));
}
// A fault a callback guard caught (the process goes on).
inline void note(wchar_t const* callback,HRESULT result,wchar_t const* message=nullptr) {
    wchar_t time[32]{},row[512]{}; stamp(time,32);
    swprintf_s(row,L"%s caught in %s hr=0x%08X %s\r\n",time,callback,unsigned(result),message ? message : L"");
    write(row);
}
inline LONG CALLBACK handler(EXCEPTION_POINTERS* info) {
    constexpr DWORD stowed=0xC000027B;
    if(!info || !info->ExceptionRecord || info->ExceptionRecord->ExceptionCode!=stowed) return EXCEPTION_CONTINUE_SEARCH;
    static LONG once{}; if(InterlockedExchange(&once,1)) return EXCEPTION_CONTINUE_SEARCH;
    wchar_t time[32]{},row[1024]{},at[MAX_PATH+32]{}; stamp(time,32);
    auto const& record=*info->ExceptionRecord;
    where(record.ExceptionAddress,at,std::size(at));
    swprintf_s(row,L"%s stowed exception pid=%lu tid=%lu at %s count=%llu\r\n",time,GetCurrentProcessId(),GetCurrentThreadId(),at,
        record.NumberParameters>=2 ? static_cast<unsigned long long>(record.ExceptionInformation[1]) : 0ULL);
    write(row);
    // No structured exception handling with this compiler: memory is checked before it is read.
    auto readable=[](void const* address,size_t bytes) {
        if(!address) return false;
        MEMORY_BASIC_INFORMATION m{};
        if(!VirtualQuery(address,&m,sizeof(m)) || m.State!=MEM_COMMIT || (m.Protect&(PAGE_GUARD|PAGE_NOACCESS))) return false;
        constexpr DWORD ok=PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY;
        return (m.Protect&ok)!=0 && static_cast<char const*>(address)+bytes<=static_cast<char const*>(m.BaseAddress)+m.RegionSize;
    };
    auto list=record.NumberParameters>=2 ? reinterpret_cast<StowedV2**>(record.ExceptionInformation[0]) : nullptr;
    const size_t count=record.NumberParameters>=2 ? std::min<size_t>(static_cast<size_t>(record.ExceptionInformation[1]),8) : 0;
    if(count && !readable(list,sizeof(void*)*count)) write(L"  stowed list unreadable\r\n");
    else for(size_t i=0;i<count;++i) {
        auto const* s=list[i]; if(!readable(s,sizeof(StowedV2))) { write(L"  stowed entry unreadable\r\n"); continue; }
        swprintf_s(row,L"  stowed[%zu] signature=0x%08lX hr=0x%08X form=%lu thread=%lu nested=%lu\r\n",i,s->header.signature,unsigned(s->result),ULONG(s->form),ULONG(s->thread)*4,s->nested_type);
        write(row);
        const ULONG words=s->form==1 ? std::min<ULONG>(s->trace.words,48) : 0;
        if(words && s->trace.word_size==sizeof(void*) && readable(s->trace.stack,sizeof(void*)*words)) {
            auto origin=static_cast<void* const*>(s->trace.stack);
            for(ULONG f=0;f<words;++f) { where(origin[f],at,std::size(at)); swprintf_s(row,L"    %2lu %s\r\n",f,at); write(row); }
        } else if(s->form==2 && readable(s->text,2)) { swprintf_s(row,L"    text %.400s\r\n",s->text); write(row); }
    }
    // The failing thread's own stack (the XAML frame that ended the process, and its caller).
    void* frames[48]{}; const USHORT n=RtlCaptureStackBackTrace(0,48,frames,nullptr);
    write(L"  thread stack\r\n");
    for(USHORT f=0;f<n;++f) { where(frames[f],at,std::size(at)); swprintf_s(row,L"    %2u %s\r\n",f,at); write(row); }
    return EXCEPTION_CONTINUE_SEARCH;
}
// Present while a session's UI callbacks exist; removed before the runtime goes away.
class Recorder {
    void* handle_{};
public:
    Recorder() { handle_=AddVectoredExceptionHandler(0,handler); }
    ~Recorder() { if(handle_) RemoveVectoredExceptionHandler(handle_); }
    Recorder(Recorder const&)=delete; Recorder& operator=(Recorder const&)=delete;
};
}
