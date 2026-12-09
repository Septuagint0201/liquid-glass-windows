// Constant-memory experimental shadow replay. No feedback into the renderer.
#pragma once
#include <cstdio>
#include "liquid_glass/taskbar/frame_pacer.hpp"
#ifdef LG_RUNTIME_CREDIT_SHADOW
#include "credit_shadow.hpp"
#endif
namespace lg_runtime {
struct PacingReplay {
    struct Tick { long long now{},source{}; uint64_t sequence{}; unsigned rate{}; bool fresh{},granted{}; };
    struct Summary {
        uint64_t ticks{},actual{},original{},pending{},recovered{},original_mismatch{},pending_mismatch{};
        uint64_t unique_sequences{},actual_unique{},replaced_unattempted{},tail_unattempted{},duplicate_grants{},invalid_identity{};
    };
private:
    liquid_glass::taskbar::FramePacer original_;
    liquid_glass::taskbar::PendingFramePacer pending_;
    Summary totals_;
    uint64_t sequence_{};
    bool attempted_{};
#ifdef LG_RUNTIME_CREDIT_SHADOW
    CreditShadow credit_;
#endif
public:
    void add(Tick t) {
#ifdef LG_RUNTIME_CREDIT_SHADOW
        credit_.add(t);
#endif
        const bool a=t.fresh && original_.accept(t.now,t.rate);
        const bool b=pending_.accept(t.now,t.rate,t.sequence,t.source);
        ++totals_.ticks; totals_.original+=a; totals_.pending+=b; totals_.actual+=t.granted;
        totals_.recovered+=b && !t.fresh;
        totals_.original_mismatch+=a!=t.granted; totals_.pending_mismatch+=b!=t.granted;
        // Count only identities actually observed after source warmup. A lost
        // identity means it was replaced without a grant, not a GPU Present loss.
        if(!t.sequence || t.sequence<sequence_) { ++totals_.invalid_identity; return; }
        if(t.sequence!=sequence_) {
            if(sequence_ && !attempted_) ++totals_.replaced_unattempted;
            if(sequence_ && (!t.fresh || t.sequence!=sequence_+1)) ++totals_.invalid_identity;
            sequence_=t.sequence; attempted_=false; ++totals_.unique_sequences;
        } else if(t.fresh) ++totals_.invalid_identity;
        if(t.granted) {
            if(attempted_) ++totals_.duplicate_grants;
            else { attempted_=true; ++totals_.actual_unique; }
        }
    }
    Summary summary() const {
        auto result=totals_; result.tail_unattempted=sequence_ && !attempted_; return result;
    }
#ifdef LG_RUNTIME_CREDIT_SHADOW
    CreditShadow::Summary credit_summary() const { return credit_.summary(); }
#endif
    void report() const {
        const auto s=summary(); auto u=[](uint64_t n){return static_cast<unsigned long long>(n);};
        std::printf("pacing_replay schema=2 ticks=%llu dropped=0 actual=%llu original=%llu pending=%llu recovered_without_fresh=%llu original_mismatch=%llu pending_mismatch=%llu unique_sequences=%llu actual_unique=%llu replaced_unattempted=%llu tail_unattempted=%llu duplicate_grants=%llu invalid_identity=%llu",
            u(s.ticks),u(s.actual),u(s.original),u(s.pending),u(s.recovered),u(s.original_mismatch),u(s.pending_mismatch),
            u(s.unique_sequences),u(s.actual_unique),u(s.replaced_unattempted),u(s.tail_unattempted),u(s.duplicate_grants),u(s.invalid_identity));
#ifdef LG_RUNTIME_CREDIT_SHADOW
        credit_.report_fields();
#endif
        std::printf("\n");
    }
};
}
