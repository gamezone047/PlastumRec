#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <cstdio>

namespace {
struct Target { DWORD pid=0; HWND window=nullptr; };
BOOL CALLBACK findFixture(HWND window,LPARAM data) {
    auto& target=*reinterpret_cast<Target*>(data); DWORD pid=0; GetWindowThreadProcessId(window,&pid);
    if(pid!=target.pid || !IsWindowVisible(window)) return TRUE;
    wchar_t name[80]{}; GetClassNameW(window,name,80);
    if(wcscmp(name,L"PlastumRecGameFixture")==0) { target.window=window; return FALSE; }
    return TRUE;
}
int64_t qpc() { LARGE_INTEGER n; QueryPerformanceCounter(&n); return n.QuadPart; }
void phase(const char* label,int64_t begin,int64_t end) {
    printf("PHASE %s begin=%lld end=%lld\n",label,begin,end); fflush(stdout);
}
}
int wmain(int argc,wchar_t** argv) {
    bool com=false,mf=false;
    try {
        if(argc!=4 || (wcscmp(argv[3],L"auto") && wcscmp(argv[3],L"window-copy")))
            throw std::runtime_error("Usage: RecordingOverhead owned-fixture-pid absolute-output.mp4 auto|window-copy");
        std::filesystem::path output(argv[2]);
        if(!output.is_absolute() || output.extension()!=L".mp4" || std::filesystem::exists(output))
            throw std::runtime_error("Use an unused absolute MP4 output filename");
        auto temporary=output.parent_path(); std::filesystem::create_directories(temporary);
        if(!SetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",temporary.c_str())) throw std::runtime_error("Cannot isolate helper temporary files");
        Target target; target.pid=wcstoul(argv[1],nullptr,10); EnumWindows(findFixture,reinterpret_cast<LPARAM>(&target));
        if(!target.pid || !target.window) throw std::runtime_error("The explicit PID does not own our fixture window");
        RECT bounds{}; GetWindowRect(target.window,&bounds);
        if(bounds.right>=GetSystemMetrics(SM_XVIRTUALSCREEN) || bounds.bottom>=GetSystemMetrics(SM_YVIRTUALSCREEN))
            throw std::runtime_error("Overhead tests require an entirely offscreen owned fixture");
        native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Initialize benchmark COM"); com=true;
        native::check(MFStartup(MF_VERSION),"Initialize benchmark Media Foundation"); mf=true; timeBeginPeriod(1);
        LARGE_INTEGER frequency; QueryPerformanceFrequency(&frequency);
        printf("TIMING frequency=%lld\n",frequency.QuadPart); fflush(stdout);
        Sleep(1000); auto before=qpc(); Sleep(8000); phase("baseline",before,qpc());
        Settings cfg; cfg.gameCapture=true; cfg.gameWindow=target.window;
        cfg.fps=60; cfg.resolution=2; cfg.encoder=0; cfg.systemAudio=cfg.microphone=false;
        cfg.forceWindowCopy=wcscmp(argv[3],L"window-copy")==0;
        if(!cfg.forceWindowCopy && borderlesscapture::Capture::available())
            throw std::runtime_error("Silent automatic benchmark is disabled where fallback might request Windows capture permission; use the explicit window-copy benchmark");
        // The script uses DX11, so direct capture should start without reaching
        // modern Windows capture or any permission prompt. Forced legacy mode
        // bypasses the helper entirely.
        unsigned count=0;
        {
            std::unique_ptr<native::Mp4> file;
            native::Pipeline pipeline(cfg,[&](native::Packet packet) { if(file) { file->put(packet); ++count; } });
            if(pipeline.testBorderlessCapture()) throw std::runtime_error("Offscreen benchmark unexpectedly selected modern Windows capture");
            file=std::make_unique<native::Mp4>(output,pipeline.width(),pipeline.height(),cfg.fps,false);
            auto started=qpc(),until=started+10*frequency.QuadPart;
            while(qpc()<until) { pipeline.tick(); Sleep(1); }
            phase("recording",started+2*frequency.QuadPart,qpc());
            pipeline.finish(); file->finish();
            printf("CAPTURE frames=%u fresh=%llu width=%u height=%u backend=%s encoder=%ls rate=%ls\n",count,pipeline.testFreshFrames(),pipeline.width(),pipeline.height(),pipeline.testWindowCopy()?"window-copy":"direct",pipeline.encoderName.c_str(),pipeline.frameRate().c_str()); fflush(stdout);
            if(count<300) throw std::runtime_error("Benchmark produced fewer than 300 frames in ten seconds");
        }
        Sleep(1000); before=qpc(); Sleep(8000); phase("recovery",before,qpc());
        timeEndPeriod(1); MFShutdown(); CoUninitialize(); return 0;
    } catch(const std::exception& e) {
        fprintf(stderr,"Recording overhead: %s\n",e.what()); timeEndPeriod(1); if(mf) MFShutdown(); if(com) CoUninitialize(); return 1;
    }
}
