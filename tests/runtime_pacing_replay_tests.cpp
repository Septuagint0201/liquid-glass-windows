#include "../mods/liquid-glass-taskbar/runtime/pacing_replay.hpp"
#include "pacing_phase_fixture.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <vector>

using lg_runtime::PacingReplay;
using liquid_glass::taskbar::PendingFramePacer;
constexpr long long second=10000000;
void require(bool condition,const char* message) {
    if(!condition) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
void conserved(PacingReplay::Summary s) {
    require(s.unique_sequences==s.actual_unique+s.replaced_unattempted+s.tail_unattempted,"source identity partition");
    require(!s.duplicate_grants && !s.invalid_identity && !s.pending_mismatch,"valid pending stream identity/replay");
    require(s.actual==s.actual_unique && s.actual==s.pending,"attempt totals");
}

// Synthetic callback/producer phases, not a reconstruction of a WGC trace.
// Alternating delivery delay preserves exactly 240 fresh identities/s but shifts
// their arrival relative to a cap schedule anchored on the first observed frame.
PacingReplay::Summary phase(unsigned delay_us,unsigned timer_phase_us,unsigned timer_hz) {
    PendingFramePacer actual; PacingReplay replay;
    for(auto t:pacing_fixture::phase_inputs(delay_us,timer_phase_us,timer_hz))
        replay.add({t.now,t.source,t.sequence,240,t.fresh,actual.accept(t.now,240,t.sequence,t.source)});
    auto s=replay.summary(); conserved(s); return s;
}

int main() {
    static_assert(sizeof(PacingReplay)<512,"shadow replay must use constant small storage");
    PacingReplay long_run; PendingFramePacer actual;
    for(unsigned i=0;i<40000;++i) {
        const auto now=static_cast<long long>(i)*second/480;
        const auto sequence=uint64_t(i/2)+3; // Real source warmup is outside replay.
        const auto source=static_cast<long long>(i/2)*second/240;
        long_run.add({now,source,sequence,240,i%2==0,actual.accept(now,240,sequence,source)});
    }
    auto s=long_run.summary(); conserved(s);
    require(s.ticks==40000 && s.actual==20000 && !s.replaced_unattempted && !s.tail_unattempted,"full stream beyond former 8192-tick boundary");
    require(s.original==20000 && !s.original_mismatch,"streaming original reference");
    require(long_run.summary().ticks==s.ticks,"reading snapshot does not mutate replay");

    PacingReplay recovery; PendingFramePacer recovering;
    const std::vector<PacingReplay::Tick> inputs{
        {0,0,3,60,true,false},{80000,80000,4,60,true,false},
        {170000,80000,4,60,false,false},{180000,180000,5,60,true,false},
        {190000,190000,6,60,true,false}, // Sequence5 replaced before its due slot.
        {3000000,190000,6,60,false,false}, // Tail expires, never granted.
        {3100000,3100000,7,240,true,false}, // Explicit fresh recovery/rate change.
        {3110000,3110000,8,240,true,false}}; // Unattempted tail remains distinct.
    for(auto t:inputs) { t.granted=recovering.accept(t.now,t.rate,t.sequence,t.source); recovery.add(t); }
    s=recovery.summary(); conserved(s);
    require(s.replaced_unattempted==2 && s.tail_unattempted==1 && s.recovered==1,"held/replaced/expired/tail distinctions");
    PacingReplay malformed;
    malformed.add({0,0,1,60,true,true}); malformed.add({1,0,1,60,false,true});
    malformed.add({2,2,3,60,true,false}); malformed.add({3,3,2,60,true,false});
    require(malformed.summary().duplicate_grants==1 && malformed.summary().invalid_identity==2
        && malformed.summary().pending_mismatch>0,"duplicate/reversed/skipped identities and grant mismatch visible");

    require(phase(0,0,0).actual==2400,"steady producer baseline");
    require(phase(1000,0,0).actual==1200,"callback phase alone can halve anchored-cap output");
    unsigned cases{}; uint64_t minimum=2400,maximum{};
    std::cout<<"synthetic_phase delay_us,timer_phase_us,timer_hz,ticks,inputs,grants,replaced,tail\n";
    for(unsigned delay:{0U,250U,500U,750U,1000U,1500U})
        for(unsigned timer_phase:{0U,1000U,2000U,3000U,4000U,5000U,6000U,7000U}) {
            s=phase(delay,timer_phase,120); ++cases;
            require(s.unique_sequences==2400 && s.actual<=2400,"equal source counts and bounded grants across phase sweep");
            minimum=std::min(minimum,s.actual); maximum=std::max(maximum,s.actual);
            std::cout<<"synthetic_phase "<<delay<<','<<timer_phase<<",120,"<<s.ticks<<','<<s.unique_sequences<<','<<s.actual<<','<<s.replaced_unattempted<<','<<s.tail_unattempted<<'\n';
        }
    require(minimum<maximum && maximum==2400,"timer/arrival phase changes grants without changing source rate");
    std::cout<<"PASS pacing_replay ticks=40000 dropped=0 phase_cases="<<cases<<" min_grants="<<minimum<<" max_grants="<<maximum
        <<" synthetic_seconds=10 storage_bytes="<<sizeof(PacingReplay)<<" live_evidence=0\n";
}
