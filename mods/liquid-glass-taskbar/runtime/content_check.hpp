#pragma once
// Quiet drawing (2026-12-06): whether a new backdrop picture differs from the one the taskbar's glass last drew.
//
// A capture frame comes whenever the desktop is composed, and the glass's own present has the desktop composed: on a
// still screen each present brought the next frame, which was drawn and presented again (the 24H2 VM: 30 draws a
// second with nothing moving, 4 a second with the draws held). The glass's picture depends only on the backdrop
// pixels and its own shapes and style, so a frame whose pixels equal the drawn ones needs no draw, and without that
// draw no further frame comes. The pixels are compared on the GPU (content_check_cs.hlsl) and the one-word answer is
// read back without waiting, at a later tick.
#include <d3d11.h>
#include <winrt/base.h>
#include <array>
#include <deque>
#include <utility>
#include <cstdint>
#include "content_check_cs.hpp"
namespace lg_quiet {
class ContentCheck {
    ID3D11Device* device_{}; ID3D11DeviceContext* context_{};
    winrt::com_ptr<ID3D11ComputeShader> shader_;
    winrt::com_ptr<ID3D11Buffer> flag_; winrt::com_ptr<ID3D11UnorderedAccessView> flag_view_;
    struct Slot { winrt::com_ptr<ID3D11Buffer> staging; uint64_t sequence{}; };
    std::array<Slot,4> slots_; unsigned head_{},count_{};
    // The two pictures' views, made once per texture (the source's crop and the glass's input live as long as the surface).
    std::array<ID3D11Texture2D*,2> viewed_{}; std::array<winrt::com_ptr<ID3D11ShaderResourceView>,2> views_;
    UINT width_{},height_{};
    ID3D11ShaderResourceView* view(unsigned i,ID3D11Texture2D* texture) {
        if(viewed_[i]!=texture) { views_[i]=nullptr; winrt::check_hresult(device_->CreateShaderResourceView(texture,nullptr,views_[i].put())); viewed_[i]=texture; }
        return views_[i].get();
    }
public:
    ContentCheck(ID3D11Device* device,ID3D11DeviceContext* context,UINT width,UINT height):device_(device),context_(context),width_(width),height_(height) {
        winrt::check_hresult(device_->CreateComputeShader(content_check_cs,sizeof(content_check_cs),nullptr,shader_.put()));
        D3D11_BUFFER_DESC flag{}; flag.ByteWidth=16; flag.Usage=D3D11_USAGE_DEFAULT; flag.BindFlags=D3D11_BIND_UNORDERED_ACCESS; flag.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        winrt::check_hresult(device_->CreateBuffer(&flag,nullptr,flag_.put()));
        D3D11_UNORDERED_ACCESS_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R32_TYPELESS; view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        view.Buffer.FirstElement=0; view.Buffer.NumElements=4; view.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
        winrt::check_hresult(device_->CreateUnorderedAccessView(flag_.get(),&view,flag_view_.put()));
        D3D11_BUFFER_DESC staging{}; staging.ByteWidth=16; staging.Usage=D3D11_USAGE_STAGING; staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(auto& slot:slots_) winrt::check_hresult(device_->CreateBuffer(&staging,nullptr,slot.staging.put()));
    }
    ContentCheck(ContentCheck const&)=delete; ContentCheck& operator=(ContentCheck const&)=delete;
    // Queues the comparison of the picture now in the source with the one the glass last drew. False when every
    // read-back slot is still waiting (the caller then takes the picture as changed).
    bool issue(ID3D11Texture2D* now,ID3D11Texture2D* drawn,uint64_t sequence) {
        if(count_==slots_.size() || !now || !drawn) return false;
        ID3D11ShaderResourceView* views[2]{view(0,now),view(1,drawn)};
        const UINT zero[4]{}; context_->ClearUnorderedAccessViewUint(flag_view_.get(),zero);
        context_->CSSetShader(shader_.get(),nullptr,0);
        context_->CSSetShaderResources(0,2,views);
        ID3D11UnorderedAccessView* flag=flag_view_.get(); context_->CSSetUnorderedAccessViews(0,1,&flag,nullptr);
        context_->Dispatch((width_+15)/16,(height_+15)/16,1);
        ID3D11ShaderResourceView* no_views[2]{}; context_->CSSetShaderResources(0,2,no_views);
        ID3D11UnorderedAccessView* no_flag{}; context_->CSSetUnorderedAccessViews(0,1,&no_flag,nullptr);
        context_->CSSetShader(nullptr,nullptr,0);
        auto& slot=slots_[(head_+count_)%slots_.size()];
        context_->CopyResource(slot.staging.get(),flag_.get()); slot.sequence=sequence; ++count_;
        return true;
    }
    // The oldest answer, once the GPU has given it: 1 the pictures differ, 0 they are the same, -1 none yet.
    int collect(uint64_t& sequence) {
        if(!count_) return -1;
        auto& slot=slots_[head_]; D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr=context_->Map(slot.staging.get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) return -1;
        winrt::check_hresult(hr);
        const uint32_t differs=*static_cast<uint32_t const*>(mapped.pData); context_->Unmap(slot.staging.get(),0);
        sequence=slot.sequence; head_=(head_+1)%slots_.size(); --count_;
        return differs ? 1 : 0;
    }
    bool pending() const { return count_>0; }
#if 0
    // The same comparison on the CPU (blocking readbacks), used once to check the GPU's answers (the 24H2 VM,
    // 2026-12-06: 2644 answers, none disagreed).
    winrt::com_ptr<ID3D11Texture2D> cpu_now_,cpu_drawn_;
    uint64_t cpu_compare(ID3D11Texture2D* now,ID3D11Texture2D* drawn) {
        D3D11_TEXTURE2D_DESC d{}; now->GetDesc(&d);
        D3D11_TEXTURE2D_DESC e{}; drawn->GetDesc(&e);
        if(d.Width!=e.Width || d.Height!=e.Height || d.Format!=e.Format) return ~0ULL;
        if(!cpu_now_) {
            D3D11_TEXTURE2D_DESC s=d; s.BindFlags=0; s.Usage=D3D11_USAGE_STAGING; s.CPUAccessFlags=D3D11_CPU_ACCESS_READ; s.MiscFlags=0; s.MipLevels=1; s.ArraySize=1;
            winrt::check_hresult(device_->CreateTexture2D(&s,nullptr,cpu_now_.put())); winrt::check_hresult(device_->CreateTexture2D(&s,nullptr,cpu_drawn_.put()));
        }
        context_->CopyResource(cpu_now_.get(),now); context_->CopyResource(cpu_drawn_.get(),drawn);
        D3D11_MAPPED_SUBRESOURCE a{},b{};
        winrt::check_hresult(context_->Map(cpu_now_.get(),0,D3D11_MAP_READ,0,&a));
        if(FAILED(context_->Map(cpu_drawn_.get(),0,D3D11_MAP_READ,0,&b))) { context_->Unmap(cpu_now_.get(),0); return ~0ULL; }
        uint64_t n=0;
        for(UINT y=0;y<d.Height;++y) {
            auto pa=reinterpret_cast<uint32_t const*>(static_cast<char const*>(a.pData)+size_t(y)*a.RowPitch);
            auto pb=reinterpret_cast<uint32_t const*>(static_cast<char const*>(b.pData)+size_t(y)*b.RowPitch);
            for(UINT x=0;x<d.Width;++x) n+=pa[x]!=pb[x];
        }
        context_->Unmap(cpu_drawn_.get(),0); context_->Unmap(cpu_now_.get(),0);
        return n;
    }
#endif
};
}
