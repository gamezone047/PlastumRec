#pragma once
#include "settings.hpp"
#include "game_capture.hpp"
#include "window_copy.hpp"
#include "borderless_capture.hpp"
#include <mutex>
#include <wrl/client.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <wmcodecdsp.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmsystem.h>
#include <avrt.h>
#include <array>
#pragma comment(lib,"avrt.lib")
#include <vector>
#include <deque>
#include <memory>
#include <functional>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <cstdint>
#include <cstring>
#include <cmath>
#include "../third_party/nvEncodeAPI.h"
#pragma warning(push)
#pragma warning(disable:4244 4267 4100 4101 4310 4018 4706 4996 4456 4457 4458 4505)
#pragma push_macro("ERROR")
#undef ERROR
#define MINIMP4_IMPLEMENTATION
#include "../third_party/minimp4.h"
#pragma pop_macro("ERROR")
#pragma warning(pop)

namespace native {
using Microsoft::WRL::ComPtr;
constexpr int64_t second=10000000;
inline void check(HRESULT hr,const char* operation) {
    if(FAILED(hr)) { char code[32]; sprintf_s(code," (0x%08lX)",(unsigned long)hr); throw std::runtime_error(std::string(operation)+code); }
}
inline int64_t clockTime() { LARGE_INTEGER n,f; QueryPerformanceCounter(&n); QueryPerformanceFrequency(&f); return (int64_t)((long double)n.QuadPart*second/f.QuadPart); }
struct Packet {
    std::shared_ptr<std::vector<uint8_t>> data;
    int64_t time=0, duration=0;
    bool audio=false, key=false;
};
using Receiver=std::function<void(Packet)>;
struct Mic { std::wstring name,id; };
inline std::vector<Mic> listMicrophones() {
    std::vector<Mic> result; ComPtr<IMMDeviceEnumerator> e;
    if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&e)))) return result;
    ComPtr<IMMDeviceCollection> devices; if(FAILED(e->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE,&devices))) return result;
    UINT count=0; devices->GetCount(&count);
    for(UINT i=0;i<count;++i) {
        ComPtr<IMMDevice> device; ComPtr<IPropertyStore> props; LPWSTR id=nullptr;
        if(FAILED(devices->Item(i,&device)) || FAILED(device->GetId(&id))) continue;
        PROPVARIANT v; PropVariantInit(&v);
        if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&props)) && SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName,&v)) && v.vt==VT_LPWSTR) result.push_back({v.pwszVal,id});
        PropVariantClear(&v); CoTaskMemFree(id);
    }
    ComPtr<IMMDevice> defaultDevice; LPWSTR defaultId=nullptr;
    if(SUCCEEDED(e->GetDefaultAudioEndpoint(eCapture,eCommunications,&defaultDevice)) && SUCCEEDED(defaultDevice->GetId(&defaultId))) {
        auto it=std::find_if(result.begin(),result.end(),[&](const Mic& m){return m.id==defaultId;});
        if(it!=result.end()) std::rotate(result.begin(),it,it+1);
        CoTaskMemFree(defaultId);
    }
    return result;
}
inline void nals(const std::vector<uint8_t>& data,const std::function<void(const uint8_t*,size_t)>& visit) {
    size_t start=data.size();
    for(size_t i=0;i+3<=data.size();) {
        size_t prefix=0;
        if(data[i]==0 && data[i+1]==0) {
            if(data[i+2]==1) prefix=3;
            else if(i+4<=data.size() && data[i+2]==0 && data[i+3]==1) prefix=4;
        }
        if(prefix) { if(start<i) visit(data.data()+start,i-start); start=i+prefix; i=start; }
        else ++i;
    }
    if(start<data.size()) visit(data.data()+start,data.size()-start);
}
inline bool isKey(const std::vector<uint8_t>& data) {
    bool key=false; nals(data,[&](const uint8_t* p,size_t n){if(n>=2) { int type=(p[0]>>1)&63; if(type>=16&&type<=21) key=true; }}); return key;
}

// MP4 is written directly to the user-requested output: no spool, sidecar or temporary file.
class Mp4 {
    HANDLE file=INVALID_HANDLE_VALUE; MP4E_mux_t* mux=nullptr; int video=-1,audio=-1;
    Packet pending; int fps=30; bool failed=false; bool configured=false;
    static int writeAt(int64_t offset,const void* bytes,size_t size,void* context) {
        auto& self=*(Mp4*)context; LARGE_INTEGER position; position.QuadPart=offset;
        if(size>MAXDWORD || !SetFilePointerEx(self.file,position,nullptr,FILE_BEGIN)) { self.failed=true; return -1; }
        DWORD written=0;
        if(!WriteFile(self.file,bytes,(DWORD)size,&written,nullptr) || written!=size) { self.failed=true; return -1; }
        return 0;
    }
    void putVideo(const Packet& p,int64_t duration) {
        std::vector<uint8_t> frame;
        nals(*p.data,[&](const uint8_t* bytes,size_t count){
            if(count<2) return; int type=(bytes[0]>>1)&63; int status=0;
            if(type==32) status=MP4E_set_vps(mux,video,bytes,(int)count);
            else if(type==33) status=MP4E_set_sps(mux,video,bytes,(int)count);
            else if(type==34) { status=MP4E_set_pps(mux,video,bytes,(int)count); configured=true; }
            else if(type<32 || type==39 || type==40) {
                for(int shift=24;shift>=0;shift-=8) frame.push_back((uint8_t)(count>>shift));
                frame.insert(frame.end(),bytes,bytes+count);
            }
            if(status<0) throw std::runtime_error("Cannot write HEVC configuration to MP4.");
        });
        if(!configured || frame.empty()) throw std::runtime_error("HEVC encoder did not supply a decodable keyframe.");
        int ticks=(int)std::max<int64_t>(1,(duration*90000+second/2)/second);
        if(MP4E_put_sample(mux,video,frame.data(),(int)frame.size(),ticks,p.key?MP4E_SAMPLE_RANDOM_ACCESS:MP4E_SAMPLE_DEFAULT)<0 || failed) throw std::runtime_error("Cannot write recording. Check free disk space.");
    }
public:
    Mp4(const std::filesystem::path& path,int width,int height,int rate,bool mic):fps(rate) {
        file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot create MP4 in the chosen folder (or filename already exists).");
        mux=MP4E_open(0,0,this,writeAt);
        if(!mux) { CloseHandle(file); file=INVALID_HANDLE_VALUE; throw std::runtime_error("Cannot initialize MP4 output."); }
        MP4E_track_t t{}; memcpy(t.language,"und",4); t.track_media_kind=e_video; t.object_type_indication=MP4_OBJECT_TYPE_HEVC; t.time_scale=90000; t.u.v.width=width; t.u.v.height=height;
        video=MP4E_add_track(mux,&t);
        if(mic) {
            t={}; memcpy(t.language,"und",4); t.track_media_kind=e_audio; t.object_type_indication=MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3; t.time_scale=48000; t.default_duration=1024; t.u.a.channelcount=2; t.u.a.samplerate_hz=48000;
            audio=MP4E_add_track(mux,&t); const uint8_t asc[]={0x11,0x90};
            MP4E_set_dsi(mux,audio,asc,2);
        }
    }
    ~Mp4() { if(mux) MP4E_close(mux); if(file!=INVALID_HANDLE_VALUE) CloseHandle(file); }
    void put(const Packet& p) {
        if(p.audio) {
            if(audio>=0 && MP4E_put_sample(mux,audio,p.data->data(),(int)p.data->size(),1024,MP4E_SAMPLE_DEFAULT)<0) throw std::runtime_error("Cannot write microphone audio.");
        } else { if(pending.data) putVideo(pending,p.time-pending.time); pending=p; }
    }
    void finish() {
        if(pending.data) { putVideo(pending,pending.duration>0?pending.duration:second/fps); pending={}; }
        int result=MP4E_close(mux); mux=nullptr;
        if(!FlushFileBuffers(file)) failed=true; CloseHandle(file); file=INVALID_HANDLE_VALUE;
        if(result<0 || failed) throw std::runtime_error("MP4 finalization failed. The requested output may be incomplete.");
    }
};

#include "gpu_cursor.hpp"
#include "gpu_brightness.hpp"

// Selected-application capture; DXGI desktop capture is diagnostic-only.
class Desktop {
    std::unique_ptr<gamecapture::Capture> game;
    std::unique_ptr<windowcopy::Capture> windowCopy;
    std::unique_ptr<borderlesscapture::Capture> windowCapture;
    HWND sourceWindow=nullptr;
    struct CompatibilityTarget { HWND window; DWORD pid; uint64_t started; };
    static bool compatibilityTarget(HWND window,DWORD pid,uint64_t started,bool remember=false) {
        static std::mutex mutex;
        static std::vector<CompatibilityTarget> targets;
        std::lock_guard<std::mutex> lock(mutex);
        for(auto& target:targets) if(target.window==window && target.pid==pid && target.started==started) return true;
        if(remember) {
            if(targets.size()>=32) targets.erase(targets.begin());
            targets.push_back({window,pid,started});
        }
        return false;
    }
    ComPtr<IDXGIOutputDuplication> duplication;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> raw, cursor, nv12Staging;
    ComPtr<ID3D11VideoDevice> videoDevice;
    ComPtr<ID3D11VideoContext> videoContext;
    ComPtr<ID3D11VideoProcessorEnumerator> processorEnum;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorInputView> inputView;
    ComPtr<ID3D11VideoProcessorInputView> rawInputView;
    ComPtr<ID3D11ShaderResourceView> rawView;
    ComPtr<ID3D11ShaderResourceView> cursorView;
    ComPtr<ID3D11RenderTargetView> cursorTarget;
    GpuCursor pointer;
    GpuBrightness brightnessPass;
    ComPtr<ID3D11Texture2D> brightnessImage;
    ComPtr<ID3D11RenderTargetView> brightnessTarget;
    ComPtr<ID3D11VideoProcessorInputView> brightnessInputView;
    int brightness=100;
    UINT sourceWidth=0,sourceHeight=0,frameNumber=0;
    ComPtr<ID3D11VideoProcessorOutputView> outputView;
    RECT desktop{}; bool haveFrame=false,ownsFrame=false,freshFrame=false;
    bool converted=false,convertedCursorVisible=false;
    CURSORINFO convertedCursor{};
    POINT convertedOrigin{};
    uint64_t freshFrames=0;
#ifdef PLASTUMREC_TEST_PATTERN
    bool synthetic=false;
    bool syntheticFresh=true,syntheticCursorOverride=false;
    CURSORINFO syntheticCursor{sizeof(CURSORINFO)};
#endif
public:
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> output;
    UINT width=0,height=0;
    Desktop(const Settings& cfg) {
        UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        ComPtr<IDXGIFactory1> factory; check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"Enumerate graphics adapters");
        ComPtr<IDXGIAdapter1> adapter; ComPtr<IDXGIOutput> out; DXGI_OUTPUT_DESC od{};
        UINT sourceW=0,sourceH=0; DXGI_FORMAT sourceFormat=DXGI_FORMAT_B8G8R8A8_UNORM;
        if(cfg.gameCapture) {
            if(!cfg.gameWindow && (cfg.gamePid || cfg.gameProcessStarted))
                throw std::runtime_error("The selected game window is no longer available. Refresh the Application list and select it again.");
            sourceWindow=cfg.gameWindow?cfg.gameWindow:gamecapture::selectTarget();
            DWORD sourcePid=0; GetWindowThreadProcessId(sourceWindow,&sourcePid);
            uint64_t sourceStarted=0; std::wstring sourcePath;
            if(!sourcePid || sourcePid==GetCurrentProcessId() ||
               !gamecapture::detail::processIdentity(sourcePid,sourcePath,sourceStarted) ||
               (cfg.gamePid && sourcePid!=cfg.gamePid) ||
               (cfg.gameProcessStarted && sourceStarted!=cfg.gameProcessStarted))
                throw std::runtime_error("The selected application changed before capture started. Refresh the Application list and select it again.");
            if(!cfg.forceWindowCopy && !compatibilityTarget(sourceWindow,sourcePid,sourceStarted)) {
                try { game=std::make_unique<gamecapture::Capture>(sourceWindow,cfg.fps,sourcePid,sourceStarted); }
                catch(const std::runtime_error&) {
                    // Fallbacks remain bound to the exact selected process and window.
                }
            }
            if(!game) {
                if(!cfg.forceWindowCopy && borderlesscapture::Capture::available())
                    windowCapture=std::make_unique<borderlesscapture::Capture>(sourceWindow,sourcePid,sourceStarted);
                if(!windowCapture) {
                    // This repaint-based fallback can visibly flicker Dota 2.
                    if(!gamecapture::allowsWindowCopy(sourcePath))
                        throw std::runtime_error("Dota 2 capture could not start. Try DirectX 11 and restart the game. The flicker-prone window-copy fallback is disabled.");
                    windowCopy=std::make_unique<windowcopy::Capture>(sourceWindow,sourcePid,sourceStarted,cfg.fps);
                }
                compatibilityTarget(sourceWindow,sourcePid,sourceStarted,true);
            }
        }
        if(game) {
            LUID wanted=game->adapter();
            for(UINT i=0;;++i) {
                ComPtr<IDXGIAdapter1> candidate; HRESULT hr=factory->EnumAdapters1(i,&candidate);
                if(hr==DXGI_ERROR_NOT_FOUND) break; check(hr,"Read game graphics adapter");
                DXGI_ADAPTER_DESC1 desc{}; candidate->GetDesc1(&desc);
                if(desc.AdapterLuid.HighPart==wanted.HighPart && desc.AdapterLuid.LowPart==wanted.LowPart) { adapter=candidate; break; }
            }
            if(!adapter) throw std::runtime_error("The game's graphics adapter is unavailable.");
            sourceW=game->width(); sourceH=game->height(); sourceFormat=DXGI_FORMAT(game->format());
            POINT origin{}; ClientToScreen(sourceWindow,&origin);
            desktop={origin.x,origin.y,origin.x+LONG(sourceW),origin.y+LONG(sourceH)};
        } else if(windowCapture) {
            sourceW=windowCapture->width(); sourceH=windowCapture->height();
            POINT origin{}; ClientToScreen(sourceWindow,&origin);
            desktop={origin.x,origin.y,origin.x+LONG(sourceW),origin.y+LONG(sourceH)};
        } else {
            HMONITOR primary=sourceWindow?MonitorFromWindow(sourceWindow,MONITOR_DEFAULTTONEAREST):MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);
            for(UINT ai=0; !out; ++ai) {
                ComPtr<IDXGIAdapter1> candidate;
                HRESULT hr=factory->EnumAdapters1(ai,&candidate); if(hr==DXGI_ERROR_NOT_FOUND) break; check(hr,"Read graphics adapter");
                for(UINT oi=0;;++oi) {
                    ComPtr<IDXGIOutput> outputCandidate; hr=candidate->EnumOutputs(oi,&outputCandidate);
                    if(hr==DXGI_ERROR_NOT_FOUND) break; check(hr,"Read graphics output");
                    DXGI_OUTPUT_DESC desc{}; check(outputCandidate->GetDesc(&desc),"Read display dimensions");
                    if(desc.AttachedToDesktop && desc.Monitor==primary) { adapter=candidate; out=outputCandidate; od=desc; break; }
                }
            }
            if(!out) throw std::runtime_error("The primary display is unavailable.");
            desktop=od.DesktopCoordinates;
            if(windowCopy) {
                sourceW=windowCopy->width(); sourceH=windowCopy->height();
                POINT origin{}; ClientToScreen(sourceWindow,&origin);
                desktop={origin.x,origin.y,origin.x+LONG(sourceW),origin.y+LONG(sourceH)};
            }
        }
        if(windowCapture) { device=windowCapture->device(); device->GetImmediateContext(&context); }
        else check(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,flags,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Create capture device");
        if(!game && !windowCopy && !windowCapture) {
            ComPtr<IDXGIOutput1> out1; check(out.As(&out1),"Desktop duplication is unavailable");
            check(out1->DuplicateOutput(device.Get(),&duplication),"Start desktop capture (unlock the desktop)");
            DXGI_OUTDUPL_DESC description{}; duplication->GetDesc(&description);
            if(description.Rotation!=DXGI_MODE_ROTATION_IDENTITY && description.Rotation!=DXGI_MODE_ROTATION_UNSPECIFIED)
                throw std::runtime_error("Rotated displays are not supported by this capture method.");
            sourceW=description.ModeDesc.Width; sourceH=description.ModeDesc.Height;
        }
        sourceWidth=sourceW; sourceHeight=sourceH;
        width=cfg.resolution?(UINT)outputWidths[cfg.resolution]:sourceW&~1u; height=cfg.resolution?(UINT)outputHeights[cfg.resolution]:sourceH&~1u;
        D3D11_TEXTURE2D_DESC td{}; td.Width=sourceW; td.Height=sourceH; td.MipLevels=1; td.ArraySize=1; td.Format=sourceFormat; td.SampleDesc.Count=1; td.Usage=D3D11_USAGE_DEFAULT; td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        check(device->CreateTexture2D(&td,nullptr,&raw),"Create desktop texture");
        check(device->CreateTexture2D(&td,nullptr,&cursor),"Create cursor texture");
        check(device->CreateShaderResourceView(raw.Get(),nullptr,&rawView),"Create desktop shader view");
        check(device->CreateRenderTargetView(cursor.Get(),nullptr,&cursorTarget),"Create cursor target"); pointer.init(device.Get());
        td.MiscFlags=0; td.Width=width; td.Height=height; td.Format=DXGI_FORMAT_NV12; td.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(device->CreateTexture2D(&td,nullptr,&output),"Create NV12 encoder texture");
        check(device.As(&videoDevice),"GPU video processing unavailable"); check(context.As(&videoContext),"GPU video context unavailable");
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{}; cd.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE; cd.InputWidth=sourceW; cd.InputHeight=sourceH; cd.OutputWidth=width; cd.OutputHeight=height; cd.InputFrameRate={UINT(cfg.fps),1}; cd.OutputFrameRate=cd.InputFrameRate; cd.Usage=D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        check(videoDevice->CreateVideoProcessorEnumerator(&cd,&processorEnum),"Create GPU scaler"); check(videoDevice->CreateVideoProcessor(processorEnum.Get(),0,&processor),"Create GPU video processor");
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv{}; iv.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
        check(videoDevice->CreateVideoProcessorInputView(cursor.Get(),processorEnum.Get(),&iv,&inputView),"Create capture video view");
        check(videoDevice->CreateVideoProcessorInputView(raw.Get(),processorEnum.Get(),&iv,&rawInputView),"Create cursor-free capture view");
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov{}; ov.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
        check(videoDevice->CreateVideoProcessorOutputView(output.Get(),processorEnum.Get(),&ov,&outputView),"Create encoder video view");
        RECT src{0,0,(LONG)sourceW,(LONG)sourceH}, full{0,0,(LONG)width,(LONG)height};
        double scale=std::min(double(width)/sourceW,double(height)/sourceH); LONG fitW=(LONG(sourceW*scale))&~1L, fitH=(LONG(sourceH*scale))&~1L;
        RECT dest{(LONG(width)-fitW)/2,(LONG(height)-fitH)/2,(LONG(width)+fitW)/2,(LONG(height)+fitH)/2};
        videoContext->VideoProcessorSetStreamSourceRect(processor.Get(),0,TRUE,&src); videoContext->VideoProcessorSetStreamDestRect(processor.Get(),0,TRUE,&dest); videoContext->VideoProcessorSetOutputTargetRect(processor.Get(),TRUE,&full);
        videoContext->VideoProcessorSetStreamFrameFormat(processor.Get(),0,D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        videoContext->VideoProcessorSetStreamAutoProcessingMode(processor.Get(),0,FALSE);
        D3D11_VIDEO_COLOR black{}; black.YCbCr.Y=16.0f/255; black.YCbCr.Cb=black.YCbCr.Cr=0.5f;
        videoContext->VideoProcessorSetOutputBackgroundColor(processor.Get(),TRUE,&black);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs{}; cs.YCbCr_Matrix=1; cs.Nominal_Range=2;
        videoContext->VideoProcessorSetStreamColorSpace(processor.Get(),0,&cs);
        cs.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        videoContext->VideoProcessorSetOutputColorSpace(processor.Get(),&cs);
        setBrightness(cfg.brightness);
    }
    ~Desktop() { if(ownsFrame) duplication->ReleaseFrame(); }
    bool fresh() const { return freshFrame; }
    void heartbeat() { if(game) game->heartbeat(); else if(windowCopy) windowCopy->heartbeat(); else if(windowCapture) windowCapture->heartbeat(); }
    std::wstring sourceName() const { if(!sourceWindow) return L""; wchar_t title[128]{}; GetWindowTextW(sourceWindow,title,128); return title; }
    void setBrightness(int percent) {
        percent=std::clamp(percent,25,200);
        if(brightness!=percent) converted=false;
        // Keep the neutral path identical. Allocate this fixed GPU surface
        // only when the user first asks for an adjustment, then reuse it.
        if(percent!=100 && !brightnessImage) {
            D3D11_TEXTURE2D_DESC desc{}; raw->GetDesc(&desc);
            ComPtr<ID3D11Texture2D> image;
            ComPtr<ID3D11RenderTargetView> target;
            ComPtr<ID3D11VideoProcessorInputView> input;
            ComPtr<ID3D11ShaderResourceView> source;
            check(device->CreateTexture2D(&desc,nullptr,&image),"Create output brightness texture");
            check(device->CreateRenderTargetView(image.Get(),nullptr,&target),"Create brightness render target");
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{}; view.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
            check(videoDevice->CreateVideoProcessorInputView(image.Get(),processorEnum.Get(),&view,&input),"Create brightness video view");
            check(device->CreateShaderResourceView(cursor.Get(),nullptr,&source),"Create brightness cursor view");
            brightnessPass.init(device.Get());
            brightnessImage=image; brightnessTarget=target; brightnessInputView=input; cursorView=source;
        }
        brightness=percent;
    }
#ifdef PLASTUMREC_TEST_PATTERN
    bool testWindowCopy() const { return bool(windowCopy); }
    bool testBorderlessCapture() const { return bool(windowCapture); }
    uint64_t testFreshFrames() const { return freshFrames; }
    UINT testConvertedFrames() const { return frameNumber; }
    void testSetFresh(bool fresh) { syntheticFresh=fresh; }
    void testCursor(HCURSOR cursorHandle,POINT position,bool visible) {
        syntheticCursorOverride=true; syntheticCursor.hCursor=cursorHandle;
        syntheticCursor.ptScreenPos=position; syntheticCursor.flags=visible?CURSOR_SHOWING:0;
    }
    RECT testBounds() const { return desktop; }
    void testFrame(unsigned index) {
        testSolid((index&1)?0xffffffffu:0xff000000u);
    }
    void testSolid(uint32_t color) {
        std::vector<uint32_t> pixels(size_t(sourceWidth)*sourceHeight,color);
        context->UpdateSubresource(raw.Get(),0,nullptr,pixels.data(),sourceWidth*4,0);
        synthetic=haveFrame=true;
    }
#endif
    bool frame() {
        freshFrame=false;
#ifdef PLASTUMREC_CAPTURE_PROFILE
        int64_t profileStart=clockTime(),profileAcquired=0,profileCursor=0;
        static int64_t copyTicks=0,cursorTicks=0,scaleTicks=0;
        static unsigned profileCount=0,visibleCount=0;
#endif
#ifdef PLASTUMREC_TEST_PATTERN
        if(!synthetic) {
#endif
        if(game || windowCopy || windowCapture) {
            freshFrame=game?game->copy(device.Get(),context.Get(),raw.Get()):windowCopy?windowCopy->copy(context.Get(),raw.Get()):windowCapture->copy(context.Get(),raw.Get());
            if(freshFrame) haveFrame=true;
            POINT origin{}; ClientToScreen(sourceWindow,&origin);
            desktop={origin.x,origin.y,origin.x+LONG(sourceWidth),origin.y+LONG(sourceHeight)};
        } else {
        // Keep ownership between captures: releasing early makes DXGI copy every
        // intervening desktop update, even though we only need the latest one.
        if(ownsFrame) { ownsFrame=false; check(duplication->ReleaseFrame(),"Release desktop frame"); }
        DXGI_OUTDUPL_FRAME_INFO info{}; ComPtr<IDXGIResource> acquired;
        HRESULT hr=duplication->AcquireNextFrame(0,&info,&acquired);
        if(SUCCEEDED(hr)) {
            ownsFrame=true;
            freshFrame=info.LastPresentTime.QuadPart!=0;
            ComPtr<ID3D11Texture2D> texture; check(acquired.As(&texture),"Read desktop texture");
            context->CopyResource(raw.Get(),texture.Get()); haveFrame=true;
        } else if(hr!=DXGI_ERROR_WAIT_TIMEOUT) check(hr,"Display capture interrupted; stop and restart recording");
        }
#ifdef PLASTUMREC_TEST_PATTERN
        } else freshFrame=syntheticFresh;
#endif
        if(!haveFrame) return false;
        if(freshFrame) ++freshFrames;
#ifdef PLASTUMREC_CAPTURE_PROFILE
        profileAcquired=clockTime();
#endif
        CURSORINFO ci{sizeof(ci)};
        bool showCursor=(!sourceWindow || GetForegroundWindow()==sourceWindow) && GetCursorInfo(&ci) && (ci.flags&CURSOR_SHOWING);
#ifdef PLASTUMREC_TEST_PATTERN
        if(synthetic) {
            showCursor=syntheticCursorOverride && (syntheticCursor.flags&CURSOR_SHOWING);
            if(syntheticCursorOverride) ci=syntheticCursor;
        }
#endif
        // Repeated output frames retain their normal timestamps, but need no
        // new full-frame GPU processing when the source and cursor are unchanged.
        if(converted && !freshFrame && showCursor==convertedCursorVisible &&
            (!showCursor || (ci.hCursor==convertedCursor.hCursor &&
                ci.ptScreenPos.x==convertedCursor.ptScreenPos.x && ci.ptScreenPos.y==convertedCursor.ptScreenPos.y &&
                desktop.left==convertedOrigin.x && desktop.top==convertedOrigin.y))) return true;
        if(showCursor) {
#ifdef PLASTUMREC_CAPTURE_PROFILE
            ++visibleCount;
#endif
            context->CopyResource(cursor.Get(),raw.Get());
            pointer.draw(device.Get(),context.Get(),rawView.Get(),cursorTarget.Get(),ci,desktop,sourceWidth,sourceHeight);
        }
#ifdef PLASTUMREC_CAPTURE_PROFILE
        profileCursor=clockTime();
#endif
        ID3D11VideoProcessorInputView* processed=showCursor?inputView.Get():rawInputView.Get();
        if(brightness!=100) {
            brightnessPass.draw(context.Get(),showCursor?cursorView.Get():rawView.Get(),brightnessTarget.Get(),sourceWidth,sourceHeight,brightness);
            processed=brightnessInputView.Get();
        }
        D3D11_VIDEO_PROCESSOR_STREAM stream{}; stream.Enable=TRUE; stream.InputFrameOrField=frameNumber; stream.pInputSurface=processed;
        check(videoContext->VideoProcessorBlt(processor.Get(),outputView.Get(),frameNumber++,1,&stream),"Scale desktop frame on GPU");
        converted=true; convertedCursorVisible=showCursor; convertedCursor=ci;
        convertedOrigin={desktop.left,desktop.top};
        // The encoder submits this context after its input copy (or Map).
        // Flushing here splits the same frame into redundant GPU submissions.
#ifdef PLASTUMREC_CAPTURE_PROFILE
        copyTicks+=profileAcquired-profileStart; cursorTicks+=profileCursor-profileAcquired; scaleTicks+=clockTime()-profileCursor;
        if(++profileCount==300) {
            fprintf(stderr,"Desktop stage ms/frame: acquire %.2f, cursor %.2f, scale %.2f; cursor visible %u/300\n",double(copyTicks)/300/10000,double(cursorTicks)/300/10000,double(scaleTicks)/300/10000,visibleCount);
            copyTicks=cursorTicks=scaleTicks=0; profileCount=visibleCount=0;
        }
#endif
        return true;
    }
    std::vector<uint8_t> readNV12() {
        if(!nv12Staging) {
            D3D11_TEXTURE2D_DESC td; output->GetDesc(&td); td.Usage=D3D11_USAGE_STAGING; td.BindFlags=0; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(device->CreateTexture2D(&td,nullptr,&nv12Staging),"Create Windows encoder transfer buffer");
        }
        context->CopyResource(nv12Staging.Get(),output.Get()); D3D11_MAPPED_SUBRESOURCE map;
        check(context->Map(nv12Staging.Get(),0,D3D11_MAP_READ,0,&map),"Read encoder input");
        std::vector<uint8_t> bytes(size_t(width)*height*3/2);
        for(UINT row=0;row<height*3/2;++row) memcpy(bytes.data()+size_t(row)*width,(uint8_t*)map.pData+size_t(row)*map.RowPitch,width);
        context->Unmap(nv12Staging.Get(),0); return bytes;
    }
};

class NvEncoder {
    HMODULE library=nullptr; NV_ENCODE_API_FUNCTION_LIST api{}; void* encoder=nullptr;
    struct Slot {
        ComPtr<ID3D11Texture2D> texture;
        NV_ENC_REGISTERED_PTR registered=nullptr;
        NV_ENC_OUTPUT_PTR bitstream=nullptr;
        NV_ENC_INPUT_PTR mapped=nullptr;
        HANDLE complete=nullptr; bool eventRegistered=false;
#ifdef PLASTUMREC_CAPTURE_PROFILE
        ComPtr<ID3D11Query> copyDone;
#endif
    };
    // Fixed pool absorbs GPU scheduling latency without growing with session length.
    std::array<Slot,8> slots;
    ComPtr<ID3D11DeviceContext> context;
    size_t head=0,pending=0,capacity=1;
    bool asynchronous=false,flushSent=false;
    HANDLE flushEvent=nullptr; bool flushRegistered=false;
    UINT width=0,height=0; int fps=30;
    void require(NVENCSTATUS status,const char* message) { if(status!=NV_ENC_SUCCESS) throw std::runtime_error(std::string(message)+" (NVENC "+std::to_string(status)+")"); }
public:
    NvEncoder()=default;
    ~NvEncoder() {
        if(encoder) {
            try { drain([](Packet){}); } catch(...) {}
            for(auto& slot:slots) {
                if(slot.mapped) api.nvEncUnmapInputResource(encoder,slot.mapped);
                if(slot.registered) api.nvEncUnregisterResource(encoder,slot.registered);
                if(slot.bitstream) api.nvEncDestroyBitstreamBuffer(encoder,slot.bitstream);
                if(slot.eventRegistered) { NV_ENC_EVENT_PARAMS e{}; e.version=NV_ENC_EVENT_PARAMS_VER; e.completionEvent=slot.complete; api.nvEncUnregisterAsyncEvent(encoder,&e); }
            }
            if(flushRegistered) { NV_ENC_EVENT_PARAMS e{}; e.version=NV_ENC_EVENT_PARAMS_VER; e.completionEvent=flushEvent; api.nvEncUnregisterAsyncEvent(encoder,&e); }
            api.nvEncDestroyEncoder(encoder);
        }
        for(auto& slot:slots) if(slot.complete) CloseHandle(slot.complete);
        if(flushEvent) CloseHandle(flushEvent);
        if(library) FreeLibrary(library);
    }
    void init(Desktop& desktop,const Settings& cfg) {
        library=LoadLibraryExW(L"nvEncodeAPI64.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!library) throw std::runtime_error("NVIDIA hardware H.265 encoder is unavailable. Install an NVIDIA driver or select Windows HEVC.");
        auto create=(NVENCSTATUS(NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*))GetProcAddress(library,"NvEncodeAPICreateInstance");
        if(!create) throw std::runtime_error("NVIDIA driver has no NVENC entry point.");
        api.version=NV_ENCODE_API_FUNCTION_LIST_VER; require(create(&api),"Initialize NVIDIA driver interface");
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS open{}; open.version=NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER; open.device=desktop.device.Get(); open.deviceType=NV_ENC_DEVICE_TYPE_DIRECTX; open.apiVersion=NVENCAPI_VERSION;
        require(api.nvEncOpenEncodeSessionEx(&open,&encoder),"Open NVIDIA HEVC session");
        NV_ENC_CAPS_PARAM caps{}; caps.version=NV_ENC_CAPS_PARAM_VER; caps.capsToQuery=NV_ENC_CAPS_ASYNC_ENCODE_SUPPORT;
        int supported=0;
        require(api.nvEncGetEncodeCaps(encoder,NV_ENC_CODEC_HEVC_GUID,&caps,&supported),"Query NVIDIA asynchronous encoding");
        asynchronous=supported!=0; capacity=asynchronous?slots.size():1;
        desktop.device->GetImmediateContext(&context);
        width=desktop.width; height=desktop.height; fps=cfg.fps;
        NV_ENC_PRESET_CONFIG preset{}; preset.version=NV_ENC_PRESET_CONFIG_VER; preset.presetCfg.version=NV_ENC_CONFIG_VER;
        require(api.nvEncGetEncodePresetConfigEx(encoder,NV_ENC_CODEC_HEVC_GUID,NV_ENC_PRESET_P4_GUID,NV_ENC_TUNING_INFO_LOW_LATENCY,&preset),"Read NVIDIA HEVC preset");
        NV_ENC_CONFIG config=preset.presetCfg; config.version=NV_ENC_CONFIG_VER; config.profileGUID=NV_ENC_HEVC_PROFILE_MAIN_GUID; config.gopLength=cfg.fps*2; config.frameIntervalP=1;
        config.rcParams.rateControlMode=NV_ENC_PARAMS_RC_VBR; config.rcParams.averageBitRate=0; config.rcParams.maxBitRate=0; config.rcParams.targetQuality=(uint8_t)cfg.quality; config.rcParams.enableLookahead=0;
#ifdef PLASTUMREC_CAPTURE_PROFILE
        fprintf(stderr,"NVENC config: AQ %u, temporal AQ %u, multipass %d, lookahead %u, reorder %d\n",config.rcParams.enableAQ,config.rcParams.enableTemporalAQ,int(config.rcParams.multiPass),config.rcParams.enableLookahead,config.frameIntervalP);
#endif
        config.encodeCodecConfig.hevcConfig.repeatSPSPPS=1; config.encodeCodecConfig.hevcConfig.idrPeriod=cfg.fps*2;
        config.encodeCodecConfig.hevcConfig.sliceMode=0; config.encodeCodecConfig.hevcConfig.sliceModeData=0;
        auto& vui=config.encodeCodecConfig.hevcConfig.hevcVUIParameters; vui.colourDescriptionPresentFlag=1; vui.videoSignalTypePresentFlag=1; vui.videoFormat=(NV_ENC_VUI_VIDEO_FORMAT)5; vui.colourPrimaries=(NV_ENC_VUI_COLOR_PRIMARIES)1; vui.transferCharacteristics=(NV_ENC_VUI_TRANSFER_CHARACTERISTIC)1; vui.colourMatrix=(NV_ENC_VUI_MATRIX_COEFFS)1; vui.videoFullRangeFlag=0;
        NV_ENC_INITIALIZE_PARAMS init{}; init.version=NV_ENC_INITIALIZE_PARAMS_VER; init.encodeGUID=NV_ENC_CODEC_HEVC_GUID; init.presetGUID=NV_ENC_PRESET_P4_GUID; init.tuningInfo=NV_ENC_TUNING_INFO_LOW_LATENCY;
        init.encodeWidth=width; init.encodeHeight=height; init.darWidth=width; init.darHeight=height; init.frameRateNum=cfg.fps; init.frameRateDen=1; init.enablePTD=1; init.encodeConfig=&config;
        init.enableEncodeAsync=asynchronous?1:0;
        require(api.nvEncInitializeEncoder(encoder,&init),"Start NVIDIA H.265 encoder");
        if(asynchronous) {
            flushEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
            if(!flushEvent) throw std::runtime_error("Create NVIDIA flush event failed");
            NV_ENC_EVENT_PARAMS event{}; event.version=NV_ENC_EVENT_PARAMS_VER; event.completionEvent=flushEvent;
            require(api.nvEncRegisterAsyncEvent(encoder,&event),"Register NVIDIA flush event"); flushRegistered=true;
        }
        for(size_t i=0;i<capacity;++i) {
            auto& slot=slots[i]; D3D11_TEXTURE2D_DESC td{}; desktop.output->GetDesc(&td);
            check(desktop.device->CreateTexture2D(&td,nullptr,&slot.texture),"Create queued encoder texture");
#ifdef PLASTUMREC_CAPTURE_PROFILE
            D3D11_QUERY_DESC query{}; query.Query=D3D11_QUERY_EVENT;
            check(desktop.device->CreateQuery(&query,&slot.copyDone),"Create GPU diagnostic query");
#endif
            NV_ENC_REGISTER_RESOURCE resource{}; resource.version=NV_ENC_REGISTER_RESOURCE_VER; resource.resourceType=NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX; resource.resourceToRegister=slot.texture.Get(); resource.width=width; resource.height=height; resource.bufferFormat=NV_ENC_BUFFER_FORMAT_NV12; resource.bufferUsage=NV_ENC_INPUT_IMAGE;
            require(api.nvEncRegisterResource(encoder,&resource),"Register GPU capture texture"); slot.registered=resource.registeredResource;
            NV_ENC_CREATE_BITSTREAM_BUFFER buffer{}; buffer.version=NV_ENC_CREATE_BITSTREAM_BUFFER_VER; require(api.nvEncCreateBitstreamBuffer(encoder,&buffer),"Create compressed video buffer"); slot.bitstream=buffer.bitstreamBuffer;
            if(asynchronous) {
                slot.complete=CreateEventW(nullptr,TRUE,FALSE,nullptr);
                if(!slot.complete) throw std::runtime_error("Create NVIDIA completion event failed");
                NV_ENC_EVENT_PARAMS event{}; event.version=NV_ENC_EVENT_PARAMS_VER; event.completionEvent=slot.complete;
                require(api.nvEncRegisterAsyncEvent(encoder,&event),"Register NVIDIA completion event"); slot.eventRegistered=true;
            }
        }
    }
    bool ready() const {
#ifdef PLASTUMREC_CAPTURE_PROFILE
        static int64_t lastCheck=0;
        if(pending==capacity && clockTime()-lastCheck>5*second) {
            BOOL complete=FALSE; auto status=context->GetData(slots[head].copyDone.Get(),&complete,sizeof(complete),D3D11_ASYNC_GETDATA_DONOTFLUSH);
            fprintf(stderr,"Full queue: oldest input GPU copy complete=%d (query result %ld)\n",int(complete),long(status)); lastCheck=clockTime();
        }
#endif
        return pending<capacity;
    }
    void encode(Desktop& desktop,int64_t time,bool key) {
        if(!ready()) throw std::runtime_error("NVIDIA encode queue is full");
        auto& slot=slots[(head+pending)%capacity];
        context->CopyResource(slot.texture.Get(),desktop.output.Get());
#ifdef PLASTUMREC_CAPTURE_PROFILE
        context->End(slot.copyDone.Get());
#endif
        context->Flush();
        NV_ENC_MAP_INPUT_RESOURCE mapped{}; mapped.version=NV_ENC_MAP_INPUT_RESOURCE_VER; mapped.registeredResource=slot.registered;
        require(api.nvEncMapInputResource(encoder,&mapped),"Map GPU frame");
        slot.mapped=mapped.mappedResource;
        if(slot.complete) ResetEvent(slot.complete);
        NV_ENC_PIC_PARAMS pic{}; pic.version=NV_ENC_PIC_PARAMS_VER; pic.inputBuffer=slot.mapped; pic.bufferFmt=NV_ENC_BUFFER_FORMAT_NV12; pic.inputWidth=width; pic.inputHeight=height; pic.outputBitstream=slot.bitstream; pic.completionEvent=slot.complete; pic.pictureStruct=NV_ENC_PIC_STRUCT_FRAME; pic.inputTimeStamp=time; pic.inputDuration=second/fps;
        if(key) pic.encodePicFlags=NV_ENC_PIC_FLAG_FORCEIDR|NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;
        auto hr=api.nvEncEncodePicture(encoder,&pic);
        if(hr!=NV_ENC_SUCCESS && hr!=NV_ENC_ERR_NEED_MORE_INPUT) {
            api.nvEncUnmapInputResource(encoder,slot.mapped); slot.mapped=nullptr; require(hr,"Encode desktop frame");
        }
        ++pending;
    }
    void poll(const Receiver& receive,bool wait=false) {
        while(pending) {
            auto& slot=slots[head];
            if(asynchronous) {
                DWORD status=WaitForSingleObject(slot.complete,wait?10000:0);
                if(status==WAIT_TIMEOUT && !wait) return;
                if(status!=WAIT_OBJECT_0) throw std::runtime_error("NVIDIA encoder did not finish a queued frame");
            }
            NV_ENC_LOCK_BITSTREAM lock{}; lock.version=NV_ENC_LOCK_BITSTREAM_VER; lock.outputBitstream=slot.bitstream; lock.doNotWait=asynchronous?1:0;
            auto hr=api.nvEncLockBitstream(encoder,&lock);
            if(hr==NV_ENC_ERR_LOCK_BUSY && !wait) return;
            require(hr,"Read encoded desktop frame");
            Packet packet;
            try { packet.data=std::make_shared<std::vector<uint8_t>>((uint8_t*)lock.bitstreamBufferPtr,(uint8_t*)lock.bitstreamBufferPtr+lock.bitstreamSizeInBytes); }
            catch(...) { api.nvEncUnlockBitstream(encoder,slot.bitstream); throw; }
            packet.time=(int64_t)lock.outputTimeStamp; packet.duration=second/fps; packet.key=isKey(*packet.data);
            api.nvEncUnlockBitstream(encoder,slot.bitstream); api.nvEncUnmapInputResource(encoder,slot.mapped); slot.mapped=nullptr;
            head=(head+1)%capacity; --pending; receive(std::move(packet));
        }
    }
    void drain(const Receiver& receive) {
        if(!pending) return;
        NV_ENC_PIC_PARAMS eos{}; eos.version=NV_ENC_PIC_PARAMS_VER; eos.encodePicFlags=NV_ENC_PIC_FLAG_EOS;
        eos.completionEvent=flushEvent;
        if(!flushSent) { require(api.nvEncEncodePicture(encoder,&eos),"Flush NVIDIA encoder"); flushSent=true; }
        poll(receive,true);
        if(flushEvent && WaitForSingleObject(flushEvent,10000)!=WAIT_OBJECT_0) throw std::runtime_error("NVIDIA encoder did not finish flushing");
    }
};

// Shared Media Foundation transform wrapper for AAC and optional Windows HEVC encoders.
class Transform {
    ComPtr<IMFTransform> transform; ComPtr<IMFMediaEventGenerator> events;
    DWORD inputId=0,outputId=0; int needInput=0,haveOutput=0; bool async=false,audio=false,drainComplete=false;
    Receiver receive; std::vector<uint8_t> headers;
    bool output() {
        MFT_OUTPUT_STREAM_INFO info{}; check(transform->GetOutputStreamInfo(outputId,&info),"Read encoder output requirements");
        ComPtr<IMFSample> sample;
        if(!(info.dwFlags&(MFT_OUTPUT_STREAM_PROVIDES_SAMPLES|MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
            check(MFCreateSample(&sample),"Allocate encoded sample"); ComPtr<IMFMediaBuffer> buffer;
            check(MFCreateMemoryBuffer(std::max<DWORD>(info.cbSize,4096),&buffer),"Allocate encoded sample buffer"); sample->AddBuffer(buffer.Get());
        }
        MFT_OUTPUT_DATA_BUFFER out{}; out.dwStreamID=outputId; out.pSample=sample.Get(); DWORD status=0;
        HRESULT hr=transform->ProcessOutput(0,1,&out,&status); if(out.pEvents) out.pEvents->Release();
        if(hr==MF_E_TRANSFORM_NEED_MORE_INPUT) return false;
        if(hr==MF_E_TRANSFORM_STREAM_CHANGE) {
            ComPtr<IMFMediaType> type; check(transform->GetOutputAvailableType(outputId,0,&type),"Update encoder output format"); check(transform->SetOutputType(outputId,type.Get(),0),"Set updated encoder output format"); return true;
        }
        check(hr,"Encode media sample"); if(!out.pSample) return false;
        if(!sample) sample.Attach(out.pSample);
        ComPtr<IMFMediaBuffer> buffer; check(sample->ConvertToContiguousBuffer(&buffer),"Read encoded media buffer");
        BYTE* bytes=nullptr; DWORD size=0; check(buffer->Lock(&bytes,nullptr,&size),"Lock encoded media buffer");
        Packet packet; packet.data=std::make_shared<std::vector<uint8_t>>(bytes,bytes+size); buffer->Unlock();
        sample->GetSampleTime(&packet.time); sample->GetSampleDuration(&packet.duration); packet.audio=audio;
        if(!audio) {
            UINT32 clean=0; sample->GetUINT32(MFSampleExtension_CleanPoint,&clean); packet.key=clean || isKey(*packet.data);
            if(packet.key) {
                ComPtr<IMFMediaType> type; if(SUCCEEDED(transform->GetOutputCurrentType(outputId,&type))) {
                    UINT32 sizeBytes=0; if(SUCCEEDED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER,&sizeBytes)) && sizeBytes) { headers.resize(sizeBytes); type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER,headers.data(),sizeBytes,nullptr); }
                }
                if(!headers.empty()) packet.data->insert(packet.data->begin(),headers.begin(),headers.end());
            }
        }
        if(!packet.data->empty()) receive(std::move(packet));
        return true;
    }
public:
    IMFTransform* get() { return transform.Get(); }
    void attach(ComPtr<IMFTransform> t,bool isAudio,Receiver callback) {
        transform=std::move(t); audio=isAudio; receive=std::move(callback);
        ComPtr<IMFAttributes> attrs; UINT32 a=0;
        if(SUCCEEDED(transform->GetAttributes(&attrs)) && SUCCEEDED(attrs->GetUINT32(MF_TRANSFORM_ASYNC,&a)) && a) {
            async=true; check(attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK,TRUE),"Unlock asynchronous encoder"); check(transform.As(&events),"Get encoder event queue");
        }
        HRESULT ids=transform->GetStreamIDs(1,&inputId,1,&outputId); if(FAILED(ids) && ids!=E_NOTIMPL) check(ids,"Get encoder stream IDs");
    }
    void begin() { check(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0),"Begin encoder streaming"); check(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0),"Start encoder stream"); }
    void poll() {
        if(!async) return;
        for(;;) { ComPtr<IMFMediaEvent> event; HRESULT hr=events->GetEvent(MF_EVENT_FLAG_NO_WAIT,&event); if(hr==MF_E_NO_EVENTS_AVAILABLE) break; check(hr,"Poll encoder event");
            MediaEventType type; event->GetType(&type); HRESULT status; event->GetStatus(&status); check(status,"Encoder event failed");
            if(type==METransformNeedInput) ++needInput; else if(type==METransformHaveOutput) ++haveOutput;
            else if(type==METransformDrainComplete) drainComplete=true;
        }
        while(haveOutput>0) { --haveOutput; output(); }
    }
    bool ready() { poll(); return !async || needInput>0; }
    void forceKey() {
        ComPtr<ICodecAPI> codec; if(SUCCEEDED(transform.As(&codec))) { VARIANT v; VariantInit(&v); v.vt=VT_UI4; v.ulVal=1; codec->SetValue(&CODECAPI_AVEncVideoForceKeyFrame,&v); }
    }
    void input(const uint8_t* data,size_t count,int64_t time,int64_t duration) {
        ComPtr<IMFSample> sample; ComPtr<IMFMediaBuffer> buffer;
        check(MFCreateSample(&sample),"Allocate media sample"); check(MFCreateMemoryBuffer((DWORD)count,&buffer),"Allocate media input");
        BYTE* dest=nullptr; check(buffer->Lock(&dest,nullptr,nullptr),"Lock media input"); memcpy(dest,data,count); buffer->Unlock(); buffer->SetCurrentLength((DWORD)count); sample->AddBuffer(buffer.Get()); sample->SetSampleTime(time); sample->SetSampleDuration(duration);
        input(sample.Get());
    }
    void input(IMFSample* sample) {
        check(transform->ProcessInput(inputId,sample,0),"Send media to encoder");
        if(async) { --needInput; poll(); } else {
            for(int i=0;i<32 && output();++i) {}
        }
    }
    void drain() {
        drainComplete=false;
        check(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM,0),"Finish encoder input");
        check(transform->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN,0),"Drain media encoder");
        if(async) {
            auto deadline=GetTickCount64()+10000;
            while(!drainComplete) {
                poll(); if(drainComplete) break;
                if(GetTickCount64()>=deadline) throw std::runtime_error("Windows encoder did not finish its pending frames within ten seconds");
                Sleep(1);
            }
        }
        else { for(int i=0;i<128 && output();++i) {} }
    }
};

class WindowsVideo {
    // The sample allocator returns a texture only after the encoder releases
    // its sample. The fixed pool never overwrites an in-flight image and never
    // grows with recording duration.
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFVideoSampleAllocatorEx> allocator;
    Transform transform;
    ComPtr<IMFSample> reserved;
    ComPtr<ID3D11DeviceContext> context;
    bool gpuInput=false;
#ifdef PLASTUMREC_TEST_PATTERN
    bool rejectGpuSetup=false;
#endif
    void reset() {
        reserved.Reset(); transform=Transform(); allocator.Reset(); manager.Reset(); context.Reset(); gpuInput=false;
    }
public:
    void init(Desktop& desktop,const Settings& cfg,Receiver callback,bool preferGpu=true) {
        MFT_REGISTER_TYPE_INFO in{MFMediaType_Video,MFVideoFormat_NV12},out{MFMediaType_Video,MFVideoFormat_HEVC};
        IMFActivate** list=nullptr; UINT32 count=0;
        UINT32 flags=MFT_ENUM_FLAG_SYNCMFT|MFT_ENUM_FLAG_ASYNCMFT|MFT_ENUM_FLAG_SORTANDFILTER;
        if(cfg.encoder!=4) flags|=MFT_ENUM_FLAG_HARDWARE;
        check(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER,flags,&in,&out,&list,&count),"Find Windows H.265 encoders");
        std::string last="No matching Windows H.265 encoder is installed. Select NVIDIA on an NVIDIA GPU or install a driver providing a Windows HEVC encoder.";
        bool success=false;
        for(UINT32 i=0;i<count && !success;++i) {
            WCHAR* name=nullptr; UINT32 length=0; list[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute,&name,&length);
            std::wstring label=name?name:L""; CoTaskMemFree(name);
            if(cfg.encoder==2 && label.find(L"Intel")==std::wstring::npos) continue;
            if(cfg.encoder==3 && label.find(L"AMD")==std::wstring::npos) continue;
            // An encoder that rejects the device manager, texture allocation,
            // or GPU media types is re-created with its original memory input.
            for(unsigned attempt=0;attempt<(preferGpu?2u:1u) && !success;++attempt) try {
                reset();
                ComPtr<IMFTransform> encoder; check(list[i]->ActivateObject(IID_PPV_ARGS(&encoder)),"Open Windows H.265 encoder"); transform=Transform(); transform.attach(encoder,false,callback);
                ComPtr<IMFAttributes> attributes; UINT32 aware=0;
                gpuInput=preferGpu && attempt==0 && SUCCEEDED(encoder->GetAttributes(&attributes)) &&
                    SUCCEEDED(attributes->GetUINT32(MF_SA_D3D11_AWARE,&aware)) && aware;
                if(gpuInput) {
                    desktop.device->GetImmediateContext(&context);
                    ComPtr<ID3D11Multithread> threading; check(context.As(&threading),"Protect Windows encoder GPU context");
                    threading->SetMultithreadProtected(TRUE);
                    UINT token=0; check(MFCreateDXGIDeviceManager(&token,&manager),"Create Windows encoder GPU manager");
                    check(manager->ResetDevice(desktop.device.Get(),token),"Share capture GPU with Windows encoder");
                    check(encoder->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,reinterpret_cast<ULONG_PTR>(manager.Get())),"Set Windows encoder GPU manager");
                }
                ComPtr<IMFMediaType> output; MFCreateMediaType(&output); output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video); output->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_HEVC);
                MFSetAttributeSize(output.Get(),MF_MT_FRAME_SIZE,desktop.width,desktop.height); MFSetAttributeRatio(output.Get(),MF_MT_FRAME_RATE,cfg.fps,1); MFSetAttributeRatio(output.Get(),MF_MT_PIXEL_ASPECT_RATIO,1,1); output->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive);
                double factor=cfg.quality==22?0.12:cfg.quality==30?0.045:0.075;
                output->SetUINT32(MF_MT_AVG_BITRATE,(UINT32)std::clamp<double>(desktop.width*double(desktop.height)*cfg.fps*factor,500000,80000000));
                check(encoder->SetOutputType(0,output.Get(),0),"Set Windows HEVC output");
                ComPtr<IMFMediaType> input; MFCreateMediaType(&input); output->CopyAllItems(input.Get()); input->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12); input->SetUINT32(MF_MT_DEFAULT_STRIDE,desktop.width); input->SetUINT32(MF_MT_SAMPLE_SIZE,desktop.width*desktop.height*3/2);
                check(encoder->SetInputType(0,input.Get(),0),"Set Windows encoder NV12 input");
                if(gpuInput) {
#ifdef PLASTUMREC_TEST_PATTERN
                    if(rejectGpuSetup) throw std::runtime_error("Simulated driver rejection of GPU input setup");
#endif
                    check(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(&allocator)),"Create Windows encoder sample pool");
                    check(allocator->SetDirectXManager(manager.Get()),"Set Windows encoder pool device");
                    ComPtr<IMFAttributes> poolAttributes; check(MFCreateAttributes(&poolAttributes,2),"Create Windows encoder pool attributes");
                    poolAttributes->SetUINT32(MF_SA_D3D11_USAGE,D3D11_USAGE_DEFAULT);
                    UINT32 bindFlags=D3D11_BIND_RENDER_TARGET;
                    ComPtr<IMFAttributes> inputAttributes;
                    if(SUCCEEDED(encoder->GetInputStreamAttributes(0,&inputAttributes)))
                        inputAttributes->GetUINT32(MF_SA_D3D11_BINDFLAGS,&bindFlags);
                    poolAttributes->SetUINT32(MF_SA_D3D11_BINDFLAGS,bindFlags);
                    check(allocator->InitializeSampleAllocatorEx(8,8,poolAttributes.Get(),input.Get()),"Allocate Windows encoder GPU input pool");
                }
                ComPtr<ICodecAPI> codec; if(SUCCEEDED(encoder.As(&codec))) {
                    VARIANT v; VariantInit(&v); v.vt=VT_UI4; v.ulVal=0; codec->SetValue(&CODECAPI_AVEncMPVDefaultBPictureCount,&v); v.ulVal=cfg.fps*2; codec->SetValue(&CODECAPI_AVEncMPVGOPSize,&v);
                    v.vt=VT_BOOL; v.boolVal=VARIANT_TRUE; codec->SetValue(&CODECAPI_AVLowLatencyMode,&v);
                }
                transform.begin(); success=true;
            } catch(const std::exception& e) { last=e.what(); reset(); list[i]->ShutdownObject(); }
        }
        for(UINT32 i=0;i<count;++i) list[i]->Release(); CoTaskMemFree(list);
        if(!success) throw std::runtime_error(last);
    }
    bool ready() {
        if(!transform.ready()) return false;
        if(!gpuInput || reserved) return true;
        HRESULT result=allocator->AllocateSample(&reserved);
        if(result==MF_E_SAMPLEALLOCATOR_EMPTY) return false;
        check(result,"Get Windows encoder GPU input sample"); return true;
    }
    void poll() { transform.poll(); }
    void encode(Desktop& desktop,int64_t time,int fps,bool key) {
        if(key) transform.forceKey();
        if(!gpuInput) { auto data=desktop.readNV12(); transform.input(data.data(),data.size(),time,second/fps); return; }
        if(!reserved) throw std::runtime_error("Windows encoder GPU input pool is full");
        ComPtr<IMFMediaBuffer> buffer; check(reserved->GetBufferByIndex(0,&buffer),"Get Windows encoder GPU buffer");
        ComPtr<IMFDXGIBuffer> surface; check(buffer.As(&surface),"Get Windows encoder DXGI buffer");
        ComPtr<ID3D11Texture2D> texture; check(surface->GetResource(IID_PPV_ARGS(&texture)),"Get Windows encoder input texture");
        UINT subresource=0; check(surface->GetSubresourceIndex(&subresource),"Get Windows encoder input surface index");
        context->CopySubresourceRegion(texture.Get(),subresource,0,0,0,desktop.output.Get(),0,nullptr);
        context->Flush();
        check(reserved->SetSampleTime(time),"Set Windows encoder input timestamp");
        check(reserved->SetSampleDuration(second/fps),"Set Windows encoder input duration");
        transform.input(reserved.Get()); reserved.Reset();
    }
    void drain() { transform.drain(); }
#ifdef PLASTUMREC_TEST_PATTERN
    bool testGpuInput() const { return gpuInput; }
    void testRejectGpuSetup() { rejectGpuSetup=true; }
#endif
};

// Timestamped WASAPI inputs share the video QPC clock. Silent loopback periods
// are filled by the mixer, so the microphone never waits for desktop sound.
class AudioSource {
    ComPtr<IAudioClient> client; ComPtr<IAudioCaptureClient> capture;
    std::deque<int16_t> samples; int64_t base=0,origin=0;
public:
    ~AudioSource() { if(client) client->Stop(); }
    void init(const Settings& cfg,bool loopback) {
        ComPtr<IMMDeviceEnumerator> e; check(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&e)),"Find audio devices");
        ComPtr<IMMDevice> device;
        if(loopback) check(e->GetDefaultAudioEndpoint(eRender,eConsole,&device),"No system playback device is available");
        else if(cfg.micId.empty()) check(e->GetDefaultAudioEndpoint(eCapture,eCommunications,&device),"No microphone is available");
        else check(e->GetDevice(cfg.micId.c_str(),&device),"Selected microphone is unavailable");
        check(device->Activate(__uuidof(IAudioClient),CLSCTX_INPROC_SERVER,nullptr,&client),"Open audio device");
        WAVEFORMATEX f{}; f.wFormatTag=WAVE_FORMAT_PCM; f.nChannels=2; f.nSamplesPerSec=48000; f.wBitsPerSample=16; f.nBlockAlign=4; f.nAvgBytesPerSec=192000;
        DWORD flags=AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY|AUDCLNT_STREAMFLAGS_NOPERSIST;
        if(loopback) flags|=AUDCLNT_STREAMFLAGS_LOOPBACK;
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,second/5,0,&f,nullptr),loopback?"Initialize system audio loopback":"Initialize microphone audio");
        check(client->GetService(IID_PPV_ARGS(&capture)),"Create audio capture service");
    }
    void begin(int64_t start) { origin=start; check(client->Start(),"Start audio capture"); }
    void stop() { if(client) client->Stop(); }
    void poll() {
        UINT32 count=0; check(capture->GetNextPacketSize(&count),"Read audio packet count");
        while(count) {
            BYTE* bytes=nullptr; DWORD flags=0; UINT64 position=0,qpc=0;
            check(capture->GetBuffer(&bytes,&count,&flags,&position,&qpc),"Read audio packet");
            int64_t end=base+(int64_t)samples.size()/2;
            int64_t target=(flags&AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)?end:((int64_t)qpc-origin)*48000/second;
            // Absorb sub-millisecond timestamp jitter without inserting gaps.
            if(std::abs(target-end)<48) target=end;
            int64_t skip=std::max<int64_t>(0,end-target);
            if(target>end && target-end<480000) samples.insert(samples.end(),size_t(target-end)*2,0);
            else if(target-end>=480000) { capture->ReleaseBuffer(count); throw std::runtime_error("Audio clock discontinuity; restart capture"); }
            for(int64_t i=skip;i<count;++i) {
                int16_t pair[2]{}; if(!(flags&AUDCLNT_BUFFERFLAGS_SILENT)) memcpy(pair,bytes+i*4,4);
                samples.push_back(pair[0]); samples.push_back(pair[1]);
            }
            check(capture->ReleaseBuffer(count),"Release audio packet");
            if(samples.size()>480000*2) throw std::runtime_error("Audio capture cannot keep up");
            check(capture->GetNextPacketSize(&count),"Read next audio packet");
        }
    }
    void mix(int16_t* output,int64_t first,size_t frames,bool attenuate) {
        while(base<first && samples.size()>=2) { samples.pop_front(); samples.pop_front(); ++base; }
        if(base<first) base=first;
        for(size_t i=0;i<frames;++i) {
            for(int channel=0;channel<2;++channel) {
                int value=0; if(!samples.empty()) { value=samples.front(); samples.pop_front(); }
                if(attenuate) value=value*7/10;
                size_t index=i*2+channel; output[index]=(int16_t)std::clamp<int>(output[index]+value,-32768,32767);
            }
            ++base;
        }
    }
};
class AudioMixer {
    std::unique_ptr<AudioSource> system,microphone; Transform aac;
    uint64_t inputFrames=0,outputFrames=0; int64_t start=0; Receiver receive;
    void emit(int64_t until) {
        while((int64_t)inputFrames+1024<=until && aac.ready()) {
            int16_t pcm[2048]{};
            if(system) system->mix(pcm,(int64_t)inputFrames,1024,microphone!=nullptr);
            if(microphone) microphone->mix(pcm,(int64_t)inputFrames,1024,system!=nullptr);
            aac.input((uint8_t*)pcm,sizeof(pcm),(int64_t)(inputFrames*second/48000),1024*second/48000); inputFrames+=1024;
        }
    }
public:
    void init(const Settings& cfg,Receiver callback) {
        receive=std::move(callback);
        if(cfg.systemAudio) { system=std::make_unique<AudioSource>(); system->init(cfg,true); }
        if(cfg.microphone) { microphone=std::make_unique<AudioSource>(); microphone->init(cfg,false); }
        WAVEFORMATEX format{}; format.wFormatTag=WAVE_FORMAT_PCM; format.nChannels=2; format.nSamplesPerSec=48000; format.wBitsPerSample=16; format.nBlockAlign=4; format.nAvgBytesPerSec=192000;
        ComPtr<IMFTransform> encoder; check(CoCreateInstance(CLSID_AACMFTEncoder,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&encoder)),"Create Windows AAC encoder");
        aac.attach(encoder,true,[this](Packet p){p.time=(int64_t)(outputFrames*second/48000); p.duration=1024*second/48000; outputFrames+=1024; receive(std::move(p));});
        ComPtr<IMFMediaType> output; MFCreateMediaType(&output); output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio); output->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_AAC); output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,2); output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,48000); output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16); output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,16000); output->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE,0);
        check(encoder->SetOutputType(0,output.Get(),0),"Set AAC output format");
        ComPtr<IMFMediaType> input; MFCreateMediaType(&input); check(MFInitMediaTypeFromWaveFormatEx(input.Get(),&format,sizeof(format)),"Set PCM microphone format"); check(encoder->SetInputType(0,input.Get(),0),"Set AAC input format"); aac.begin();
    }
    void begin(int64_t origin) { start=origin; if(system) system->begin(origin); if(microphone) microphone->begin(origin); }
    void tick() {
        if(system) system->poll(); if(microphone) microphone->poll();
        // 100 ms of alignment headroom handles independent endpoint packet delivery.
        emit(std::max<int64_t>(0,(clockTime()-start-second/10)*48000/second));
    }
    void finish() {
        int64_t end=(clockTime()-start)*48000/second;
        if(system) { system->stop(); system->poll(); } if(microphone) { microphone->stop(); microphone->poll(); }
        emit((end+1023)/1024*1024); aac.drain();
    }
};

class Pipeline {
    Settings cfg; Receiver receiver; std::unique_ptr<Desktop> desktop; std::unique_ptr<NvEncoder> nv; std::unique_ptr<WindowsVideo> windows; std::unique_ptr<AudioMixer> mic;
    int64_t origin=0,lastSlot=-1,lastKey=-second*10; bool force=true; bool timing=false;
    HANDLE multimediaTask=nullptr;
    int64_t metricStart=0; uint64_t metricFrames=0,metricFresh=0;
    double measuredFps=0,measuredFresh=0;
#ifdef PLASTUMREC_CAPTURE_PROFILE
    int64_t audioTicks=0,desktopTicks=0,encoderTicks=0;
    uint64_t wakeCount=0,slotSkips=0,queueSkips=0;
    int64_t previousTick=0,maxTickGap=0;
#endif
public:
    std::wstring encoderName;
    Pipeline(const Settings& s,Receiver callback):cfg(s),receiver(std::move(callback)) {
        desktop=std::make_unique<Desktop>(cfg);
        if(cfg.encoder==0 || cfg.encoder==1) {
            try { nv=std::make_unique<NvEncoder>(); nv->init(*desktop,cfg); encoderName=L"NVIDIA NVENC"; }
            catch(...) { nv.reset(); if(cfg.encoder==1) throw; }
        }
        if(!nv) { windows=std::make_unique<WindowsVideo>(); windows->init(*desktop,cfg,receiver); encoderName=L"Windows HEVC"; }
        if(cfg.microphone || cfg.systemAudio) { mic=std::make_unique<AudioMixer>(); mic->init(cfg,receiver); }
        origin=clockTime(); if(mic) mic->begin(origin); timeBeginPeriod(1); timing=true;
        DWORD taskIndex=0;
        multimediaTask=AvSetMmThreadCharacteristicsW(L"Capture",&taskIndex);
    }
    ~Pipeline() { if(multimediaTask) AvRevertMmThreadCharacteristics(multimediaTask); if(timing) timeEndPeriod(1); }
    std::wstring sourceName() const { return desktop->sourceName(); }
#ifdef PLASTUMREC_TEST_PATTERN
    uint64_t testFreshFrames() const { return desktop->testFreshFrames(); }
    bool testWindowCopy() const { return desktop->testWindowCopy(); }
    bool testBorderlessCapture() const { return desktop->testBorderlessCapture(); }
#endif
    UINT width() const { return desktop->width; } UINT height() const { return desktop->height; }
    void setBrightness(int percent) { desktop->setBrightness(percent); cfg.brightness=std::clamp(percent,25,200); }
    void keyframe() { force=true; }
    int64_t waitTime() const {
        // Absolute frame slots prevent cumulative sleep/encode drift. Service
        // audio and asynchronous encoders at least every 10 ms; retry a stalled
        // encoder after 1 ms instead of spinning on an overdue deadline.
        int64_t deadline=origin+((lastSlot+1)*second+cfg.fps-1)/cfg.fps;
        return std::clamp<int64_t>(deadline-clockTime(),second/1000,second/100);
    }
    std::wstring frameRate() const {
        wchar_t value[96];
        if(measuredFps==0) swprintf_s(value,L"target %d FPS",cfg.fps);
        else swprintf_s(value,L"%.1f/%d FPS; %.1f fresh",measuredFps,cfg.fps,measuredFresh);
        return value;
    }
    void tick() {
        desktop->heartbeat();
#ifdef PLASTUMREC_CAPTURE_PROFILE
        int64_t entered=clockTime();
        ++wakeCount; if(previousTick) maxTickGap=std::max(maxTickGap,entered-previousTick); previousTick=entered;
#endif
        if(nv) nv->poll(receiver);
        if(mic) mic->tick(); if(windows) windows->poll();
#ifdef PLASTUMREC_CAPTURE_PROFILE
        audioTicks+=clockTime()-entered;
#endif
        int64_t now=clockTime()-origin,slot=now*cfg.fps/second;
        if(slot<=lastSlot) {
#ifdef PLASTUMREC_CAPTURE_PROFILE
            ++slotSkips;
#endif
            return;
        }
        if((nv && !nv->ready()) || (windows && !windows->ready())) {
#ifdef PLASTUMREC_CAPTURE_PROFILE
            ++queueSkips;
#endif
            return;
        }
        if(!desktop->frame()) return;
#ifdef PLASTUMREC_CAPTURE_PROFILE
        int64_t frameDone=clockTime(); desktopTicks+=frameDone-origin-now;
#endif
        int64_t pts=slot*second/cfg.fps; bool key=force || pts-lastKey>=2*second;
        if(nv) nv->encode(*desktop,pts,key); else windows->encode(*desktop,pts,cfg.fps,key);
#ifdef PLASTUMREC_CAPTURE_PROFILE
        encoderTicks+=clockTime()-frameDone;
#endif
        ++metricFrames;
        if(desktop->fresh()) ++metricFresh;
        if(now-metricStart>=5*second) {
            measuredFps=double(metricFrames)*second/(now-metricStart);
            measuredFresh=double(metricFresh)*second/(now-metricStart);
#ifdef PLASTUMREC_CAPTURE_PROFILE
            fprintf(stderr,"Capture stage ms/frame: audio %.2f, desktop %.2f, encoder %.2f\n",double(audioTicks)/metricFrames/10000,double(desktopTicks)/metricFrames/10000,double(encoderTicks)/metricFrames/10000);
            fprintf(stderr,"Pacing: wakes %llu, early %llu, queue-full %llu, max tick gap %.2f ms\n",wakeCount,slotSkips,queueSkips,double(maxTickGap)/10000);
            wakeCount=slotSkips=queueSkips=0; maxTickGap=0;
            audioTicks=desktopTicks=encoderTicks=0;
#endif
            metricFrames=metricFresh=0; metricStart=now;
        }
        if(key) { force=false; lastKey=pts; } lastSlot=slot;
    }
    void finish() { if(nv) nv->drain(receiver); if(mic) mic->finish(); if(windows) windows->drain(); }
};
} // namespace native
