#pragma once

#include <algorithm>
#include <cstdint>

namespace liquid_glass::taskbar {

// Monotonic 100ns timestamps. Keep an anchored schedule rather than adding a
// rounded interval to every late callback, which permanently loses cadence.
// Call only for fresh input. Missed slots are skipped, never replayed in a loop.
class FramePacer final {
public:
    [[nodiscard]] bool accept(std::int64_t now, unsigned fps) noexcept {
        if (now < 0 || fps == 0 || fps > 240 || (rate_ && now < observed_)) {
            return false;
        }
        observed_ = now;
        if (rate_ != fps) {
            rate_ = fps;
            anchor_ = now;
            slot_ = 0;
            return true;
        }
        constexpr std::uint64_t second = 10000000;
        // Small early tolerance prevents timestamp quantization / timer jitter
        // around a deadline from turning a matching source rate into half rate.
        const auto tolerance = std::min<std::uint64_t>(10000, second / fps / 8);
        const auto elapsed = static_cast<std::uint64_t>(now - anchor_) + tolerance;
        // Split before multiplying so even a long-running clock cannot overflow.
        const auto current = (elapsed / second) * fps + (elapsed % second) * fps / second;
        if (current <= slot_) return false;
        slot_ = current;
        return true;
    }

private:
    std::int64_t anchor_{}, observed_{};
    std::uint64_t slot_{};
    unsigned rate_{};
};

// A newly acquired texture can remain unattempted until the next rate slot.
// Sequence identity prevents repeated rendering; source age bounds its lifetime.
// The provider owns/replaces the texture. This class owns no pixels or queue.
class PendingFramePacer final {
public:
    [[nodiscard]] bool accept(std::int64_t now,unsigned fps,std::uint64_t sequence,
                              std::int64_t source_time) noexcept {
        if(now<0 || source_time<0 || !sequence || sequence<=attempted_
            || (source_time>now && source_time-now>100000)
            || (now>=source_time && now-source_time>2500000)) return false;
        if(!pacer_.accept(now,fps)) return false;
        attempted_=sequence;
        return true;
    }
private:
    FramePacer pacer_;
    std::uint64_t attempted_{};
};

// Production pacer (promoted from the October 4 audited channel-9 pilot).
// Credit is measured in 100ns * frames/second, with one frame costing 10^7.
// Capacity 1.5 frames absorbs at most half a frame of phase variation. For a
// fixed rate r, any interval of length dt containing N grants obeys
// N*cost <= capacity + dt*r. Consecutive grants are >= ceil(cost/(2*r)) apart.
// Rate changes preserve credit and accrue elapsed time using the OLD rate;
// they never refill the bucket. Invalid input cannot consume identity/credit.
// A valid clock/rate update still advances budget even with no eligible source.
class CreditPacer final {
public:
    static constexpr std::uint64_t cost=10000000;
    static constexpr std::uint64_t capacity=cost+cost/2;

    [[nodiscard]] bool accept(std::int64_t now,unsigned fps,std::uint64_t sequence,
                              std::int64_t source_time) noexcept {
        if(now<0 || !fps || fps>240 || (rate_ && now<observed_)) return false;
        if(!rate_) credit_=capacity;
        else {
            const auto elapsed=static_cast<std::uint64_t>(now-observed_);
            const auto missing=capacity-credit_;
            // Saturate BEFORE multiplication; even an INT64_MAX idle gap is safe.
            const auto fill_ticks=(missing+rate_-1)/rate_;
            credit_=elapsed>=fill_ticks ? capacity : credit_+elapsed*rate_;
        }
        observed_=now; rate_=fps;
        if(source_time<0 || !sequence || sequence<=attempted_
            || (source_time>now && source_time-now>100000)
            || (now>=source_time && now-source_time>2500000)) return false;
        const auto minimum_gap=(cost+2*fps-1)/(2*fps);
        if(last_grant_>=0 && static_cast<std::uint64_t>(now-last_grant_)<minimum_gap) return false;
        if(credit_<cost) return false;
        credit_-=cost; attempted_=sequence; last_grant_=now;
        return true;
    }
private:
    std::int64_t observed_{},last_grant_{-1};
    std::uint64_t credit_{},attempted_{};
    unsigned rate_{};
};

}  // namespace liquid_glass::taskbar
