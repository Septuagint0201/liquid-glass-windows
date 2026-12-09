#pragma once
#include "native_counters.hpp"
#include <d3d11.h>
namespace lg_runtime::source_descriptor {
struct Record {DWORD magic{},size{},pid{},synthetic{};uint64_t birth{};UINT width{},height{},format{},samples{};};
inline std::wstring name(DWORD pid,uint64_t birth) {return L"Local\\LiquidGlass.SourceDescriptor.v1."+std::to_wstring(pid)+L"."+std::to_wstring(birth);}
class Writer {
    HANDLE mapping_{};Record* record_{};
public:
    Writer()=default;Writer(Writer const&)=delete;Writer& operator=(Writer const&)=delete;
    void publish(ID3D11Texture2D* input,bool synthetic) {
        if(mapping_)throw std::runtime_error("descriptor already published");
        D3D11_TEXTURE2D_DESC d{};input->GetDesc(&d);
        const auto pid=GetCurrentProcessId();const auto birth=native_counts::birth(GetCurrentProcess());
        mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Record),name(pid,birth).c_str());
        if(!mapping_ || GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("source descriptor collision");
        record_=static_cast<Record*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(Record)));
        if(!record_)throw std::runtime_error("source descriptor view");
        record_->size=sizeof(Record);record_->pid=pid;record_->birth=birth;record_->synthetic=synthetic;
        record_->width=d.Width;record_->height=d.Height;record_->format=d.Format;record_->samples=d.SampleDesc.Count;
        MemoryBarrier();record_->magic=0x4c475331;
    }
    ~Writer(){if(record_)UnmapViewOfFile(record_);if(mapping_)CloseHandle(mapping_);}
};
}
