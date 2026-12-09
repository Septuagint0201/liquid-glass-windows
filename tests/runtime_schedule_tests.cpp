#include "../mods/liquid-glass-taskbar/runtime/schedule_diagnostics.hpp"
#include <iostream>
int main() {
    using namespace lg_runtime;
    ScheduleDiagnostics s;
    if(s.words()!=std::array<uint64_t,schedule_names.size()>{}) return 1;
    s.begin_poll(100); s.decision(false,true,false); ++s.source.empty;
    s.begin_poll(1100); s.decision(true,true,false); ++s.source.dequeued;
    s.begin_poll(2100); s.decision(true,true,false); ++s.source.dequeued;
    s.begin_poll(3100); s.decision(true,false,true); ++s.source.dequeued;
    s.begin_poll(4100); s.decision(true,false,false); ++s.source.dequeued;
    s.begin_poll(5100); s.decision(false,false,false); ++s.source.empty;
    s.begin_poll(105100); s.decision(false,false,false); ++s.source.dequeued; ++s.source.repeat; ++s.source.empty;
    s.begin_poll(305101); ++s.poll_errors;
    const auto words=s.words();
    if(words[0]!=8 || words[1]!=4 || words[2]!=3 || words[3]!=2 || words[4]!=2 || words[5]!=1 || words[6]!=1
        || words[7]!=1 || words[8]!=5 || words[9]!=3 || words[11]!=1 || words[13]!=7 || words[14]!=1
        || words[15]!=1 || words[16]!=20001 || words[17]!=30500) return 2;
    if(s.polls!=s.warmup+s.no_fresh+s.paced+s.granted+s.poll_errors || s.fresh!=s.fresh_warmup+s.paced+s.granted) return 3;
    ScheduleDiagnostics next_generation;
    next_generation.begin_poll(500000); next_generation.decision(true,true,false);
    if(next_generation.words()[13]!=0 || next_generation.words()[17]!=0 || s.polls!=8) return 4;
    s.begin_poll(306101); s.decision(false,false,true); s.attempt(3);
    if(s.polls!=s.warmup+s.no_fresh+s.paced+s.granted+s.poll_errors ||
       s.fresh!=s.fresh_warmup+s.paced+s.fresh_grants || s.granted!=s.fresh_grants+s.held_grants ||
       s.held_grants!=1 || s.duplicate_attempts) return 5;
    s.attempt(3); s.attempt(0); s.attempt(4);
    if(s.duplicate_attempts!=2) return 6;
#if defined(LG_RUNTIME_HIGH_REFRESH) && (defined(LG_RUNTIME_PENDING_FRAME) || defined(LG_RUNTIME_CREDIT_LIVE))
    if(s.words()[18]!=1 || s.words()[19]!=1 || s.words()[20]!=2) return 7;
#endif
    std::cout<<"PASS schedule accounting warmup/fresh/held/no-frame/pacer/error/gaps/generation/duplicate\n";
}
