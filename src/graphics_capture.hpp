#pragma once
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#pragma comment(lib,"runtimeobject.lib")

// ABI from windows.graphics.capture.interop.h, absent in the 17763 build SDK.
struct __declspec(uuid("3628e81b-3cac-4c60-b7f4-23ce0e0c3356")) RecCaptureItemInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND,REFIID,void**)=0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR,REFIID,void**)=0;
};

class GraphicsCapture {
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};
    bool initialized=false;
public:
    GraphicsCapture()=default;
    GraphicsCapture(const GraphicsCapture&)=delete;
    GraphicsCapture& operator=(const GraphicsCapture&)=delete;
    ~GraphicsCapture() { close(); }
    void close() noexcept {
        // Shutdown must also be safe after partial initialization/device removal.
        try { if(session) session.Close(); } catch(...) {}
        try { if(pool) pool.Close(); } catch(...) {}
        session=nullptr; pool=nullptr;
        if(initialized) { RoUninitialize(); initialized=false; }
    }
    bool active() const { return bool(session); }
    bool start(IDXGIDevice* device,HMONITOR monitor) {
        try {
            winrt::check_hresult(RoInitialize(RO_INIT_MULTITHREADED)); initialized=true;
            using namespace winrt::Windows::Graphics::Capture;
            if(!GraphicsCaptureSession::IsSupported()) { close(); return false; }
            auto factory=winrt::get_activation_factory<GraphicsCaptureItem,RecCaptureItemInterop>();
            GraphicsCaptureItem item{nullptr};
            winrt::check_hresult(factory->CreateForMonitor(monitor,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)));
            winrt::com_ptr<IInspectable> inspectable;
            winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device,inspectable.put()));
            auto direct=inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
            pool=Direct3D11CaptureFramePool::CreateFreeThreaded(direct,winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,3,item.Size());
            session=pool.CreateCaptureSession(item); session.StartCapture(); return true;
        } catch(const winrt::hresult_error&) { close(); return false; }
    }
    bool copyLatest(ID3D11DeviceContext* context,ID3D11Texture2D* target) {
        try {
            auto frame=pool.TryGetNextFrame();
            if(!frame) return false;
            // Bounded latest-frame policy, never build up a session-length queue.
            for(int i=1;i<3;++i) {
                auto next=pool.TryGetNextFrame(); if(!next) break;
                frame.Close(); frame=std::move(next);
            }
            try {
                auto access=frame.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
                winrt::com_ptr<ID3D11Texture2D> texture;
                winrt::check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
                D3D11_TEXTURE2D_DESC source{},dest{}; texture->GetDesc(&source); target->GetDesc(&dest);
                auto size=frame.ContentSize();
                if(size.Width!=int(dest.Width) || size.Height!=int(dest.Height) || source.Width<dest.Width || source.Height<dest.Height)
                    throw std::runtime_error("Display dimensions changed; stop and restart recording.");
                D3D11_BOX box{0,0,0,dest.Width,dest.Height,1};
                context->CopySubresourceRegion(target,0,0,0,0,texture.get(),0,&box);
                // Submit the copy before returning the source buffer to Windows.
                context->Flush();
            } catch(...) { frame.Close(); throw; }
            frame.Close(); return true;
        } catch(const winrt::hresult_error& e) {
            char code[32]; sprintf_s(code," (0x%08lX)",(unsigned long)e.code().value);
            throw std::runtime_error(std::string("Windows capture interrupted; stop and restart recording")+code);
        }
    }
};
