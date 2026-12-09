#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace pacing_fixture {
struct Input { long long now{},source{}; std::uint64_t sequence{}; bool fresh{}; };
// Constructed 240Hz arrivals with alternating delay and an optional timer.
// Not a recorded Windows capture trace; arrival ordering requires delay <4166us.
inline std::vector<Input> phase_inputs(unsigned delay_us,unsigned timer_phase_us,unsigned timer_hz) {
    constexpr long long second=10000000; constexpr unsigned seconds=10;
    std::vector<long long> arrivals,callbacks;
    for(unsigned i=0;i<240*seconds;++i) {
        const auto time=static_cast<long long>(i)*second/240+(i%2==0 ? delay_us*10 : 0);
        arrivals.push_back(time); callbacks.push_back(time);
    }
    if(timer_hz) for(unsigned i=0;i<timer_hz*seconds;++i) {
        const auto time=static_cast<long long>(i)*second/timer_hz+timer_phase_us*10;
        if(time<seconds*second) callbacks.push_back(time);
    }
    std::sort(callbacks.begin(),callbacks.end());
    callbacks.erase(std::unique(callbacks.begin(),callbacks.end()),callbacks.end());
    std::vector<Input> inputs; std::uint64_t sequence{}; unsigned next{};
    for(auto time:callbacks) {
        const auto previous=sequence;
        while(next<arrivals.size() && arrivals[next]<=time) sequence=++next;
        if(sequence) inputs.push_back({time,static_cast<long long>(sequence-1)*second/240,sequence,sequence!=previous});
    }
    return inputs;
}
}
