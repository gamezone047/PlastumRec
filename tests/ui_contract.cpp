// Tests this application's own hidden controls, without launching or touching
// the user's installed recorder, registering hotkeys, or starting capture.
#define wWinMain recorderEntry
#include "../src/main.cpp"
#undef wWinMain
#include <iostream>
void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
int wmain() {
    try {
        auto instance=GetModuleHandleW(nullptr); CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES}; InitCommonControlsEx(&cc);
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=wndProc; cls.lpszClassName=L"PlastumRecUiContract"; cls.hbrBackground=darkBackground; RegisterClassW(&cls);
        HWND h=CreateWindowW(cls.lpszClassName,L"Hidden UI contract",WS_OVERLAPPED,0,0,608,950,nullptr,nullptr,instance,nullptr);
        require(h!=nullptr,"UI creation failed");
        require(settings.systemAudio,"System audio default is off");
        require(!settings.prioritizeRecording && SendDlgItemMessageW(h,PRIORITIZE,BM_GETCHECK,0,0)==BST_UNCHECKED,"Priority must be opt-in");
        require(SendDlgItemMessageW(h,SYSTEMAUDIO,BM_GETCHECK,0,0)==BST_CHECKED,"System audio checkbox not selected");
        for(int i=0;i<3;++i) require(SendDlgItemMessageW(h,HKREC+i,HKM_GETHOTKEY,0,0)==MAKEWORD(VK_F9+i,0),"Wrong default hotkey");
        require(!IsWindowEnabled(GetDlgItem(h,SAVE)),"Save enabled at startup");
        require(GetDlgItem(h,APPLY)==nullptr,"Apply button still exists");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Manual recording",true,false,false,true});
        require(!IsWindowEnabled(GetDlgItem(h,SAVE)),"Save enabled during non-replay recording");
        for(int id:{REPLAY,FPS,RESOLUTION,MICROPHONE,SYSTEMAUDIO,DURATION,FOLDER}) require(IsWindowEnabled(GetDlgItem(h,id)),"Live setting control disabled during capture");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay recording",true,true,false,true});
        require(IsWindowEnabled(GetDlgItem(h,SAVE)),"Save unavailable during replay");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay stopped",false,true,false,true});
        require(IsWindowEnabled(GetDlgItem(h,SAVE)),"Save unavailable for stopped replay");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay armed",false,true,false,false});
        require(!IsWindowEnabled(GetDlgItem(h,SAVE)),"Save enabled with empty buffer");
        LOGBRUSH brush{}; GetObjectW(darkBackground,sizeof(brush),&brush); require(brush.lbColor==RGB(30,31,34),"Wrong dark background");
        require(saveToast::textFor(5.2333)==L"Replay saved\nDuration: 00:05.2","Wrong popup duration");
        require(saveToast::textFor(59.96)==L"Replay saved\nDuration: 01:00.0","Duration rounding failed");
        // Change visible controls without Apply while stale saved settings disagree.
        settings.fps=30; settings.microphone=true;
        SetDlgItemTextW(h,FOLDER,L"G:\\Codex\\Temp\\ui-contract-output");
        SendDlgItemMessageW(h,FPS,CB_SETCURSEL,2,0);
        SendDlgItemMessageW(h,MICROPHONE,BM_SETCHECK,BST_UNCHECKED,0);
        auto fresh=readSettings();
        require(fresh.fps==60 && !fresh.microphone,"Record snapshot uses stale FPS or microphone state");
        require(fresh.systemAudio,"Disabling microphone disabled system audio");
        fpsOverlay::create(instance,0);
        require(!IsWindowVisible(fpsOverlay::window),"Recording indicator visible while idle");
        fpsOverlay::tick(true); require(IsWindowVisible(fpsOverlay::window),"Recording indicator absent while recording");
        fpsOverlay::tick(false); require(!IsWindowVisible(fpsOverlay::window),"Recording indicator remains visible after Stop");
        fpsOverlay::destroy();
        configPath=L"G:\\Codex\\Temp\\plastumrec-v140-ui.ini";
        engine=std::make_unique<Engine>(fresh);
        for(int i=0;i<3;++i) SendDlgItemMessageW(h,HKREC+i,HKM_SETHOTKEY,MAKEWORD(VK_F21+i,HOTKEYF_CONTROL|HOTKEYF_ALT|HOTKEYF_SHIFT),0);
        SendDlgItemMessageW(h,FPS,CB_SETCURSEL,0,0);
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(FPS,CBN_SELCHANGE),(LPARAM)GetDlgItem(h,FPS));
        require(settings.fps==24,"Combo change did not automatically apply");
        SendDlgItemMessageW(h,SYSTEMAUDIO,BM_SETCHECK,BST_UNCHECKED,0);
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(SYSTEMAUDIO,BN_CLICKED),(LPARAM)GetDlgItem(h,SYSTEMAUDIO));
        require(!settings.systemAudio,"Audio checkbox did not automatically apply");
        SendDlgItemMessageW(h,PRIORITIZE,BM_SETCHECK,BST_CHECKED,0);
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(PRIORITIZE,BN_CLICKED),(LPARAM)GetDlgItem(h,PRIORITIZE));
        require(settings.prioritizeRecording && GetPrivateProfileIntW(L"Settings",L"PrioritizeRecording",0,configPath.c_str())==1,"Priority checkbox did not apply and persist");
        SetDlgItemTextW(h,DURATION,L"15");
        SendMessageW(h,WM_TIMER,2,0);
        require(settings.seconds==15 && GetPrivateProfileIntW(L"Settings",L"Seconds",0,configPath.c_str())==15,"Debounced field did not persist");
        SetDlgItemTextW(h,DURATION,L""); SendMessageW(h,WM_TIMER,2,0);
        require(settings.seconds==15,"Invalid partial edit changed active settings");
        engine->send(-1); engine.reset(); DestroyWindow(h); CoUninitialize();
        std::cout<<"UI contract passed: fresh 60 FPS/mic-off settings, rec visibility, F-key defaults and replay controls\n"; return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
}
