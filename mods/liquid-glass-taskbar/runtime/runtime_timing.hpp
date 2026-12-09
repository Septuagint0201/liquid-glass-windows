#pragma once
#include "timing_summary.hpp"
#include "schedule_diagnostics.hpp"
#ifdef LG_RUNTIME_CREDIT_NATIVE
#include "pacing_replay.hpp"
#endif
namespace lg_runtime {
struct RuntimeTiming {
#ifdef LG_RUNTIME_CREDIT_NATIVE
    PacingReplay credit;
    uint64_t generation{};
#endif
#ifdef LG_RUNTIME_HIGH_REFRESH
    ScheduleDiagnostics schedule;
#endif
    std::array<TimingHistogram,timing_metric_count> metrics;
    lg_live::w::GpuTimestampQueries crop,render;
    std::array<lg_live::w::GpuTimestampStatistics,2> query_stats{};
    uint64_t attempts{},presented{},busy{},query_init_failed{};
    long long previous_present{};
    bool finished{};
    RuntimeTiming() { for(unsigned i=3;i<=5;++i) metrics[i].step_us=100; }
    void initialize(lg_live::w::D3D11Device& device) {
        if(!crop.initialize(device)) ++query_init_failed;
        if(!render.initialize(device)) ++query_init_failed;
    }
    void poll(ID3D11DeviceContext* context) {
        for(auto pair:{std::pair{&crop,6U},std::pair{&render,7U}}) {
            const auto result=pair.first->poll(context);
            for(size_t i=0;i<result.valid_sample_count;++i) if(result.valid_samples[i].frame_id>60)
                metrics[pair.second].add_ticks(static_cast<int64_t>(std::ceil(result.valid_samples[i].milliseconds*10000)));
        }
        query_stats={crop.statistics(),render.statistics()};
    }
    void finish(ID3D11DeviceContext* context) {
        if(finished) return;
        poll(context); crop.shutdown(); render.shutdown(); finished=true;
    }
};
}
