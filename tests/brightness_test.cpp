#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <iostream>

namespace {
void require(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
void verifyPixels() {
    using namespace native;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Create brightness test device");
    constexpr UINT width=256,height=64;
    std::vector<uint32_t> pixels(width*height);
    for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x) {
        UINT red=y<32?x:(x<64?255:x<128?0:x<192?64:192);
        UINT green=y<32?x:(x<64?0:x<128?255:x<192?128:64);
        UINT blue=y<32?x:(x<128?0:x<192?192:255);
        UINT alpha=(x+3*y)&255;
        pixels[y*width+x]=(alpha<<24)|(red<<16)|(green<<8)|blue;
    }
    D3D11_TEXTURE2D_DESC desc{}; desc.Width=width; desc.Height=height; desc.MipLevels=desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    D3D11_SUBRESOURCE_DATA data{}; data.pSysMem=pixels.data(); data.SysMemPitch=width*4;
    ComPtr<ID3D11Texture2D> source,target,staging;
    check(device->CreateTexture2D(&desc,&data,&source),"Create brightness pattern");
    check(device->CreateTexture2D(&desc,nullptr,&target),"Create brightness result");
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(device->CreateTexture2D(&desc,nullptr,&staging),"Create brightness readback");
    ComPtr<ID3D11ShaderResourceView> input; ComPtr<ID3D11RenderTargetView> output;
    check(device->CreateShaderResourceView(source.Get(),nullptr,&input),"Create brightness input view");
    check(device->CreateRenderTargetView(target.Get(),nullptr,&output),"Create brightness output view");
    GpuBrightness effect; effect.init(device.Get());
    for(int brightness:{100,50,150}) {
        effect.draw(context.Get(),input.Get(),output.Get(),width,height,brightness);
        context->CopyResource(staging.Get(),target.Get()); D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Read brightness result");
        unsigned errors=0,blackErrors=0,alphaErrors=0;
        for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x) {
            auto actual=static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch+x*4;
            auto original=reinterpret_cast<const uint8_t*>(&pixels[y*width+x]);
            for(unsigned channel=0;channel<3;++channel) {
                int expected=std::min(255,int(std::lround(double(original[channel])*brightness/100)));
                if(std::abs(int(actual[channel])-expected)>(brightness==100?0:1)) ++errors;
                if(original[channel]==0 && actual[channel]!=0) ++blackErrors;
            }
            if(actual[3]!=original[3]) ++alphaErrors;
        }
        context->Unmap(staging.Get(),0);
        require(errors==0,"Brightness gradient/color-bar values differ from expected RGB gain");
        require(blackErrors==0,"Brightness lifted black pixels"); require(alphaErrors==0,"Brightness changed alpha");
        std::cout<<"PASS: GPU brightness "<<brightness<<"% gradient, color bars, black preservation and alpha\n";
    }
    context->CopyResource(staging.Get(),source.Get()); D3D11_MAPPED_SUBRESOURCE mapped{};
    check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Read unchanged brightness input");
    bool unchanged=true; for(UINT y=0;y<height;++y) if(memcmp(static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,pixels.data()+y*width,width*4)) unchanged=false;
    context->Unmap(staging.Get(),0); require(unchanged,"Brightness modified the source texture");
}
void verifyEncoded(const wchar_t* path) {
    Settings cfg; cfg.fps=30; cfg.resolution=1; cfg.encoder=1; cfg.systemAudio=cfg.microphone=false; cfg.brightness=100;
    native::Desktop desktop(cfg); native::NvEncoder encoder; encoder.init(desktop,cfg);
    desktop.testSolid(0xff808080u);
    native::Mp4 output(path,desktop.width,desktop.height,cfg.fps,false); unsigned count=0;
    auto receive=[&](native::Packet packet) { output.put(packet); ++count; };
    constexpr int levels[]{100,50,150,100};
    for(unsigned frame=0;frame<240;++frame) {
        if(frame%60==0) desktop.setBrightness(levels[frame/60]);
        auto deadline=native::clockTime()+10*native::second;
        while(!encoder.ready()) { require(native::clockTime()<deadline,"Brightness encoder did not free a slot"); encoder.poll(receive); Sleep(1); }
        require(desktop.frame(),"Brightness synthetic frame unavailable");
        encoder.encode(desktop,int64_t(frame)*native::second/cfg.fps,frame%60==0); encoder.poll(receive);
    }
    encoder.drain(receive); output.finish(); require(count==240,"Brightness change lost encoded frames");
    std::cout<<"PASS: one encoder produced240 frames across live100/50/150/100percent changes\n";
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) { std::cerr<<"Usage: BrightnessTest output.mp4\n"; return 2; }
    bool com=false;
    try { native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Initialize brightness test COM"); com=true; verifyPixels(); verifyEncoded(argv[1]); CoUninitialize(); return 0; }
    catch(const std::exception& error) { std::cerr<<error.what()<<std::endl; if(com) CoUninitialize(); return 1; }
}
