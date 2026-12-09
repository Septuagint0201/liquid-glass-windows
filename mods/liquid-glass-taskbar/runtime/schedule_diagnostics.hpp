#pragma once
#include <array>
#include <algorithm>
#include <cstdint>

namespace lg_runtime {
// High-refresh diagnostics only. Counts have no warmup exclusion and cover one
// surface generation. They observe decisions; they never make pacing decisions.
struct SourcePollCounts {
    uint64_t dequeued{},empty{},epoch{},repeat{},old{};
};
inline constexpr std::array schedule_names{
    "polls","fresh","warmup","fresh_warmup","no_fresh","paced","granted","poll_errors",
    "dequeued","empty","epoch","repeat","old","gap_samples","gap_over_10ms",
    "gap_over_20ms","gap_max_us","elapsed_us"
#if defined(LG_RUNTIME_HIGH_REFRESH) && (defined(LG_RUNTIME_PENDING_FRAME) || defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_CREDIT_NATIVE))
    ,"fresh_grants","held_grants","duplicate_attempts"
#endif
    };
inline constexpr std::array dispatch_names{"rendering","timer","reentrant","detached"};
struct ScheduleDiagnostics {
    SourcePollCounts source;
    uint64_t polls{},fresh{},warmup{},fresh_warmup{},no_fresh{},paced{},granted{},poll_errors{};
    uint64_t gap_samples{},gap_over_10ms{},gap_over_20ms{},gap_max_us{};
    int64_t first{},last{};
    uint64_t fresh_grants{},held_grants{},duplicate_attempts{},attempted_sequence{};
    void attempt(uint64_t sequence) {
        if(!sequence || sequence<=attempted_sequence) ++duplicate_attempts;
        attempted_sequence=sequence;
    }
    void begin_poll(int64_t ticks) {
        if(polls) {
            const auto gap=uint64_t(std::max<int64_t>(0,ticks-last));
            ++gap_samples;
            gap_over_10ms+=gap>100000; gap_over_20ms+=gap>200000;
            gap_max_us=std::max(gap_max_us,(gap+9)/10);
        } else first=ticks;
        last=ticks; ++polls;
    }
    void decision(bool is_fresh,bool is_warmup,bool is_granted) {
        fresh+=is_fresh;
        if(is_warmup) { ++warmup; fresh_warmup+=is_fresh; }
        else if(is_granted) { ++granted; if(is_fresh) ++fresh_grants; else ++held_grants; }
        else if(!is_fresh) ++no_fresh;
        else ++paced;
    }
    auto words() const {
        return std::array<uint64_t,schedule_names.size()>{polls,fresh,warmup,fresh_warmup,no_fresh,paced,granted,poll_errors,
            source.dequeued,source.empty,source.epoch,source.repeat,source.old,gap_samples,gap_over_10ms,
            gap_over_20ms,gap_max_us,uint64_t(std::max<int64_t>(0,last-first)/10)
#if defined(LG_RUNTIME_HIGH_REFRESH) && (defined(LG_RUNTIME_PENDING_FRAME) || defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_CREDIT_NATIVE))
            ,fresh_grants,held_grants,duplicate_attempts
#endif
            };
    }
};
}
