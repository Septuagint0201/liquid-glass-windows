// Experimental actual pacer: owned channel8 or explicitly audited channel9.
#pragma once
#if (!defined(LG_RUNTIME_CREDIT_NATIVE) && (!defined(LG_RUNTIME_CREDIT_LIVE) || !defined(LG_RUNTIME_OWNED_TEST))) || (defined(LG_RUNTIME_CREDIT_NATIVE) && defined(LG_RUNTIME_CREDIT_LIVE)) || !defined(LG_RUNTIME_PROFILE) || !defined(LG_RUNTIME_HIGH_REFRESH) || !defined(LG_RUNTIME_CREDIT_SHADOW) || defined(LG_RUNTIME_PENDING_FRAME)
#error Live credit requires an isolated owned or native high profile with independent shadow
#endif
#include "../experiments/pacing/bounded_credit_pacer.hpp"
namespace lg_runtime {
using LiveCreditPacer=liquid_glass::taskbar::experiment::BoundedCreditPacer;
}
