#include "../src/native_capture.hpp"
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <iostream>
#include <tlhelp32.h>
#include <psapi.h>
#pragma comment(lib,"psapi.lib")
using namespace std::chrono_literals;
constexpr UINT WM_EXITREADY=WM_APP+2;
enum {RECORD=101,STOP,SAVE,REPLAY,APPLY};
HWND windowHandle=nullptr;
std::atomic<bool> running{false},buffered{false},failed{false};
std::atomic<int> saves{0};
std::atomic<double> savedSeconds{0};
std::atomic<double> savedTotal{0};
std::atomic<int64_t> savedEnd{0};
std::atomic<bool> overlaps{false};
std::wstring wide(const std::string& value) { return {value.begin(),value.end()}; }
std::wstring stamp() { return std::to_wstring(GetTickCount64()); }
void report(std::wstring text,bool recording=false,bool=false,bool=false,bool buffer=false) {
    running=recording; buffered=buffer;
    if(text.find(L"Error:")==0 || text.find(L"Replay save failed:")==0) failed=true;
    std::wcout<<text<<std::endl;
}
void notifyReplaySaved(double seconds,int64_t start,int64_t end) {
    if(start<savedEnd.exchange(end)) overlaps=true;
    savedSeconds=seconds; savedTotal=savedTotal.load()+seconds; ++saves;
}
#include "../src/native_engine.hpp"
namespace {
void require(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
struct Target { DWORD pid=0; HWND window=nullptr; };
BOOL CALLBACK findFixture(HWND window,LPARAM value) {
    auto& target=*reinterpret_cast<Target*>(value); DWORD pid=0; GetWindowThreadProcessId(window,&pid);
    wchar_t cls[80]{}; GetClassNameW(window,cls,80);
    if(pid==target.pid && IsWindowVisible(window) && wcscmp(cls,L"PlastumRecGameFixture")==0) { target.window=window; return FALSE; }
    return TRUE;
}
template<class Predicate> void waitUntil(Predicate predicate,unsigned milliseconds,const char* message) {
    auto until=GetTickCount64()+milliseconds;
    while(!predicate() && !failed && GetTickCount64()<until) Sleep(20);
    require(!failed && predicate(),message);
}
uintptr_t helperModule(DWORD pid,unsigned& count) {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
    require(snapshot!=INVALID_HANDLE_VALUE,"Cannot inspect fixture helper modules");
    MODULEENTRY32W entry{}; entry.dwSize=sizeof(entry); uintptr_t found=0; count=0;
    if(Module32FirstW(snapshot,&entry)) do {
        std::wstring name=entry.szModule;
        if(name.find(L"PlastumRecCapture")!=std::wstring::npos || name.find(L"plastumrec-capture")!=std::wstring::npos) { found=reinterpret_cast<uintptr_t>(entry.modBaseAddr); ++count; }
    } while(Module32NextW(snapshot,&entry));
    CloseHandle(snapshot); return found;
}
}
int wmain(int argc,wchar_t** argv) {
    bool windowCopy=argc==5 && wcscmp(argv[4],L"--window-copy")==0;
    if(argc!=4 && !windowCopy) { std::cerr<<"Usage: GameLifecycle fixture-pid output-directory close|resize|soak|brightness|brightness-manual [--window-copy]\n"; return 2; }
    Target target; target.pid=wcstoul(argv[1],nullptr,10); EnumWindows(findFixture,reinterpret_cast<LPARAM>(&target));
    if(!target.pid || !target.window) { std::cerr<<"PID must own our visible game fixture\n"; return 2; }
    bool resize=wcscmp(argv[3],L"resize")==0;
    bool soak=wcscmp(argv[3],L"soak")==0;
    bool brightness=wcscmp(argv[3],L"brightness")==0;
    bool brightnessManual=wcscmp(argv[3],L"brightness-manual")==0;
    if(!resize && !soak && !brightness && !brightnessManual && wcscmp(argv[3],L"close")!=0) return 2;
    Settings cfg; cfg.folder=std::filesystem::absolute(argv[2]); std::filesystem::create_directories(cfg.folder);
    SetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",cfg.folder.c_str());
    cfg.seconds=brightness?15:soak?(windowCopy?10:30):8; cfg.fps=60; cfg.resolution=0; cfg.encoder=1; cfg.systemAudio=cfg.microphone=false;
    cfg.replayMode=!brightnessManual; cfg.gameCapture=true; cfg.gameWindow=target.window; cfg.forceWindowCopy=windowCopy;
    Engine engine(cfg);
    try {
        if(soak) {
            RECT client{}; GetClientRect(target.window,&client);
            require(client.right==1920 && client.bottom==1080,"Soak fixture must run at native 1920x1080");
            engine.send(RECORD,cfg); waitUntil([] { return running.load(); },15000,"Replay soak did not start");
            auto began=GetTickCount64(); SIZE_T minPrivate=SIZE_MAX,maxPrivate=0; DWORD minHandles=MAXDWORD,maxHandles=0,minGdi=MAXDWORD,maxGdi=0;
            unsigned duration=windowCopy?30:120,step=windowCopy?5:10,saveEvery=windowCopy?10:30;
            for(unsigned elapsed=step;elapsed<=duration;elapsed+=step) {
                while(GetTickCount64()-began<elapsed*1000ull && running && !failed) Sleep(50);
                require(running && !failed,"Replay capture stopped during the bounded soak");
                if(elapsed%saveEvery==0) {
                    int expected=saves.load()+1; engine.send(SAVE);
                    waitUntil([expected] { return saves.load()==expected; },8000,"Periodic soak replay save failed");
                    require(!overlaps,"Periodic saved replay intervals overlap");
                }
                PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb=sizeof(memory);
                require(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))!=FALSE,"Read soak memory counters");
                DWORD handles=0; require(GetProcessHandleCount(GetCurrentProcess(),&handles)!=FALSE,"Read soak handle count");
                DWORD gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
                if(elapsed>=saveEvery) { minPrivate=std::min(minPrivate,memory.PrivateUsage); maxPrivate=std::max(maxPrivate,memory.PrivateUsage); minHandles=std::min(minHandles,handles); maxHandles=std::max(maxHandles,handles); minGdi=std::min(minGdi,gdi); maxGdi=std::max(maxGdi,gdi); }
                std::cout<<"SOAK elapsed="<<elapsed<<" privateBytes="<<memory.PrivateUsage<<" handles="<<handles<<" gdi="<<gdi<<" savedClips="<<saves<<std::endl;
            }
            engine.send(STOP); waitUntil([] { return !running.load(); },5000,"Replay soak did not stop");
            require(saves==int(duration/saveEvery) && savedTotal>(windowCopy?20:100) && !overlaps,"Soak did not save substantial unique replay clips");
            require(maxPrivate-minPrivate<32ull*1024*1024,"Recorder private memory grew more than 32 MiB after warmup");
            require(maxHandles-minHandles<=16,"Recorder handles kept growing during the soak");
            require(maxGdi-minGdi<=8,"Recorder GDI resources kept growing during the soak");
            if(windowCopy) { unsigned helpers=0; helperModule(target.pid,helpers); require(helpers==0,"Window-copy soak loaded a game helper"); }
            std::cout<<"PASS: "<<duration<<"-second native1080p60 replay soak; "<<saves<<" unique clips, total="<<savedTotal<<" seconds; private-range="<<(maxPrivate-minPrivate)<<" bytes; handle-range="<<(maxHandles-minHandles)<<"; gdi-range="<<(maxGdi-minGdi)<<std::endl;
            engine.send(-1); return 0;
        }
        engine.send(RECORD,cfg); waitUntil([] { return running.load(); },15000,"Replay did not start"); Sleep(3000);
        unsigned helpers=0; uintptr_t first=helperModule(target.pid,helpers);
        require(windowCopy?helpers==0:bool(first && helpers==1),"Wrong helper count for the selected capture backend");
        if(brightnessManual) {
            cfg.brightness=50; engine.send(APPLY,cfg); Sleep(3000);
            require(running && !failed,"Live brightness stopped manual recording");
            engine.send(STOP); waitUntil([] { return !running.load(); },5000,"Manual brightness recording did not stop");
            unsigned clips=0; for(auto& entry:std::filesystem::directory_iterator(cfg.folder)) if(entry.path().extension()==L".mp4") ++clips;
            require(clips==1,"Live brightness split manual recording into multiple files");
            std::cout<<"PASS: live brightness retained one continuous manual recording\n";
            engine.send(-1); return 0;
        }
        if(brightness) {
            cfg.brightness=50; engine.send(APPLY,cfg); Sleep(3000);
            require(running && !failed,"Live brightness change stopped capture");
            engine.send(SAVE); waitUntil([] { return saves.load()==1; },5000,"First brightness replay save failed");
            require(savedSeconds>5.0,"Brightness change restarted capture or discarded earlier replay");
            cfg.brightness=150; engine.send(APPLY,cfg); Sleep(3000);
            require(running && !failed,"Second brightness change stopped capture");
            engine.send(SAVE); waitUntil([] { return saves.load()==2; },5000,"Second brightness replay save failed");
            require(savedSeconds>2 && !overlaps,"Live brightness replay intervals overlapped or were lost");
            engine.send(STOP); waitUntil([] { return !running.load(); },5000,"Brightness capture did not stop");
            std::cout<<"PASS: live brightness changes retained earlier replay and saved two unique intervals totaling "<<savedTotal<<" seconds\n";
            engine.send(-1); return 0;
        }
        engine.send(STOP); waitUntil([] { return !running.load(); },5000,"First stop timed out");
        require(buffered && !failed,"Stop discarded the replay");
        unsigned stoppedHelpers=0; require(helperModule(target.pid,stoppedHelpers)==first && stoppedHelpers==(windowCopy?0u:1u),"Stop changed the expected helper state");
        engine.send(RECORD,cfg); waitUntil([] { return running.load(); },15000,"Replay restart failed"); Sleep(3000);
        unsigned restartedHelpers=0; require(helperModule(target.pid,restartedHelpers)==first && restartedHelpers==(windowCopy?0u:1u),"Restart changed the expected helper state");
        if(resize) {
            RECT bounds{}; GetWindowRect(target.window,&bounds);
            require(SetWindowPos(target.window,nullptr,bounds.left,bounds.top,bounds.right-bounds.left+160,bounds.bottom-bounds.top+90,SWP_NOACTIVATE|SWP_NOZORDER)!=FALSE,"Resize our fixture");
        } else require(PostMessageW(target.window,WM_CLOSE,0,0)!=FALSE,"Close our fixture");
        waitUntil([] { return !running.load(); },8000,"Source end did not stop capture");
        require(buffered && !failed,"Source end discarded the replay or reported an error");
        engine.send(SAVE); waitUntil([] { return saves.load()==1; },8000,"Saved replay was unavailable after source end");
        require(savedSeconds>1.5 && !buffered,"Stopped replay duration is too short or was not consumed");
        unsigned clips=0; for(auto& entry:std::filesystem::directory_iterator(cfg.folder)) if(entry.path().extension()==L".mp4") { require(entry.file_size()>0,"Replay file was empty"); ++clips; }
        require(clips==1,"Lifecycle must produce exactly one requested replay file");
        std::cout<<"PASS: stop/restart "<<(windowCopy?"used window copy without a helper":"reused one helper")<<"; "<<(resize?"resize":"close")<<" stopped capture and preserved "<<savedSeconds<<" seconds for Save\n";
        engine.send(-1); return 0;
    } catch(const std::exception& e) { std::cerr<<"Game lifecycle test: "<<e.what()<<std::endl; engine.send(-1); return 1; }
}
