#pragma once
#include "game_capture.hpp"
#include <roapi.h>
#include <dwmapi.h>
#include <d3d11_4.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#pragma comment(lib,"runtimeobject.lib")
#pragma comment(lib,"dwmapi.lib")

namespace borderlesscapture {
using Microsoft::WRL::ComPtr;
class Unavailable : public std::runtime_error {
public: Unavailable():std::runtime_error("This Windows version does not support verified border-free window capture.") {}
};
class PermissionDenied : public std::runtime_error {
public: PermissionDenied():std::runtime_error("Windows did not grant border-free capture access. No window capture session was started.") {}
};
namespace detail {
#ifdef PLASTUMREC_TEST_PATTERN
struct TestCounters { unsigned permissionRequests=0,sessionCreations=0,sessionStarts=0; };
inline TestCounters testCounters;
#endif
// Published Microsoft WinRT ABI, missing from the project's SDK 17763.
// https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/winrt/windows.graphics.capture.h
struct __declspec(uuid("3628e81b-3cac-4c60-b7f4-23ce0e0c3356")) ItemInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND,REFIID,void**)=0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR,REFIID,void**)=0;
};
struct __declspec(uuid("827caf42-5fe6-5b5b-84ce-c44834134d3d")) AccessOperation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(INT32*)=0;
};
struct __declspec(uuid("743ed370-06ec-5040-a58a-901f0f757095")) AccessStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(INT32,AccessOperation**)=0;
};
struct __declspec(uuid("f2cdd966-22ae-5ea1-9596-3a289344c3be")) BorderSession : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(boolean*)=0;
    virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(boolean)=0;
};
struct __declspec(uuid("2c39ae40-7d2e-5044-804e-8b6799d4cf9e")) CursorSession : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(boolean*)=0;
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(boolean)=0;
};
template<class Interface> Interface activation(const wchar_t* className) {
    // SDK 17763's projected static methods retain cached factories after the
    // final apartment closes. Use scoped references across recording restarts.
    winrt::hstring name(className); Interface result{nullptr};
    winrt::check_hresult(RoGetActivationFactory(static_cast<HSTRING>(winrt::get_abi(name)),
        winrt::guid_of<Interface>(),winrt::put_abi(result)));
    return result;
}
inline bool supportedInApartment() {
    auto api=activation<winrt::Windows::Foundation::Metadata::IApiInformationStatics>(L"Windows.Foundation.Metadata.ApiInformation");
    return api.IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession",L"IsBorderRequired") &&
        api.IsTypePresent(L"Windows.Graphics.Capture.GraphicsCaptureAccess") &&
        api.IsMethodPresent(L"Windows.Graphics.Capture.GraphicsCaptureAccess",L"RequestAccessAsync");
}
inline std::runtime_error error(const char* operation,const winrt::hresult_error& e) {
    char code[32]; sprintf_s(code," (0x%08lX)",(unsigned long)e.code().value);
    return std::runtime_error(std::string(operation)+code);
}
}

class Capture {
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame pending{nullptr};
    winrt::com_ptr<detail::BorderSession> borderSession;
    ComPtr<ID3D11Device> gpu;
    HANDLE process=nullptr;
    HWND target=nullptr;
    DWORD pid=0;
    UINT clientWidth=0,clientHeight=0,frameWidth=0,frameHeight=0;
    int64_t lastTimestamp=0;
    bool initialized=false;
    void close() noexcept {
        try { if(pending) pending.Close(); } catch(...) {} pending=nullptr;
        try { if(session) session.Close(); } catch(...) {}
        try { if(pool) pool.Close(); } catch(...) {}
        borderSession=nullptr; session=nullptr; pool=nullptr; item=nullptr; gpu.Reset();
        if(process) { CloseHandle(process); process=nullptr; }
        if(initialized) { RoUninitialize(); initialized=false; }
    }
    void checkIdentity() const {
        DWORD owner=0; GetWindowThreadProcessId(target,&owner);
        if(!target || !IsWindow(target) || owner!=pid || !process || WaitForSingleObject(process,0)!=WAIT_TIMEOUT)
            throw gamecapture::SourceEnded("The selected game closed. Recording has stopped.");
    }
    void requestAccess() {
        winrt::hstring name(L"Windows.Graphics.Capture.GraphicsCaptureAccess");
        winrt::com_ptr<detail::AccessStatics> access;
        winrt::check_hresult(RoGetActivationFactory(static_cast<HSTRING>(winrt::get_abi(name)),__uuidof(detail::AccessStatics),access.put_void()));
        winrt::com_ptr<detail::AccessOperation> operation;
#ifdef PLASTUMREC_TEST_PATTERN
        ++detail::testCounters.permissionRequests;
#endif
        winrt::check_hresult(access->RequestAccessAsync(0,operation.put())); // Borderless.
        auto async=operation.as<winrt::Windows::Foundation::IAsyncInfo>();
        using winrt::Windows::Foundation::AsyncStatus;
        try {
            // This constructor runs on the recorder's MTA worker. There are no
            // completion callbacks or objects escaping their capture lifetime.
            const auto deadline=GetTickCount64()+15000;
            while(async.Status()==AsyncStatus::Started) {
                checkIdentity();
                if(GetTickCount64()>=deadline) throw std::runtime_error("Windows did not finish the border-free capture permission request. Try recording again.");
                Sleep(10);
            }
            if(async.Status()==AsyncStatus::Error) winrt::check_hresult(async.ErrorCode());
            if(async.Status()!=AsyncStatus::Completed) throw std::runtime_error("The border-free capture permission request was canceled.");
            INT32 status=0; winrt::check_hresult(operation->GetResults(&status));
            if(status!=4) throw PermissionDenied(); // AppCapabilityAccessStatus::Allowed.
            async.Close();
        } catch(...) {
            try { async.Cancel(); } catch(...) {}
            try { async.Close(); } catch(...) {}
            throw;
        }
    }
    void createDevice() {
        ComPtr<IDXGIFactory1> factory; winrt::check_hresult(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        ComPtr<IDXGIAdapter1> adapter;
        HMONITOR monitor=MonitorFromWindow(target,MONITOR_DEFAULTTONEAREST);
        for(UINT ai=0;!adapter;++ai) {
            ComPtr<IDXGIAdapter1> candidate; HRESULT hr=factory->EnumAdapters1(ai,&candidate);
            if(hr==DXGI_ERROR_NOT_FOUND) break; winrt::check_hresult(hr);
            for(UINT oi=0;;++oi) {
                ComPtr<IDXGIOutput> output; hr=candidate->EnumOutputs(oi,&output);
                if(hr==DXGI_ERROR_NOT_FOUND) break; winrt::check_hresult(hr);
                DXGI_OUTPUT_DESC description{}; winrt::check_hresult(output->GetDesc(&description));
                if(description.AttachedToDesktop && description.Monitor==monitor) { adapter=candidate; break; }
            }
        }
        winrt::check_hresult(D3D11CreateDevice(adapter.Get(),adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,nullptr));
        ComPtr<ID3D11DeviceContext> immediate; gpu->GetImmediateContext(&immediate);
        ComPtr<ID3D11Multithread> multithread; winrt::check_hresult(immediate.As(&multithread));
        multithread->SetMultithreadProtected(TRUE);
        if(!multithread->GetMultithreadProtected()) throw std::runtime_error("Windows could not protect the capture device's shared GPU context.");
    }
    D3D11_BOX clientBox(UINT contentWidth,UINT contentHeight) const {
        if(contentWidth==clientWidth && contentHeight==clientHeight) return {0,0,0,clientWidth,clientHeight,1};
        RECT bounds{};
        auto matches=[&] { return bounds.right>bounds.left && bounds.bottom>bounds.top &&
            UINT(bounds.right-bounds.left)==contentWidth && UINT(bounds.bottom-bounds.top)==contentHeight; };
        if(FAILED(DwmGetWindowAttribute(target,DWMWA_EXTENDED_FRAME_BOUNDS,&bounds,sizeof(bounds))) || !matches()) {
            if(!GetWindowRect(target,&bounds) || !matches())
                throw gamecapture::SourceEnded("The game's captured window bounds changed. The recorded video has been kept; restart recording.");
        }
        POINT origin{};
        if(!ClientToScreen(target,&origin)) throw gamecapture::SourceEnded("The selected game window is no longer available.");
        int64_t x=int64_t(origin.x)-bounds.left,y=int64_t(origin.y)-bounds.top;
        if(x<0 || y<0 || x+clientWidth>contentWidth || y+clientHeight>contentHeight)
            throw gamecapture::SourceEnded("The game's client area could not be matched to its captured window. Restart recording.");
        return {UINT(x),UINT(y),0,UINT(x)+clientWidth,UINT(y)+clientHeight,1};
    }
    void initialize(DWORD expectedPid,uint64_t expectedStarted) {
        winrt::check_hresult(RoInitialize(RO_INIT_MULTITHREADED)); initialized=true;
        // This gate precedes permission requests, devices, capture items and
        // sessions. Unsupported Windows never starts a yellow-border session.
        if(!detail::supportedInApartment()) throw Unavailable();
        auto support=detail::activation<winrt::Windows::Graphics::Capture::IGraphicsCaptureSessionStatics>(L"Windows.Graphics.Capture.GraphicsCaptureSession");
        if(!support.IsSupported()) throw std::runtime_error("Windows cannot start border-free capture on this system. Check the system's capture policy and graphics support.");
        GetWindowThreadProcessId(target,&pid);
        if(!target || !expectedPid || !expectedStarted || pid!=expectedPid || !IsWindow(target))
            throw std::runtime_error("The selected application changed before border-free capture began.");
        process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);
        FILETIME created{},exited{},kernel{},user{};
        if(!process || !GetProcessTimes(process,&created,&exited,&kernel,&user) ||
           ((uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime)!=expectedStarted)
            throw std::runtime_error("The selected application closed or restarted before border-free capture began.");
        checkIdentity();
        RECT client{};
        if(!GetClientRect(target,&client) || client.right<=client.left || client.bottom<=client.top)
            throw std::runtime_error("The selected application has no capture area.");
        clientWidth=UINT(client.right-client.left); clientHeight=UINT(client.bottom-client.top);
        if(uint64_t(clientWidth)*clientHeight*4>256ull*1024*1024/3)
            throw std::runtime_error("The selected window is too large for the capture buffer.");
        requestAccess(); // No session exists unless Windows explicitly grants access.
        heartbeat(); createDevice();
        using namespace winrt::Windows::Graphics::Capture;
        winrt::hstring itemName(L"Windows.Graphics.Capture.GraphicsCaptureItem");
        winrt::com_ptr<detail::ItemInterop> factory;
        winrt::check_hresult(RoGetActivationFactory(static_cast<HSTRING>(winrt::get_abi(itemName)),__uuidof(detail::ItemInterop),factory.put_void()));
        winrt::check_hresult(factory->CreateForWindow(target,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)));
        auto size=item.Size();
        if(size.Width<=0 || size.Height<=0 || uint64_t(size.Width)*size.Height*4>256ull*1024*1024/3)
            throw std::runtime_error("The selected window has no supported capture surface.");
        ComPtr<IDXGIDevice> dxgi; winrt::check_hresult(gpu.As(&dxgi));
        winrt::com_ptr<IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(),inspectable.put()));
        auto direct=inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
        auto poolFactory=detail::activation<IDirect3D11CaptureFramePoolStatics2>(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool");
        pool=poolFactory.CreateFreeThreaded(direct,
            winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,3,size);
#ifdef PLASTUMREC_TEST_PATTERN
        ++detail::testCounters.sessionCreations;
#endif
        session=pool.CreateCaptureSession(item);
        borderSession=session.as<detail::BorderSession>();
        winrt::check_hresult(borderSession->put_IsBorderRequired(false));
        boolean required=true; winrt::check_hresult(borderSession->get_IsBorderRequired(&required));
        if(required) throw std::runtime_error("Windows did not confirm border-free capture. Capture was not started.");
        // NativeDesktop composites its own cursor once, on the selected game.
        auto cursor=session.as<detail::CursorSession>(); winrt::check_hresult(cursor->put_IsCursorCaptureEnabled(false));
        heartbeat();
#ifdef PLASTUMREC_TEST_PATTERN
        ++detail::testCounters.sessionStarts;
#endif
        session.StartCapture();
        const auto deadline=GetTickCount64()+2000;
        while(!pending && GetTickCount64()<deadline) { heartbeat(); pending=pool.TryGetNextFrame(); if(!pending) Sleep(5); }
        if(!pending) throw std::runtime_error("The selected application did not provide a border-free window image within two seconds.");
        auto content=pending.ContentSize();
        if(content.Width<=0 || content.Height<=0) throw std::runtime_error("The selected application provided an empty capture image.");
        frameWidth=UINT(content.Width); frameHeight=UINT(content.Height);
        auto box=clientBox(frameWidth,frameHeight);
        auto textureDescription=[&] {
            auto access=pending.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            winrt::com_ptr<ID3D11Texture2D> texture;
            winrt::check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
            D3D11_TEXTURE2D_DESC description{}; texture->GetDesc(&description); return description;
        };
        auto description=textureDescription();
        if(description.Width<frameWidth || description.Height<frameHeight) {
            // A window can grow between item creation and the first frame.
            // Recreate once, before exposing a partially populated image.
            if(uint64_t(frameWidth)*frameHeight*4>256ull*1024*1024/3)
                throw std::runtime_error("The selected window is too large for the capture buffer.");
            pending.Close(); pending=nullptr;
            pool.Recreate(direct,winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,3,content);
            while(!pending && GetTickCount64()<deadline) { heartbeat(); pending=pool.TryGetNextFrame(); if(!pending) Sleep(5); }
            if(!pending) throw std::runtime_error("The selected application did not provide its resized capture image within two seconds.");
            auto nextContent=pending.ContentSize();
            if(nextContent.Width!=content.Width || nextContent.Height!=content.Height)
                throw gamecapture::SourceEnded("The game changed its capture size during startup. Restart recording.");
            description=textureDescription();
        }
        if(description.Format!=DXGI_FORMAT_B8G8R8A8_UNORM || description.Width<box.right || description.Height<box.bottom)
            throw std::runtime_error("The selected application's capture texture does not contain its client area.");
    }
public:
    // Read-only preflight: no permission request, capture item or session.
    static bool available() {
        bool apartment=false;
        try {
            winrt::check_hresult(RoInitialize(RO_INIT_MULTITHREADED)); apartment=true;
            bool result=detail::supportedInApartment(); RoUninitialize(); return result;
        } catch(const winrt::hresult_error& e) { if(apartment) RoUninitialize(); throw detail::error("Cannot check border-free Windows capture support",e); }
        catch(...) { if(apartment) RoUninitialize(); throw; }
    }
    Capture(HWND window,DWORD expectedPid,uint64_t expectedStarted):target(window) {
        try { initialize(expectedPid,expectedStarted); }
        catch(const winrt::hresult_error& e) { close(); throw detail::error("Border-free Windows capture failed",e); }
        catch(...) { close(); throw; }
    }
    ~Capture() { close(); }
    Capture(const Capture&)=delete;
    Capture& operator=(const Capture&)=delete;
    ID3D11Device* device() const { return gpu.Get(); }
    UINT width() const { return clientWidth; }
    UINT height() const { return clientHeight; }
    HWND window() const { return target; }
    void heartbeat() const {
        checkIdentity();
        if(IsIconic(target)) return;
        RECT client{};
        if(!GetClientRect(target,&client) || UINT(client.right-client.left)!=clientWidth || UINT(client.bottom-client.top)!=clientHeight)
            throw gamecapture::SourceEnded("The game changed its window size. The recorded video has been kept; press Record to start again.");
    }
    bool copy(ID3D11DeviceContext* context,ID3D11Texture2D* destination) {
        heartbeat(); if(IsIconic(target) || !IsWindowVisible(target)) return false;
        if(!context || !destination) throw std::runtime_error("The border-free capture destination is unavailable.");
        ComPtr<ID3D11Device> contextDevice,destinationDevice; context->GetDevice(&contextDevice); destination->GetDevice(&destinationDevice);
        D3D11_TEXTURE2D_DESC dest{}; destination->GetDesc(&dest);
        if(contextDevice.Get()!=gpu.Get() || destinationDevice.Get()!=gpu.Get() || dest.Width!=clientWidth || dest.Height!=clientHeight || dest.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)
            throw std::runtime_error("The border-free capture destination does not match its device or client area.");
        try {
            boolean required=true; winrt::check_hresult(borderSession->get_IsBorderRequired(&required));
            if(required) throw gamecapture::SourceEnded("Windows no longer confirms border-free capture. Recording has stopped.");
            auto frame=pending?std::move(pending):pool.TryGetNextFrame(); pending=nullptr;
            if(!frame) return false;
            for(unsigned i=1;i<3;++i) { auto next=pool.TryGetNextFrame(); if(!next) break; frame.Close(); frame=std::move(next); }
            bool fresh=false;
            try {
                auto content=frame.ContentSize();
                if(content.Width!=int(frameWidth) || content.Height!=int(frameHeight))
                    throw gamecapture::SourceEnded("The game's captured window changed size. The recorded video has been kept; restart recording.");
                int64_t timestamp=frame.SystemRelativeTime().count();
                if(timestamp!=lastTimestamp) {
                    auto access=frame.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
                    winrt::com_ptr<ID3D11Texture2D> texture;
                    winrt::check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
                    D3D11_TEXTURE2D_DESC source{}; texture->GetDesc(&source);
                    auto box=clientBox(frameWidth,frameHeight);
                    if(source.Format!=dest.Format || source.Width<box.right || source.Height<box.bottom)
                        throw gamecapture::SourceEnded("The game's captured texture changed format. The recorded video has been kept; restart recording.");
                    context->CopySubresourceRegion(destination,0,0,0,0,texture.get(),0,&box); context->Flush();
                    lastTimestamp=timestamp; fresh=true;
                }
            } catch(...) { frame.Close(); throw; }
            frame.Close(); return fresh;
        } catch(const winrt::hresult_error&) { throw gamecapture::SourceEnded("Border-free window capture ended. The recorded video has been kept; restart recording."); }
    }
};
}
