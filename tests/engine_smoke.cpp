#include "../src/native_capture.hpp"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <iostream>
#include <atomic>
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
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    Settings s; s.folder=argv[1]; s.seconds=6; s.resolution=1;
    std::filesystem::create_directories(s.folder);
    Engine engine(s);
    try {
        engine.send(REPLAY); Sleep(1500);
        require(!running && !buffered && std::filesystem::is_empty(s.folder),"Arming replay captured or wrote files");
        Settings fresh=s; fresh.fps=60; fresh.microphone=false;
        fresh.micId=L"deliberately-invalid-microphone-id";
        engine.send(RECORD,fresh); Sleep(4500);
        fresh.seconds=8; engine.send(APPLY,fresh); Sleep(5000);
        require(running && buffered && !failed,"Replay did not start");
        require(std::filesystem::is_empty(s.folder),"Replay wrote an unsolicited file");
        engine.send(SAVE); Sleep(1500);
        require(saves==1 && running && !failed,"First save interrupted capture");
        require(firstSavedSeconds>6.0,"Changing replay duration unexpectedly reset history");
        Sleep(2000);
        engine.send(STOP); Sleep(1000);
        require(!running && buffered,"Stop did not preserve replay");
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
        engine.send(-1);
        std::cout<<"Engine replay arming, start, rolling limit, stop, saved snapshot and manual mode passed\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;engine.send(-1);return 1;}
}
