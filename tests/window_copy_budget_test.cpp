#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>
// PW_RENDERFULLCONTENT can copy a redirected GDI window without dispatching
// WM_PRINTCLIENT. Replace only this system-call boundary for a deterministic
// delay: the actual production worker, slots, pacing and GPU upload run intact.
// The owned window handles a real bounded synchronous message on its render
// thread and draws into the production DIB supplied by Capture.
BOOL slowWindowCopy(HWND window,HDC dc,UINT flags) {
    if(flags!=(PW_CLIENTONLY|PW_RENDERFULLCONTENT)) return FALSE;
    DWORD_PTR result=0;
    return SendMessageTimeoutW(window,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT,
        SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,2000,&result)!=0;
}
#define PrintWindow slowWindowCopy
#include "../src/window_copy.hpp"
#undef PrintWindow

using Microsoft::WRL::ComPtr;
namespace {
void require(bool ok,const char* text) { if(!ok) throw std::runtime_error(text); }
int64_t ticks() { LARGE_INTEGER value{}; QueryPerformanceCounter(&value); return value.QuadPart; }
int64_t frequency() { LARGE_INTEGER value{}; QueryPerformanceFrequency(&value); return value.QuadPart; }
struct Call { int64_t began,ended; };
struct Source {
    std::atomic<HWND> window{nullptr};
    std::atomic<bool> stop{false},failed{false};
    std::atomic<unsigned> calls{0};
    std::atomic<uint64_t> rendered{0};
    std::mutex mutex;
    std::vector<Call> history;
    std::thread thread;
    static LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
        auto source=reinterpret_cast<Source*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            source=static_cast<Source*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(source));
        }
        if(message==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if(message==WM_PRINT || message==WM_PRINTCLIENT) {
            auto began=ticks(); unsigned count=++source->calls;
            Sleep(30); // A synchronous capture request blocks this simulated game's render thread.
            RECT client{}; GetClientRect(window,&client);
            auto brush=CreateSolidBrush(RGB((count*17)&255,(count*47)&255,(count*83)&255));
            FillRect(reinterpret_cast<HDC>(wp),&client,brush); DeleteObject(brush); GdiFlush();
            auto ended=ticks();
            { std::lock_guard<std::mutex> lock(source->mutex); source->history.push_back({began,ended}); }
            return 0;
        }
        if(message==WM_PAINT) { PAINTSTRUCT paint{}; BeginPaint(window,&paint); EndPaint(window,&paint); return 0; }
        if(message==WM_CLOSE) { source->stop=true; return 0; }
        return DefWindowProcW(window,message,wp,lp);
    }
    Source() {
        thread=std::thread([this] {
            auto instance=GetModuleHandleW(nullptr); WNDCLASSW cls{};
            cls.hInstance=instance; cls.lpfnWndProc=procedure; cls.lpszClassName=L"PlastumRecSlowPrintFixture";
            if(!RegisterClassW(&cls)) { failed=true; return; }
            int x=GetSystemMetrics(SM_XVIRTUALSCREEN)-10000,y=GetSystemMetrics(SM_YVIRTUALSCREEN)-10000;
            HWND h=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"PlastumRec owned slow capture fixture",WS_POPUP,x,y,320,180,nullptr,nullptr,instance,this);
            if(!h) { failed=true; UnregisterClassW(cls.lpszClassName,instance); return; }
            RECT location{}; GetWindowRect(h,&location);
            if(location.right>=GetSystemMetrics(SM_XVIRTUALSCREEN) || location.bottom>=GetSystemMetrics(SM_YVIRTUALSCREEN)) {
                failed=true; DestroyWindow(h); UnregisterClassW(cls.lpszClassName,instance); return;
            }
            ShowWindow(h,SW_SHOWNOACTIVATE); window=h;
            while(!stop) {
                MSG message{};
                while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
                ++rendered; Sleep(1);
            }
            DestroyWindow(h); window=nullptr; UnregisterClassW(cls.lpszClassName,instance);
        });
        auto deadline=GetTickCount64()+3000;
        while(!window && !failed && GetTickCount64()<deadline) Sleep(1);
        if(!window) { stop=true; thread.join(); throw std::runtime_error("Owned offscreen fixture could not start"); }
    }
    ~Source() { stop=true; if(thread.joinable()) thread.join(); }
    std::vector<Call> snapshot() { std::lock_guard<std::mutex> lock(mutex); return history; }
};
}

int wmain() {
    try {
        SetProcessDPIAware();
        HWND foreground=GetForegroundWindow(); Source source;
        auto baselineStart=ticks(); auto baselineFrames=source.rendered.load(); Sleep(500);
        double baselineRate=double(source.rendered.load()-baselineFrames)*frequency()/double(ticks()-baselineStart);
        ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context)),"Create software test device");
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=320; desc.Height=180; desc.MipLevels=desc.ArraySize=1; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1; desc.Usage=D3D11_USAGE_DEFAULT;
        ComPtr<ID3D11Texture2D> texture,readback;
        require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&texture)),"Create test input texture");
        desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&readback)),"Create test verification texture");
        FILETIME created{},exited{},kernel{},user{};
        require(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)!=FALSE,"Read owned process identity");
        uint64_t started=(uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
        auto capture=std::make_unique<windowcopy::Capture>(source.window,GetCurrentProcessId(),started,60);
        Sleep(250);
        require(source.calls.load()==1,"Capture keeps repainting while its first completed frame is unconsumed");
        unsigned copied=0,distinct=0; uint32_t previous=0;
        auto activeStart=ticks(); auto activeFrames=source.rendered.load(); auto until=activeStart+frequency()*2;
        int64_t next=activeStart;
        while(ticks()<until) {
            if(ticks()<next) { Sleep(1); continue; }
            next=std::max(next+frequency()/60,ticks());
            if(capture->copy(context.Get(),texture.Get())) {
                ++copied; context->CopyResource(readback.Get(),texture.Get()); D3D11_MAPPED_SUBRESOURCE mapped{};
                require(SUCCEEDED(context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read captured fixture image");
                uint32_t pixel=*static_cast<uint32_t*>(mapped.pData); context->Unmap(readback.Get(),0);
                if(copied==1 || pixel!=previous) ++distinct; previous=pixel;
            }
        }
        double activeRate=double(source.rendered.load()-activeFrames)*frequency()/double(ticks()-activeStart);
        require(copied>=15 && copied==distinct,"Budgeted capture did not retain changing frames");
        auto calls=source.snapshot(); require(calls.size()>=15,"Window copy did not exercise the slow native window handler");
        double minIdleMs=1e9,maxCostMs=0;
        for(size_t i=1;i<calls.size();++i) {
            double cost=double(calls[i-1].ended-calls[i-1].began)*1000/frequency();
            double idle=double(calls[i].began-calls[i-1].ended)*1000/frequency();
            minIdleMs=std::min(minIdleMs,idle); maxCostMs=std::max(maxCostMs,cost);
            require(idle+1.5>=cost,"Slow synchronous capture received less recovery time than its own cost");
        }
        require(activeRate>=baselineRate*0.25,"Slow capture starved the owned render loop");
        Sleep(150); auto pausedCalls=source.calls.load(); Sleep(250);
        require(source.calls.load()==pausedCalls,"Capture continues repainting after the consumer pauses");
        require(!capture->copy(context.Get(),texture.Get()),"Consumer reused an obsolete prefetched frame after its pause");
        Sleep(100); require(source.calls.load()==pausedCalls+1,"Resume did not request exactly one replacement frame");
        require(capture->copy(context.Get(),texture.Get()),"Consumer did not receive a fresh replacement frame after pause");
        auto stopStart=ticks(); capture.reset(); double stopMs=double(ticks()-stopStart)*1000/frequency();
        require(stopMs<500,"Budget wait delayed Stop");
        require(GetForegroundWindow()!=source.window,"Owned fixture took foreground focus");
        printf("PASS: simulated slow window-copy budget; requested60; copied=%u; distinct=%u; minIdle=%.2fms; maxCost=%.2fms; renderBaseline=%.1f; renderActive=%.1f; idleRequests=0; stop=%.2fms; initialForegroundUnchanged=%d\n",copied,distinct,minIdleMs,maxCostMs,baselineRate,activeRate,stopMs,int(GetForegroundWindow()==foreground));
        return 0;
    } catch(const std::exception& error) { fprintf(stderr,"Window-copy budget: %s\n",error.what()); return 1; }
}
