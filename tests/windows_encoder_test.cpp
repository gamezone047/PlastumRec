#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <iostream>

namespace {
void require(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
void run(const std::filesystem::path& output,bool gpu,bool rejectSetup=false) {
    Settings settings; settings.encoder=0; settings.fps=30; settings.resolution=1;
    settings.microphone=settings.systemAudio=false;
    native::Desktop desktop(settings); desktop.testSolid(0xff000000);
    native::Mp4 file(output,desktop.width,desktop.height,settings.fps,false);
    unsigned packets=0,keys=0,waits=0;
    int64_t previous=-1,encodeTicks=0;
    native::WindowsVideo encoder;
    if(rejectSetup) encoder.testRejectGpuSetup();
    encoder.init(desktop,settings,[&](native::Packet packet) {
        require(packet.time>previous,"Windows encoder output timestamps are not increasing"); previous=packet.time;
        file.put(packet); ++packets; if(packet.key) ++keys;
    },gpu);
    if(rejectSetup) require(!encoder.testGpuInput(),"Rejected GPU setup did not fall back to memory input");
    else if(gpu) require(encoder.testGpuInput(),"GPU-capable Windows encoder was not selected on this test system");
    else require(!encoder.testGpuInput(),"Forced memory input still selected GPU samples");
    auto began=native::clockTime();
    for(unsigned frame=0;frame<120;++frame) {
        auto deadline=native::clockTime()+10*native::second;
        while(!encoder.ready()) {
            require(native::clockTime()<deadline,"Windows encoder input pool did not become ready");
            ++waits; Sleep(1);
        }
        if(frame%10==0) desktop.testSolid((frame/10)&1?0xffffffff:0xff000000);
        require(desktop.frame(),"Synthetic Windows encoder image unavailable");
        auto start=native::clockTime(); encoder.encode(desktop,int64_t(frame)*native::second/settings.fps,settings.fps,frame%60==0);
        encodeTicks+=native::clockTime()-start; encoder.poll();
    }
    encoder.drain(); file.finish();
    require(packets==120,"Windows encoder did not drain all submitted frames");
    require(keys>=2,"Windows encoder did not honor requested keyframes");
    std::cout<<"PASS: Windows encoder "<<(rejectSetup?"rejected GPU -> memory":gpu?"GPU":"memory")<<" input; 120 frames; keys="<<keys
        <<"; pool waits="<<waits<<"; submit ms/frame="<<double(encodeTicks)/120/10000
        <<"; elapsed ms="<<double(native::clockTime()-began)/10000<<std::endl;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=4 && !(argc==3 && std::wstring(argv[1])==L"--fallback-only")) {
        std::cerr<<"Usage: WindowsEncoderTest gpu.mp4 memory.mp4 fallback.mp4 | --fallback-only fallback.mp4\n"; return 2;
    }
    bool com=false,mf=false;
    try {
        native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Initialize encoder test COM"); com=true;
        native::check(MFStartup(MF_VERSION),"Initialize encoder test media"); mf=true;
        if(argc==3) run(argv[2],true,true);
        else { run(argv[1],true); run(argv[2],false); run(argv[3],true,true); }
        MFShutdown(); CoUninitialize(); return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<std::endl; if(mf) MFShutdown(); if(com) CoUninitialize(); return 1; }
}
