#include <windows.h>
#include <d3d11_1.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
UINT requestedWidth=640,requestedHeight=360;
bool resized=false,closeRequested=false;
bool tenBit=false;
void check(HRESULT hr,const char* operation) {
    if(FAILED(hr)) { char value[160]; sprintf_s(value,"%s (0x%08lX)",operation,(unsigned long)hr); throw std::runtime_error(value); }
}
int64_t now() { LARGE_INTEGER n; QueryPerformanceCounter(&n); return n.QuadPart; }
LRESULT CALLBACK windowProc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_SIZE && wp!=SIZE_MINIMIZED) {
        requestedWidth=LOWORD(lp); requestedHeight=HIWORD(lp); resized=true; return 0;
    }
    if(message==WM_ERASEBKGND) return 1;
    if(message==WM_CLOSE) { closeRequested=true; return 0; }
    if(message==WM_DESTROY) { closeRequested=true; PostQuitMessage(0); return 0; }
    return DefWindowProcW(window,message,wp,lp);
}
// The first 16 bits are directly readable from a captured frame. Bit i is the
// rectangle x=[8+18*i,24+18*i), y=[8,88). Pixels outside a set bit stay black.
// Sampling the center of each rectangle survives normal HEVC compression.
std::vector<D3D11_RECT> counterRects(uint32_t frame) {
    std::vector<D3D11_RECT> rects;
    for(unsigned bit=0;bit<16;++bit) if(frame&(1u<<bit))
        rects.push_back({LONG(8+bit*18),8,LONG(24+bit*18),88});
    return rects;
}
class Renderer {
public:
    virtual ~Renderer()=default;
    virtual void resize(UINT width,UINT height)=0;
    virtual void present(uint32_t frame)=0;
};
class Dx11 final:public Renderer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext1> context;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11RenderTargetView> target;
    void makeTarget() {
        ComPtr<ID3D11Texture2D> texture; check(swap->GetBuffer(0,IID_PPV_ARGS(&texture)),"DX11 back buffer");
        check(device->CreateRenderTargetView(texture.Get(),nullptr,&target),"DX11 render target");
    }
public:
    explicit Dx11(HWND window) {
        ComPtr<ID3D11DeviceContext> base;
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&base),"DX11 device");
        check(base.As(&context),"DX11 context1");
        ComPtr<IDXGIDevice> dxgi; check(device.As(&dxgi),"DX11 DXGI device");
        ComPtr<IDXGIAdapter> adapter; check(dxgi->GetAdapter(&adapter),"DX11 adapter");
        ComPtr<IDXGIFactory2> factory; check(adapter->GetParent(IID_PPV_ARGS(&factory)),"DX11 factory");
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=requestedWidth; desc.Height=requestedHeight;
        desc.Format=tenBit?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount=2; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        check(factory->CreateSwapChainForHwnd(device.Get(),window,&desc,nullptr,nullptr,&swap),"DX11 swap chain");
        factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER); makeTarget();
    }
    void resize(UINT width,UINT height) override {
        if(!width || !height) return;
        context->OMSetRenderTargets(0,nullptr,nullptr); target.Reset(); context->Flush();
        check(swap->ResizeBuffers(2,width,height,DXGI_FORMAT_UNKNOWN,0),"DX11 resize"); makeTarget();
    }
    void present(uint32_t frame) override {
        const float black[]{0,0,0,1},white[]{1,1,1,1};
        context->ClearRenderTargetView(target.Get(),black);
        auto rects=counterRects(frame);
        if(!rects.empty()) context->ClearView(target.Get(),white,rects.data(),UINT(rects.size()));
        check(swap->Present(0,0),"DX11 present");
    }
};
class Dx12 final:public Renderer {
    static constexpr UINT buffers=2;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain3> swap;
    ComPtr<ID3D12DescriptorHeap> heap;
    std::array<ComPtr<ID3D12Resource>,buffers> back;
    std::array<ComPtr<ID3D12CommandAllocator>,buffers> allocators;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12Fence> fence;
    std::array<UINT64,buffers> frameFence{};
    UINT64 serial=0;
    HANDLE event=nullptr;
    UINT stride=0;
    void wait(UINT64 value) {
        if(fence->GetCompletedValue()>=value) return;
        check(fence->SetEventOnCompletion(value,event),"DX12 fence event");
        if(WaitForSingleObject(event,5000)!=WAIT_OBJECT_0) throw std::runtime_error("DX12 fixture GPU timeout");
    }
    void idle() { check(queue->Signal(fence.Get(),++serial),"DX12 idle signal"); wait(serial); }
    void makeTargets() {
        auto handle=heap->GetCPUDescriptorHandleForHeapStart();
        for(UINT i=0;i<buffers;++i) {
            check(swap->GetBuffer(i,IID_PPV_ARGS(&back[i])),"DX12 back buffer");
            device->CreateRenderTargetView(back[i].Get(),nullptr,handle); handle.ptr+=stride;
        }
    }
public:
    explicit Dx12(HWND window) {
        check(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"DX12 device");
        D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        check(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)),"DX12 queue");
        ComPtr<IDXGIFactory2> factory; check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DX12 factory");
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=requestedWidth; desc.Height=requestedHeight;
        desc.Format=tenBit?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount=buffers; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> base; check(factory->CreateSwapChainForHwnd(queue.Get(),window,&desc,nullptr,nullptr,&base),"DX12 swap chain");
        check(base.As(&swap),"DX12 swap chain3"); factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER);
        D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=buffers;
        check(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)),"DX12 target heap");
        stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV); makeTargets();
        for(auto& allocator:allocators) check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"DX12 allocator");
        check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocators[0].Get(),nullptr,IID_PPV_ARGS(&commands)),"DX12 list");
        check(commands->Close(),"DX12 initial close");
        check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"DX12 fence");
        event=CreateEventW(nullptr,FALSE,FALSE,nullptr); if(!event) throw std::runtime_error("DX12 fixture event creation failed");
    }
    ~Dx12() override { if(event) { try { idle(); } catch(...) {} CloseHandle(event); } }
    void resize(UINT width,UINT height) override {
        if(!width || !height) return;
        idle(); for(auto& texture:back) texture.Reset();
        check(swap->ResizeBuffers(buffers,width,height,DXGI_FORMAT_UNKNOWN,0),"DX12 resize");
        makeTargets(); frameFence.fill(0);
    }
    void present(uint32_t frame) override {
        UINT index=swap->GetCurrentBackBufferIndex(); wait(frameFence[index]);
        check(allocators[index]->Reset(),"DX12 allocator reset");
        check(commands->Reset(allocators[index].Get(),nullptr),"DX12 list reset");
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource=back[index].Get(); barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_PRESENT; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;
        commands->ResourceBarrier(1,&barrier);
        auto handle=heap->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=size_t(index)*stride;
        const float black[]{0,0,0,1},white[]{1,1,1,1}; commands->ClearRenderTargetView(handle,black,0,nullptr);
        auto rects=counterRects(frame);
        if(!rects.empty()) commands->ClearRenderTargetView(handle,white,UINT(rects.size()),reinterpret_cast<const D3D12_RECT*>(rects.data()));
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); commands->ResourceBarrier(1,&barrier);
        check(commands->Close(),"DX12 list close"); ID3D12CommandList* list=commands.Get(); queue->ExecuteCommandLists(1,&list);
        check(swap->Present(0,0),"DX12 present");
        check(queue->Signal(fence.Get(),++serial),"DX12 frame signal"); frameFence[index]=serial;
    }
};
}
int wmain(int argc,wchar_t** argv) {
    HWND window=nullptr;
    try {
        bool dx12=argc>1 && _wcsicmp(argv[1],L"dx12")==0;
        int seconds=argc>2?std::clamp(_wtoi(argv[2]),1,3600):30;
        bool autoResize=argc>3 && _wcsicmp(argv[3],L"resize")==0;
        bool filtered=argc>3 && _wcsicmp(argv[3],L"filtered")==0;
        tenBit=argc>3 && _wcsicmp(argv[3],L"tenbit")==0;
        wchar_t quietValue[8]{};
        bool quiet=GetEnvironmentVariableW(L"PLASTUMREC_TEST_OFFSCREEN",quietValue,DWORD(std::size(quietValue))) && quietValue[0]==L'1';
        int fixtureX=quiet?GetSystemMetrics(SM_XVIRTUALSCREEN)-10000:20;
        int fixtureY=quiet?GetSystemMetrics(SM_YVIRTUALSCREEN)-10000:20;
        // Optional native dimensions: GameFixture dx12 30 fixed 1920 1080.
        if(argc>4) {
            if(argc!=6) throw std::runtime_error("Pass both fixture width and height");
            int width=_wtoi(argv[4]),height=_wtoi(argv[5]);
            if(width<320 || width>3840 || height<160 || height>2160) throw std::runtime_error("Fixture size must be between 320x160 and 3840x2160");
            requestedWidth=UINT(width); requestedHeight=UINT(height);
        }
        SetProcessDPIAware(); timeBeginPeriod(1);
        WNDCLASSW cls{}; cls.hInstance=GetModuleHandleW(nullptr); cls.lpfnWndProc=windowProc;
        cls.lpszClassName=L"PlastumRecGameFixture"; cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if(!RegisterClassW(&cls)) throw std::runtime_error("Register fixture window");
        RECT rect{0,0,LONG(requestedWidth),LONG(requestedHeight)}; AdjustWindowRect(&rect,WS_OVERLAPPEDWINDOW,FALSE);
        window=CreateWindowExW(WS_EX_NOACTIVATE|(quiet?WS_EX_TOOLWINDOW:0),cls.lpszClassName,dx12?L"PlastumRec DX12 capture fixture":L"PlastumRec DX11 capture fixture",WS_OVERLAPPEDWINDOW,fixtureX,fixtureY,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,cls.hInstance,nullptr);
        if(!window) throw std::runtime_error("Create fixture window");
        if(quiet) {
            SetWindowPos(window,nullptr,fixtureX,fixtureY,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
            RECT location{}; GetWindowRect(window,&location);
            if(location.right>=GetSystemMetrics(SM_XVIRTUALSCREEN) || location.bottom>=GetSystemMetrics(SM_YVIRTUALSCREEN))
                throw std::runtime_error("Quiet fixture could not be placed outside the virtual desktop");
        }
        std::unique_ptr<Renderer> renderer;
        if(dx12) renderer=std::make_unique<Dx12>(window); else renderer=std::make_unique<Dx11>(window);
        resized=false; ShowWindow(window,SW_SHOWNOACTIVATE);
        printf("READY pid=%lu hwnd=%llu renderer=%s width=%u height=%u bits=16 bitX=8 bitStep=18 bitWidth=16 bitY=8 bitHeight=80\n",GetCurrentProcessId(),(unsigned long long)(uintptr_t)window,dx12?"DX12":"DX11",requestedWidth,requestedHeight); fflush(stdout);
        LARGE_INTEGER frequency; QueryPerformanceFrequency(&frequency); int64_t start=now(),next=start;
        uint32_t frames=0; bool done=false,didResize=false;
        while(!done && !closeRequested && now()-start<int64_t(seconds)*frequency.QuadPart) {
            // Some games retrieve only selected queued messages. Sent messages
            // still dispatch here, but a posted WM_NULL never enters this pump.
            MSG msg; while(PeekMessageW(&msg,nullptr,filtered?WM_APP:0,filtered?WM_APP:0,PM_REMOVE)) { if(msg.message==WM_QUIT) done=true; else { TranslateMessage(&msg); DispatchMessageW(&msg); } }
            if(done || closeRequested) break;
            if(autoResize && !didResize && now()-start>=2*frequency.QuadPart) {
                RECT size{0,0,800,450}; AdjustWindowRect(&size,WS_OVERLAPPEDWINDOW,FALSE);
                SetWindowPos(window,nullptr,quiet?fixtureX:60,quiet?fixtureY:60,size.right-size.left,size.bottom-size.top,SWP_NOACTIVATE|SWP_NOZORDER); didResize=true;
            }
            if(resized) { renderer->resize(requestedWidth,requestedHeight); resized=false; printf("RESIZED width=%u height=%u\n",requestedWidth,requestedHeight); fflush(stdout); }
            if(now()<next) { Sleep(1); continue; }
            renderer->present(frames++); next=start+int64_t(frames)*frequency.QuadPart/60;
            // Skip overdue deadlines rather than burst frames after a GPU stall.
            if(next<now()-frequency.QuadPart/60) next=now()+frequency.QuadPart/60;
        }
        printf("DONE frames=%u elapsed=%.3f\n",frames,double(now()-start)/frequency.QuadPart); fflush(stdout);
        renderer.reset(); if(IsWindow(window)) DestroyWindow(window); timeEndPeriod(1); return 0;
    } catch(const std::exception& e) { fprintf(stderr,"Fixture error: %s\n",e.what()); if(IsWindow(window)) DestroyWindow(window); timeEndPeriod(1); return 1; }
}
