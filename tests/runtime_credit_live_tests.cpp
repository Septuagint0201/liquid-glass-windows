#include "../mods/liquid-glass-taskbar/runtime/credit_live.hpp"
#include "../mods/liquid-glass-taskbar/runtime/pacing_replay.hpp"
#include "../mods/liquid-glass-taskbar/runtime/frame_rate_policy.hpp"
#include "pacing_phase_fixture.hpp"
#include <cstdlib>
#include <iostream>
void require(bool ok,const char* why) { if(!ok) {std::cerr<<why<<'\n';std::exit(1);} }
int main() {
    using namespace lg_runtime;
    static_assert(high_credit && !high_pending && channel_version==8);
    unsigned cases{};
    for(unsigned cap:{30U,60U,120U,144U,240U}) for(unsigned input:{1U,5U,15U,240U}) {
        LiveCreditPacer live; PacingReplay replay;
        uint64_t previous{};
        for(unsigned i=0;i<4800;++i) {
            const int64_t now=int64_t(i)*10000000/480;
            const uint64_t sequence=uint64_t(i)*input/480+1;
            const int64_t source=int64_t(sequence-1)*10000000/input;
            const bool grant=live.accept(now,cap,sequence,source);
            replay.add({now,source,sequence,cap,sequence!=previous,grant}); previous=sequence;
        }
        const auto s=replay.summary(); const auto c=replay.credit_summary();
        require(!c.errors && !c.candidate_only && !c.actual_only && s.actual==c.grants,"live/shadow audit mismatch");
        require(s.actual_unique==c.unique && !s.duplicate_grants && !s.invalid_identity,"live unique identities");
        // A last unattempted identity may be granted once, possibly after more
        // credit accrues. Stop cannot invent further identities or waive age.
        unsigned tail_grants{};
        for(int64_t now=100000000;now<=103000000;now+=50000)
            tail_grants+=live.accept(now,240,previous,int64_t(previous-1)*10000000/input);
        require(tail_grants<=1,"retained identity retried");
        require(!live.accept(200000000,240,previous,int64_t(previous-1)*10000000/input),"expired identity granted");
        require(live.accept(200000001,cap,previous+1,200000001),"fresh source recovery");
        ++cases;
    }
    LiveCreditPacer live; PacingReplay replay;
    for(auto t:pacing_fixture::phase_inputs(1000,0,120))
        replay.add({t.now,t.source,t.sequence,240,t.fresh,live.accept(t.now,240,t.sequence,t.source)});
    require(replay.summary().actual==2400 && !replay.credit_summary().errors,"phase-tolerant actual selection");
    require(!replay.credit_summary().candidate_only && !replay.credit_summary().actual_only,"actual matches shadow");
    std::cout<<"PASS credit_live sparse_rate_stop_cases="<<cases<<" phase_grants=2400 channel=8 native_connections=0\n";
}
