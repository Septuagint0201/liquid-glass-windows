#include "../mods/liquid-glass-taskbar/runtime/credit_profile.hpp"
#include "../mods/liquid-glass-taskbar/runtime/credit_live.hpp"
#include "../mods/liquid-glass-taskbar/runtime/pacing_replay.hpp"
#include "../mods/liquid-glass-taskbar/runtime/frame_rate_policy.hpp"
#include <iostream>
#include <stdexcept>
using namespace lg_runtime;
void check(bool ok,const char* why) { if(!ok) throw std::runtime_error(why); }
uint64_t field(const CreditProfileWords& words,const char* key) {
    for(size_t i=0;i<words.size();++i) if(std::string_view(credit_profile_names[i])==key) return words[i];
    throw std::runtime_error("unknown field");
}
int main() {
    static_assert(native_credit && high_credit && channel_version==9);
    static_assert(sizeof(CreditProfileWords)==160);
    LiveCreditPacer live; PacingReplay replay;
    auto absent=credit_profile_words(0,false,replay);
    for(auto v:absent) check(v==0,"unused slot must be zero");
    for(uint64_t i=1;i<=600;++i) {
        const int64_t now=static_cast<int64_t>(i)*50000;
        const bool grant=live.accept(now,120,i,now);
        replay.add({now,now,i,120,true,grant});
    }
    const auto active=credit_profile_words(7,false,replay);
    const auto closed=credit_profile_words(7,true,replay);
    check(field(active,"schema")==1 && field(active,"generation")==7 && !field(active,"closed"),"active identity");
    for(size_t i=0;i<active.size();++i) check(std::string_view(credit_profile_names[i])=="closed" ? closed[i]==1 : closed[i]==active[i],"close lost evidence");
    check(field(closed,"ticks")==600 && field(closed,"unique_sequences")==600,"full tick stream");
    check(field(closed,"actual")==field(closed,"credit_grants") && field(closed,"actual")==field(closed,"actual_unique"),"actual/shadow counts");
    check(field(closed,"actual")+field(closed,"replaced_unattempted")+field(closed,"tail_unattempted")==600,"identity partition");
    check(!field(closed,"credit_errors") && !field(closed,"credit_candidate_only") && !field(closed,"credit_actual_only"),"audit did not survive serialization");
    const auto fresh=credit_profile_words(8,false,PacingReplay{});
    check(field(fresh,"generation")==8 && !field(fresh,"ticks") && !field(fresh,"closed"),"new generation inherited old state");
    // A transport must preserve faulty evidence, not sanitize it into PASS.
    PacingReplay fault; fault.add({0,0,1,240,true,false});
    const auto bad=credit_profile_words(1,true,fault);
    check(field(bad,"credit_candidate_only")==1,"divergence silently cleared");
    std::cout<<"PASS credit_profile words=20 generation_retained=1 replacement_isolated=1 audit_preserved=1\n";
}
