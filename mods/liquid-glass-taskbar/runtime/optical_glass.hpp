// Optical glass: the personal site's refraction model on the taskbar. A bake pass
// (optical_bake_ps.hlsl) traces each pixel once per geometry/style; the frame pass
// (optical_glass_ps.hlsl) only samples the scene. Two layers, as the site's nested
// surfaces: islands (the bar capsules) and compact pills (button highlights) that refract
// the island glass. Same public surface as lg_live::Glass for rendering and presenting.
#pragma once
#include "glass_style.hpp"
#include <optical_bake_ps.hpp>
#include <optical_glass_ps.hpp>
#include <array>
#include <vector>

namespace lg_live {
// Taskbar follows the system (not app) theme. Read-only; dark when unreadable.
inline bool system_dark_theme() {
    DWORD value=0,size=sizeof(value);
    const auto result=RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size);
    return result!=ERROR_SUCCESS || value==0;
}
inline bool style_dark(lg_style::GlassStyle const& style) {
    return style.theme==lg_style::Theme::dark || (style.theme==lg_style::Theme::system && system_dark_theme());
}
// A glass footprint in texture DIPs (CSS px), with its corner radius.
struct GlassRect {
    float left{},top{},width{},height{},radius{},presence{1};
    bool operator==(GlassRect const&) const=default;
};
inline constexpr size_t max_glass_surfaces=8;
// Islands (layer 0) may be more: Task View has one per window. Pills and their hover arrays stay at 8.
inline constexpr size_t max_islands=32;
struct OpticalGeometry {
    float left{},top{},width{},height{}; // Initial single island, texture px (radius from style).
    float scale{1};                      // Device px per DIP.
    float light_origin_x{},light_origin_y{}; // Texture origin in monitor DIPs.
    float viewport_width{1},viewport_height{1}; // Monitor size, DIPs.
    std::array<float,4> corners{-1,-1,-1,-1}; // Optional per-corner radii, DIPs.
};

class OpticalGlass final {
    struct alignas(16) BakeConstants { float material[4],curve[4],section[4],light[4],surface[4],corners[4],frame[4],rects[max_islands][4],radii[max_islands][4],map[4]; };
    struct alignas(16) FrameConstants { float tint[4],params[4],stage[4],hover[2][4],presence[2][4],map[4],attention[2][4],attention_color[4]; };
    struct Layer {
        std::array<com_ptr<ID3D11Texture2D>,3> maps; std::array<com_ptr<ID3D11RenderTargetView>,3> rtv;
        std::array<com_ptr<ID3D11ShaderResourceView>,3> srv; std::vector<GlassRect> surfaces; bool compact{};
        com_ptr<ID3D11Buffer> frame;
    };
    // The scene spans height_ rows; glass (and the bake maps) only rows [map_top_, height_).
    // Banded (band_>0): the island maps hold band_ rows only and render() bakes and draws the
    // glass band by band, so a full-screen surface that is drawn rarely does not keep
    // full-screen maps (40 bytes a pixel). first_ is the first glass row, fixed.
    w::D3D11Device& device_; UINT width_,height_,map_top_{},first_{},band_{}; OpticalGeometry geometry_;
    lg_style::GlassStyle style_; bool dark_{true},pills_{true};
    com_ptr<ID3D11Texture2D> input_,middle_,output_; com_ptr<ID3D11ShaderResourceView> srv_,middle_srv_;
    com_ptr<ID3D11RenderTargetView> middle_rtv_,rtv_;
    std::array<Layer,2> layers_;
    std::array<float,max_glass_surfaces> hover_{},presence_{}; float pointer_x_{-10000},pointer_y_{-10000};
    // Pills whose button asks for attention, and Windows' attention colour (pills layer only).
    std::array<float,max_glass_surfaces> attention_{}; std::array<float,3> attention_rgb_{};
    static constexpr float attention_tint=0.42F;
    std::uint64_t changes_{1}; // Bumped whenever the next render would differ (style, theme, shapes, pointer).
    com_ptr<ID3D11VertexShader> vertex_; com_ptr<ID3D11PixelShader> bake_,frame_;
    com_ptr<ID3D11Buffer> bake_constants_; com_ptr<ID3D11SamplerState> sampler_;
    std::unique_ptr<BackdropDomain> domain_;
    void texture(DXGI_FORMAT format,UINT bind,com_ptr<ID3D11Texture2D>& out,UINT rows=0,UINT columns=0) {
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=columns ? columns : width_; desc.Height=rows ? rows : height_; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=format; desc.SampleDesc.Count=1; desc.BindFlags=bind;
        winrt::check_hresult(device_.device()->CreateTexture2D(&desc,nullptr,out.put()));
    }
    static com_ptr<ID3D11Buffer> constants(ID3D11Device* device,UINT size) {
        D3D11_BUFFER_DESC desc{}; desc.ByteWidth=size; desc.Usage=D3D11_USAGE_DEFAULT; desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        com_ptr<ID3D11Buffer> buffer; winrt::check_hresult(device->CreateBuffer(&desc,nullptr,buffer.put())); return buffer;
    }
    void draw(ID3D11DeviceContext* context,ID3D11PixelShader* shader,float top=0,float rows=0) {
        const D3D11_VIEWPORT viewport{0,top,float(width_),rows>0 ? rows : float(height_),0,1};
        context->RSSetViewports(1,&viewport); context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex_.get(),nullptr,0); context->PSSetShader(shader,nullptr,0); context->Draw(3,0);
    }
    void bake(Layer& layer) {
        const auto& s=style_; const auto& g=geometry_; const float k=g.scale;
        BakeConstants c{
            {s.ior,s.thickness,s.roughness,s.dispersion},
            {s.shoulder,s.edge,s.bias,s.exponent},
            {s.front,s.scene_distance*(layer.compact ? s.compact_depth : 1.0F),float(s.profile),s.refraction ? 1.0F : 0.0F},
            {s.light_x,s.light_y,g.viewport_width,g.viewport_height},
            {s.reflection,0.0F,1.0F,float(std::min(layer.surfaces.size(),layer.compact ? max_glass_surfaces : max_islands))},
            {g.corners[0],g.corners[1],g.corners[2],g.corners[3]},
            {k,g.light_origin_x,g.light_origin_y,layer.compact ? s.pill_merge : s.island_merge},{},{},
            // z: how fast the contours inside a rounded surface grow rounder (optical_bake_ps.hlsl
            // roundDepth): 1 in the round preset; 0.5 in classic (style radius under 24), whose
            // narrow rim follows the native corner more closely (2026-11-22).
            {float(map_top_),float(first_),s.radius<24.0F ? 0.5F : 1.0F,0}};
        for(size_t i=0;i<layer.surfaces.size() && i<(layer.compact ? max_glass_surfaces : max_islands);++i) {
            auto const& r=layer.surfaces[i];
            c.rects[i][0]=r.left; c.rects[i][1]=r.top; c.rects[i][2]=r.width; c.rects[i][3]=r.height; c.radii[i][0]=r.radius; c.radii[i][1]=r.presence;
        }
        auto context=device_.context(); context->UpdateSubresource(bake_constants_.get(),0,nullptr,&c,0,0);
        ID3D11RenderTargetView* targets[3]{layer.rtv[0].get(),layer.rtv[1].get(),layer.rtv[2].get()};
        context->OMSetRenderTargets(3,targets,nullptr); context->OMSetBlendState(nullptr,nullptr,0xffffffff);
        auto buffer=bake_constants_.get(); context->PSSetConstantBuffers(0,1,&buffer);
        draw(context,bake_.get(),0,float(rows())); context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    void update_frame_constants() {
        // In dark mode the dark tint, at least lg_style::dark_min_tint (glass_style.hpp).
        float rgb[3]; lg_style::tint_color(dark_,lg_style::tint_inverted(style_,dark_),style_.light_tint,rgb);
        for(size_t l=0;l<layers_.size();++l) {
            const bool compact=layers_[l].compact;
            // Site nested treatment: roughness x0.45 and tint x0.65 (thickness unchanged with a profile).
            const float roughness=style_.roughness*(compact ? style_.compact_roughness : 1.0F);
            const float tint=lg_style::tint_amount(style_,dark_)*(compact ? style_.compact_tint : 1.0F);
            FrameConstants c{{rgb[0],rgb[1],rgb[2],tint},{geometry_.scale,roughness,1.0F/float(width_),1.0F/float(height_)},
                {float(l),pointer_x_,pointer_y_,style_.edge_mirror ? 1.0F : 0.0F},{},{},{float(map_top_),float(first_),0,0},{},
                {attention_rgb_[0],attention_rgb_[1],attention_rgb_[2],compact ? attention_tint : 0.0F}};
            for(size_t i=0;i<max_glass_surfaces;++i) { c.hover[i/4][i%4]=compact ? hover_[i] : 0.0F; c.presence[i/4][i%4]=compact ? presence_[i] : 1.0F; c.attention[i/4][i%4]=compact ? attention_[i] : 0.0F; }
            device_.context()->UpdateSubresource(layers_[l].frame.get(),0,nullptr,&c,0,0);
        }
    }
    // Rows the island maps cover from map_top_ down.
    UINT rows() const { return band_ ? std::min(band_,height_-map_top_) : height_-map_top_; }
    void layer_pass(ID3D11DeviceContext* context,Layer& layer,ID3D11ShaderResourceView* scene,ID3D11ShaderResourceView* original,ID3D11RenderTargetView* target,bool whole=false) {
        context->OMSetRenderTargets(1,&target,nullptr);
        ID3D11ShaderResourceView* views[5]{scene,layer.srv[0].get(),layer.srv[1].get(),layer.srv[2].get(),original};
        context->PSSetShaderResources(0,5,views); auto sampler=sampler_.get(); context->PSSetSamplers(0,1,&sampler);
        auto buffer=layer.frame.get(); context->PSSetConstantBuffers(0,1,&buffer);
        draw(context,frame_.get(),float(map_top_),float(whole ? height_-map_top_ : rows()));
        ID3D11ShaderResourceView* empty[5]{}; context->PSSetShaderResources(0,5,empty);
        context->OMSetRenderTargets(0,nullptr,nullptr);
    }
public:
    OpticalGlass(w::D3D11Device& device,UINT width,UINT height,OpticalGeometry geometry,lg_style::GlassStyle style,bool dark,UINT backdrop_top=0,bool pills=true,UINT band_rows=0)
        :device_(device),width_(width),height_(height),map_top_(std::min(backdrop_top,height-1)),first_(map_top_),band_(!pills && !backdrop_top && band_rows>=16 && band_rows<height-map_top_ ? band_rows : 0),geometry_(geometry),style_(lg_style::normalize(style)),dark_(dark),pills_(pills) {
        demand(width>=2 && height>=2 && width<=8192 && height<=4320 && geometry.scale>0 && geometry.width>0 && geometry.height>0,L"bounded optical glass dimensions");
        // A banded surface reads its source directly (the caller keeps it; it must be a shader
        // resource) instead of keeping a copy.
        if(!band_) {
            texture(DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,input_);
            winrt::check_hresult(device.device()->CreateShaderResourceView(input_.get(),nullptr,srv_.put()));
        }
        texture(DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,middle_);
        winrt::check_hresult(device.device()->CreateRenderTargetView(middle_.get(),nullptr,middle_rtv_.put()));
        winrt::check_hresult(device.device()->CreateShaderResourceView(middle_.get(),nullptr,middle_srv_.put()));
        texture(DXGI_FORMAT_B8G8R8A8_UNORM,D3D11_BIND_RENDER_TARGET,output_);
        winrt::check_hresult(device.device()->CreateRenderTargetView(output_.get(),nullptr,rtv_.put()));
        for(size_t l=0;l<layers_.size();++l) {
            auto& layer=layers_[l]; layer.compact=l==1;
            for(size_t i=0;i<layer.maps.size();++i) {
                // The maps are the bulk of a surface's memory (three per layer). Maps 0 and 1 hold
                // sample positions in pixels and need 32-bit floats; map 2 holds lighting terms
                // and a surface index, for which 16-bit floats are enough. A surface that never
                // draws pills gets 1 x 1 pill maps: the frame shader reads them with Load, which
                // returns zero outside the texture, that is, no pill coverage anywhere.
                const bool small=l==1 && !pills;
                texture(i==2 ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,layer.maps[i],small ? 1 : rows(),small ? 1 : 0);
                winrt::check_hresult(device.device()->CreateRenderTargetView(layer.maps[i].get(),nullptr,layer.rtv[i].put()));
                winrt::check_hresult(device.device()->CreateShaderResourceView(layer.maps[i].get(),nullptr,layer.srv[i].put()));
            }
            layer.frame=constants(device.device(),sizeof(FrameConstants));
        }
        const auto shaders=w::embedded_shaders().composite;
        winrt::check_hresult(device.device()->CreateVertexShader(shaders.fullscreen_vs.data,shaders.fullscreen_vs.size,nullptr,vertex_.put()));
        winrt::check_hresult(device.device()->CreatePixelShader(optical_bake_ps,sizeof(optical_bake_ps),nullptr,bake_.put()));
        winrt::check_hresult(device.device()->CreatePixelShader(optical_glass_ps,sizeof(optical_glass_ps),nullptr,frame_.put()));
        bake_constants_=constants(device.device(),sizeof(BakeConstants));
        D3D11_SAMPLER_DESC sampler{}; sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; sampler.MaxLOD=D3D11_FLOAT32_MAX;
        winrt::check_hresult(device.device()->CreateSamplerState(&sampler,sampler_.put()));
        if(backdrop_top) domain_=std::make_unique<BackdropDomain>(device,width,height,backdrop_top);
        const float k=geometry.scale;
        layers_[0].surfaces={{geometry.left/k,geometry.top/k,geometry.width/k,geometry.height/k,style_.radius}};
        bake(layers_[0]); bake(layers_[1]); update_frame_constants();
    }
    void set_style(lg_style::GlassStyle style,bool dark) {
        style_=lg_style::normalize(style); dark_=dark; bake(layers_[0]); bake(layers_[1]); update_frame_constants(); ++changes_;
    }
    void set_theme(bool dark) { if(dark!=dark_) { dark_=dark; update_frame_constants(); ++changes_; } }
    // Moves the texture's origin on the monitor (the light is fixed to the monitor): a small glass
    // that travels with a dragged window.
    void set_light_origin(float x,float y) {
        if(x==geometry_.light_origin_x && y==geometry_.light_origin_y) return;
        geometry_.light_origin_x=x; geometry_.light_origin_y=y; bake(layers_[0]); bake(layers_[1]); ++changes_;
    }
    std::uint64_t changes() const { return changes_; }
    lg_style::GlassStyle const& style() const { return style_; }
    // Islands (layer 0) and compact pills (layer 1), texture DIPs. Rebakes only what changed.
    bool set_surfaces(std::vector<GlassRect> islands,std::vector<GlassRect> pills) {
        bool changed{};
        if(islands.size()>max_islands) islands.resize(max_islands);
        if(pills.size()>max_glass_surfaces) pills.resize(max_glass_surfaces);
        if(!pills_) pills.clear();
        if(islands!=layers_[0].surfaces) { layers_[0].surfaces=std::move(islands); if(!band_) bake(layers_[0]); changed=true; }
        if(pills!=layers_[1].surfaces) { layers_[1].surfaces=std::move(pills); bake(layers_[1]); changed=true; }
        if(changed) ++changes_;
        return changed;
    }
    std::vector<GlassRect> const& islands() const { return layers_[0].surfaces; }
    // Pointer in texture DIPs and per-pill hover amounts (site hover hotspot).
    // Presence fades a pill with its native highlight (0..1).
    void set_hover(float x,float y,std::array<float,max_glass_surfaces> const& hover,std::array<float,max_glass_surfaces> const& presence) {
        // The pointer only enters the picture through the hotspot, which is scaled by hover: with
        // no hover anywhere its position is irrelevant, and is not counted as a change.
        bool lit{}; for(float h:hover) if(h>0) lit=true;
        if(!lit) { x=-10000; y=-10000; }
        if(x==pointer_x_ && y==pointer_y_ && hover==hover_ && presence==presence_) return;
        pointer_x_=x; pointer_y_=y; hover_=hover; presence_=presence; update_frame_constants(); ++changes_;
    }
    // Per-pill attention (0..1) and its tint colour; the taskbar's pills only.
    void set_attention(std::array<float,max_glass_surfaces> const& attention,std::array<float,3> const& rgb) {
        bool any{}; for(float a:attention) if(a>0) any=true;
        if(attention==attention_ && (!any || rgb==attention_rgb_)) return;
        attention_=attention; if(any) attention_rgb_=rgb; update_frame_constants(); ++changes_;
    }
    void render(ID3D11Texture2D* source,c::MaterialSettings={},float=0) {
        D3D11_TEXTURE2D_DESC desc{}; source->GetDesc(&desc); com_ptr<ID3D11Device> owner; source->GetDevice(owner.put());
        demand(owner.get()==device_.device() && desc.Width==width_ && desc.Height==height_
            && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM && desc.SampleDesc.Count==1,L"optical glass input contract");
        auto context=device_.context(); context->OMSetRenderTargets(0,nullptr,nullptr);
        com_ptr<ID3D11ShaderResourceView> direct;
        if(input_) context->CopyResource(input_.get(),source);
        else { demand((desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)!=0,L"optical glass direct source"); winrt::check_hresult(device_.device()->CreateShaderResourceView(source,nullptr,direct.put())); }
        context->OMSetBlendState(nullptr,nullptr,0xffffffff);
        auto scene=!input_ ? direct.get() : domain_ ? domain_->apply(context,srv_.get()) : srv_.get();
        { com_ptr<ID3D11Resource> resource; scene->GetResource(resource.put()); context->CopyResource(middle_.get(),resource.get()); }
        if(band_) {
            for(UINT top=first_;top<height_;top+=band_) { map_top_=top; bake(layers_[0]); update_frame_constants(); layer_pass(context,layers_[0],scene,nullptr,middle_rtv_.get()); }
            map_top_=first_; update_frame_constants();
        } else layer_pass(context,layers_[0],scene,nullptr,middle_rtv_.get());
        layer_pass(context,layers_[1],middle_srv_.get(),scene,rtv_.get(),true);
    }
    ID3D11Texture2D* output() const { return output_.get(); }
    // The backdrop picture last drawn (a copy of the source, kept until the next render); null for a banded surface.
    ID3D11Texture2D* input() const { return input_.get(); }
    // Diagnostic on request: the presented rows as seen on screen without the native
    // foreground (glass composited over the captured backdrop), 24-bit BMP. Only on request.
    bool snapshot(std::wstring const& path,UINT top,UINT rows) {
        if(top>=height_ || rows==0 || top+rows>height_ || !input_) return false;
        D3D11_TEXTURE2D_DESC desc{}; output_->GetDesc(&desc); desc.Height=height_; desc.BindFlags=0;
        desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.MiscFlags=0;
        com_ptr<ID3D11Texture2D> glass,scene;
        if(FAILED(device_.device()->CreateTexture2D(&desc,nullptr,glass.put())) || FAILED(device_.device()->CreateTexture2D(&desc,nullptr,scene.put()))) return false;
        auto context=device_.context(); context->CopyResource(glass.get(),output_.get()); context->CopyResource(scene.get(),input_.get());
        D3D11_MAPPED_SUBRESOURCE g{},s{};
        if(FAILED(context->Map(glass.get(),0,D3D11_MAP_READ,0,&g))) return false;
        if(FAILED(context->Map(scene.get(),0,D3D11_MAP_READ,0,&s))) { context->Unmap(glass.get(),0); return false; }
        // Composite of the presented rows, plus the raw captured backdrop (all rows) beside it.
        auto write=[&](std::wstring const& file_path,UINT first,UINT count,bool composite) {
            const UINT stride=(width_*3+3)&~3U; std::vector<uint8_t> bits(size_t(stride)*count);
            for(UINT y=0;y<count;++y) for(UINT x=0;x<width_;++x) {
                auto gp=static_cast<uint8_t const*>(g.pData)+size_t(first+y)*g.RowPitch+x*4;
                auto sp=static_cast<uint8_t const*>(s.pData)+size_t(first+y)*s.RowPitch+x*4;
                auto out=&bits[size_t(count-1-y)*stride+x*3]; const float a=composite ? gp[3]/255.0F : 0.0F;
                for(int c=0;c<3;++c) out[c]=uint8_t(std::min(255.0F,(composite ? gp[c] : 0)+sp[c]*(1-a)+0.5F));
            }
            BITMAPFILEHEADER file{}; BITMAPINFOHEADER info{};
            file.bfType=0x4D42; file.bfOffBits=sizeof(file)+sizeof(info); file.bfSize=DWORD(file.bfOffBits+bits.size());
            info.biSize=sizeof(info); info.biWidth=LONG(width_); info.biHeight=LONG(count); info.biPlanes=1; info.biBitCount=24;
            HANDLE handle=CreateFileW(file_path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(handle==INVALID_HANDLE_VALUE) return false;
            // Every byte checked; a file not fully written is deleted (code review T1, 2026-12-03).
            auto put=[&](void const* data,DWORD size) { DWORD written{}; return WriteFile(handle,data,size,&written,nullptr) && written==size; };
            const bool ok=put(&file,sizeof(file)) && put(&info,sizeof(info)) && put(bits.data(),DWORD(bits.size()));
            CloseHandle(handle); if(!ok) DeleteFileW(file_path.c_str()); return ok;
        };
        // The raw captured backdrop (all rows of the strip behind the taskbar, which can show what is on screen there)
        // only in a diagnostic build (code review T1, 2026-12-03): the snapshot's output names the composite only.
#ifdef LG_RUNTIME_SNAPSHOT_SCENE
        const bool ok=write(path,top,rows,true) && write(path.substr(0,path.size()-4)+L"-scene.bmp",0,height_,false);
#else
        const bool ok=write(path,top,rows,true);
#endif
        context->Unmap(glass.get(),0); context->Unmap(scene.get(),0);
        return ok;
    }
    void copy_for_present(IDXGISwapChain1* swapchain,UINT top,UINT height) {
        com_ptr<ID3D11Texture2D> buffer; winrt::check_hresult(swapchain->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
        D3D11_TEXTURE2D_DESC desc{}; buffer->GetDesc(&desc); com_ptr<ID3D11Device> owner; buffer->GetDevice(owner.put());
        demand(owner.get()==device_.device() && desc.Width==width_ && desc.Height==height && top<=height_ && height<=height_-top
            && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM && desc.SampleDesc.Count==1,L"native swapchain mapping");
        const D3D11_BOX crop{0,top,0,width_,top+height,1};
        device_.context()->CopySubresourceRegion(buffer.get(),0,0,0,0,output_.get(),0,&crop);
    }
    bool present(IDXGISwapChain1* swapchain,UINT top,UINT height) {
        copy_for_present(swapchain,top,height); return Glass::submit_present(swapchain);
    }
};
}
