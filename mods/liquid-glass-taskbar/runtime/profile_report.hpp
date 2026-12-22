#pragma once
#include "control_channel.hpp"
#include <ostream>
namespace lg_runtime {
inline bool read_profile(ChannelData& data,std::array<uint64_t,profile_words>& words) {
    for(unsigned attempt=0;attempt<3;++attempt) {
        const auto revision=read64(data.profile_revision); if(revision&1) continue;
        for(unsigned i=0;i<profile_words;++i) words[i]=uint64_t(read64(data.profile[i]));
        if(read64(data.profile_revision)==revision) return true;
    }
    return false;
}
// The module inventory watch at the session's end (0.3.1; inventory_watch.hpp): readings that could not be completed,
// their longest run, and why the session ended for a foreign tool (0 it did not). run.ps1 reads foreign_reason.
inline void print_inventory(std::ostream& out,ChannelData& data) {
    out<<"session_inventory unknown_reads="<<read32(data.inventory_unknown_reads)<<" unknown_longest_ms="<<read32(data.inventory_unknown_longest_ms)
       <<" foreign_reason="<<read32(data.foreign_reason)<<'\n';
}
inline void print_profile(std::ostream& out,ChannelData& data) {
    std::array<uint64_t,profile_words> words{};
    if(!read_profile(data,words)) { out<<"profile_snapshot_busy=1\n"; return; }
    out<<"profile_enabled="<<words[0]<<" warmup=60 quantiles=upper_bounds actual_scanout_included=0\n";
    if(!words[0]) return;
    for(unsigned slot=0;slot<2;++slot) {
        unsigned index=1+slot*profile_stride;
        out<<"profile_age slot="<<slot<<" qualified="<<(words[index+3*8]>0 && !(words[index+3*8+6] || words[index+4*8+6]))
            <<" quantiles_nonnegative_only=1\n";
        for(unsigned metric=0;metric<timing_metric_count;++metric) {
            out<<"profile slot="<<slot<<" metric="<<timing_names[metric];
            for(auto label:{" samples="," p50_us="," p95_us="," p99_us="," max_us="," overflow="," invalid="," negative_max_us="}) out<<label<<words[index++];
            out<<'\n';
        }
        out<<"profile_counts slot="<<slot;
        for(auto label:{" attempts="," presented="," busy="," query_init_failed="}) out<<label<<words[index++];
        out<<'\n';
        for(auto phase:{"crop","render_copy"}) {
            out<<"profile_gpu slot="<<slot<<" phase="<<phase;
            for(auto label:{" submitted="," pending="," valid="," disjoint="," failed="," dropped="}) out<<label<<words[index++];
            out<<'\n';
        }
    }
#ifdef LG_RUNTIME_HIGH_REFRESH
    unsigned index=timing_words;
    out<<"profile_dispatch scope=session";
    for(auto name:dispatch_names) out<<' '<<name<<'='<<words[index++];
    out<<'\n';
    for(unsigned slot=0;slot<2;++slot) {
        out<<"profile_schedule slot="<<slot<<" scope=generation";
        for(auto name:schedule_names) out<<' '<<name<<'='<<words[index++];
        out<<'\n';
    }
#ifdef LG_RUNTIME_CREDIT_NATIVE
    for(unsigned slot=0;slot<2;++slot) {
        out<<"profile_credit slot="<<slot<<" scope=generation";
        for(auto name:credit_profile_names) out<<' '<<name<<'='<<words[index++];
        out<<'\n';
    }
#endif
#endif
}
}
