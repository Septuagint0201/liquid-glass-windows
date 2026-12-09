#include "../mods/liquid-glass-taskbar/experiments/pacing/bounded_credit_pacer.hpp"
#include "liquid_glass/taskbar/frame_pacer.hpp"
#include "pacing_phase_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>

using Candidate=liquid_glass::taskbar::experiment::BoundedCreditPacer;
using Baseline=liquid_glass::taskbar::PendingFramePacer;
constexpr std::int64_t second=10000000;
void require(bool value,const char* why) { if(!value){std::cerr<<"FAIL "<<why<<'\n';std::exit(1);} }

// Independent grant-envelope oracle. Integrate every valid clock/rate update,
// then check ALL grant-to-grant intervals via the running minimum of
// (grant_index*cost - integral). This is not a second token-bucket implementation.
struct Audit {
    std::int64_t observed{},integral{},last_time{},minimum{};
    std::uint64_t grants{},last_sequence{}; unsigned previous_rate{};
    bool add(std::int64_t now,unsigned rate,std::uint64_t sequence,std::int64_t source,bool granted) {
        if(previous_rate) integral+=(now-observed)*previous_rate;
        observed=now;previous_rate=rate;
        if(!granted) return true;
        if(!sequence || sequence<=last_sequence || source<0 || source-now>100000 || now-source>2500000) return false;
        if(grants && now-last_time<static_cast<std::int64_t>((Candidate::cost+2*rate-1)/(2*rate))) return false;
        const auto transformed=static_cast<std::int64_t>(grants)*second-integral;
        minimum=grants ? std::min(minimum,transformed) : transformed;
        if(transformed-minimum+second>static_cast<std::int64_t>(Candidate::capacity)) return false;
        ++grants;last_sequence=sequence;last_time=now;return true;
    }
};

void boundaries() {
    for(unsigned rate:{1U,30U,60U,120U,144U,240U}) {
        Candidate p; const auto gap=static_cast<std::int64_t>((Candidate::cost+2*rate-1)/(2*rate));
        require(p.accept(0,rate,1,0),"initial valid frame");
        require(!p.accept(0,rate,2,0),"no same-timestamp burst");
        require(!p.accept(gap-1,rate,2,gap-1),"minimum gap below boundary");
        require(p.accept(gap,rate,2,gap),"minimum gap inclusive boundary");
        for(unsigned i=0;i<100;++i) require(!p.accept(gap,i%2 ? 30:240,3,gap),"rate toggles cannot mint credit");
        require(!p.accept(gap-1,240,3,gap),"reversed time rejected across rate change");
        require(!p.accept(10*second,rate,2,10*second),"idle cannot retry an attempted texture");
        require(!p.accept(10*second,rate,3,0),"stale input cannot use saved credit");
        require(p.accept(10*second,rate,4,10*second),"fresh input resumes after stopped source");
        for(unsigned i=0;i<100;++i) require(!p.accept(10*second,rate,5+i,10*second),"long idle never accumulates a catch-up burst");
    }
    Candidate invalid;
    require(!invalid.accept(-1,240,1,0) && !invalid.accept(0,0,1,0) && !invalid.accept(0,241,1,0)
        && !invalid.accept(0,240,0,0) && !invalid.accept(0,240,1,-1),"invalid clock/rate/identity/source");
    require(invalid.accept(0,240,1,0),"invalid input consumes no attempt or credit");
    Candidate age,future;
    require(!age.accept(2500001,240,1,0) && age.accept(2500001,240,1,1),"250ms source-age boundary and invalid recovery");
    require(!future.accept(0,240,1,100001) && future.accept(0,240,1,100000),"10ms future boundary and invalid recovery");
    Candidate overflow;
    const auto max=std::numeric_limits<std::int64_t>::max();
    require(overflow.accept(0,240,1,0) && overflow.accept(max-1000000,240,2,max-1000000)
        && !overflow.accept(max-1000000,240,3,max-1000000) && overflow.accept(max,240,3,max),"saturate large clock gaps before multiply");
    Candidate lower;
    require(lower.accept(0,240,1,0),"rate transition starts");
    require(!lower.accept(100000,30,2,100000),"lower cap applies its own minimum gap despite old high-rate credit");
    require(lower.accept(166667,30,2,166667),"lower cap recovers when gap is safe");
    Audit bad;
    require(bad.add(0,240,1,0,true) && !bad.add(1,240,2,1,true),"oracle rejects an unbounded fresh-only policy");
}

int main() {
    static_assert(sizeof(Candidate)<=64,"prototype uses bounded scalar state");
    boundaries();
    unsigned phase_cases{},strict_gains{}; std::uint64_t old_min=2400,new_min=2400;
    std::cout<<"credit_phase delay_us,timer_phase_us,timer_hz,baseline,candidate\n";
    for(unsigned timer:{0U,120U}) for(unsigned delay:{0U,250U,500U,750U,1000U,1500U})
        for(unsigned timer_phase:{0U,1000U,2000U,3000U,4000U,5000U,6000U,7000U}) {
            Candidate p; Baseline baseline; Audit audit; unsigned original{};
            for(auto t:pacing_fixture::phase_inputs(delay,timer_phase,timer)) {
                original+=baseline.accept(t.now,240,t.sequence,t.source);
                const auto granted=p.accept(t.now,240,t.sequence,t.source);
                require(audit.add(t.now,240,t.sequence,t.source,granted),"phase envelope/identity/gap/age");
            }
            require(audit.grants==2400,"bounded delay phase fixture retains every input");
            strict_gains+=audit.grants>original; ++phase_cases;
            old_min=std::min(old_min,std::uint64_t(original));new_min=std::min(new_min,audit.grants);
            std::cout<<"credit_phase "<<delay<<','<<timer_phase<<','<<timer<<','<<original<<','<<audit.grants<<'\n';
        }
    unsigned rate_cases{},sparse_cases{};
    {
        Candidate p; Audit audit;
        // 3ms alternating delay exceeds the 2.0834ms minimum-gap budget at240.
        // Dropping is intentional here; throughput must not waive burst safety.
        for(auto t:pacing_fixture::phase_inputs(3000,0,0))
            require(audit.add(t.now,240,t.sequence,t.source,p.accept(t.now,240,t.sequence,t.source)),"over-budget jitter remains safe");
        require(audit.grants==1200,"large jitter cannot buy unsafe catch-up grants");
    }
    for(unsigned rate:{1U,30U,60U,120U,144U,240U}) {
        Candidate p; Audit audit;
        // Adversarial fresh input at 10kHz checks sliding-window, not just total, rate.
        for(unsigned i=0;i<100000;++i) {
            const auto time=std::int64_t(i)*1000;
            require(audit.add(time,rate,i+1,time,p.accept(time,rate,i+1,time)),"saturated arbitrary-window rate bound");
        }
        require(audit.grants>=rate*10 && audit.grants<=rate*10+1,"saturated output retains cap with bounded initial allowance");
        ++rate_cases;
        for(unsigned source:{1U,5U,15U}) {
            Candidate sparse; Audit check;
            for(unsigned i=0;i<4800;++i) {
                const auto time=std::int64_t(i)*second/480;
                const auto sequence=std::uint64_t(i)*source/480+1;
                const auto stamp=std::int64_t(sequence-1)*second/source;
                require(check.add(time,rate,sequence,stamp,sparse.accept(time,rate,sequence,stamp)),"sparse rate/identity safety");
            }
            const auto expected=std::min(source,rate)*10;
            require(check.grants>=expected && check.grants<=expected+1,"sparse source has no invented frames");++sparse_cases;
        }
    }
    unsigned random_cases{};
    for(std::uint64_t seed=1;seed<=32;++seed) {
        Candidate p; Audit audit; std::uint64_t random=seed,sequence{}; std::int64_t now{},stamp{};
        unsigned rate=240; constexpr unsigned rates[]{1,30,60,120,144,240};
        for(unsigned i=0;i<20000;++i) {
            random^=random<<13;random^=random>>7;random^=random<<17;
            now+=static_cast<std::int64_t>(random%60001);
            if(i%41==0) rate=rates[(random>>16)%6];
            if(random%3) { ++sequence; stamp=now; }
            if(i%97==0) stamp=now+100001;
            if(i%113==0) stamp=now-2500001;
            require(audit.add(now,rate,sequence,stamp,p.accept(now,rate,sequence,stamp)),"jitter/rate-change integrated envelope");
        }
        require(audit.grants>0,"random stream made progress");++random_cases;
    }
    std::cout<<"PASS bounded_credit phase_cases="<<phase_cases<<" strict_gains="<<strict_gains<<" baseline_min="<<old_min
        <<" candidate_min="<<new_min<<" saturated_cases="<<rate_cases<<" sparse_cases="<<sparse_cases
        <<" random_cases="<<random_cases<<" random_ticks=640000 over_budget_grants=1200 storage_bytes="<<sizeof(Candidate)<<" live_evidence=0\n";
}
