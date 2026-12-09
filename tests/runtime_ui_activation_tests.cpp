#include "../mods/liquid-glass-taskbar/runtime/ui_activation.hpp"
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <thread>

using lg_runtime::UiActivation;
void require(bool value,char const* message) {
    if(!value) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}

int main() {
    unsigned cases{};
    {
        UiActivation activation;
        require(!activation.requested() && !activation.finished(),"no root leaves no pending activation");
        require(!activation.reject_pending() && !activation.enter(),"no operation cannot claim completion or execute");
        ++cases;
    }
    {
        UiActivation activation;
        require(activation.queue(),"first root schedules activation");
        require(!activation.queue(),"duplicate root while queued is coalesced");
        require(!activation.finished(),"queued work blocks unsubscribe");
        require(activation.enter(),"accepted callback enters once");
        require(!activation.enter() && !activation.queue(),"duplicate Add/callback cannot enter executing activation");
        activation.started();
        require(!activation.reject_pending() && !activation.finished(),"late dispatch error cannot acknowledge active UI");
        activation.retire_ui();
        require(activation.finished(),"UI cleanup acknowledges active runtime");
        require(!activation.queue() && !activation.enter(),"root replay after cleanup cannot restart UI");
        ++cases;
    }
    // These outcomes all require no-start retirement. An abandoned dispatcher
    // callback may still arrive; it must not create a runtime after unsubscribe.
    for(auto outcome:{"dispatch throw","shutdown no callback","canceled","completion error","completion handler registration throw"}) {
        UiActivation activation;
        require(activation.queue(),outcome);
        require(activation.reject_pending() && activation.finished(),outcome);
        require(!activation.enter() && !activation.queue(),"late callback/Add after rejected dispatch is inert");
        require(!activation.reject_pending(),"duplicate completion cannot re-retire");
        ++cases;
    }
    {
        UiActivation activation;
        require(activation.queue() && activation.enter(),"stop arrives while activation executes");
        require(!activation.reject_pending() && !activation.finished(),"error completion cannot retire executing callback");
        activation.retire_ui(); // Callback observed stop before creating Runtime.
        require(activation.finished(),"no-start callback acknowledges only after returning UI ownership");
        activation.started();
        require(activation.finished(),"late started cannot resurrect retired UI");
        ++cases;
    }
    {
        UiActivation activation;
        require(activation.queue() && activation.enter(),"partial initialization starts on UI");
        activation.started(); // begin_ui failed with resources still requiring cleanup.
        require(!activation.finished(),"failed partial activation retains cleanup ownership");
        require(!activation.reject_pending(),"worker cannot replace missing UI cleanup acknowledgement");
        activation.retire_ui();
        require(activation.finished(),"eventual partial-activation cleanup retires");
        ++cases;
    }
    for(unsigned i=0;i<500;++i) {
        UiActivation activation; require(activation.queue(),"race schedule");
        std::atomic<bool> start{};
        bool entered{},rejected{};
        std::thread ui([&] { while(!start.load()) std::this_thread::yield(); entered=activation.enter(); });
        std::thread completion([&] { while(!start.load()) std::this_thread::yield(); rejected=activation.reject_pending(); });
        start=true; ui.join(); completion.join();
        require(entered!=rejected,"dispatch and completion race has exactly one owner");
        require(activation.finished()==rejected,"executing callback is never falsely acknowledged");
        if(entered) { activation.started(); activation.retire_ui(); }
        require(activation.finished() && !activation.enter() && !activation.queue(),"race ends permanently retired");
        ++cases;
    }
    std::cout<<"PASS runtime UI activation cases="<<cases<<" races=500 native_connections=0\n";
}
