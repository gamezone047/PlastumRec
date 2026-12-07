#pragma once
#include "native_capture.hpp"
#include <future>
#include "fps_overlay.hpp"

struct Command { int action; Settings cfg; };
// Interruptible high-resolution pacing, with a fallback for older Windows.
// Commands always wake the worker immediately; no permanent 1 ms polling loop.
class CaptureWake {
    HANDLE command=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_ALL_ACCESS);
public:
    CaptureWake() {
        if(!command) { if(timer) CloseHandle(timer); throw std::runtime_error("Cannot create recording wake event"); }
        if(!timer) timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
    }
    ~CaptureWake() { if(timer) CloseHandle(timer); CloseHandle(command); }
    void signal() { SetEvent(command); }
    void wait(int64_t ticks) {
        LARGE_INTEGER due{}; due.QuadPart=-ticks;
        if(timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)) {
            HANDLE handles[]{command,timer}; WaitForMultipleObjects(2,handles,FALSE,INFINITE);
        } else WaitForSingleObject(command,DWORD((ticks+9999)/10000));
    }
};
class Engine {
    std::mutex mutex; std::deque<Command> queue; CaptureWake wake; std::thread worker;
    Settings cfg; std::unique_ptr<native::Pipeline> capture; std::unique_ptr<native::Mp4> recordingFile;
    std::deque<native::Packet> video,audio;
    bool replay=false,recording=false,waitingKey=false,ramLimited=false;
    int64_t recordStart=0; size_t bufferedBytes=0;
    static constexpr size_t memoryLimit=512ull*1024*1024;
    std::filesystem::path recordingPath;
    struct SavedReplay { std::filesystem::path path; double seconds; int64_t start,finish; uint64_t generation; };
    std::future<SavedReplay> exportJob;
    unsigned serial=0;
    int bufferWidth=0,bufferHeight=0;
    int64_t replayFloor=0;
    uint64_t generation=0;
    void publish(std::wstring text) { report(std::move(text),recording,replay,false,!video.empty()); }
    std::filesystem::path outputPath(const wchar_t* prefix) {
        if(!std::filesystem::exists(cfg.folder)) std::filesystem::create_directories(cfg.folder);
        if(std::filesystem::space(cfg.folder).available<64ull*1024*1024) throw std::runtime_error("Not enough space in the save folder.");
        return cfg.folder/(std::wstring(prefix)+L"_"+stamp()+L"_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(++serial)+L".mp4");
    }
    std::wstring state() const {
        auto s=std::wstring(recording?(replay?L"Replay capturing in RAM":L"Recording"):replay?(video.empty()?L"Replay armed - press Start":L"Replay stopped - Save replay or Start again"):L"Ready");
        if(capture) { if(!capture->sourceName().empty()) s+=L" | "+capture->sourceName(); s+=L" | "+capture->frameRate(); }
        s+=cfg.systemAudio?L" | System on":L" | System off";
        s+=cfg.microphone?L" | Mic on":L" | Mic off";
        if(ramLimited) s+=L" | Replay shortened: 512 MB limit";
        return s;
    }
    void trim() {
        if(video.empty()) {
            // A paused or unavailable source can delay its first image. Keep
            // only a short audio lead-in while waiting, never an unbounded ring.
            while(audio.size()>1 && audio.back().time-audio.front().time>2*native::second) {
                bufferedBytes-=audio.front().data->size(); audio.pop_front();
            }
            return;
        }
        int64_t cutoff=video.back().time-int64_t(cfg.seconds)*native::second;
        for(;;) {
            size_t next=1; while(next<video.size() && !video[next].key) ++next;
            if(next>=video.size()) break;
            bool timeExpired=video[next].time<=cutoff;
            if(!timeExpired && bufferedBytes<=memoryLimit) break;
            if(!timeExpired) ramLimited=true;
            int64_t first=video[next].time;
            while(next--) { bufferedBytes-=video.front().data->size(); video.pop_front(); }
            while(!audio.empty() && audio.front().time<first) { bufferedBytes-=audio.front().data->size(); audio.pop_front(); }
        }
    }
    void accept(native::Packet packet) {
        if(packet.audio) {
            bufferedBytes+=packet.data->size(); audio.push_back(packet);
            if(recordingFile && packet.time>=recordStart) recordingFile->put(packet);
        } else {
            if(!video.empty()) video.back().duration=packet.time-video.back().time;
            bufferedBytes+=packet.data->size(); video.push_back(packet);
            if(waitingKey && packet.key) {
                recordingFile=std::make_unique<native::Mp4>(recordingPath,(int)capture->width(),(int)capture->height(),cfg.fps,cfg.microphone||cfg.systemAudio);
                recordStart=packet.time; waitingKey=false;
                for(const auto& a:audio) if(a.time>=recordStart) recordingFile->put(a);
            }
            if(recordingFile && packet.time>=recordStart) recordingFile->put(packet);
        }
        trim();
    }
    void startCapture() {
        if(capture) return;
        video.clear(); audio.clear(); bufferedBytes=0; ramLimited=false;
        replayFloor=0; ++generation;
        capture=std::make_unique<native::Pipeline>(cfg,[this](native::Packet packet){accept(std::move(packet));});
        bufferWidth=(int)capture->width(); bufferHeight=(int)capture->height();
    }
    void endCapture(bool keepBuffer=false) {
        if(capture) { capture->finish(); capture.reset(); }
        if(!keepBuffer) { video.clear(); audio.clear(); bufferedBytes=0; }
    }
    void stopRecording(bool quiet=false) {
        if(!recording) return;
        endCapture(replay);
        if(recordingFile) { recordingFile->finish(); recordingFile.reset(); }
        bool hadFrame=!waitingKey; waitingKey=false; recording=false;
        if(!quiet) publish(replay?state():hadFrame?L"Saved "+recordingPath.filename().wstring()+L" | "+state():L"Recording stopped before a frame was available.");
    }
    void saveReplay() {
        if(!replay) throw std::runtime_error("Enable replay mode before saving replay.");
        if(exportJob.valid()) throw std::runtime_error("A replay is already being saved. Wait for it to finish.");
        if(video.empty()) throw std::runtime_error("Replay is warming up; wait for the first keyframe.");
        int64_t cutoff=std::max(replayFloor,video.back().time+video.back().duration-int64_t(cfg.seconds)*native::second); size_t begin=0;
        // Start on a keyframe within the requested interval, never before it.
        while(begin<video.size() && (!video[begin].key || video[begin].time<cutoff)) ++begin;
        if(begin==video.size()) throw std::runtime_error("Wait for a replay keyframe.");
        int64_t start=video[begin].time,finish=video.back().time+video.back().duration;
        std::vector<native::Packet> packets(video.begin()+begin,video.end());
        for(const auto& a:audio) if(a.time>=start && a.time<finish) packets.push_back(a);
        std::stable_sort(packets.begin(),packets.end(),[](const auto& a,const auto& b){return a.time<b.time;});
        auto path=outputPath(L"Replay"); int width=bufferWidth,height=bufferHeight,fps=cfg.fps; bool mic=cfg.microphone||cfg.systemAudio;
        auto savedGeneration=generation;
        if(capture) capture->keyframe();
        exportJob=std::async(std::launch::async,[packets=std::move(packets),path,width,height,fps,mic,start,finish,savedGeneration] {
            native::Mp4 file(path,width,height,fps,mic);
            for(const auto& p:packets) file.put(p);
            file.finish(); return SavedReplay{path,double(finish-start)/native::second,start,finish,savedGeneration};
        });
        publish(L"Saving replay from memory...");
    }
    void handle(const Command& c) {
        if(c.action==APPLY) {
            bool restart=cfg.fps!=c.cfg.fps || cfg.resolution!=c.cfg.resolution || cfg.quality!=c.cfg.quality || cfg.encoder!=c.cfg.encoder || cfg.microphone!=c.cfg.microphone || cfg.systemAudio!=c.cfg.systemAudio || ((cfg.microphone || c.cfg.microphone) && cfg.micId!=c.cfg.micId);
            bool resume=recording;
            if(restart && recording) stopRecording(true);
            cfg=c.cfg;
            if(restart) {
                ++generation; replayFloor=0; video.clear(); audio.clear(); bufferedBytes=0;
                if(resume) {
                    startCapture();
                    if(!replay) { recordingPath=outputPath(L"Recording"); waitingKey=true; }
                    recording=true; capture->keyframe();
                }
            } else {
                // Brightness changes affect only newly captured frames. They
                // neither split a manual file nor discard buffered replay.
                if(capture) capture->setBrightness(cfg.brightness);
                trim();
            }
            publish(restart && resume?(replay?L"Live settings applied - replay buffer restarted | ":L"Live settings applied - continuing in a new MP4 | ")+state():L"Settings saved | "+state());
        }
        else if(c.action==REPLAY) {
            bool resume=recording; if(resume) stopRecording(true);
            replay=!replay; ++generation; replayFloor=0; video.clear(); audio.clear(); bufferedBytes=0;
            if(resume) handle(Command{RECORD,cfg}); else publish(state());
        } else if(c.action==RECORD && !recording) {
            if(!c.cfg.folder.empty()) cfg=c.cfg;
            startCapture();
            if(!replay) { recordingPath=outputPath(L"Recording"); waitingKey=true; }
            recording=true; capture->keyframe(); publish(state());
        } else if(c.action==STOP) stopRecording();
        else if(c.action==SAVE) saveReplay();
    }
    void run() {
        HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED); HRESULT mf=MFStartup(MF_VERSION);
        bool quit=false,exitFailed=false; int64_t lastStatus=0;
        while(!quit) {
            Command c{}; bool has=false;
            { std::lock_guard<std::mutex> lock(mutex); if(!queue.empty()) { c=queue.front(); queue.pop_front(); has=true; } }
            if(!has) {
                wake.wait(capture?capture->waitTime():native::second/10);
                std::lock_guard<std::mutex> lock(mutex);
                if(!queue.empty()) { c=queue.front(); queue.pop_front(); has=true; }
            }
            try {
                if(has && c.action==-1) {
                    quit=true;
                    stopRecording(); if(capture) endCapture();
                    if(exportJob.valid()) exportJob.get();
                } else {
                    native::check(com,"Initialize Windows recording thread"); native::check(mf,"Initialize Windows media services");
                    if(has) { handle(c); lastStatus=native::clockTime(); }
                    if(capture) capture->tick();
                    if(exportJob.valid() && exportJob.wait_for(0ms)==std::future_status::ready) {
                        try { auto saved=exportJob.get();
                            if(saved.generation==generation) {
                                replayFloor=std::max(replayFloor,saved.finish);
                                while(!video.empty() && video.front().time<replayFloor) { bufferedBytes-=video.front().data->size(); video.pop_front(); }
                                while(!audio.empty() && audio.front().time<replayFloor) { bufferedBytes-=audio.front().data->size(); audio.pop_front(); }
                            }
                            publish(L"Saved "+saved.path.filename().wstring()+L" | "+state()); notifyReplaySaved(saved.seconds,saved.start,saved.finish); }
                        catch(const std::exception& e) { publish(L"Replay save failed: "+wide(e.what())); }
                        lastStatus=native::clockTime();
                    }
                    if(capture && native::clockTime()-lastStatus>5*native::second) { publish(state()); lastStatus=native::clockTime(); }
                }
            } catch(const gamecapture::SourceEnded& e) {
                // Closing/resizing the source must not discard the replay the
                // user was about to save. Drain completed frames and finalize.
                try { stopRecording(true); }
                catch(...) {
                    capture.reset();
                    if(recordingFile) { try { recordingFile->finish(); } catch(...) {} recordingFile.reset(); }
                    recording=false; waitingKey=false;
                }
                publish(wide(e.what())+L" | "+state()); lastStatus=native::clockTime();
            } catch(const std::exception& e) {
                if(quit) exitFailed=true;
                // A failed replay export does not stop the live capture.
                if(!(has && c.action==SAVE)) {
                    capture.reset();
                    if(recordingFile) { try { recordingFile->finish(); } catch(...) {} recordingFile.reset(); }
                    recording=false; waitingKey=false; video.clear(); audio.clear(); bufferedBytes=0;
                }
                publish(L"Error: "+wide(e.what())); lastStatus=native::clockTime();
            }
        }
        if(SUCCEEDED(mf)) MFShutdown(); if(SUCCEEDED(com)) CoUninitialize();
        PostMessageW(windowHandle,WM_EXITREADY,exitFailed?1:0,0);
    }
public:
    Engine(Settings s):cfg(std::move(s)) { replay=cfg.replayMode; worker=std::thread([this]{run();}); }
    ~Engine() { if(worker.joinable()) worker.join(); }
    void send(int action,Settings s={}) { { std::lock_guard<std::mutex> lock(mutex); queue.push_back({action,std::move(s)}); } wake.signal(); }
};
