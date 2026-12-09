// UI-thread runtime policy. The connection owner outlives all pending cleanup.
#pragma once
#include "session_controller.hpp"
#include "reveal_policy.hpp"
#include "frame_rate_policy.hpp"
#include <cstdint>

namespace lg_runtime {
struct Settings {
    uint64_t revision{},retry{};
    bool enabled{},capture_consent{};
    unsigned frames_per_second{30};
    bool valid() const noexcept { return revision && frame_rate_allowed(frames_per_second); }
};
enum class State : unsigned { disabled, waiting_root, running, faulted, stopping, stopped, suspended };
class Session {
    Settings settings_{};
    lg_session::Controller controller_;
    uint64_t command_{};
    std::array<uint64_t,2> generation_{};
    std::array<bool,2> faulted_{},was_active_{};
    std::array<Visibility,2> visibility_{};
    std::array<bool,2> suspended_during_tick_{};
    bool stopping_{};
public:
    explicit Session(std::function<std::unique_ptr<lg_session::Surface>(unsigned,lg_session::Grid const&)> factory)
        :controller_(std::move(factory)) {}
    Settings const& settings() const noexcept { return settings_; }
    lg_session::Controller& controller() noexcept { return controller_; }
    void visibility(unsigned slot,Visibility value) { visibility_.at(slot)=value; }
    bool consume_suspension(unsigned slot) { const bool value=suspended_during_tick_.at(slot); suspended_during_tick_[slot]=false; return value; }
    bool configure(Settings settings) {
        if (stopping_ || !settings.valid() || settings.revision<=settings_.revision || settings.retry<settings_.retry) return false;
        if (!settings.enabled || settings.retry>settings_.retry) faulted_.fill(false);
        settings_=settings; return true;
    }
    void tick() {
        if(!stopping_) {
            for(unsigned i=0;i<2;++i) {
                if(!settings_.enabled || !settings_.capture_consent || visibility_[i]!=Visibility::ready) {
                    const auto result=controller_.execute(controller_.token(i),++command_,false);
                    was_active_[i]=false;
                    if(!settings_.enabled || !settings_.capture_consent) faulted_[i]=false;
                    if(result==lg_session::Result::failed) faulted_[i]=true;
                }
            }
        }
        controller_.pump();
        if (stopping_) return;
        for (unsigned i=0;i<2;++i) {
            if(controller_.consume_suspension(i)) {
                visibility_[i]=Visibility::suspended; was_active_[i]=false;
                suspended_during_tick_[i]=true;
            }
            const auto token=controller_.token(i);
            if (token.generation!=generation_[i]) {
                generation_[i]=token.generation; faulted_[i]=false; was_active_[i]=false;
            } else if (was_active_[i] && !controller_.active(i)) faulted_[i]=true;
            if(settings_.enabled && settings_.capture_consent && visibility_[i]==Visibility::invalid) faulted_[i]=true;
            const bool desired=settings_.enabled && settings_.capture_consent && !faulted_[i] && visibility_[i]==Visibility::ready;
            if (controller_.available(i)) {
                const auto result=controller_.execute(token,++command_,desired);
                if (result==lg_session::Result::failed) faulted_[i]=true;
            }
            was_active_[i]=controller_.active(i);
        }
    }
    State state(unsigned slot=0) const {
        if (stopping_) return controller_.ready_to_unsubscribe() ? State::stopped : State::stopping;
        if (!settings_.enabled || !settings_.capture_consent) return State::disabled;
        if (faulted_.at(slot)) return State::faulted;
        if (visibility_.at(slot)==Visibility::suspended) return State::suspended;
        return controller_.active(slot) ? State::running : State::waiting_root;
    }
    void stop() { stopping_=true; controller_.shutdown(); }
};
}
