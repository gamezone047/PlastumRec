#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <thread>
#include <atomic>
#include <iostream>
#include <dwmapi.h>
#pragma comment(lib,"dwmapi.lib")

std::atomic<HWND> fixture{nullptr};
std::atomic<unsigned> paints{0};
std::atomic<bool> fixtureReady{false};
int64_t startTime=0;
LRESULT CALLBACK patternWindow(HWND h,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_TIMER) { InvalidateRect(h,nullptr,FALSE); UpdateWindow(h); return 0; }
    if(message==WM_PAINT) {
        PAINTSTRUCT paint{}; auto dc=BeginPaint(h,&paint);
        // Paint one complete bitmap: separate background/bit GDI calls allowed
        // DWM to capture half-painted counters, producing false order failures.
        std::array<uint32_t,320*160> pixels; pixels.fill(0xff000000u);
        unsigned value=unsigned((native::clockTime()-startTime)*60/native::second);
        for(unsigned bit=0;bit<16;++bit) {
            if(value&(1u<<bit)) for(unsigned y=8;y<88;++y)
                for(unsigned x=8+bit*18;x<24+bit*18;++x) pixels[y*320+x]=0xffffffffu;
        }
        BITMAPINFO bitmap{}; bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth=320; bitmap.bmiHeader.biHeight=-160;
        bitmap.bmiHeader.biPlanes=1; bitmap.bmiHeader.biBitCount=32; bitmap.bmiHeader.biCompression=BI_RGB;
        SetDIBitsToDevice(dc,0,0,320,160,0,0,0,160,pixels.data(),&bitmap,DIB_RGB_COLORS);
        EndPaint(h,&paint); ++paints; return 0;
    }
    if(message==WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h,message,wp,lp);
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    SetProcessDPIAware();
    struct Runtime {
        Runtime() { native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM"); timeBeginPeriod(1); }
        ~Runtime() { timeEndPeriod(1); CoUninitialize(); }
    } runtime;
    std::thread producer;
    try {
        Settings cfg; cfg.fps=60; cfg.resolution=0; cfg.encoder=1; cfg.systemAudio=false;
        native::Desktop desktop(cfg); native::NvEncoder encoder; encoder.init(desktop,cfg);
        RECT bounds=desktop.testBounds(); startTime=native::clockTime();
        producer=std::thread([bounds] {
            WNDCLASSW cls{}; cls.hInstance=GetModuleHandleW(nullptr); cls.lpfnWndProc=patternWindow; cls.lpszClassName=L"PlastumRecMotionFixture"; RegisterClassW(&cls);
            HWND h=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"PlastumRec motion test",WS_POPUP,bounds.left+20,bounds.top+20,320,160,nullptr,nullptr,cls.hInstance,nullptr);
            fixture=h; if(!h) { fixtureReady=true; return; }
            ShowWindow(h,SW_SHOWNOACTIVATE); UpdateWindow(h); DwmFlush();
            fixtureReady=true; SetTimer(h,1,16,nullptr);
            MSG msg; while(GetMessageW(&msg,nullptr,0,0)>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        });
        int64_t readyDeadline=native::clockTime()+5*native::second;
        while(!fixtureReady && native::clockTime()<readyDeadline) Sleep(1);
        if(!fixture.load()) throw std::runtime_error("Motion fixture window could not start");
        std::vector<native::Packet> packets; auto receive=[&](native::Packet p){packets.push_back(std::move(p));};
        int64_t origin=native::clockTime(),last=-1;
        while(native::clockTime()-origin<6*native::second) {
            encoder.poll(receive); int64_t slot=(native::clockTime()-origin)*60/native::second;
            if(slot>last && encoder.ready() && desktop.frame()) { encoder.encode(desktop,slot*native::second/60,last<0); last=slot; }
            Sleep(1);
        }
        encoder.drain(receive);
        PostMessageW(fixture,WM_CLOSE,0,0); producer.join();
        native::Mp4 output(argv[1],desktop.width,desktop.height,60,false);
        for(auto& packet:packets) output.put(packet); output.finish();
        std::cout<<"Fixture paints "<<paints<<", fresh desktop frames "<<desktop.testFreshFrames()<<", encoded frames "<<packets.size()<<", size "<<desktop.width<<"x"<<desktop.height<<std::endl;
        return 0;
    } catch(const std::exception& e) {
        if(fixture) PostMessageW(fixture,WM_CLOSE,0,0);
        if(producer.joinable()) { PostThreadMessageW(GetThreadId(producer.native_handle()),WM_QUIT,0,0); producer.join(); }
        std::cerr<<e.what()<<std::endl; return 1;
    }
}
