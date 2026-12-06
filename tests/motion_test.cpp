#define PLASTUMREC_TEST_PATTERN
#include "../src/native_capture.hpp"
#include <iostream>
// Known alternating images through the actual scaler and encoder. No visible
// window, desktop readback or diagnostic GPU scheduling change is required.
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    struct Runtime { Runtime() { native::check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM"); } ~Runtime() { CoUninitialize(); } } runtime;
    try {
        Settings cfg; cfg.fps=60; cfg.resolution=2; cfg.encoder=1; cfg.systemAudio=false;
        native::Desktop desktop(cfg); native::NvEncoder encoder; encoder.init(desktop,cfg);
        native::Mp4 output(argv[1],desktop.width,desktop.height,60,false);
        unsigned count=0;
        auto receive=[&](native::Packet packet){output.put(packet); ++count;};
        for(unsigned i=0;i<120;++i) {
            auto deadline=native::clockTime()+10*native::second;
            while(!encoder.ready()) {
                if(native::clockTime()>deadline) throw std::runtime_error("Encoder did not free a test slot");
                encoder.poll(receive); Sleep(1);
            }
            desktop.testFrame(i); if(!desktop.frame()) throw std::runtime_error("Missing test frame");
            encoder.encode(desktop,int64_t(i)*native::second/60,i%60==0); encoder.poll(receive);
        }
        encoder.drain(receive); output.finish();
        if(count!=120) throw std::runtime_error("Lost encoded test frames");
        std::cout<<"Encoded 120 alternating black/white frames; verify their decoded content.\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl; return 1;}
}
