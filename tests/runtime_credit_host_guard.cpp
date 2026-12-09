// Load only in this test process, which has no owned fixture window. No Explorer
// connection, XAML diagnostics initialization or visual-tree subscription.
#include <windows.h>
#include <ocidl.h>
#include <iostream>
#include "../mods/liquid-glass-taskbar/runtime/control_channel.hpp"
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    auto dll=LoadLibraryW(argv[1]); if(!dll) return 3;
    auto get=reinterpret_cast<HRESULT (__stdcall*)(REFCLSID,REFIID,void**)>(GetProcAddress(dll,"DllGetClassObject"));
    if(!get) return 4;
    IClassFactory* factory{};
    if(FAILED(get(lg_runtime::runtime_clsid,IID_IClassFactory,reinterpret_cast<void**>(&factory)))) return 5;
    IObjectWithSite* tap{};
    const auto created=factory->CreateInstance(nullptr,IID_IObjectWithSite,reinterpret_cast<void**>(&tap));
    if(FAILED(created)) {factory->Release();return 6;}
    // A real IUnknown, but deliberately no diagnostics interfaces. The owned
    // host gate must return ACCESSDENIED before any QueryInterface/Advise.
    const auto result=tap->SetSite(factory);
    tap->Release(); factory->Release();
    if(result!=E_ACCESSDENIED) {std::cerr<<"Unexpected host result "<<std::hex<<result<<'\n';return 7;}
    std::cout<<"PASS credit_host_guard refused_before_site_query=1 native_connections=0\n";
    return 0;
}
