#include "../src/native_capture.hpp"
#include <iostream>
// Render only synthetic textures and test cursors; no desktop or app capture.
int main() {
    using namespace native;
    try {
        ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Create cursor test device");
        constexpr UINT w=128,h=128;
        std::vector<uint32_t> background(w*h);
        for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) background[y*w+x]=0xff000000|(x*2<<16)|(y*2<<8)|((x+y)&255);
        D3D11_TEXTURE2D_DESC td{}; td.Width=w; td.Height=h; td.MipLevels=1; td.ArraySize=1; td.Format=DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count=1; td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        D3D11_SUBRESOURCE_DATA data{}; data.pSysMem=background.data(); data.SysMemPitch=w*4;
        ComPtr<ID3D11Texture2D> raw,target,staging;
        check(device->CreateTexture2D(&td,&data,&raw),"Create background"); check(device->CreateTexture2D(&td,nullptr,&target),"Create target");
        td.BindFlags=0; td.Usage=D3D11_USAGE_STAGING; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&td,nullptr,&staging),"Create test readback");
        ComPtr<ID3D11ShaderResourceView> source; ComPtr<ID3D11RenderTargetView> destination;
        check(device->CreateShaderResourceView(raw.Get(),nullptr,&source),"Create source view"); check(device->CreateRenderTargetView(target.Get(),nullptr,&destination),"Create destination view");
        GpuCursor renderer; renderer.init(device.Get());
        std::array<BYTE,128> andMask{},xorMask{}; andMask.fill(0xff); xorMask.fill(0xff);
        HCURSOR invert=CreateCursor(GetModuleHandleW(nullptr),0,0,32,32,andMask.data(),xorMask.data());
        if(!invert) throw std::runtime_error("Create XOR test cursor");
        for(HCURSOR cursor:{LoadCursorW(nullptr,IDC_ARROW),LoadCursorW(nullptr,IDC_IBEAM),invert}) {
            ICONINFO icon{}; if(!GetIconInfo(cursor,&icon)) throw std::runtime_error("Read test cursor");
            int hotX=icon.xHotspot,hotY=icon.yHotspot;
            if(icon.hbmColor) DeleteObject(icon.hbmColor); if(icon.hbmMask) DeleteObject(icon.hbmMask);
            for(int offset:{20,-4}) {
                BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER); info.bmiHeader.biWidth=w; info.bmiHeader.biHeight=-int(h); info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32;
                void* pixels=nullptr; HDC dc=CreateCompatibleDC(nullptr); HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
                if(!dc || !bitmap) throw std::runtime_error("Create reference bitmap");
                HGDIOBJ old=SelectObject(dc,bitmap); memcpy(pixels,background.data(),background.size()*4);
                DrawIconEx(dc,offset,offset,cursor,0,0,0,nullptr,DI_NORMAL); GdiFlush();
                context->CopyResource(target.Get(),raw.Get());
                CURSORINFO ci{}; ci.hCursor=cursor; ci.ptScreenPos={offset+hotX,offset+hotY}; RECT desktop{0,0,w,h};
                renderer.draw(device.Get(),context.Get(),source.Get(),destination.Get(),ci,desktop,w,h);
                context->CopyResource(staging.Get(),target.Get()); D3D11_MAPPED_SUBRESOURCE mapped{};
                check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Read rendered cursor");
                unsigned errors=0;
                for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) for(int channel=0;channel<3;++channel) {
                    int actual=static_cast<BYTE*>(mapped.pData)[y*mapped.RowPitch+x*4+channel];
                    int expected=static_cast<BYTE*>(pixels)[(y*w+x)*4+channel];
                    if(std::abs(actual-expected)>2) ++errors;
                }
                context->Unmap(staging.Get(),0); SelectObject(dc,old); DeleteObject(bitmap); DeleteDC(dc);
                if(errors) throw std::runtime_error("GPU cursor differs from reference: "+std::to_string(errors)+" channels");
            }
        }
        DestroyCursor(invert);
        std::cout<<"GPU cursor matches GDI: arrow, I-beam, XOR and screen-edge clipping\n"; return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
}
