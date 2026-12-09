#pragma once
#include <cstdint>
namespace lg_runtime {
enum class Visibility { ready, suspended, invalid };
class RevealGate {
    uint64_t since_{};
    bool tracking_{};
public:
    void reset() { tracking_=false; }
    Visibility update(Visibility observed,uint64_t now) {
        if(observed!=Visibility::ready) { reset(); return observed; }
        if(!tracking_ || now<since_) { since_=now; tracking_=true; }
        return now-since_>=250 ? Visibility::ready : Visibility::suspended;
    }
};
}
