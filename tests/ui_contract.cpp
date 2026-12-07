// Tests this application's own hidden controls, without launching or touching
// the user's installed recorder. Selector-only mode does not start capture;
// integration mode targets only explicitly supplied owned game fixtures.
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
void testGameSelector(HWND h) {
    require(GetDlgItem(h,GAMEAPP) && GetDlgItem(h,GAMEREFRESH),"Game selector controls are missing");
    require((GetWindowLongW(GetDlgItem(h,GAMEAPP),GWL_STYLE)&CBS_DROPDOWNLIST)==CBS_DROPDOWNLIST,"Game selector allows arbitrary typed targets");
    auto candidate=[](uintptr_t window,DWORD pid,const wchar_t* title,const wchar_t* path) {
        gamecapture::Target value; value.window=reinterpret_cast<HWND>(window); value.pid=pid;
        value.title=title; value.executablePath=path; value.executableName=fs::path(path).filename().wstring(); value.processStarted=pid*100ull;
        return value;
    };
    auto first=candidate(0x10001,17001,L"First game",L"G:\\Games\\First\\Game.exe");
    auto second=candidate(0x10002,17002,L"Second game",L"G:\\Games\\Second\\Game.exe");
    auto duplicate=candidate(0x10003,17003,L"Second game — another instance",second.executablePath.c_str());
    configPath=L"G:\\Codex\\Temp\\plastumrec-v201-selector-ui.ini";
    WritePrivateProfileStringW(L"Settings",L"GameExecutable",nullptr,configPath.c_str());
    WritePrivateProfileStringW(L"Settings",L"GameExecutableUtf8Hex",nullptr,configPath.c_str());
    selectedGame={}; preferredGamePath.clear();
    populateGameTargets({first,second});
    require(selection(GAMEAPP)==0,"Multiple applications were selected implicitly");
    SendDlgItemMessageW(h,GAMEAPP,CB_SETCURSEL,2,0);
    SendMessageW(h,WM_COMMAND,MAKEWPARAM(GAMEAPP,CBN_SELCHANGE),(LPARAM)GetDlgItem(h,GAMEAPP));
    require(selectedGame.window==second.window && preferredGamePath==second.executablePath,"Explicit application choice was not applied");
    selectedGame={}; preferredGamePath.clear(); loadGamePreference();
    require(preferredGamePath==second.executablePath,"Selected application was not persisted immediately");
    populateGameTargets({second,first});
    require(selection(GAMEAPP)==1 && selectedGame.window==second.window,"Refresh switched the selected application");
    selectedGame={}; preferredGamePath.clear(); loadGamePreference();
    populateGameTargets({first,second});
    require(preferredGamePath==second.executablePath && selection(GAMEAPP)==2 && selectedGame.window==second.window,"Reopened picker lost the saved application default");
    // A changed title/handle/PID is expected after an application restarts.
    auto reopened=second; reopened.window=reinterpret_cast<HWND>(0x10004); reopened.pid=17004; reopened.processStarted=1700400;
    reopened.title=L"Second game — new title";
    selectedGame={}; populateGameTargets({first,reopened});
    require(selectedGame.window==reopened.window,"Saved application was matched by stale title or window identity");
    selectedGame={}; populateGameTargets({first,second,duplicate});
    require(selection(GAMEAPP)==0 && !selectedGame.window,"Duplicate saved application instances were selected implicitly");
    SendDlgItemMessageW(h,GAMEAPP,CB_SETCURSEL,3,0); rememberGameSelection();
    populateGameTargets({duplicate,first,second});
    require(selection(GAMEAPP)==1 && selectedGame.window==duplicate.window,"Refresh lost the explicitly selected instance");
    populateGameTargets({first});
    require(selection(GAMEAPP)==0 && !selectedGame.window && preferredGamePath==second.executablePath,"Closed application silently fell back to another program");
    bool rejected=false;
    try { (void)selectedGameTarget(); } catch(const std::exception&) { rejected=true; }
    require(rejected,"Recording did not reject an unavailable selected application");
    selectedGame={}; populateGameTargets({second});
    rejected=false; try { (void)selectedGameTarget(); } catch(const std::exception&) { rejected=true; }
    require(rejected,"Recording trusted a stale window/process identity");
    require(gamecapture::sameExecutablePath(L"G:\\Games\\Second\\Game.exe",L"g:\\games\\second\\GAME.EXE"),"Saved application matching is case sensitive");
    SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Capture active",true,false,false,false});
    require(!IsWindowEnabled(GetDlgItem(h,GAMEAPP)) && !IsWindowEnabled(GetDlgItem(h,GAMEREFRESH)),"Capture target can change during recording");
    SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Busy",false,false,true,false});
    require(!IsWindowEnabled(GetDlgItem(h,GAMEAPP)) && !IsWindowEnabled(GetDlgItem(h,GAMEREFRESH)),"Capture target can change during a pending operation");
    SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Ready",false,false,false,false});
    require(IsWindowEnabled(GetDlgItem(h,GAMEAPP)) && IsWindowEnabled(GetDlgItem(h,GAMEREFRESH)),"Idle game selector remains disabled");
    RECT source{},refresh{},mode{}; GetWindowRect(GetDlgItem(h,GAMEAPP),&source); GetWindowRect(GetDlgItem(h,GAMEREFRESH),&refresh); GetWindowRect(GetDlgItem(h,REPLAY),&mode);
    require(source.right<=refresh.left && source.bottom<=mode.top,"Application selector overlaps its refresh button or mode switch");
    auto unicode=candidate(0x10005,17005,L"Unicode game",L"G:\\Ігри з пробілами\\遊戲\\Game.exe");
    selectedGame={}; preferredGamePath.clear(); populateGameTargets({unicode});
    SendDlgItemMessageW(h,GAMEAPP,CB_SETCURSEL,1,0); rememberGameSelection();
    selectedGame={}; preferredGamePath.clear(); loadGamePreference();
    require(preferredGamePath==unicode.executablePath,"Saved application path lost Unicode characters or spaces");
    populateGameTargets({unicode}); require(selectedGame.window==unicode.window,"Unicode application default was not restored");
    WritePrivateProfileStringW(L"Settings",L"GameExecutableUtf8Hex",L"xyz",configPath.c_str()); loadGamePreference();
    populateGameTargets({first}); require(preferredGamePath.empty() && !selectedGame.window,"Malformed saved application selected an unrelated program");
    WritePrivateProfileStringW(L"Settings",L"GameExecutableUtf8Hex",nullptr,configPath.c_str());
    WritePrivateProfileStringW(L"Settings",L"GameExecutable",first.executablePath.c_str(),configPath.c_str()); loadGamePreference();
    require(preferredGamePath==first.executablePath,"Legacy saved application preference was not restored");
    selectedGame={}; preferredGamePath.clear(); populateGameTargets({});
}
void testGameSelectorIntegration(HWND h,DWORD firstPid,DWORD secondPid,const fs::path& output) {
    require(firstPid && secondPid && firstPid!=secondPid,"Two distinct fixture PIDs are required");
    require(output.is_absolute(),"Integration output directory must be absolute"); fs::create_directories(output);
    configPath=output/L"plastumrec.ini"; SetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",output.c_str());
    auto fixtures=gamecapture::listTargets(); gamecapture::Target first,second;
    for(auto& target:fixtures) {
        wchar_t cls[80]{}; GetClassNameW(target.window,cls,80);
        if(wcscmp(cls,L"PlastumRecGameFixture")!=0) continue;
        if(target.pid==firstPid) first=target; if(target.pid==secondPid) second=target;
    }
    require(first.window && second.window,"Both PIDs must own eligible PlastumRec game fixtures");
    gamecapture::detail::Handle firstProcess(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,firstPid));
    gamecapture::detail::Handle secondProcess(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,secondPid));
    require(firstProcess && secondProcess,"Cannot observe owned fixture shutdown");
    auto helpers=[](DWORD pid) { unsigned count=0; for(auto& module:gamecapture::detail::modules(pid)) if(module.name==L"plastumreccapture.dll") ++count; return count; };
    require(!helpers(firstPid) && !helpers(secondPid),"Fixtures already contain a capture helper");
    populateGameTargets(std::move(fixtures));
    int firstIndex=-1; for(size_t i=0;i<gameTargets.size();++i) if(gameTargets[i].window==first.window) firstIndex=int(i)+1;
    require(firstIndex>0,"First fixture is missing from the application selector");
    SendDlgItemMessageW(h,GAMEAPP,CB_SETCURSEL,firstIndex,0);
    SendMessageW(h,WM_COMMAND,MAKEWPARAM(GAMEAPP,CBN_SELCHANGE),(LPARAM)GetDlgItem(h,GAMEAPP));
    require(sameGameInstance(selectedGame,first),"Combo selection did not choose the first fixture");
    settings.gameCapture=true; settings.folder=output; settings.replayMode=false;
    SetDlgItemTextW(h,FOLDER,output.c_str()); SendDlgItemMessageW(h,FPS,CB_SETCURSEL,2,0);
    SendDlgItemMessageW(h,MICROPHONE,BM_SETCHECK,BST_UNCHECKED,0); SendDlgItemMessageW(h,SYSTEMAUDIO,BM_SETCHECK,BST_UNCHECKED,0);
    for(int i=0;i<2;++i) SendDlgItemMessageW(h,hotkeyControls[i],HKM_SETHOTKEY,MAKEWORD(VK_F21+i,HOTKEYF_CONTROL|HOTKEYF_ALT|HOTKEYF_SHIFT),0);
    settings=readSettings(); engine=std::make_unique<Engine>(settings);
    // Both targets are our test applications; moving focus must not change the
    // explicit selection when the hidden recorder receives the F9 command.
    ShowWindow(second.window,SW_SHOW); SetForegroundWindow(second.window);
    pumpUntil([&]{return GetForegroundWindow()==second.window;});
    SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return captureActive && !commandPending;});
    require(settings.gameWindow==first.window && settings.gamePid==first.pid && settings.gameProcessStarted==first.processStarted,"F9 captured the foreground application instead of the selected application");
    require(helpers(firstPid)==1 && helpers(secondPid)==0,"Capture helper was not confined to the selected application");
    Sleep(3000); SendMessageW(h,WM_HOTKEY,1,0); pumpUntil([]{return !captureActive && !commandPending;});
    require(helpers(firstPid)==1 && helpers(secondPid)==0,"Stop changed the wrong application's helper state");
    unsigned clips=0; for(auto& entry:fs::directory_iterator(output)) if(entry.path().extension()==L".mp4") {
        require(entry.file_size()>1024,"Integration recording is empty"); ++clips; std::wcout<<L"CLIP "<<entry.path().wstring()<<std::endl;
    }
    require(clips==1,"Integration recording must create exactly one finalized MP4");
    engine->send(-1); engine.reset();
    MSG exitMessage; while(PeekMessageW(&exitMessage,h,WM_EXITREADY,WM_EXITREADY,PM_REMOVE)) {}
    // Close the exact validated fixture HWNDs; .NET MainWindowHandle discovery
    // can miss our no-activate test windows after another window loses focus.
    require(PostMessageW(first.window,WM_CLOSE,0,0) && PostMessageW(second.window,WM_CLOSE,0,0),"Cannot close the owned fixture windows");
    require(WaitForSingleObject(firstProcess.value,5000)==WAIT_OBJECT_0 && WaitForSingleObject(secondProcess.value,5000)==WAIT_OBJECT_0,"Owned fixtures did not finish native process shutdown");
    DWORD firstExit=1,secondExit=1;
    require(GetExitCodeProcess(firstProcess.value,&firstExit) && GetExitCodeProcess(secondProcess.value,&secondExit) && !firstExit && !secondExit,"Owned fixture exited unsuccessfully");
    std::cout<<"Game selector integration passed: selected first fixture while second was foreground; F9 start/stop and helper isolation verified\n";
}
void testBrightness(HWND h) {
    require(Settings{}.brightness==100,"Brightness default must preserve the image");
    require(GetDlgItem(h,BRIGHTNESS) && GetDlgItem(h,BRIGHTNESSVALUE) && GetDlgItem(h,BRIGHTNESSRESET),"Brightness controls are missing");
    require(SendDlgItemMessageW(h,BRIGHTNESS,TBM_GETRANGEMIN,0,0)==25 && SendDlgItemMessageW(h,BRIGHTNESS,TBM_GETRANGEMAX,0,0)==200,"Brightness slider range is incorrect");
    require(SendDlgItemMessageW(h,BRIGHTNESS,TBM_GETPOS,0,0)==100 && textOf(BRIGHTNESSVALUE)==L"100%","Brightness starts with a changed image");
    configPath=L"G:\\Codex\\Temp\\plastumrec-v203-brightness-ui.ini";
    WritePrivateProfileStringW(L"Settings",L"Brightness",nullptr,configPath.c_str()); require(loadBrightnessSetting()==100,"Missing saved brightness did not restore100%");
    WritePrivateProfileStringW(L"Settings",L"Brightness",L"5",configPath.c_str()); require(loadBrightnessSetting()==25,"Saved low brightness was not clamped");
    WritePrivateProfileStringW(L"Settings",L"Brightness",L"999",configPath.c_str()); require(loadBrightnessSetting()==200,"Saved high brightness was not clamped");
    WritePrivateProfileStringW(L"Settings",L"Brightness",L"150",configPath.c_str()); require(loadBrightnessSetting()==150,"Valid saved brightness was not restored");
    settings.folder=L"G:\\Codex\\Temp\\plastumrec-brightness-tests\\ui-output"; SetDlgItemTextW(h,FOLDER,settings.folder.c_str());
    for(int i=0;i<2;++i) SendDlgItemMessageW(h,hotkeyControls[i],HKM_SETHOTKEY,MAKEWORD(VK_F21+i,HOTKEYF_CONTROL|HOTKEYF_ALT|HOTKEYF_SHIFT),0);
    engine=std::make_unique<Engine>(settings);
    SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Capture active",true,false,false,false});
    for(int id:{BRIGHTNESS,BRIGHTNESSVALUE,BRIGHTNESSRESET}) require(IsWindowEnabled(GetDlgItem(h,id)),"Brightness cannot be changed during capture");
    SendDlgItemMessageW(h,BRIGHTNESS,TBM_SETPOS,TRUE,50);
    SendMessageW(h,WM_HSCROLL,MAKEWPARAM(TB_THUMBTRACK,50),(LPARAM)GetDlgItem(h,BRIGHTNESS));
    require(textOf(BRIGHTNESSVALUE)==L"50%" && settingsPending && settings.brightness==100,"Brightness debounce/readout is incorrect");
    SendMessageW(h,WM_TIMER,2,0); pumpUntil([] { return !commandPending; });
    require(settings.brightness==50 && loadBrightnessSetting()==50,"Brightness did not apply and persist automatically");
    SendMessageW(h,WM_COMMAND,MAKEWPARAM(BRIGHTNESSRESET,BN_CLICKED),(LPARAM)GetDlgItem(h,BRIGHTNESSRESET));
    pumpUntil([] { return !commandPending; });
    require(settings.brightness==100 && textOf(BRIGHTNESSVALUE)==L"100%" && loadBrightnessSetting()==100,"Brightness reset did not apply/persist 100%");
    SendDlgItemMessageW(h,BRIGHTNESS,TBM_SETPOS,TRUE,999); require(readSettings().brightness==200,"Brightness upper bound failed");
    SendDlgItemMessageW(h,BRIGHTNESS,TBM_SETPOS,TRUE,0); require(readSettings().brightness==25,"Brightness lower bound failed");
    SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Busy",false,false,true,false});
    for(int id:{BRIGHTNESS,BRIGHTNESSVALUE,BRIGHTNESSRESET}) require(!IsWindowEnabled(GetDlgItem(h,id)),"Busy brightness controls remain enabled");
    engine->send(-1); engine.reset();
    MSG exitMessage; while(PeekMessageW(&exitMessage,h,WM_EXITREADY,WM_EXITREADY,PM_REMOVE)) {}
    std::cout<<"Brightness UI contract passed: default, range, debounce, saved setting, reset and capture controls\n";
}
int wmain(int argc,wchar_t** argv) {
    try {
        auto instance=GetModuleHandleW(nullptr); CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES}; InitCommonControlsEx(&cc);
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=wndProc; cls.lpszClassName=L"PlastumRecUiContract"; cls.hbrBackground=darkBackground; RegisterClassW(&cls);
        HWND h=CreateWindowW(cls.lpszClassName,L"Hidden UI contract",WS_OVERLAPPED,0,0,uiWidth,uiHeight+40,nullptr,nullptr,instance,nullptr);
        require(h!=nullptr,"UI creation failed");
        if(argc==2 && wcscmp(argv[1],L"--brightness-only")==0) {
            testBrightness(h); DestroyWindow(h); CoUninitialize(); return 0;
        }
        if(argc==5 && wcscmp(argv[1],L"--selector-integration")==0) {
            testGameSelectorIntegration(h,wcstoul(argv[2],nullptr,10),wcstoul(argv[3],nullptr,10),fs::path(argv[4]));
            DestroyWindow(h); CoUninitialize(); return 0;
        }
        testGameSelector(h);
        if(argc==2 && wcscmp(argv[1],L"--selector-only")==0) {
            DestroyWindow(h); CoUninitialize(); std::cout<<"Game selector contract passed: explicit choice, refresh, saved default, duplicate instances, stale targets and capture gating\n"; return 0;
        }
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
