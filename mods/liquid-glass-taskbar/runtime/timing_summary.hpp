// Bounded histograms. Quantiles are bucket upper bounds, never exact timings.
#pragma once
#include <array>
#include <cstdint>
#include <algorithm>
namespace lg_runtime {
inline constexpr unsigned timing_metric_count=9;
inline constexpr const char* timing_names[]{"poll_cpu","render_cpu","present_cpu","capture_age","submit_age","present_interval","gpu_crop","gpu_render_copy","poll_to_present"};
struct TimingSummary { uint64_t count{},p50_us{},p95_us{},p99_us{},max_us{},overflow{},invalid{},negative_max_us{}; };
struct TimingHistogram {
    std::array<uint64_t,2048> bins{};
    uint64_t count{},maximum{},overflow{},invalid{},negative_max_us{};
    unsigned step_us{10};
    void add_ticks(int64_t ticks) {
        if(ticks<0) { ++invalid; negative_max_us=std::max(negative_max_us,(uint64_t(-(ticks+1))+10)/10); return; }
        const auto us=(uint64_t(ticks)+9)/10; ++count; maximum=std::max(maximum,us);
        const auto bin=us ? (us-1)/step_us : 0;
        if(bin>=bins.size()) ++overflow; else ++bins[static_cast<size_t>(bin)];
    }
    uint64_t quantile(unsigned percent) const {
        if(!count) return 0;
        const auto rank=(count*percent+99)/100; uint64_t seen{};
        for(size_t i=0;i<bins.size();++i) if((seen+=bins[i])>=rank) return (i+1)*step_us;
        return maximum; // Conservative upper bound for an overflowing percentile.
    }
    TimingSummary summary() const { return {count,quantile(50),quantile(95),quantile(99),maximum,overflow,invalid,negative_max_us}; }
};
}
