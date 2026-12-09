// Quality profiles: the profile in force, its frame cap, and its Task View follow setting.
#include "../mods/liquid-glass-taskbar/runtime/glass_style.hpp"
#include "../mods/liquid-glass-taskbar/runtime/frame_rate_policy.hpp"
#include <iostream>
int main() {
    using namespace lg_style;
    unsigned checks{};
    auto check=[&](bool value,int line) { ++checks; if(!value) { std::cout<<"FAIL runtime_quality line="<<line<<'\n'; std::exit(1); } };
#define CHECK(x) check((x),__LINE__)
    // Defaults: scripted sessions keep their own frame rate; the battery switch is opt-in.
    GlassStyle s{};
    CHECK(s.quality==Quality::custom && s.battery_saver==0 && s.follow==1);
    // The profile in force.
    for(auto quality:{Quality::custom,Quality::visual_first,Quality::power_saver}) {
        s.quality=quality; s.battery_saver=0;
        CHECK(active_quality(s,false)==quality); CHECK(active_quality(s,true)==quality);
        s.battery_saver=1;
        CHECK(active_quality(s,false)==quality);
        CHECK(active_quality(s,true)==(quality==Quality::custom ? Quality::custom : Quality::power_saver));
    }
    // Frame caps. Every cap a profile returns is one the runtime accepts; custom returns none.
    for(unsigned refresh=0;refresh<=1000;++refresh) {
        CHECK(quality_frame_cap(Quality::custom,refresh)==0);
        CHECK(quality_frame_cap(Quality::power_saver,refresh)==60);
        const unsigned cap=quality_frame_cap(Quality::visual_first,refresh);
        // One below a supported rate counts as that rate (119 Hz for 119.88, 143 for 143.86).
        const unsigned expected=refresh>=239 ? 240U : refresh>=143 ? 144U : refresh>=119 ? 120U : 60U;
        CHECK(cap==expected); CHECK(lg_runtime::frame_rate_allowed(cap));
    }
    // Follow: on under both profiles, as requested under custom.
    for(std::uint32_t follow:{0U,1U}) {
        s=GlassStyle{}; s.follow=follow; s.ior=1.6F;
        CHECK(with_quality(s,Quality::custom).follow==follow);
        CHECK(with_quality(s,Quality::visual_first).follow==1);
        CHECK(with_quality(s,Quality::power_saver).follow==1);
        CHECK(with_quality(s,Quality::power_saver).ior==1.6F);
    }
    // normalize: an out-of-range profile falls back to the default; the switch becomes 0 or 1.
    CHECK(std::uint32_t(Quality::power_saver)==2); // a style saved as the former balanced
    s=GlassStyle{}; s.quality=Quality(3); CHECK(normalize(s).quality==Quality::custom); // the dropped 30 fps profile
    s=GlassStyle{}; s.quality=Quality(7); s.battery_saver=9;
    CHECK(normalize(s).quality==Quality::custom && normalize(s).battery_saver==1);
    s.quality=Quality::power_saver; CHECK(normalize(s).quality==Quality::power_saver);
    std::cout<<"PASS runtime_quality checks="<<checks<<'\n';
}
