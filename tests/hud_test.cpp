#include <windows.h>
#include <commctrl.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include "../src/fps_overlay.hpp"
#include "../src/save_toast.hpp"

namespace {
void require(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
struct Counts { unsigned positions=0,paints=0,activations=0; };
LRESULT CALLBACK countMessages(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto& count=*reinterpret_cast<Counts*>(data);
    if(message==WM_WINDOWPOSCHANGED) ++count.positions;
    if(message==WM_PAINT) ++count.paints;
    if(message==WM_ACTIVATE && LOWORD(wp)!=WA_INACTIVE) ++count.activations;
    return DefSubclassProc(window,message,wp,lp);
}
void pump() {
    MSG message{};
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
}
void pumpUntil(ULONGLONG deadline) { while(GetTickCount64()<deadline) { pump(); Sleep(5); } pump(); }
void verifyStyles(HWND window) {
    auto style=GetWindowLongPtrW(window,GWL_EXSTYLE);
    constexpr LONG_PTR expected=WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW;
    require((style&expected)==expected,"HUD is missing a transparent/nonactivating overlay style");
    require(SendMessageW(window,WM_NCHITTEST,0,0)==HTTRANSPARENT,"HUD intercepts pointer hit tests");
    require(SendMessageW(window,WM_MOUSEACTIVATE,0,0)==MA_NOACTIVATE,"HUD can activate on a pointer click");
    require(GetActiveWindow()!=window && GetForegroundWindow()!=window,"HUD took activation or foreground focus");
}
void stableTicks(Counts& count,bool active) {
    UpdateWindow(fpsOverlay::window); pump(); ValidateRect(fpsOverlay::window,nullptr); count={};
    for(unsigned i=0;i<100;++i) fpsOverlay::tick(active);
    require(count.positions==0,"Unchanged recording state repeatedly repositions the HUD");
    require(!GetUpdateRect(fpsOverlay::window,nullptr,FALSE),"Unchanged recording state invalidates the HUD");
    pump(); require(count.paints==0,"Unchanged recording state repaints the HUD");
    require(count.activations==0,"Repeated HUD ticks activate a window");
}
}

int wmain() {
    // Isolation must happen before creating any windows or hooks. The desktop
    // is never made visible: this test deliberately has no SwitchDesktop call.
    HDESK original=GetThreadDesktop(GetCurrentThreadId());
    std::wstring name=L"PlastumRecHudTest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    HDESK isolated=CreateDesktopW(name.c_str(),nullptr,nullptr,0,DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS|DESKTOP_ENUMERATE,nullptr);
    if(!isolated) { std::cerr<<"Cannot create an inactive test desktop: "<<GetLastError()<<"; no HUD windows created\n"; return 2; }
    if(!SetThreadDesktop(isolated)) { auto error=GetLastError(); CloseDesktop(isolated); std::cerr<<"Cannot isolate HUD test desktop: "<<error<<"; no HUD windows created\n"; return 2; }
    int result=0;
    Counts indicator{},toast{};
    try {
        wchar_t currentName[256]{}; DWORD bytes=0;
        require(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,currentName,sizeof(currentName),&bytes)!=FALSE && name==currentName,"HUD test thread is not on its private desktop");
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES}; InitCommonControlsEx(&controls);
        fpsOverlay::create(GetModuleHandleW(nullptr)); require(fpsOverlay::window!=nullptr,"Recording HUD creation failed");
        require(!IsWindowVisible(fpsOverlay::window),"Recording HUD appears before capture starts");
        require(SetWindowSubclass(fpsOverlay::window,countMessages,1,reinterpret_cast<DWORD_PTR>(&indicator))!=FALSE,"Cannot observe recording HUD messages");
        fpsOverlay::tick(true); UpdateWindow(fpsOverlay::window); pump();
        require(IsWindowVisible(fpsOverlay::window),"Recording HUD did not appear when capture started"); verifyStyles(fpsOverlay::window);
        stableTicks(indicator,true);
        require(saveToast::textFor(12.34)==L"Replay saved · 00:12.3" && saveToast::textFor(59.96)==L"Replay saved · 01:00.0","Replay toast duration text is incorrect");
        saveToast::show(12.34); require(saveToast::window!=nullptr,"Replay toast creation failed");
        require(SetWindowSubclass(saveToast::window,countMessages,2,reinterpret_cast<DWORD_PTR>(&toast))!=FALSE,"Cannot observe replay toast messages");
        require(IsWindowVisible(saveToast::window),"Saved replay toast did not appear"); verifyStyles(saveToast::window);
        require(saveToast::message.find(L'\n')==std::wstring::npos,"Replay toast is not a compact single line");
        RECT rec{},saved{}; GetWindowRect(fpsOverlay::window,&rec); GetWindowRect(saveToast::window,&saved);
        require(saved.left==rec.right+12 && saved.top==rec.top && saved.bottom-saved.top==44,"Replay toast is not beside the recording HUD with the expected gap/alignment");
        RECT overlap{}; require(!IntersectRect(&overlap,&rec,&saved),"Replay toast overlaps the recording HUD");
        fpsOverlay::tick(false); require(!IsWindowVisible(fpsOverlay::window),"Recording HUD remains visible after Stop");
        RECT stopped{}; GetWindowRect(saveToast::window,&stopped); require(EqualRect(&saved,&stopped)!=FALSE,"Stopping capture moved the replay toast");
        stableTicks(indicator,false);
        saveToast::show(12.34); auto shownAt=GetTickCount64();
        require(!IsWindowVisible(fpsOverlay::window),"Saving a stopped replay re-shows the recording HUD");
        RECT second{}; GetWindowRect(saveToast::window,&second); require(EqualRect(&saved,&second)!=FALSE,"Stopped replay toast uses a different location");
        pumpUntil(shownAt+3200); require(IsWindowVisible(saveToast::window),"Replay toast hid before its display interval");
        while(IsWindowVisible(saveToast::window) && GetTickCount64()<shownAt+5000) { pump(); Sleep(5); }
        require(!IsWindowVisible(saveToast::window),"Replay toast did not auto-hide");
        require(indicator.activations==0 && toast.activations==0,"HUD activated while being shown or hidden");
        std::cout<<"PASS: inactive-desktop HUD placement, gap12, click-through/no activation, stable repeated ticks, stopped-replay anchor, and auto-hide in "<<GetTickCount64()-shownAt<<" ms\n";
    } catch(const std::exception& error) { std::cerr<<"HUD regression: "<<error.what()<<std::endl; result=1; }
    if(fpsOverlay::window) RemoveWindowSubclass(fpsOverlay::window,countMessages,1);
    if(saveToast::window) RemoveWindowSubclass(saveToast::window,countMessages,2);
    saveToast::destroy(); fpsOverlay::destroy();
    if(!SetThreadDesktop(original)) { std::cerr<<"Could not restore the test thread's original desktop after destroying HUD windows\n"; result=1; }
    if(!CloseDesktop(isolated)) { std::cerr<<"Could not close the private test desktop\n"; result=1; }
    return result;
}
