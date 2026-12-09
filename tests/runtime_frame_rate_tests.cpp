#include "../mods/liquid-glass-taskbar/runtime/frame_rate_policy.hpp"
#include <iostream>
int main() {
    using namespace lg_runtime;
    for(unsigned fps=0;fps<=300;++fps) {
        const bool expected=fps==30 || fps==60 || fps==120 || fps==144 || fps==240;
        if(frame_rate_allowed(fps)!=expected) return 1;
    }
    if(frame_rate_allowed(~0U) || channel_version!=(native_credit ? 9U : high_credit ? 8U : high_pending ? 7U : high_refresh ? 6U : 16U)
        || dispatch_interval_ms!=4U || !rendering_event) return 2;
    std::cout<<"PASS runtime_frame_rate high_refresh="<<high_refresh<<" values=302\n";
}
