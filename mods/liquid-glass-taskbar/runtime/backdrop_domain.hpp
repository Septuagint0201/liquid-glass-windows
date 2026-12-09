// Adapter-owned valid source domain; no desktop pixels leave the GPU.
#pragma once
#include <backdrop_domain_ps.hpp>

namespace lg_live {
class BackdropDomain final {
    com_ptr<ID3D11Texture2D> texture_;
    com_ptr<ID3D11RenderTargetView> target_;
    com_ptr<ID3D11ShaderResourceView> view_;
    com_ptr<ID3D11VertexShader> vertex_;
    com_ptr<ID3D11PixelShader> pixel_;
    com_ptr<ID3D11Buffer> bounds_;
    UINT width_,height_;
public:
    BackdropDomain(w::D3D11Device& device,UINT width,UINT height,UINT top):width_(width),height_(height) {
        demand(width && height && top<height,L"valid backdrop domain");
        D3D11_TEXTURE2D_DESC texture{}; texture.Width=width; texture.Height=height;
        texture.MipLevels=1; texture.ArraySize=1; texture.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        texture.SampleDesc.Count=1; texture.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        winrt::check_hresult(device.device()->CreateTexture2D(&texture,nullptr,texture_.put()));
        winrt::check_hresult(device.device()->CreateRenderTargetView(texture_.get(),nullptr,target_.put()));
        winrt::check_hresult(device.device()->CreateShaderResourceView(texture_.get(),nullptr,view_.put()));
        const auto shaders=w::embedded_shaders().composite;
        winrt::check_hresult(device.device()->CreateVertexShader(shaders.fullscreen_vs.data,shaders.fullscreen_vs.size,nullptr,vertex_.put()));
        winrt::check_hresult(device.device()->CreatePixelShader(backdrop_domain_ps,sizeof(backdrop_domain_ps),nullptr,pixel_.put()));
        const int rect[]{0,int(top),int(width),int(height)};
        D3D11_BUFFER_DESC buffer{}; buffer.ByteWidth=sizeof(rect); buffer.Usage=D3D11_USAGE_IMMUTABLE;
        buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER; D3D11_SUBRESOURCE_DATA data{rect,0,0};
        winrt::check_hresult(device.device()->CreateBuffer(&buffer,&data,bounds_.put()));
    }
    ID3D11ShaderResourceView* apply(ID3D11DeviceContext* context,ID3D11ShaderResourceView* source) {
        const D3D11_VIEWPORT viewport{0,0,float(width_),float(height_),0,1};
        context->RSSetViewports(1,&viewport); ID3D11RenderTargetView* target=target_.get();
        context->OMSetRenderTargets(1,&target,nullptr); context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex_.get(),nullptr,0); context->PSSetShader(pixel_.get(),nullptr,0);
        auto bounds=bounds_.get(); context->PSSetConstantBuffers(0,1,&bounds);
        context->PSSetShaderResources(0,1,&source); context->Draw(3,0);
        ID3D11ShaderResourceView* empty{}; context->PSSetShaderResources(0,1,&empty);
        context->OMSetRenderTargets(0,nullptr,nullptr); return view_.get();
    }
};
}
