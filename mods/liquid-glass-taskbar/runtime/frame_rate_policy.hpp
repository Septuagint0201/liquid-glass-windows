#pragma once
#if defined(LG_RUNTIME_CREDIT_NATIVE) && (!defined(LG_RUNTIME_HIGH_REFRESH) || defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_PENDING_FRAME))
#error Native credit channel requires high refresh and excludes other candidates
#endif
#if defined(LG_RUNTIME_CREDIT_LIVE) && (!defined(LG_RUNTIME_HIGH_REFRESH) || !defined(LG_RUNTIME_OWNED_TEST) || defined(LG_RUNTIME_PENDING_FRAME))
#error Live credit channel requires owned high refresh and excludes pending
#endif
namespace lg_runtime {
#ifdef LG_RUNTIME_CREDIT_NATIVE
inline constexpr bool native_credit=true;
#else
inline constexpr bool native_credit=false;
#endif
#if defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_CREDIT_NATIVE)
inline constexpr bool high_credit=true;
#else
inline constexpr bool high_credit=false;
#endif
// Experimental commands cannot be interpreted by a default helper or DLL.
#ifdef LG_RUNTIME_HIGH_REFRESH
#ifdef LG_RUNTIME_PENDING_FRAME
inline constexpr bool high_pending=true;
#else
inline constexpr bool high_pending=false;
#endif
inline constexpr unsigned channel_version=native_credit ? 9 : high_credit ? 8 : high_pending ? 7 : 6;
inline constexpr unsigned dispatch_interval_ms=4;
inline constexpr bool high_refresh=true;
inline constexpr bool rendering_event=true;
#else
inline constexpr bool high_pending=false;
// Production channel 16 (15 + the style's fake_tint key, 2026-12-02, which moves the fields
// after the style block; 15 the style's backdrop_recording key and the remote and capture
// reasons for the still backdrop; 14 the style's backdrop key and backdrop status; 13 added quality
// profile status and tick cost; 12 the diagnostics release/rebind status; 11 the glass style block):
// credit pacing, per-frame Rendering dispatch with a 4 ms timer fallback, and caps up to 240.
// Profile layout stays channel-4 sized.
inline constexpr unsigned channel_version=16;
inline constexpr unsigned dispatch_interval_ms=4;
inline constexpr bool high_refresh=false;
inline constexpr bool rendering_event=true;
#endif
inline constexpr bool frame_rate_allowed(unsigned fps) noexcept {
    return fps==30 || fps==60 || fps==120 || fps==144 || fps==240;
}
}
