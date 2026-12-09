// Explicit experimental profiling only; cannot supply a renderer decision.
#pragma once
#if !defined(LG_RUNTIME_CREDIT_SHADOW) || (!defined(LG_RUNTIME_OWNED_TEST) && !defined(LG_RUNTIME_CREDIT_NATIVE)) || !defined(LG_RUNTIME_PROFILE) || !defined(LG_RUNTIME_HIGH_REFRESH)
#error Credit shadow requires an explicitly enabled owned high-refresh profile build
#endif
#include <cstdint>
#include <cstdio>
#include "../experiments/pacing/bounded_credit_pacer.hpp"
namespace lg_runtime {
// Independent debt-envelope audit: outstanding grants decay at the previous
// rate, never below zero. Unlike the candidate's credit balance, this starts at
// zero and checks each grant AFTER charging it. No accumulated clock integral.
struct CreditGrantAudit {
    uint64_t errors{},debt{},last_sequence{},minimum_gap{};
    int64_t observed{},last_grant{-1};
    unsigned rate{};
    void add(int64_t now,int64_t source,uint64_t sequence,unsigned fps,bool grant) {
        if(now<0 || !fps || fps>240 || (rate && now<observed)) { errors+=grant; return; }
        if(rate) {
            const auto elapsed=uint64_t(now-observed);
            // debt remains <=25M even when a faulty candidate overdraws: latch
            // the error and cap it below. Multiplication therefore stays safe.
            if(elapsed>25000000) debt=0;
            else { const auto paid=elapsed*rate; debt=paid>=debt ? 0 : debt-paid; }
        }
        observed=now; rate=fps;
        if(!grant) return;
        errors+=!sequence || sequence<=last_sequence || source<0 ||
            (source>now && source-now>100000) || (now>=source && now-source>2500000);
        if(last_grant>=0) {
            const auto gap=uint64_t(now-last_grant);
            if(!minimum_gap || gap<minimum_gap) minimum_gap=gap;
            errors+=gap<5000000 && gap*uint64_t(fps)<5000000;
        }
        debt+=10000000;
        if(debt>15000000) { ++errors; if(debt>25000000) debt=25000000; }
        last_sequence=sequence; last_grant=now;
    }
};
struct CreditShadow {
    struct Summary {
        uint64_t grants{},held{},unique{},replaced{},tail{},candidate_only{},actual_only{},errors{},minimum_gap{};
    };
private:
    liquid_glass::taskbar::experiment::BoundedCreditPacer candidate_;
    CreditGrantAudit audit_;
    Summary totals_;
    uint64_t sequence_{};
    bool attempted_{};
public:
    template<class Tick> void add(const Tick& t) {
        const bool grant=candidate_.accept(t.now,t.rate,t.sequence,t.source);
        audit_.add(t.now,t.source,t.sequence,t.rate,grant);
        totals_.grants+=grant; totals_.held+=grant&&!t.fresh;
        totals_.candidate_only+=grant&&!t.granted; totals_.actual_only+=!grant&&t.granted;
        if(!t.sequence || t.sequence<sequence_) { ++totals_.errors; return; }
        if(t.sequence!=sequence_) {
            totals_.replaced+=sequence_&&!attempted_;
            sequence_=t.sequence; attempted_=false;
        }
        if(grant) { totals_.errors+=attempted_; totals_.unique+=!attempted_; attempted_=true; }
    }
    Summary summary() const {
        auto s=totals_; s.tail=sequence_&&!attempted_; s.errors+=audit_.errors; s.minimum_gap=audit_.minimum_gap; return s;
    }
    void report_fields() const {
        const auto s=summary(); auto u=[](uint64_t n){return static_cast<unsigned long long>(n);};
        std::printf(" credit_schema=1 credit_shadow_only=1 credit_grants=%llu credit_held=%llu credit_unique=%llu credit_replaced=%llu credit_tail=%llu credit_candidate_only=%llu credit_actual_only=%llu credit_errors=%llu credit_min_gap_100ns=%llu",
            u(s.grants),u(s.held),u(s.unique),u(s.replaced),u(s.tail),u(s.candidate_only),u(s.actual_only),u(s.errors),u(s.minimum_gap));
    }
};
}
