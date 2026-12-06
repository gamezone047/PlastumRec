// Tests this application's own hidden controls, without launching or touching
// the user's installed recorder, registering hotkeys, or starting capture.
#define wWinMain recorderEntry
#include "../src/main.cpp"
#undef wWinMain
#include <iostream>
void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
void pumpUntil(const std::function<bool()>& done) {
    auto deadline=GetTickCount64()+10000;
    while(!done() && GetTickCount64()<deadline) {
        MSG msg; while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        Sleep(10);
    }
    require(done(),"UI command did not complete");
}
int wmain() {
    try {
        auto instance=GetModuleHandleW(nullptr); CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES}; InitCommonControlsEx(&cc);
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=wndProc; cls.lpszClassName=L"PlastumRecUiContract"; cls.hbrBackground=darkBackground; RegisterClassW(&cls);
        HWND h=CreateWindowW(cls.lpszClassName,L"Hidden UI contract",WS_OVERLAPPED,0,0,608,950,nullptr,nullptr,instance,nullptr);
        require(h!=nullptr,"UI creation failed");
        require(settings.systemAudio,"System audio default is off");
        for(int id:{PRIORITIZE,DISPLAY,CHECKUPDATE,STOP,HKSTOP,ENCODER}) require(GetDlgItem(h,id)==nullptr,"Removed control still exists");
        require(textOf(REPLAY)==L"Record mode selected","Wrong initial switch state");
        require(GetDlgItem(h,MODEBADGE)==nullptr,"Old mode badge still exists");
        require((GetWindowLongW(GetDlgItem(h,REPLAY),GWL_STYLE)&BS_TYPEMASK)==BS_OWNERDRAW,"Mode switch is still a checkbox");
        selectMode(false); require(!commandPending,"Selecting the current mode sent a command");
        require(textOf(RECORD)==L"●  Record" && captureAction(RECORD)==RECORD,"Idle Record button is incorrect");
        require(!(GetWindowLongW(GetDlgItem(h,SAVE),GWL_STYLE)&WS_VISIBLE),"Save should be hidden in Record mode");
        startupUpdateStarted=true;
        std::promise<updater::Result> checked; updateCheck=checked.get_future();
        updater::Result result; result.message="Up to date"; checked.set_value(result);
        pollUpdates(); pollUpdates(); require(!updateCheck.valid(),"Update check restarted after startup");
        require(SendDlgItemMessageW(h,SYSTEMAUDIO,BM_GETCHECK,0,0)==BST_CHECKED,"System audio checkbox not selected");
        for(int i=0;i<2;++i) require(SendDlgItemMessageW(h,hotkeyControls[i],HKM_GETHOTKEY,0,0)==MAKEWORD(VK_F9+hotkeyStorage[i],0),"Wrong default hotkey");
        require(!IsWindowEnabled(GetDlgItem(h,SAVE)),"Save enabled at startup");
        require(GetDlgItem(h,APPLY)==nullptr,"Apply button still exists");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Manual recording",true,false,false,true});
        require(!IsWindowEnabled(GetDlgItem(h,SAVE)),"Save enabled during non-replay recording");
        require(textOf(RECORD)==L"■  Stop" && IsWindowEnabled(GetDlgItem(h,RECORD)) && captureAction(RECORD)==STOP,"Active toggle did not become Stop");
        for(int id:{REPLAY,FPS,RESOLUTION,MICROPHONE,SYSTEMAUDIO,FOLDER}) require(IsWindowEnabled(GetDlgItem(h,id)),"Live setting control disabled during capture");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay recording",true,true,false,true});
        require(IsWindowEnabled(GetDlgItem(h,SAVE)),"Save unavailable during replay");
        require(GetWindowLongW(GetDlgItem(h,SAVE),GWL_STYLE)&WS_VISIBLE,"Save hidden in Replay mode");
        RECT bounds{}; GetWindowRect(GetDlgItem(h,RECORD),&bounds); require(bounds.right-bounds.left==270,"Replay toggle is not half-width");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay stopped",false,true,false,true});
        require(IsWindowEnabled(GetDlgItem(h,SAVE)),"Save unavailable for stopped replay");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay armed",false,true,false,false});
        require(!IsWindowEnabled(GetDlgItem(h,SAVE)),"Save enabled with empty buffer");
        require(textOf(RECORD)==L"●  Start","Replay idle action should say Start");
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
        fpsOverlay::create(instance);
        require(!IsWindowVisible(fpsOverlay::window),"Recording indicator visible while idle");
        fpsOverlay::tick(true); require(IsWindowVisible(fpsOverlay::window),"Recording indicator absent while recording");
        fpsOverlay::tick(false); require(!IsWindowVisible(fpsOverlay::window),"Recording indicator remains visible after Stop");
        fpsOverlay::destroy();
        configPath=L"G:\\Codex\\Temp\\plastumrec-v140-ui.ini";
        WritePrivateProfileStringW(L"Settings",L"PrioritizeRecording",L"1",configPath.c_str());
        WritePrivateProfileStringW(L"Settings",L"Display",L"5",configPath.c_str());
        WritePrivateProfileStringW(L"Settings",L"Encoder",L"4",configPath.c_str());
        WritePrivateProfileStringW(L"Settings",L"Hotkey1",L"121",configPath.c_str());
        engine=std::make_unique<Engine>(fresh);
        for(int i=0;i<2;++i) SendDlgItemMessageW(h,hotkeyControls[i],HKM_SETHOTKEY,MAKEWORD(VK_F21+i,HOTKEYF_CONTROL|HOTKEYF_ALT|HOTKEYF_SHIFT),0);
        SendDlgItemMessageW(h,FPS,CB_SETCURSEL,0,0);
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(FPS,CBN_SELCHANGE),(LPARAM)GetDlgItem(h,FPS));
        require(settings.fps==24,"Combo change did not automatically apply");
        require(settings.encoder==0 && GetPrivateProfileIntW(L"Settings",L"Encoder",999,configPath.c_str())==999,"Retired choice remains active");
        require(GetPrivateProfileIntW(L"Settings",L"Hotkey1",999,configPath.c_str())==999,"Stop shortcut persisted");
        Settings restored; loadModeAndKeys(restored);
        require(restored.keys[0]==settings.keys[0] && restored.keys[1]==settings.keys[1],"Custom remaining shortcuts were not preserved");
        require(GetPrivateProfileIntW(L"Settings",L"PrioritizeRecording",999,configPath.c_str())==999 &&
                GetPrivateProfileIntW(L"Settings",L"Display",999,configPath.c_str())==999,"Removed settings were not retired");
        SendDlgItemMessageW(h,SYSTEMAUDIO,BM_SETCHECK,BST_UNCHECKED,0);
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(SYSTEMAUDIO,BN_CLICKED),(LPARAM)GetDlgItem(h,SYSTEMAUDIO));
        require(!settings.systemAudio,"Audio checkbox did not automatically apply");
        SetDlgItemTextW(h,DURATION,L"15");
        SendMessageW(h,WM_TIMER,2,0);
        require(settings.seconds==15 && GetPrivateProfileIntW(L"Settings",L"Seconds",0,configPath.c_str())==15,"Debounced field did not persist");
        SetDlgItemTextW(h,DURATION,L""); SendMessageW(h,WM_TIMER,2,0);
        require(settings.seconds==15,"Invalid partial edit changed active settings");
        SetDlgItemTextW(h,DURATION,L"15"); SendMessageW(h,WM_TIMER,2,0);
        pumpUntil([]{return !commandPending;});
        SendMessageW(h,WM_HOTKEY,1,0);
        pumpUntil([]{return captureActive && !commandPending;});
        require(textOf(RECORD)==L"■  Stop","F9 did not start recording");
        Sleep(1200); SendMessageW(h,WM_COMMAND,MAKEWPARAM(RECORD,BN_CLICKED),(LPARAM)GetDlgItem(h,RECORD));
        pumpUntil([]{return !captureActive && !commandPending;});
        SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return captureActive && !commandPending;});
        Sleep(1200); SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return !captureActive && !commandPending;});
        SendDlgItemMessageW(h,REPLAY,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(420,20));
        SendDlgItemMessageW(h,REPLAY,WM_LBUTTONUP,0,MAKELPARAM(420,20));
        pumpUntil([]{return replayActive && !commandPending;});
        require(textOf(RECORD)==L"●  Start","Replay mode did not switch action label");
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(RECORD,BN_CLICKED),(LPARAM)GetDlgItem(h,RECORD));
        pumpUntil([]{return captureActive && !commandPending;});
        Sleep(1200); SendMessageW(h,WM_HOTKEY,2,0);
        require(captureActive && !commandPending,"Retired Stop shortcut still controls capture");
        SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return !captureActive && !commandPending;});
        require(bufferAvailable && IsWindowEnabled(GetDlgItem(h,SAVE)),"Toggle did not retain the stopped replay");
        require(GetPrivateProfileIntW(L"Settings",L"ReplayMode",0,configPath.c_str())==1,"Replay selection was not saved");
        selectMode(true); require(!commandPending,"Clicking selected Replay mode restarted capture");
        SendDlgItemMessageW(h,REPLAY,WM_KEYDOWN,VK_LEFT,0);
        pumpUntil([]{return !replayActive && !commandPending;});
        require(textOf(REPLAY)==L"Record mode selected" && textOf(RECORD)==L"●  Record","Left arrow did not select Record mode");
        require(GetPrivateProfileIntW(L"Settings",L"ReplayMode",1,configPath.c_str())==0,"Record selection was not saved");
        selectMode(true); pumpUntil([]{return replayActive && !commandPending;});
        Settings reopened=settings; loadModeAndKeys(reopened);
        require(reopened.replayMode,"Reopened settings lost Replay mode");
        engine->send(-1); engine.reset();
        MSG exitMessage; while(PeekMessageW(&exitMessage,h,WM_EXITREADY,WM_EXITREADY,PM_REMOVE)) {}
        captureActive=bufferAvailable=false; replayActive=reopened.replayMode; refreshModeUI();
        engine=std::make_unique<Engine>(reopened); commandPending=true; engine->send(APPLY,reopened);
        pumpUntil([]{return !commandPending;});
        require(replayActive && !captureActive && !bufferAvailable && textOf(RECORD)==L"●  Start","Restored mode started recording or disagrees with engine");
        SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return captureActive && !commandPending;});
        Sleep(1200); SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return !captureActive && !commandPending;});
        require(bufferAvailable,"Restored Replay mode recorded a manual file instead of buffering");
        engine->send(-1); engine.reset(); DestroyWindow(h); CoUninitialize();
        std::cout<<"UI contract passed: mode layout, F9/button toggles, remembered idle mode, live settings, retired controls, and startup-only updates\n"; return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
}
