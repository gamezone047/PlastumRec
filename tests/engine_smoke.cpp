#include "../src/native_capture.hpp"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <iostream>
#include <atomic>
#include <psapi.h>
#include <io.h>
#pragma comment(lib,"psapi.lib")
using namespace std::chrono_literals;
constexpr UINT WM_EXITREADY=WM_APP+2;
enum {RECORD=101,STOP,SAVE,REPLAY,APPLY};
HWND windowHandle=nullptr;
std::atomic<bool> running{false},buffered{false},failed{false};
std::wstring wide(const std::string& s) {return {s.begin(),s.end()};}
std::wstring stamp(){return std::to_wstring(GetTickCount64());}
void report(std::wstring text,bool recording=false,bool=false,bool=false,bool buffer=false) {
    running=recording; buffered=buffer;
    if(text.find(L"Error:")==0) failed=true;
    std::wcout<<text<<std::endl;
}
std::atomic<int> saves{0};
std::atomic<double> firstSavedSeconds{0};
std::atomic<int64_t> previousEnd{0};
std::atomic<bool> overlap{false};
void notifyReplaySaved(double seconds,int64_t start,int64_t end) {
    if(start<previousEnd.load()) overlap=true;
    if(saves==0) firstSavedSeconds=seconds;
    previousEnd=end; ++saves;
    std::cout<<"Replay notification: "<<seconds<<" seconds, source interval ["<<start<<", "<<end<<")\n";
}
#include "../src/native_engine.hpp"
void require(bool ok,const char* s) {if(!ok) throw std::runtime_error(s);}
int gpuClass() {
    auto get=reinterpret_cast<LONG(WINAPI*)(HANDLE,int*)>(GetProcAddress(GetModuleHandleW(L"gdi32.dll"),"D3DKMTGetProcessSchedulingPriorityClass"));
    int value=-1; if(!get || get(GetCurrentProcess(),&value)!=0) return -1; return value;
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2 && argc!=3 && argc!=4) return 2;
    bool prioritize=false;
    if(argc==4) {
        prioritize=std::wstring(argv[3])==L"priority-on";
        if(!prioritize && std::wstring(argv[3])!=L"priority-off") return 2;
        std::filesystem::create_directories(argv[1]);
        auto log=std::filesystem::path(argv[1])/L"diagnostic.txt";
        FILE* file=nullptr; if(_wfreopen_s(&file,log.c_str(),L"w",stdout)!=0) return 3;
        _dup2(_fileno(stdout),_fileno(stderr));
    }
    Settings s; s.folder=argv[1]; s.seconds=6; s.resolution=1;
    s.prioritizeRecording=prioritize;
    int initialGpuClass=gpuClass(); DWORD initialCpuClass=GetPriorityClass(GetCurrentProcess());
    std::filesystem::create_directories(s.folder);
    Engine engine(s);
    try {
        if(argc==2) {
            { native::CaptureGpuPriority priority; priority.apply(false); require(gpuClass()==initialGpuClass,"Disabled option altered GPU priority");
              priority.apply(true); require(priority.active() && gpuClass()==5,"Opt-in GPU priority did not activate");
              priority.apply(true); priority.apply(false); require(gpuClass()==initialGpuClass,"Live disable failed to restore priority"); }
            try { native::CaptureGpuPriority priority; priority.apply(true); throw 1; } catch(int) {}
            require(gpuClass()==initialGpuClass && GetPriorityClass(GetCurrentProcess())==initialCpuClass,"Exception cleanup changed GPU or CPU priority");
        }
        // Optional real-time soak using the production ring, pacing and exports.
        // Unlike NativeSmoke, this never retains the entire session in RAM.
        if(argc>=3) {
            int duration=_wtoi(argv[2]); require(duration>=10,"Soak must run at least 10 seconds");
            s.seconds=30; s.fps=60; s.resolution=2; s.encoder=1;
            s.microphone=false; s.systemAudio=true;
            engine.send(REPLAY); engine.send(RECORD,s);
            for(int elapsed=0;elapsed<duration;elapsed+=10) {
                Sleep(10000); require(running && !failed,"Capture failed during soak");
                require(gpuClass()==(prioritize?5:initialGpuClass),"Capture GPU priority does not match the setting");
                PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb=sizeof(memory);
                require(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))!=FALSE,"Memory measurement failed");
                DWORD handles=0; GetProcessHandleCount(GetCurrentProcess(),&handles);
                std::cout<<"SOAK "<<elapsed+10<<" seconds; private bytes="<<memory.PrivateUsage<<"; handles="<<handles<<"; GDI="<<GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<<std::endl;
                if(elapsed==30 || elapsed+10>=duration) {
                    int previous=saves; engine.send(SAVE);
                    for(int i=0;i<100 && saves==previous && !failed;++i) Sleep(100);
                    require(saves==previous+1 && !failed && !overlap,"Soak export failed or overlapped");
                }
            }
            engine.send(STOP); Sleep(1000); require(!running && !failed,"Soak stop failed");
            require(gpuClass()==initialGpuClass && GetPriorityClass(GetCurrentProcess())==initialCpuClass,"Stop did not restore priority");
            engine.send(-1); std::cout<<"Soak passed\n"; return 0;
        }
        engine.send(REPLAY); Sleep(1500);
        require(!running && !buffered && std::filesystem::is_empty(s.folder),"Arming replay captured or wrote files");
        Settings fresh=s; fresh.fps=60; fresh.microphone=false;
        fresh.micId=L"deliberately-invalid-microphone-id";
        engine.send(RECORD,fresh); Sleep(4500);
        fresh.seconds=8; fresh.prioritizeRecording=true; engine.send(APPLY,fresh); Sleep(2500);
        require(gpuClass()==5,"Live priority enable failed");
        fresh.prioritizeRecording=false; engine.send(APPLY,fresh); Sleep(2500);
        require(gpuClass()==initialGpuClass,"Live priority disable failed");
        require(running && buffered && !failed,"Replay did not start");
        require(std::filesystem::is_empty(s.folder),"Replay wrote an unsolicited file");
        engine.send(SAVE); Sleep(1500);
        require(saves==1 && running && !failed,"First save interrupted capture");
        require(firstSavedSeconds>6.0,"Changing replay duration unexpectedly reset history");
        Sleep(2000);
        engine.send(STOP); Sleep(1000);
        require(!running && buffered,"Stop did not preserve replay");
        require(gpuClass()==initialGpuClass,"Stop did not restore original priority");
        engine.send(SAVE); Sleep(1500);
        require(!failed && saves==2 && !overlap,"Saved replay clips overlap or did not complete");
        require(!buffered,"Saved stopped replay was not consumed");
        engine.send(SAVE); Sleep(300);
        require(failed && saves==2,"Duplicate saved replay was allowed"); failed=false;
        engine.send(REPLAY); Sleep(300);
        require(!buffered,"Disabling replay did not clear buffer");
        engine.send(RECORD); Sleep(2500);
        engine.send(SAVE); Sleep(300);
        require(failed && running,"Save outside replay was not rejected without stopping recording");
        failed=false;
        Settings live=fresh; live.fps=30; live.systemAudio=false;
        engine.send(APPLY,live); Sleep(2500);
        require(running && !failed,"Live format/audio change stopped recording");
        engine.send(REPLAY); Sleep(1500);
        require(running && !failed,"Live replay mode switch stopped capture");
        engine.send(REPLAY); Sleep(1500);
        require(running && !failed,"Live manual mode switch stopped capture");
        engine.send(STOP); Sleep(1000);
        require(!failed && !running && !buffered,"Manual recording did not finalize");
        Settings invalid=fresh; invalid.prioritizeRecording=true; invalid.display=999;
        engine.send(RECORD,invalid); Sleep(1000);
        require(failed && !running && gpuClass()==initialGpuClass,"Capture startup failure did not restore priority");
        engine.send(-1);
        std::cout<<"Engine replay arming, start, rolling limit, stop, saved snapshot and manual mode passed\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;engine.send(-1);return 1;}
}
