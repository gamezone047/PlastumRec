#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <cstdio>
#include <cerrno>

namespace {
struct Target { DWORD pid=0; HWND window=nullptr; };
void require(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
int compatibilityGate() {
    try {
        borderlesscapture::detail::testCounters={};
        require(!gamecapture::allowsWindowCopy(L"G:\\Games\\Dota 2\\game\\bin\\win64\\dota2.exe"),"Dota 2 legacy capture policy did not match its executable");
        require(!gamecapture::allowsWindowCopy(L"G:/Games/DOTA 2/DoTa2.ExE"),"Dota 2 legacy capture policy is not case insensitive");
        require(gamecapture::allowsWindowCopy(L"G:\\Games\\World of Warcraft\\Wow.exe"),"Legacy capture policy incorrectly blocks WoW");
        require(gamecapture::allowsWindowCopy(L"G:\\Games\\dota2.exe\\GameFixture.exe"),"Legacy capture policy matched a directory instead of the executable");
        const bool available=borderlesscapture::Capture::available();
        printf("Border-free Windows capability: %s\n",available?"available":"unavailable");
        if(!available) {
            // Deliberately invalid identity: an unsupported OS must reject at
            // its capability gate, before target validation or any capture.
            // Repeat across apartment teardown to catch stale WinRT factories.
            for(unsigned attempt=0;attempt<3;++attempt) {
                require(!borderlesscapture::Capture::available(),"Capability changed across apartment teardown");
                bool rejected=false;
                try { borderlesscapture::Capture impossible(nullptr,GetCurrentProcessId(),1); }
                catch(const borderlesscapture::Unavailable&) { rejected=true; }
                require(rejected,"Unsupported Windows did not fail at the capability gate");
            }
            printf("Unsupported Windows constructor rejected before target validation\n");
        } else printf("SKIP: unsupported-Windows constructor check; no capture permission was requested\n");
        const auto& counters=borderlesscapture::detail::testCounters;
        require(counters.permissionRequests==0 && counters.sessionCreations==0 && counters.sessionStarts==0,"Capability check requested permission or created/started capture");
        printf("Permission requests=%u; session creations=%u; session starts=%u\n",counters.permissionRequests,counters.sessionCreations,counters.sessionStarts);
        printf("PASS: border-free capability gate and executable-specific legacy policy\n");
        return 0;
    } catch(const std::exception& error) { fprintf(stderr,"Compatibility gate: %s\n",error.what()); return 1; }
}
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
std::string utf8(const std::wstring& text) {
    int size=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    std::string result(size,'\0');
    if(size) WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),result.data(),size,nullptr,nullptr);
    return result;
}
int recordApplication(const wchar_t* pidText,const wchar_t* outputPath,const wchar_t* temporaryDirectory) {
    bool com=false,mf=false;
    try {
        wchar_t* end=nullptr; errno=0; unsigned long parsed=wcstoul(pidText,&end,10);
        if(!*pidText || *pidText==L'-' || !end || *end || errno==ERANGE || !parsed)
            throw std::runtime_error("Recording diagnostic requires an explicit positive application PID");
        std::filesystem::path temporary(temporaryDirectory),output(outputPath);
        if(!temporary.is_absolute() || !output.is_absolute() || output.extension()!=L".mp4")
            throw std::runtime_error("Recording diagnostic requires absolute temporary/output paths and an MP4 filename");
        if(std::filesystem::exists(output)) throw std::runtime_error("Recording diagnostic will not overwrite an existing clip");
        std::filesystem::create_directories(temporary); std::filesystem::create_directories(output.parent_path());
        if(!SetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",temporary.c_str())) throw std::runtime_error("Cannot set diagnostic helper directory");
        std::vector<gamecapture::Target> matches;
        for(auto& candidate:gamecapture::listTargets()) if(candidate.pid==DWORD(parsed)) matches.push_back(candidate);
        if(matches.size()!=1 || !gamecapture::validateTarget(matches.front())) throw std::runtime_error("Explicit PID must own one eligible, unchanged application window");
        const auto& target=matches.front();
        native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Initialize recording diagnostic COM"); com=true;
        native::check(MFStartup(MF_VERSION),"Initialize recording diagnostic media"); mf=true; SetProcessDPIAware();
        Settings cfg; cfg.gameCapture=true; cfg.gameWindow=target.window; cfg.gamePid=target.pid; cfg.gameProcessStarted=target.processStarted;
        cfg.fps=60; cfg.resolution=2; cfg.encoder=0; cfg.systemAudio=cfg.microphone=false;
        printf("Application recording: PID=%lu; title=%s; executable=%s; duration=8s; audio=off\n",target.pid,utf8(target.title).c_str(),utf8(target.executablePath).c_str()); fflush(stdout);
        {
            unsigned count=0; std::unique_ptr<native::Mp4> file;
            native::Pipeline pipeline(cfg,[&](native::Packet packet) { if(file) { file->put(packet); ++count; } });
            file=std::make_unique<native::Mp4>(output,pipeline.width(),pipeline.height(),cfg.fps,false);
            auto until=native::clockTime()+8*native::second;
            while(native::clockTime()<until) { pipeline.tick(); Sleep(1); }
            pipeline.finish(); file->finish();
            printf("Captured %u frames; fresh %llu; output %ux%u; backend=%s; encoder=%s; rate=%s\n",count,pipeline.testFreshFrames(),pipeline.width(),pipeline.height(),pipeline.testWindowCopy()?"window copy":pipeline.testBorderlessCapture()?"border-free Windows capture":"DirectX helper",utf8(pipeline.encoderName).c_str(),utf8(pipeline.frameRate()).c_str());
            if(count<120 || pipeline.testFreshFrames()<30) throw std::runtime_error("Application recording produced too few frames");
            printf("Application recording diagnostic passed: requested window captured without input or focus changes\n");
        }
        MFShutdown(); CoUninitialize(); return 0;
    } catch(const std::exception& error) {
        fprintf(stderr,"Application recording diagnostic: %s\n",error.what()); if(mf) MFShutdown(); if(com) CoUninitialize(); return 1;
    }
}
int probeApplication(const wchar_t* pidText,const wchar_t* temporaryDirectory) {
    try {
        wchar_t* end=nullptr; errno=0; unsigned long parsed=wcstoul(pidText,&end,10);
        if(!*pidText || *pidText==L'-' || !end || *end || errno==ERANGE || !parsed)
            throw std::runtime_error("Probe requires an explicit positive application PID");
        std::filesystem::path temporary(temporaryDirectory);
        if(temporary.empty() || !temporary.is_absolute())
            throw std::runtime_error("Probe requires an absolute temporary directory");
        if(!SetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",temporary.c_str()))
            throw std::runtime_error("Cannot set the probe's temporary helper directory");
        std::vector<gamecapture::Target> matches;
        for(auto& candidate:gamecapture::listTargets()) if(candidate.pid==DWORD(parsed)) matches.push_back(candidate);
        if(matches.empty()) throw std::runtime_error("The explicit PID has no eligible DirectX application window");
        if(matches.size()!=1) throw std::runtime_error("The explicit PID has multiple eligible windows; the probe will not guess");
        const auto& target=matches.front();
        if(!gamecapture::validateTarget(target)) throw std::runtime_error("The selected application changed before the probe began");
        printf("Application probe: PID=%lu; title=%s; executable=%s\n",target.pid,utf8(target.title).c_str(),utf8(target.executablePath).c_str());
        fflush(stdout);
        // Explicit diagnostics mode only: no focus/input changes, encoder,
        // microphone, desktop capture, covering window or output video.
        gamecapture::Capture capture(target.window,60,target.pid,target.processStarted);
        ProducerMetrics producer(target.pid);
        auto until=GetTickCount64()+2000;
        while(producer.frames()==0 && GetTickCount64()<until) { capture.heartbeat(); Sleep(10); }
        auto diagnostics=gamecapture::readStartupDiagnostics(*producer.shared);
        printf("Capture API=DirectX shared texture; dimensions=%ux%u; DXGI-format=%u; published-frames=%lld\n",
            capture.width(),capture.height(),capture.format(),producer.frames());
        printf("Startup diagnostics: %s\n",diagnostics.text().c_str());
        if(producer.frames()<=0) throw std::runtime_error("The helper initialized but published no game frames within two seconds");
        printf("Application startup probe passed: selected process published game frames\n");
        return 0;
    } catch(const gamecapture::StartupError& error) {
        fprintf(stderr,"Application startup probe: %s\nStartup diagnostics: %s\n",error.what(),error.diagnostics.text().c_str());
        return 1;
    } catch(const std::exception& error) {
        fprintf(stderr,"Application startup probe: %s\n",error.what()); return 1;
    }
}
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
    if(argc==2 && wcscmp(argv[1],L"--compatibility-gate")==0) return compatibilityGate();
    if(argc==5 && wcscmp(argv[1],L"--record-application")==0) return recordApplication(argv[2],argv[3],argv[4]);
    if(argc==4 && wcscmp(argv[1],L"--probe-application")==0) return probeApplication(argv[2],argv[3]);
    bool windowCopy=argc==4 && wcscmp(argv[3],L"--window-copy")==0;
    bool autoFallback=argc==4 && wcscmp(argv[3],L"--auto-fallback")==0;
    bool rejectWindowCopy=argc==4 && wcscmp(argv[3],L"--reject-window-copy")==0;
    if(argc!=3 && !windowCopy && !autoFallback && !rejectWindowCopy) { fprintf(stderr,"Usage: GameCaptureTest fixture-pid output.mp4 [--window-copy|--auto-fallback|--reject-window-copy]\n       GameCaptureTest --compatibility-gate\n       GameCaptureTest --probe-application PID absolute-temp-directory\n       GameCaptureTest --record-application PID output.mp4 absolute-temp-directory\n"); return 2; }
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
        cfg.gameCapture=true; cfg.gameWindow=target.window; cfg.forceWindowCopy=windowCopy || rejectWindowCopy;
        auto noHelper=[&] {
            for(auto& module:gamecapture::detail::modules(target.pid))
                if(module.name==L"plastumreccapture.dll") throw std::runtime_error("Forced window copy loaded a capture helper");
        };
        if(rejectWindowCopy) {
            borderlesscapture::detail::testCounters={};
            uint64_t started=0; std::wstring path;
            require(gamecapture::detail::processIdentity(target.pid,path,started),"Cannot identify owned policy fixture");
            require(!gamecapture::allowsWindowCopy(path),"Policy fixture does not have a blocked executable identity");
            bool rejected=false;
            try { native::Desktop blocked(cfg); }
            catch(const std::runtime_error& error) { rejected=std::string(error.what()).find("window-copy fallback is disabled")!=std::string::npos; if(!rejected) throw; }
            require(rejected,"The recorder allowed the disabled legacy fallback for Dota 2");
            const auto& counters=borderlesscapture::detail::testCounters;
            require(counters.permissionRequests==0 && counters.sessionCreations==0 && counters.sessionStarts==0,"Forced legacy policy test unexpectedly requested Windows capture");
            noHelper();
            require(!std::filesystem::exists(argv[2]),"Rejected capture unexpectedly created a recording");
            printf("PASS: production recorder rejected owned dota2.exe fixture before legacy capture\n");
            timeEndPeriod(1); CoUninitialize(); return 0;
        }
        const bool expectedBorderless=autoFallback && borderlesscapture::Capture::available();
        const bool expectedWindowCopy=windowCopy || (autoFallback && !expectedBorderless);
        wchar_t quietValue[8]{};
        if(expectedBorderless && GetEnvironmentVariableW(L"PLASTUMREC_TEST_OFFSCREEN",quietValue,DWORD(std::size(quietValue))) && quietValue[0]==L'1')
            throw std::runtime_error("Quiet automatic-fallback test cannot request Windows capture permission; run this branch only in an explicitly interactive test");
        unsigned count=0;
        {
            native::Desktop desktop(cfg); native::NvEncoder encoder; encoder.init(desktop,cfg);
            if(desktop.testWindowCopy()!=expectedWindowCopy) throw std::runtime_error("Unexpected capture backend");
            if(desktop.testBorderlessCapture()!=expectedBorderless) throw std::runtime_error("Unexpected border-free Windows capture backend");
            if(windowCopy) noHelper();
            if(autoFallback) {
                bool attempted=false; for(auto& module:gamecapture::detail::modules(target.pid)) if(module.name==L"plastumreccapture.dll") attempted=true;
                if(!attempted) throw std::runtime_error("Automatic fallback did not first attempt the direct helper");
            }
            if(desktop.width!=(UINT(client.right)&~1u) || desktop.height!=(UINT(client.bottom)&~1u)) throw std::runtime_error("Capture output does not match the fixture's native client dimensions");
            native::Mp4 output(argv[2],desktop.width,desktop.height,cfg.fps,false);
            std::unique_ptr<ProducerMetrics> producer;
            if(!expectedWindowCopy && !expectedBorderless) producer=std::make_unique<ProducerMetrics>(target.pid);
            LONG64 publishedBefore=producer?producer->frames():0;
            auto receive=[&](native::Packet packet) { output.put(packet); ++count; };
            // A desktop crop would record this solid magenta covering window.
            // Both game-only backends must retain the fixture counter instead.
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
            LONG64 publishedAfter=producer?producer->frames():0; encoder.drain(receive); output.finish();
            printf("Captured %u frames; fresh %llu; output %ux%u; fixture fully occluded\n",count,desktop.testFreshFrames(),desktop.width,desktop.height);
            if(producer) printf("Producer publications during capture: %lld (before=%lld, after=%lld)\n",publishedAfter-publishedBefore,publishedBefore,publishedAfter);
            else if(windowCopy) { noHelper(); printf("Window-copy backend used without a game helper\n"); }
            else printf("Automatic fallback used %s after a direct-helper attempt\n",expectedBorderless?"border-free Windows capture":"window copy");
            if(count<150) throw std::runtime_error("Too few encoded frames in six-second fixture capture");
        }
        if(autoFallback) {
            auto began=GetTickCount64(); native::Desktop restarted(cfg);
            if(restarted.testWindowCopy()!=expectedWindowCopy || restarted.testBorderlessCapture()!=expectedBorderless) throw std::runtime_error("Automatic fallback restart changed backend");
            printf("Automatic compatibility restart initialized in %llu ms\n",GetTickCount64()-began);
        }
        timeEndPeriod(1); CoUninitialize(); return 0;
    } catch(const std::exception& e) { fprintf(stderr,"Game capture test: %s\n",e.what()); timeEndPeriod(1); CoUninitialize(); return 1; }
}
