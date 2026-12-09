// The desktop wallpaper of one monitor as Windows lays it out (2026-12-03, the 24H2 adaptation), for Task View's
// backdrop: on 26100 Task View's wallpaper element holds a shared visual (a bare Windows.UI.Composition.Visual) whose
// capture gives no frame, so its backdrop timed out ("taskview backdrop timeout") and Task View kept its native look.
// IDesktopWallpaper gives the monitor's image, the position (fill, fit, stretch, center, tile, span) and the
// background colour; WIC decodes and scales the image. The result is BGRA, top-down, the monitor's physical pixels
// (the caller is per-monitor DPI aware, as Explorer is). A solid colour wallpaper (no image) is that colour. Empty,
// with a reason, when it cannot be read.
#pragma once
#include <windows.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <winrt/base.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace lg_wallpaper {
// Defined here, so that no import library is added for them.
inline constexpr GUID desktop_wallpaper_clsid{0xc2cf3110,0x460e,0x4fc1,{0xb9,0xd0,0x8a,0x1c,0x0c,0x9c,0xc4,0xbd}};
inline constexpr GUID wic_factory_clsid{0xcacaf262,0x9370,0x4615,{0xa1,0x3b,0x9f,0x55,0x39,0xda,0x4c,0x0a}};
inline constexpr GUID wic_bgra{0x6fddc324,0x4e03,0x4bfe,{0xb1,0x85,0x3d,0x77,0x76,0x8d,0xc9,0x0f}};

struct Image { std::vector<std::uint8_t> pixels; UINT width{},height{}; std::wstring source; int position{}; };

inline wchar_t const* position_name(int position) {
    switch(position) { case DWPOS_CENTER: return L"center"; case DWPOS_TILE: return L"tile"; case DWPOS_STRETCH: return L"stretch";
        case DWPOS_FIT: return L"fit"; case DWPOS_FILL: return L"fill"; case DWPOS_SPAN: return L"span"; default: return L"?"; }
}

// The wallpaper of `monitor`, at its size in physical pixels. COM must be initialized on the calling thread.
inline Image monitor_wallpaper(HMONITOR monitor,std::wstring& why) {
    Image out;
    MONITORINFO info{}; info.cbSize=sizeof(info);
    if(!monitor || !GetMonitorInfoW(monitor,&info)) { why=L"the monitor cannot be read"; return out; }
    const UINT width=UINT(info.rcMonitor.right-info.rcMonitor.left),height=UINT(info.rcMonitor.bottom-info.rcMonitor.top);
    if(width<16 || height<16 || width>16384 || height>16384) { why=L"the monitor's size"; return out; }
    winrt::com_ptr<IDesktopWallpaper> wallpaper;
    if(FAILED(CoCreateInstance(desktop_wallpaper_clsid,nullptr,CLSCTX_ALL,__uuidof(IDesktopWallpaper),wallpaper.put_void())) || !wallpaper) { why=L"IDesktopWallpaper unavailable"; return out; }
    // The monitor's id: the one whose rectangle is this monitor's.
    std::wstring id; UINT count{};
    if(SUCCEEDED(wallpaper->GetMonitorDevicePathCount(&count))) for(UINT i=0;i<count && id.empty();++i) {
        LPWSTR path{}; if(FAILED(wallpaper->GetMonitorDevicePathAt(i,&path)) || !path) continue;
        RECT r{}; if(SUCCEEDED(wallpaper->GetMonitorRECT(path,&r)) && EqualRect(&r,&info.rcMonitor)) id=path;
        CoTaskMemFree(path);
    }
    LPWSTR file{}; std::wstring image_path;
    if(SUCCEEDED(wallpaper->GetWallpaper(id.empty() ? nullptr : id.c_str(),&file)) && file) image_path=file;
    if(file) CoTaskMemFree(file);
    DESKTOP_WALLPAPER_POSITION position=DWPOS_FILL; if(FAILED(wallpaper->GetPosition(&position))) position=DWPOS_FILL;
    COLORREF colour=0; if(FAILED(wallpaper->GetBackgroundColor(&colour))) colour=0;
    out.width=width; out.height=height; out.position=int(position);
    out.pixels.resize(std::size_t(width)*height*4);
    for(std::size_t i=0;i<out.pixels.size();i+=4) { out.pixels[i]=GetBValue(colour); out.pixels[i+1]=GetGValue(colour); out.pixels[i+2]=GetRValue(colour); out.pixels[i+3]=255; }
    if(image_path.empty() || GetFileAttributesW(image_path.c_str())==INVALID_FILE_ATTRIBUTES) { out.source=L"the background colour"; return out; }
    winrt::com_ptr<IWICImagingFactory> wic; winrt::com_ptr<IWICBitmapDecoder> decoder; winrt::com_ptr<IWICBitmapFrameDecode> frame; winrt::com_ptr<IWICFormatConverter> converter;
    if(FAILED(CoCreateInstance(wic_factory_clsid,nullptr,CLSCTX_INPROC_SERVER,__uuidof(IWICImagingFactory),wic.put_void())) || !wic
        || FAILED(wic->CreateDecoderFromFilename(image_path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.put()))
        || FAILED(decoder->GetFrame(0,frame.put())) || FAILED(wic->CreateFormatConverter(converter.put()))
        || FAILED(converter->Initialize(frame.get(),wic_bgra,WICBitmapDitherTypeNone,nullptr,0.0,WICBitmapPaletteTypeCustom))) {
        out.pixels.clear(); why=L"the image could not be decoded: "+image_path; return out; }
    UINT iw{},ih{}; if(FAILED(converter->GetSize(&iw,&ih)) || !iw || !ih) { out.pixels.clear(); why=L"the image's size"; return out; }
    // The area the image is laid out in: the monitor, or the whole desktop when it spans.
    RECT area=info.rcMonitor;
    if(position==DWPOS_SPAN) area={GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN)+GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    const double aw=double(area.right-area.left),ah=double(area.bottom-area.top);
    double sw=iw,sh=ih;
    if(position==DWPOS_FILL || position==DWPOS_SPAN) { const double s=std::max(aw/iw,ah/ih); sw=iw*s; sh=ih*s; }
    else if(position==DWPOS_FIT) { const double s=std::min(aw/iw,ah/ih); sw=iw*s; sh=ih*s; }
    else if(position==DWPOS_STRETCH) { sw=aw; sh=ah; }
    const UINT tw=std::max<UINT>(1,UINT(std::lround(sw))),th=std::max<UINT>(1,UINT(std::lround(sh)));
    winrt::com_ptr<IWICBitmapSource> source;
    if(tw==iw && th==ih) source.copy_from(converter.get());
    else { winrt::com_ptr<IWICBitmapScaler> scaler;
        if(FAILED(wic->CreateBitmapScaler(scaler.put())) || FAILED(scaler->Initialize(converter.get(),tw,th,WICBitmapInterpolationModeFant))) { out.pixels.clear(); why=L"the image could not be scaled"; return out; }
        source.copy_from(scaler.get()); }
    // The image's top-left corner in the area (dx, dy), and the monitor's (mx, my): its visible part copied in.
    const LONG mx=info.rcMonitor.left-area.left,my=info.rcMonitor.top-area.top;
    auto place=[&](LONG dx,LONG dy) -> bool {
        const LONG x0=std::max<LONG>(0,mx-dx),y0=std::max<LONG>(0,my-dy);
        const LONG x1=std::min<LONG>(LONG(tw),mx-dx+LONG(width)),y1=std::min<LONG>(LONG(th),my-dy+LONG(height));
        if(x1<=x0 || y1<=y0) return true;
        const std::size_t offset=(std::size_t(y0+dy-my)*width+std::size_t(x0+dx-mx))*4;
        WICRect part{x0,y0,x1-x0,y1-y0};
        return SUCCEEDED(source->CopyPixels(&part,width*4,UINT(out.pixels.size()-offset),out.pixels.data()+offset));
    };
    bool placed=true;
    if(position==DWPOS_TILE) { for(LONG y=0;y<LONG(ah) && placed;y+=LONG(th)) for(LONG x=0;x<LONG(aw) && placed;x+=LONG(tw)) placed=place(x,y); }
    else if(position==DWPOS_STRETCH) placed=place(0,0);
    else placed=place(LONG(std::floor((aw-tw)/2)),LONG(std::floor((ah-th)/2)));
    if(!placed) { out.pixels.clear(); why=L"the image's pixels could not be read"; return out; }
    for(std::size_t i=3;i<out.pixels.size();i+=4) out.pixels[i]=255;
    out.source=image_path;
    return out;
}
}
