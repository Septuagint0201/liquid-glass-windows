// Bounded scalar wire schema for the experimental native credit profile.
// No renderer, prototype, pointers, pixels or clock access in the reader.
#pragma once
#include <array>
#include <cstdint>
namespace lg_runtime {
inline constexpr std::array credit_profile_names{
    "schema","generation","closed","ticks","actual","unique_sequences",
    "actual_unique","replaced_unattempted","tail_unattempted","duplicate_grants","invalid_identity",
    "credit_grants","credit_held","credit_unique","credit_replaced","credit_tail",
    "credit_candidate_only","credit_actual_only","credit_errors","credit_min_gap_100ns"};
using CreditProfileWords=std::array<uint64_t,credit_profile_names.size()>;
template<class Replay> CreditProfileWords credit_profile_words(uint64_t generation,bool closed,const Replay& replay) {
    if(!generation) return {};
    const auto s=replay.summary(); const auto c=replay.credit_summary();
    return {1,generation,uint64_t(closed),s.ticks,s.actual,s.unique_sequences,s.actual_unique,
        s.replaced_unattempted,s.tail_unattempted,s.duplicate_grants,s.invalid_identity,
        c.grants,c.held,c.unique,c.replaced,c.tail,c.candidate_only,c.actual_only,c.errors,c.minimum_gap};
}
}
