// Which captures count as a screen recording (capture_watch.hpp): not this project's own, not an assistant's.
#include "../mods/liquid-glass-taskbar/runtime/capture_watch.hpp"
#include <cstdio>
int main() {
    int failed=0; auto check=[&](bool ok,char const* what){ if(!ok) { ++failed; std::printf("FAIL %s\n",what); } };
    using namespace lg_capture;
    check(assistant(lower(L"C:\\apps\\Codex\\bin\\codex-computer-use.exe")),"codex-computer-use.exe");
    check(assistant(lower(L"C:\\apps\\Codex\\x64\\Codex-Computer-Use-Swift.exe")),"the swift helper, any case");
    check(!assistant(lower(L"C:\\apps\\codex-computer-use\\recorder.exe")),"another program in such a folder");
    check(!assistant(lower(L"C:\\Program Files\\obs-studio\\bin\\64bit\\obs64.exe")),"obs");
    check(!assistant(lower(L"C:\\apps\\Discord\\app-1.0.9275\\Discord.exe")),"discord");
    check(!assistant(lower(L"C:\\x\\codex-computer-user.exe")),"a longer name");
    check(!assistant(L""),"empty");
    check(own(lower(L"C:\\Windows\\explorer.exe")),"explorer is ours");
    check(!own(lower(L"C:\\x\\codex-computer-use.exe")),"the helper is not ours");
    std::printf("%s\n",failed ? "capture watch tests FAILED" : "capture watch tests passed"); return failed;
}
