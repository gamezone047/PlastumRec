#include "../src/native_capture.hpp"
#include <iostream>
#include <thread>
int wmain(int argc,wchar_t** argv) {
    if(argc<2) { std::cerr<<"Usage: NativeSmoke output.mp4 [fps] [resolution index] [microphone 0/1] [seconds]\n"; return 2; }
    HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED); HRESULT mf=MFStartup(MF_VERSION);
    try {
        native::check(com,"COM"); native::check(mf,"Media Foundation");
        Settings cfg; cfg.fps=argc>2?_wtoi(argv[2]):30; cfg.resolution=argc>3?_wtoi(argv[3]):1; cfg.microphone=argc>4 && _wtoi(argv[4])!=0;
        cfg.systemAudio=argc>6?_wtoi(argv[6])!=0:true;
        int seconds=argc>5?_wtoi(argv[5]):6;
        if(cfg.microphone) { auto m=native::listMicrophones(); if(m.empty()) throw std::runtime_error("No microphone detected"); cfg.micId=m.front().id; }
        std::vector<native::Packet> packets;
        std::vector<int16_t> tone(48000*2*seconds);
        HWAVEOUT player=nullptr; WAVEHDR header{};
        if(argc>7 && _wtoi(argv[7])) {
            for(size_t i=0;i<tone.size()/2;++i) tone[i*2]=tone[i*2+1]=(int16_t)(4000*std::sin(2*3.141592653589793*997*i/48000));
            WAVEFORMATEX f{}; f.wFormatTag=WAVE_FORMAT_PCM; f.nChannels=2; f.nSamplesPerSec=48000; f.wBitsPerSample=16; f.nBlockAlign=4; f.nAvgBytesPerSec=192000;
            if(waveOutOpen(&player,WAVE_MAPPER,&f,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR) throw std::runtime_error("Cannot play loopback verification tone");
            header.lpData=(LPSTR)tone.data(); header.dwBufferLength=(DWORD)(tone.size()*2);
            waveOutPrepareHeader(player,&header,sizeof(header));
        }
        {
            native::Pipeline pipeline(cfg,[&](native::Packet p){packets.push_back(std::move(p));});
            if(player) waveOutWrite(player,&header,sizeof(header));
            std::wcout<<L"Encoder: "<<pipeline.encoderName<<L"; "<<pipeline.width()<<L"x"<<pipeline.height()<<L"; "<<cfg.fps<<L" FPS; mic "<<cfg.microphone<<std::endl;
            int64_t end=native::clockTime()+seconds*native::second;
            while(native::clockTime()<end) { pipeline.tick(); Sleep(1); } pipeline.finish();
            native::Mp4 output(argv[1],(int)pipeline.width(),(int)pipeline.height(),cfg.fps,cfg.microphone||cfg.systemAudio);
            for(const auto& packet:packets) output.put(packet); output.finish();
        }
        if(player) {waveOutReset(player);waveOutUnprepareHeader(player,&header,sizeof(header));waveOutClose(player);}
        size_t video=0,audio=0,keys=0; for(auto& p:packets) { if(p.audio) ++audio; else { ++video; if(p.key) ++keys; } }
        std::cout<<"Video frames: "<<video<<"; audio packets: "<<audio<<"; keyframes: "<<keys<<std::endl;
        if(video<2 || !keys || ((cfg.microphone||cfg.systemAudio) && !audio)) throw std::runtime_error("Missing encoded media");
        MFShutdown(); CoUninitialize(); return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<std::endl; MFShutdown(); CoUninitialize(); return 1; }
}
