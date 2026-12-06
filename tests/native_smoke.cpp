#include "../src/native_capture.hpp"
#include <iostream>
#include <thread>
int wmain(int argc,wchar_t** argv) {
    if(argc<2) { std::cerr<<"Usage: NativeSmoke output.mp4 [fps] [resolution index] [microphone 0/1] [seconds]\n"; return 2; }
    HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED); HRESULT mf=MFStartup(MF_VERSION);
    try {
        native::check(com,"COM"); native::check(mf,"Media Foundation");
        Settings cfg; cfg.fps=argc>2?_wtoi(argv[2]):30; cfg.resolution=argc>3?_wtoi(argv[3]):1; cfg.microphone=argc>4 && _wtoi(argv[4])!=0;
        int seconds=argc>5?_wtoi(argv[5]):6;
        if(cfg.microphone) { auto m=native::listMicrophones(); if(m.empty()) throw std::runtime_error("No microphone detected"); cfg.micId=m.front().id; }
        std::vector<native::Packet> packets;
        {
            native::Pipeline pipeline(cfg,[&](native::Packet p){packets.push_back(std::move(p));});
            std::wcout<<L"Encoder: "<<pipeline.encoderName<<L"; "<<pipeline.width()<<L"x"<<pipeline.height()<<L"; "<<cfg.fps<<L" FPS; mic "<<cfg.microphone<<std::endl;
            int64_t end=native::clockTime()+seconds*native::second;
            while(native::clockTime()<end) { pipeline.tick(); Sleep(1); } pipeline.finish();
            native::Mp4 output(argv[1],(int)pipeline.width(),(int)pipeline.height(),cfg.fps,cfg.microphone);
            for(const auto& packet:packets) output.put(packet); output.finish();
        }
        size_t video=0,audio=0,keys=0; for(auto& p:packets) { if(p.audio) ++audio; else { ++video; if(p.key) ++keys; } }
        std::cout<<"Video frames: "<<video<<"; audio packets: "<<audio<<"; keyframes: "<<keys<<std::endl;
        if(video<2 || !keys || (cfg.microphone && !audio)) throw std::runtime_error("Missing encoded media");
        MFShutdown(); CoUninitialize(); return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<std::endl; MFShutdown(); CoUninitialize(); return 1; }
}
