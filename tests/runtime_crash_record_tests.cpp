// The crash recorder writes a stowed exception's origin stack and lets the crash go on.
// Run as: liquid_glass_runtime_crash_record            (parent: checks the child's record)
//         liquid_glass_runtime_crash_record --raise    (child: raises the stowed exception)
#include "../mods/liquid-glass-taskbar/runtime/crash_record.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
__declspec(noinline) static void* here() { return __builtin_return_address(0); }
int wmain(int argc,wchar_t** argv) {
    if(argc>1 && std::wstring_view(argv[1])==L"--raise") {
        lg_crash::Recorder recorder;
        lg_crash::note(L"test guard",E_FAIL,L"guard note");
        static void* frames[3]{here(),reinterpret_cast<void*>(&wmain),nullptr};
        static lg_crash::StowedV2 info{};
        info.header={sizeof(info),0x53453032}; info.result=static_cast<HRESULT>(0x8000FFFF); info.form=1; info.thread=GetCurrentThreadId()/4;
        info.trace.address=frames[0]; info.trace.word_size=sizeof(void*); info.trace.words=2; info.trace.stack=frames;
        static lg_crash::StowedV2* list[1]{&info};
        const ULONG_PTR parameters[2]{reinterpret_cast<ULONG_PTR>(list),1};
        RaiseException(0xC000027B,EXCEPTION_NONCONTINUABLE,2,parameters);
        return 0; // not reached
    }
    wchar_t dir[MAX_PATH]{}; GetTempPathW(MAX_PATH,dir);
    std::wstring temp=std::wstring(dir)+L"lg-crash-record-"+std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(temp.c_str(),nullptr);
    std::wstring env=L"TMP="+temp+L"\\"; _wputenv(env.c_str()); env=L"TEMP="+temp+L"\\"; _wputenv(env.c_str());
    wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr,self,MAX_PATH);
    std::wstring command=L"\""+std::wstring(self)+L"\" --raise";
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    if(!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)) { std::cout<<"FAIL runtime_crash_record spawn\n"; return 1; }
    WaitForSingleObject(pi.hProcess,20000); DWORD code{}; GetExitCodeProcess(pi.hProcess,&code); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    std::wstring text;
    if(HANDLE in=CreateFileW((temp+L"\\LiquidGlass-crash.txt").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr); in!=INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size{}; GetFileSizeEx(in,&size); text.resize(size_t(size.QuadPart)/sizeof(wchar_t));
        DWORD read{}; ReadFile(in,text.data(),DWORD(text.size()*sizeof(wchar_t)),&read,nullptr); CloseHandle(in);
    }
    unsigned checks{}; auto check=[&](bool value,char const* what){ ++checks; if(!value) { std::cout<<"FAIL runtime_crash_record "<<what<<"\n"; std::exit(1); } };
    check(code==0xC000027B,"the crash goes on (child ended with the stowed exception code)");
    check(text.find(L"caught in test guard hr=0x80004005 guard note")!=std::wstring::npos,"guard note written");
    check(text.find(L"stowed exception pid=")!=std::wstring::npos,"stowed exception line");
    check(text.find(L"hr=0x8000FFFF form=1")!=std::wstring::npos,"stowed result and form");
    check(text.find(L"    0 liquid_glass_runtime_crash_record.exe+0x")!=std::wstring::npos,"origin frame resolved to the module");
    check(text.find(L"  thread stack")!=std::wstring::npos,"thread stack written");
    std::cout<<"PASS runtime_crash_record checks="<<checks<<"\n";
    return 0;
}
