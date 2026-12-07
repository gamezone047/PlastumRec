#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <cstdio>

namespace {
struct Target { DWORD pid=0; HWND window=nullptr; };
struct ProducerMetrics {
    HANDLE mapping=nullptr;
    const gamecapture::Shared* shared=nullptr;
    explicit ProducerMetrics(DWORD pid) {
        wchar_t name[80]; gamecapture::mappingName(name,pid);
        mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
        if(mapping) shared=static_cast<const gamecapture::Shared*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(gamecapture::Shared)));
        if(!shared) { if(mapping) CloseHandle(mapping); mapping=nullptr; throw std::runtime_error("Cannot read fixture capture diagnostics"); }
    }
    ~ProducerMetrics() { if(shared) UnmapViewOfFile(shared); if(mapping) CloseHandle(mapping); }
    // Naturally aligned 64-bit reads are atomic on this x64-only test target.
    LONG64 frames() const { return shared->frames; }
};
BOOL CALLBACK findFixture(HWND window,LPARAM data) {
    auto& target=*reinterpret_cast<Target*>(data); DWORD pid=0; GetWindowThreadProcessId(window,&pid);
    if(pid!=target.pid || !IsWindowVisible(window)) return TRUE;
    wchar_t name[80]{}; GetClassNameW(window,name,80);
    if(wcscmp(name,L"PlastumRecGameFixture")==0) { target.window=window; return FALSE; }
    return TRUE;
}
LRESULT CALLBACK occluderProc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_PAINT) {
        PAINTSTRUCT paint{}; auto dc=BeginPaint(window,&paint); RECT bounds; GetClientRect(window,&bounds);
        HBRUSH brush=CreateSolidBrush(RGB(255,0,255)); FillRect(dc,&bounds,brush); DeleteObject(brush); EndPaint(window,&paint); return 0;
    }
    if(message==WM_NCHITTEST) return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(window,message,wp,lp);
}
struct Occluder {
    HWND window=nullptr;
    explicit Occluder(HWND fixture) {
        WNDCLASSW cls{}; cls.hInstance=GetModuleHandleW(nullptr); cls.lpfnWndProc=occluderProc; cls.lpszClassName=L"PlastumRecGameTestOccluder";
        RegisterClassW(&cls); RECT bounds{}; GetWindowRect(fixture,&bounds);
        window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"PlastumRec capture test occluder",WS_POPUP,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,nullptr,nullptr,cls.hInstance,nullptr);
        if(!window) throw std::runtime_error("Cannot create fixture occluder");
        ShowWindow(window,SW_SHOWNOACTIVATE); UpdateWindow(window);
    }
    ~Occluder() { if(window) DestroyWindow(window); }
};
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=3) { fprintf(stderr,"Usage: GameCaptureTest fixture-pid output.mp4\n"); return 2; }
    try {
        native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Initialize test COM"); timeBeginPeriod(1); SetProcessDPIAware();
        auto temporary=std::filesystem::absolute(std::filesystem::path(argv[2])).parent_path().wstring();
        if(!SetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",temporary.c_str())) throw std::runtime_error("Set isolated hook test directory");
        Target target; target.pid=wcstoul(argv[1],nullptr,10); EnumWindows(findFixture,reinterpret_cast<LPARAM>(&target));
        // Never inject a test hook into an arbitrary process: the explicit PID
        // must own our fixture class and a visible test window.
        if(!target.pid || !target.window) throw std::runtime_error("The PID does not own a visible PlastumRec game fixture");
        RECT client{}; if(!GetClientRect(target.window,&client)) throw std::runtime_error("Cannot read fixture client size");
        Settings cfg; cfg.fps=60; cfg.resolution=0; cfg.encoder=1; cfg.systemAudio=false; cfg.microphone=false;
        cfg.gameCapture=true; cfg.gameWindow=target.window;
        unsigned count=0;
        {
            native::Desktop desktop(cfg); native::NvEncoder encoder; encoder.init(desktop,cfg);
            if(desktop.width!=(UINT(client.right)&~1u) || desktop.height!=(UINT(client.bottom)&~1u)) throw std::runtime_error("Capture output does not match the fixture's native client dimensions");
            native::Mp4 output(argv[2],desktop.width,desktop.height,cfg.fps,false);
            ProducerMetrics producer(target.pid); LONG64 publishedBefore=producer.frames();
            auto receive=[&](native::Packet packet) { output.put(packet); ++count; };
            // A desktop crop would record this solid magenta covering window.
            // Direct swap-chain capture must retain the fixture counter instead.
            Occluder cover(target.window);
            int64_t origin=native::clockTime(),last=-1;
            while(native::clockTime()-origin<6*native::second) {
                MSG message; while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
                if(!IsWindow(target.window)) throw std::runtime_error("Fixture closed before test capture completed");
                desktop.heartbeat();
                encoder.poll(receive); int64_t slot=(native::clockTime()-origin)*cfg.fps/native::second;
                if(slot>last && encoder.ready() && desktop.frame()) { encoder.encode(desktop,slot*native::second/cfg.fps,last<0 || slot%120==0); last=slot; }
                Sleep(1);
            }
            LONG64 publishedAfter=producer.frames(); encoder.drain(receive); output.finish();
            printf("Captured %u frames; fresh %llu; output %ux%u; fixture fully occluded\n",count,desktop.testFreshFrames(),desktop.width,desktop.height);
            printf("Producer publications during capture: %lld (before=%lld, after=%lld)\n",publishedAfter-publishedBefore,publishedBefore,publishedAfter);
            if(count<150) throw std::runtime_error("Too few encoded frames in six-second fixture capture");
        }
        timeEndPeriod(1); CoUninitialize(); return 0;
    } catch(const std::exception& e) { fprintf(stderr,"Game capture test: %s\n",e.what()); timeEndPeriod(1); CoUninitialize(); return 1; }
}
