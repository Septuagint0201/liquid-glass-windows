#include "../mods/liquid-glass-taskbar/runtime/pacing_replay.hpp"
#include "pacing_phase_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
using lg_runtime::PacingReplay;
using lg_runtime::CreditGrantAudit;
void require(bool condition,const char* message) {
    if(!condition) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
void conserved(const PacingReplay& replay) {
    const auto s=replay.summary(); const auto c=replay.credit_summary();
    require(!c.errors && c.grants==c.unique,"candidate grant audit");
    require(c.unique+c.replaced+c.tail==s.unique_sequences,"candidate identity partition");
    require(c.grants-c.candidate_only==s.actual-c.actual_only,"shared grant intersection");
}
int main() {
    static_assert(sizeof(PacingReplay)<768,"bounded shadow storage");
    unsigned cases{};
    for(bool original:{false,true}) for(unsigned delay:{0U,250U,500U,750U,1000U,1500U})
        for(unsigned phase:{0U,1000U,2000U,3000U,4000U,5000U,6000U,7000U}) {
            PacingReplay replay; liquid_glass::taskbar::FramePacer a; liquid_glass::taskbar::PendingFramePacer b;
            for(auto t:pacing_fixture::phase_inputs(delay,phase,120)) {
                const bool actual=original ? t.fresh&&a.accept(t.now,240) : b.accept(t.now,240,t.sequence,t.source);
                replay.add({t.now,t.source,t.sequence,240,t.fresh,actual});
            }
            conserved(replay); const auto s=replay.summary();
            require(!(original?s.original_mismatch:s.pending_mismatch),"actual policy unchanged");
            require(replay.credit_summary().grants==2400,"phase candidate count"); ++cases;
        }
    PacingReplay full;
    for(unsigned i=0;i<40000;++i) {
        const auto now=int64_t(i)*10000000/480;
        full.add({now,int64_t(i/2)*10000000/240,uint64_t(i/2)+3,240,i%2==0,i%2==0});
    }
    conserved(full); require(full.credit_summary().grants==20000,"all callbacks audited");
    // The oracle must catch faulty grants, not simply trust candidate output.
    CreditGrantAudit duplicate; duplicate.add(0,0,1,240,true); duplicate.add(41667,41667,1,240,true);
    require(duplicate.errors>0,"duplicate oracle");
    CreditGrantAudit gap; gap.add(0,0,1,240,true); gap.add(20833,20833,2,240,true);
    require(gap.errors>0,"half-period oracle");
    CreditGrantAudit burst;
    for(unsigned i=0;i<4;++i) burst.add(i*20834,i*20834,i+1,240,true);
    require(burst.errors>0,"cumulative envelope oracle");
    CreditGrantAudit age; age.add(2500001,0,1,60,true); require(age.errors>0,"age oracle");
    CreditGrantAudit future; future.add(0,100001,1,60,true); require(future.errors>0,"future oracle");
    CreditGrantAudit clock; clock.add(100,100,1,60,true); clock.add(99,99,2,60,true);
    require(clock.errors>0,"clock oracle");
    CreditGrantAudit huge; huge.add(0,0,1,240,true);
    huge.add(std::numeric_limits<int64_t>::max(),std::numeric_limits<int64_t>::max(),2,240,true);
    require(!huge.errors,"long gap no arithmetic overflow");
    // Rate changes conserve prior-rate service rather than resetting the budget.
    CreditGrantAudit rates; rates.add(0,0,1,1,true); rates.add(20834,20834,2,240,true);
    require(rates.errors>0,"rate change cannot refill credit");
    for(uint64_t seed=1;seed<=32;++seed) {
        liquid_glass::taskbar::experiment::BoundedCreditPacer candidate; CreditGrantAudit audit;
        uint64_t random=seed,sequence{}; int64_t now{},source{};
        constexpr unsigned caps[]{1,30,60,120,144,240}; unsigned rate=240;
        for(unsigned i=0;i<20000;++i) {
            random^=random<<13; random^=random>>7; random^=random<<17;
            now+=static_cast<int64_t>(random%60001);
            if(i%41==0) rate=caps[(random>>16)%6];
            if(random%3) {++sequence; source=now;}
            if(i%97==0) source=now+100001;
            if(i%113==0) source=now-2500001;
            audit.add(now,source,sequence,rate,candidate.accept(now,rate,sequence,source));
        }
        require(!audit.errors,"randomized debt audit agrees with independent offline integral oracle");
    }
    full.report();
    std::cout<<"PASS credit_shadow phase_cases="<<cases<<" ticks=40000 random_ticks=640000 storage_bytes="<<sizeof(PacingReplay)<<" live_feedback=0\n";
}
