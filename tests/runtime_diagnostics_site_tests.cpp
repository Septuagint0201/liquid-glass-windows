#include "../mods/liquid-glass-taskbar/runtime/diagnostics_site.hpp"
#include <cstdlib>
#include <iostream>
#include <thread>

void require(bool value,char const* message) {
    if(!value) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
// A real IUnknown implementation with observable ownership; the fixture itself
// lives on the stack, so Release records references without deleting it.
struct TestSite final : IUnknown {
    std::atomic<ULONG> references{1};
    lg_runtime::DiagnosticsSite* reenter{};
    HRESULT __stdcall QueryInterface(REFIID iid,void** value) override {
        if(!value) return E_POINTER; *value=nullptr;
        if(!IsEqualIID(iid,IID_IUnknown)) return E_NOINTERFACE;
        *value=static_cast<IUnknown*>(this); AddRef(); return S_OK;
    }
    ULONG __stdcall AddRef() override { return ++references; }
    ULONG __stdcall Release() override {
        const auto result=--references;
        if(reenter) {
            void* value=reinterpret_cast<void*>(1);
            require(reenter->query(IID_IUnknown,&value)==E_FAIL && !value,"Release may re-enter GetSite after detach");
        }
        return result;
    }
};

int main() {
    unsigned cases{};
    {
        TestSite container;
        lg_runtime::DiagnosticsSite association;
        void* result=reinterpret_cast<void*>(1);
        require(!association.attached(),"worker cannot subscribe before initial association");
        require(association.query(IID_IUnknown,nullptr)==E_POINTER,"GetSite validates output pointer");
        require(association.query(IID_IUnknown,&result)==E_FAIL && !result,"GetSite before SetSite has no association");
        require(association.attach(&container) && container.references==2,"SetSite retains one public reference");
        require(association.attached(),"worker sees live association before starting");
        require(!association.attach(&container) && container.references==2,"duplicate attach does not retain extra reference");
        require(association.query(IID_IUnknown,&result)==S_OK && result==static_cast<IUnknown*>(&container)
            && container.references==3,"GetSite returns independently owned COM reference");
        static_cast<IUnknown*>(result)->Release();
        // Active diagnostics owns independent private references until cleanup.
        container.AddRef();
        container.reenter=&association;
        association.detach();
        container.reenter=nullptr;
        require(association.detached() && !association.attached() && container.references==2,"detached-before-worker-start refuses subscription and keeps private cleanup alive");
        result=reinterpret_cast<void*>(1);
        require(association.query(IID_IUnknown,&result)==E_FAIL && !result,"GetSite after SetSite null fails");
        require(!association.attach(&container) && container.references==2,"single-session TAP cannot reattach after detach");
        association.detach(); require(container.references==2,"repeated null is idempotent");
        container.Release(); require(container.references==1,"private cleanup can release normally");
        ++cases;
    }
    {
        TestSite container;
        { lg_runtime::DiagnosticsSite association; require(association.attach(&container),"destructor fixture attaches"); }
        require(container.references==1,"destructor releases remaining public association");
        ++cases;
    }
    for(unsigned i=0;i<500;++i) {
        TestSite container; lg_runtime::DiagnosticsSite association; std::atomic<bool> start{};
        std::thread attach([&] { while(!start.load()) std::this_thread::yield(); (void)association.attach(&container); });
        std::thread detach([&] { while(!start.load()) std::this_thread::yield(); association.detach(); });
        start=true; attach.join(); detach.join();
        void* result=reinterpret_cast<void*>(1);
        require(association.detached() && container.references==1,"attach/detach race balances references");
        require(association.query(IID_IUnknown,&result)==E_FAIL && !result,"attach/detach race leaves GetSite closed");
        ++cases;
    }
    {
        TestSite container; lg_runtime::DiagnosticsSite association; std::atomic<bool> start{};
        require(association.attach(&container),"query/detach fixture attaches");
        std::thread query([&] {
            while(!start.load()) std::this_thread::yield();
            for(unsigned i=0;i<1000;++i) {
                void* result=reinterpret_cast<void*>(1); const auto hr=association.query(IID_IUnknown,&result);
                require((hr==S_OK && result==static_cast<IUnknown*>(&container)) || (hr==E_FAIL && !result),"concurrent GetSite returns valid owned reference or no site");
                if(result) static_cast<IUnknown*>(result)->Release();
            }
        });
        start=true; association.detach(); query.join();
        require(container.references==1,"concurrent GetSite/detach balances references");
        ++cases;
    }
    std::cout<<"PASS diagnostics site COM ownership cases="<<cases<<" attach_detach_races=500 concurrent_queries=1000 native_connections=0\n";
}
