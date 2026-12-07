#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <algorithm>
// Older Windows SDK GDI+ headers expect unqualified min/max, even with NOMINMAX.
namespace Gdiplus { using std::min; using std::max; }
#pragma warning(push)
#pragma warning(disable:4458)
#include <gdiplus.h>
#pragma warning(pop)
#include "settings.hpp"
#include "native_capture.hpp"
#include "updater.hpp"
#include "fps_overlay.hpp"
#include "save_toast.hpp"
#include <uxtheme.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <deque>
#include <algorithm>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <memory>
#include <stdexcept>
#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;
using namespace std::chrono_literals;
constexpr UINT WM_UPDATE = WM_APP + 1, WM_EXITREADY = WM_APP + 2, WM_REPLAYSAVED = WM_APP + 3;
enum { RECORD=101, STOP, SAVE, REPLAY, APPLY, BROWSE, OPEN, FOLDER, DURATION, FPS, QUALITY, DISPLAY, ENCODER, HKREC, HKSTOP, HKSAVE, STATUS, RESOLUTION, MICROPHONE, MICDEVICE, BRAND, ABOUT, CHECKUPDATE, UPDATESTATUS, SYSTEMAUDIO, PRIORITIZE, MODEBADGE, DURATIONLABEL, GAMEAPP, GAMEREFRESH, GAMELABEL, BRIGHTNESS, BRIGHTNESSVALUE, BRIGHTNESSRESET };
constexpr int uiWidth=608,uiHeight=968;
HWND windowHandle{};
fs::path appDir, configPath;
HFONT uiFont{}, titleFont{};
HBRUSH darkBackground=CreateSolidBrush(RGB(30,31,34)), darkField=CreateSolidBrush(RGB(45,47,51));
bool shuttingDown=false;
bool replayActive=false;
bool captureActive=false, bufferAvailable=false, commandPending=false, settingsPending=false;
std::future<updater::Result> updateCheck;
updater::Result readyUpdate;
bool startupUpdateStarted=false;
void pollUpdates();
ULONG_PTR graphicsToken{};
IStream* bannerStream=nullptr;
IStream* logoStream=nullptr;
std::unique_ptr<Gdiplus::Bitmap> headerBanner, brandLogo;

std::vector<native::Mic> microphones;
std::vector<gamecapture::Target> gameTargets;
gamecapture::Target selectedGame{};
std::wstring preferredGamePath;
void enumerateMicrophones() { microphones=native::listMicrophones(); }
void loadBrandImage(int id,IStream*& stream,std::unique_ptr<Gdiplus::Bitmap>& bitmap) {
    HRSRC resource=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
    if(!resource) return;
    DWORD size=SizeofResource(nullptr,resource); void* data=LockResource(LoadResource(nullptr,resource));
    HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,size); if(!memory) return;
    void* dest=GlobalLock(memory); if(!dest) { GlobalFree(memory); return; }
    memcpy(dest,data,size); GlobalUnlock(memory);
    if(FAILED(CreateStreamOnHGlobal(memory,TRUE,&stream))) { GlobalFree(memory); return; }
    bitmap=std::make_unique<Gdiplus::Bitmap>(stream);
}
void drawBrand(HDC dc) {
    using namespace Gdiplus;
    Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    GraphicsPath outline;
    outline.AddArc(0,0,20,20,180,90); outline.AddArc(536,0,20,20,270,90);
    outline.AddArc(536,165,20,20,0,90); outline.AddArc(0,165,20,20,90,90); outline.CloseFigure();
    g.SetClip(&outline);
    SolidBrush background(Color(8,17,28)); g.FillRectangle(&background,0,0,556,185);
    if(headerBanner && headerBanner->GetLastStatus()==Ok) g.DrawImage(headerBanner.get(),Rect(0,0,556,185));
    if(brandLogo && brandLogo->GetLastStatus()==Ok) g.DrawImage(brandLogo.get(),Rect(8,40,298,99));
}
void drawButton(const DRAWITEMSTRUCT& d) {
    bool disabled=(d.itemState&ODS_DISABLED)!=0, down=(d.itemState&ODS_SELECTED)!=0;
    COLORREF bg=RGB(55,58,63), fg=RGB(235,237,240);
    if(d.CtlID==RECORD) { bg=RGB(224,47,63); fg=RGB(255,255,255); }
    if(d.CtlID==SAVE || d.CtlID==APPLY) { bg=RGB(32,44,64); fg=RGB(255,255,255); }
    if(down) bg=RGB(GetRValue(bg)*85/100,GetGValue(bg)*85/100,GetBValue(bg)*85/100);
    if(disabled) { bg=RGB(39,41,45); fg=RGB(112,117,125); }
    FillRect(d.hDC,&d.rcItem,darkBackground);
    HBRUSH brush=CreateSolidBrush(bg); HGDIOBJ oldBrush=SelectObject(d.hDC,brush),oldPen=SelectObject(d.hDC,GetStockObject(NULL_PEN));
    RoundRect(d.hDC,d.rcItem.left,d.rcItem.top,d.rcItem.right,d.rcItem.bottom,10,10);
    SelectObject(d.hDC,oldBrush); SelectObject(d.hDC,oldPen); DeleteObject(brush);
    wchar_t text[100]; GetWindowTextW(d.hwndItem,text,100); SetBkMode(d.hDC,TRANSPARENT); SetTextColor(d.hDC,fg);
    auto oldFont=SelectObject(d.hDC,uiFont); RECT r=d.rcItem; DrawTextW(d.hDC,text,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE); SelectObject(d.hDC,oldFont);
    if(d.itemState&ODS_FOCUS) { InflateRect(&r,-5,-5); DrawFocusRect(d.hDC,&r); }
}

std::wstring wide(const std::string& s) {
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
    std::wstring r(n,0); if(n) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),r.data(),n); return r;
}
std::string utf8(const std::wstring& s) {
    int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr);
    std::string r(n,0); if(n) WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),r.data(),n,nullptr,nullptr); return r;
}
std::wstring quote(const std::wstring& s) {
    std::wstring r=L"\""; unsigned slashes=0;
    for(auto c:s) { if(c==L'\\') { ++slashes; continue; } if(c==L'\"') r.append(slashes*2+1,L'\\'); else r.append(slashes,L'\\'); r+=c; slashes=0; }
    r.append(slashes*2,L'\\'); return r+L"\"";
}
std::wstring stamp() {
    SYSTEMTIME t; GetLocalTime(&t); wchar_t b[80];
    swprintf_s(b,L"%04u-%02u-%02u_%02u-%02u-%02u-%03u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds); return b;
}
Settings settings;
struct Update { std::wstring text; bool recording, replay, busy, buffered; };
void report(std::wstring text,bool recording=false,bool replay=false,bool busy=false,bool buffered=false) {
    auto p=new Update{std::move(text),recording,replay,busy,buffered};
    if(!PostMessageW(windowHandle,WM_UPDATE,0,(LPARAM)p)) delete p;
}

void notifyReplaySaved(double seconds,int64_t,int64_t) { PostMessageW(windowHandle,WM_REPLAYSAVED,(WPARAM)std::llround(seconds*1000),0); }
#include "native_engine.hpp"
std::unique_ptr<Engine> engine;

std::wstring textOf(int id) { HWND h=GetDlgItem(windowHandle,id); int n=GetWindowTextLengthW(h); std::wstring s(n+1,0); GetWindowTextW(h,s.data(),n+1); s.resize(n); return s; }
void setText(int id,const std::wstring& s) { SetDlgItemTextW(windowHandle,id,s.c_str()); }
int selection(int id) { return (int)SendDlgItemMessageW(windowHandle,id,CB_GETCURSEL,0,0); }
HWND control(const wchar_t* cls,const wchar_t* text,int id,int x,int y,int w,int h,DWORD style=0) {
    HWND p=CreateWindowExW((style&WS_BORDER)?WS_EX_CLIENTEDGE:0,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,w,h,windowHandle,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
    SetWindowTheme(p,L"",L""); SendMessageW(p,WM_SETFONT,(WPARAM)uiFont,TRUE); return p;
}
void label(const wchar_t* s,int x,int y,int w=230) { control(L"STATIC",s,0,x,y,w,22); }
void combo(int id,int x,int y,int w,const std::vector<std::wstring>& items,int selected) {
    auto h=control(L"COMBOBOX",L"",id,x,y,w,250,CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP|WS_VSCROLL);
    for(auto& s:items) SendMessageW(h,CB_ADDSTRING,0,(LPARAM)s.c_str()); SendMessageW(h,CB_SETCURSEL,selected,0);
}
bool sameGameInstance(const gamecapture::Target& a,const gamecapture::Target& b) {
    return a.window && a.window==b.window && a.pid==b.pid && a.processStarted==b.processStarted &&
        gamecapture::sameExecutablePath(a.executablePath,b.executablePath);
}
void loadGamePreference() {
    // Existing INI files may use the system ANSI encoding. Store UTF-8 bytes
    // as ASCII hex so application paths survive every Windows language.
    std::wstring encoded(196608,L'\0');
    auto length=GetPrivateProfileStringW(L"Settings",L"GameExecutableUtf8Hex",L"",encoded.data(),DWORD(encoded.size()),configPath.c_str());
    encoded.resize(length); preferredGamePath.clear(); selectedGame={};
    if(!encoded.empty()) {
        if(encoded.size()%2) return;
        auto digit=[](wchar_t c) { return c>=L'0' && c<=L'9'?int(c-L'0'):c>=L'a' && c<=L'f'?int(c-L'a'+10):c>=L'A' && c<=L'F'?int(c-L'A'+10):-1; };
        std::string bytes; bytes.reserve(encoded.size()/2);
        for(size_t i=0;i<encoded.size();i+=2) {
            int high=digit(encoded[i]),low=digit(encoded[i+1]); if(high<0 || low<0) return;
            char byte=char((high<<4)|low); if(!byte) return; bytes.push_back(byte);
        }
        int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),nullptr,0);
        if(size<=0) return;
        preferredGamePath.resize(size);
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),preferredGamePath.data(),size);
        return;
    }
    wchar_t path[32768]{};
    GetPrivateProfileStringW(L"Settings",L"GameExecutable",L"",path,DWORD(std::size(path)),configPath.c_str());
    preferredGamePath=path;
}
void populateGameTargets(std::vector<gamecapture::Target> targets) {
    int selected=-1,matches=0,matching=-1;
    for(size_t i=0;i<targets.size();++i) {
        if(sameGameInstance(selectedGame,targets[i])) selected=int(i);
        if(!preferredGamePath.empty() && gamecapture::sameExecutablePath(preferredGamePath,targets[i].executablePath)) { ++matches; matching=int(i); }
    }
    if(selected<0 && matches==1) selected=matching;
    gameTargets=std::move(targets);
    selectedGame=selected<0?gamecapture::Target{}:gameTargets[size_t(selected)];
    std::wstring prompt=L"Choose an application to record";
    if(!preferredGamePath.empty() && matches!=1) {
        prompt=fs::path(preferredGamePath).filename().wstring();
        prompt+=matches>1?L" — choose a window":L" — not running; open it and refresh";
    } else if(gameTargets.empty()) prompt=L"No supported applications — open a game and refresh";
    auto combo=GetDlgItem(windowHandle,GAMEAPP);
    SendMessageW(combo,WM_SETREDRAW,FALSE,0); SendMessageW(combo,CB_RESETCONTENT,0,0);
    SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)prompt.c_str());
    for(auto& target:gameTargets) {
        std::wstring name=target.title.empty()?target.executableName:target.title;
        name+=L" — "+target.executableName+L" ("+std::to_wstring(target.pid)+L")";
        SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)name.c_str());
    }
    SendMessageW(combo,CB_SETCURSEL,selected+1,0);
    SendMessageW(combo,WM_SETREDRAW,TRUE,0); InvalidateRect(combo,nullptr,TRUE);
}
void refreshGameTargets() { populateGameTargets(gamecapture::listTargets()); }
void rememberGameSelection() {
    int index=selection(GAMEAPP)-1;
    if(index<0 || index>=int(gameTargets.size())) { populateGameTargets(gameTargets); return; }
    const auto& target=gameTargets[size_t(index)];
    std::wstring encoded; constexpr wchar_t hex[]=L"0123456789abcdef";
    for(unsigned char byte:utf8(target.executablePath)) { encoded+=hex[byte>>4]; encoded+=hex[byte&15]; }
    if(!WritePrivateProfileStringW(L"Settings",L"GameExecutableUtf8Hex",encoded.c_str(),configPath.c_str())) {
        populateGameTargets(gameTargets);
        throw std::runtime_error("Cannot save the selected application beside PlastumRec.");
    }
    WritePrivateProfileStringW(L"Settings",L"GameExecutable",nullptr,configPath.c_str());
    selectedGame=target; preferredGamePath=target.executablePath;
    populateGameTargets(gameTargets);
}
gamecapture::Target selectedGameTarget() {
    if(!gamecapture::validateTarget(selectedGame)) refreshGameTargets();
    if(selectedGame.window && gamecapture::validateTarget(selectedGame)) return selectedGame;
    if(!preferredGamePath.empty()) {
        unsigned matches=0;
        for(auto& target:gameTargets) if(gamecapture::sameExecutablePath(preferredGamePath,target.executablePath)) ++matches;
        if(matches>1) throw std::runtime_error("More than one window of your saved application is open. Choose the window to record in Application.");
        throw std::runtime_error("Your selected application is not available. Open it and click Refresh, or choose another application.");
    }
    throw std::runtime_error("Choose the game to record in the Application list. Click Refresh if you opened it after PlastumRec.");
}
constexpr int hotkeyControls[]={HKREC,HKSAVE};
constexpr int hotkeyIds[]={1,3}; // Retain legacy action IDs; ID 2 is retired.
constexpr int hotkeyStorage[]={0,2}; // Preserve existing custom Start/Stop and Save keys.
int loadBrightnessSetting() {
    return std::clamp(int(GetPrivateProfileIntW(L"Settings",L"Brightness",100,configPath.c_str())),25,200);
}
void loadModeAndKeys(Settings& target) {
    target.encoder=0;
    target.replayMode=GetPrivateProfileIntW(L"Settings",L"ReplayMode",0,configPath.c_str())!=0;
    for(int i=0;i<2;++i) {
        target.keys[i]=(WORD)GetPrivateProfileIntW(L"Settings",(L"Hotkey"+std::to_wstring(hotkeyStorage[i])).c_str(),target.keys[i],configPath.c_str());
        if(GetPrivateProfileIntW(L"Settings",L"HotkeyDefaultsVersion",1,configPath.c_str())<2 &&
           target.keys[i]==MAKEWORD(VK_F9+hotkeyStorage[i],HOTKEYF_CONTROL|HOTKEYF_SHIFT))
            target.keys[i]=MAKEWORD(VK_F9+hotkeyStorage[i],0);
    }
}
bool registerKeys(const Settings& s) {
    for(int id=1;id<=3;++id) UnregisterHotKey(windowHandle,id);
    for(int i=0;i<2;++i) {
        BYTE flags=HIBYTE(s.keys[i]); UINT mods=MOD_NOREPEAT;
        if(flags&HOTKEYF_CONTROL) mods|=MOD_CONTROL; if(flags&HOTKEYF_SHIFT) mods|=MOD_SHIFT; if(flags&HOTKEYF_ALT) mods|=MOD_ALT;
        if(!LOBYTE(s.keys[i]) || !RegisterHotKey(windowHandle,hotkeyIds[i],mods,LOBYTE(s.keys[i]))) {
            for(int id:hotkeyIds) UnregisterHotKey(windowHandle,id); return false;
        }
    } return true;
}
void rememberMode(bool replay) {
    if(!WritePrivateProfileStringW(L"Settings",L"ReplayMode",replay?L"1":L"0",configPath.c_str()))
        throw std::runtime_error("Cannot save the selected mode beside the application.");
    settings.replayMode=replay;
}
void saveSettings() {
    auto put=[&](const wchar_t* k,const std::wstring& v) { if(!WritePrivateProfileStringW(L"Settings",k,v.c_str(),configPath.c_str())) throw std::runtime_error("Cannot save settings beside the application."); };
    put(L"Folder",settings.folder.wstring()); put(L"Seconds",std::to_wstring(settings.seconds)); put(L"FPS",std::to_wstring(settings.fps)); put(L"Quality",std::to_wstring(settings.quality));
    put(L"Brightness",std::to_wstring(settings.brightness));
    put(L"ReplayMode",settings.replayMode?L"1":L"0");
    WritePrivateProfileStringW(L"Settings",L"Encoder",nullptr,configPath.c_str());
    WritePrivateProfileStringW(L"Settings",L"Hotkey1",nullptr,configPath.c_str());
    put(L"SystemAudio",settings.systemAudio?L"1":L"0"); put(L"HotkeyDefaultsVersion",L"2");
    WritePrivateProfileStringW(L"Settings",L"PrioritizeRecording",nullptr,configPath.c_str());
    WritePrivateProfileStringW(L"Settings",L"Display",nullptr,configPath.c_str());
    put(L"Resolution",std::to_wstring(settings.resolution)); put(L"Microphone",settings.microphone?L"1":L"0"); put(L"MicId",settings.micId);
    for(int i=0;i<2;++i) put((L"Hotkey"+std::to_wstring(hotkeyStorage[i])).c_str(),std::to_wstring(settings.keys[i]));
}
Settings readSettings() {
    Settings next=settings; next.folder=textOf(FOLDER);
    auto number=[](const std::wstring& s,int low,int high) { size_t n; int v=std::stoi(s,&n); if(n!=s.size() || v<low || v>high) throw std::runtime_error("Replay must be 4-3600 seconds."); return v; };
    next.seconds=number(textOf(DURATION),4,3600);
    next.fps=frameRates[std::clamp(selection(FPS),0,3)]; next.resolution=std::clamp(selection(RESOLUTION),0,4);
    int qualityValues[]={22,26,30}; next.quality=qualityValues[selection(QUALITY)]; next.encoder=0;
    next.brightness=std::clamp(int(SendDlgItemMessageW(windowHandle,BRIGHTNESS,TBM_GETPOS,0,0)),25,200);
    next.systemAudio=SendDlgItemMessageW(windowHandle,SYSTEMAUDIO,BM_GETCHECK,0,0)==BST_CHECKED;
    next.microphone=SendDlgItemMessageW(windowHandle,MICROPHONE,BM_GETCHECK,0,0)==BST_CHECKED;
    int mic=selection(MICDEVICE);
    if(next.microphone && (mic<0 || mic>=(int)microphones.size())) throw std::runtime_error("No microphone selected. Connect a microphone and reopen the app, or turn microphone audio off.");
    next.micId=(mic>=0 && mic<(int)microphones.size())?microphones[mic].id:L"";
    if(next.folder.empty() || !next.folder.is_absolute()) throw std::runtime_error("Choose an absolute destination folder.");
    for(int i=0;i<2;++i) next.keys[i]=(WORD)SendDlgItemMessageW(windowHandle,hotkeyControls[i],HKM_GETHOTKEY,0,0);
    return next;
}
void applySettings(bool sendToEngine=true) {
    KillTimer(windowHandle,2); settingsPending=false;
    Settings next=readSettings();
    fs::create_directories(next.folder);
    if(!registerKeys(next)) { registerKeys(settings); throw std::runtime_error("Hotkeys are blank, duplicated, or used by another app. Choose other keys."); }
    settings=next; saveSettings(); fpsOverlay::position(); if(sendToEngine) { commandPending=true; engine->send(APPLY,settings); }
}
void autoApplySettings() {
    if(!engine || shuttingDown) return;
    try { applySettings(); }
    catch(const std::exception& e) { setText(STATUS,L"Settings not changed: "+wide(e.what())); }
}
void browse() {
    IFileDialog* dialog=nullptr;
    if(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))) {
        DWORD options; dialog->GetOptions(&options); dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);
        if(SUCCEEDED(dialog->Show(windowHandle))) { IShellItem* item=nullptr; if(SUCCEEDED(dialog->GetResult(&item))) { PWSTR path=nullptr; if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) { setText(FOLDER,path); CoTaskMemFree(path); } item->Release(); } }
        dialog->Release();
    }
}
void selectMode(bool replay) {
    if(replay!=replayActive && !commandPending && IsWindowEnabled(GetDlgItem(windowHandle,REPLAY)))
        SendMessageW(windowHandle,WM_COMMAND,MAKEWPARAM(REPLAY,BN_CLICKED),(LPARAM)GetDlgItem(windowHandle,REPLAY));
}
LRESULT CALLBACK modeSwitchProc(HWND h,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(message==WM_GETDLGCODE) return DefSubclassProc(h,message,wp,lp)|DLGC_WANTARROWS;
    if(message==WM_KEYDOWN && (wp==VK_LEFT || wp==VK_RIGHT)) { selectMode(wp==VK_RIGHT); return 0; }
    if(message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK) { SetFocus(h); SetCapture(h); SendMessageW(h,BM_SETSTATE,TRUE,0); return 0; }
    if(message==WM_LBUTTONUP) {
        bool held=GetCapture()==h; if(held) ReleaseCapture(); SendMessageW(h,BM_SETSTATE,FALSE,0);
        RECT r{}; GetClientRect(h,&r); POINT point{(short)LOWORD(lp),(short)HIWORD(lp)};
        if(held && PtInRect(&r,point)) selectMode(point.x>=(r.right-r.left)/2);
        return 0;
    }
    if(message==WM_CAPTURECHANGED) SendMessageW(h,BM_SETSTATE,FALSE,0);
    if(message==WM_NCDESTROY) RemoveWindowSubclass(h,modeSwitchProc,1);
    return DefSubclassProc(h,message,wp,lp);
}
void refreshModeUI() {
    setText(REPLAY,replayActive?L"Replay mode selected":L"Record mode selected");
    setText(RECORD,captureActive?L"■  Stop":replayActive?L"●  Start":L"●  Record");
    ShowWindow(GetDlgItem(windowHandle,SAVE),replayActive?SW_SHOW:SW_HIDE);
    SetWindowPos(GetDlgItem(windowHandle,RECORD),nullptr,24,326,replayActive?270:556,44,SWP_NOZORDER|SWP_NOACTIVATE);
    EnableWindow(GetDlgItem(windowHandle,DURATION),replayActive);
    EnableWindow(GetDlgItem(windowHandle,DURATIONLABEL),replayActive);
    InvalidateRect(GetDlgItem(windowHandle,REPLAY),nullptr,TRUE);
    InvalidateRect(GetDlgItem(windowHandle,RECORD),nullptr,TRUE);
}
int captureAction(int id) { return id==RECORD && captureActive?STOP:id; }
void createUI() {
    uiFont=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    titleFont=CreateFontW(-19,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    control(L"STATIC",L"Plastum rec",BRAND,24,14,556,185,SS_OWNERDRAW);
    control(L"STATIC",L"Application",GAMELABEL,24,210,556,22);
    combo(GAMEAPP,24,234,454,{},0);
    SendDlgItemMessageW(windowHandle,GAMEAPP,CB_SETDROPPEDWIDTH,556,0);
    control(L"BUTTON",L"Refresh",GAMEREFRESH,486,233,94,30,WS_TABSTOP|BS_OWNERDRAW);
    refreshGameTargets();
    auto mode=control(L"BUTTON",L"Record mode selected",REPLAY,24,274,556,44,WS_TABSTOP|BS_OWNERDRAW);
    SetWindowSubclass(mode,modeSwitchProc,1,0);
    control(L"BUTTON",L"●  Record",RECORD,24,326,556,44,WS_TABSTOP|BS_OWNERDRAW);
    control(L"BUTTON",L"Save replay",SAVE,310,326,270,44,WS_TABSTOP|BS_OWNERDRAW);
    control(L"STATIC",L"Replay length (seconds)",DURATIONLABEL,24,388,270,22);
    control(L"EDIT",std::to_wstring(settings.seconds).c_str(),DURATION,310,382,270,28,WS_BORDER|WS_TABSTOP|ES_NUMBER);
    label(L"Output resolution",24,424,270); label(L"Frame rate",310,424,270);
    combo(RESOLUTION,24,448,270,{L"Native — match game",L"1280 × 720 (720p)",L"1920 × 1080 (1080p)",L"2560 × 1440 (1440p)",L"3840 × 2160 (4K)"},settings.resolution);
    int fpsIndex=1; for(int i=0;i<4;++i) if(frameRates[i]==settings.fps) fpsIndex=i;
    combo(FPS,310,448,270,{L"24 FPS",L"30 FPS",L"60 FPS",L"120 FPS"},fpsIndex);
    label(L"Video quality",24,494); combo(QUALITY,310,488,270,{L"High quality",L"Balanced",L"Smaller files"},settings.quality==22?0:settings.quality==30?2:1);
    label(L"Output brightness",24,530,270);
    auto brightness=control(TRACKBAR_CLASSW,L"Output brightness",BRIGHTNESS,310,524,146,30,WS_TABSTOP|TBS_HORZ|TBS_NOTICKS);
    SendMessageW(brightness,TBM_SETRANGE,FALSE,MAKELPARAM(25,200));
    SendMessageW(brightness,TBM_SETPAGESIZE,0,10);
    SendMessageW(brightness,TBM_SETPOS,TRUE,std::clamp(settings.brightness,25,200));
    control(L"STATIC",(std::to_wstring(std::clamp(settings.brightness,25,200))+L"%").c_str(),BRIGHTNESSVALUE,462,530,48,22,SS_RIGHT);
    control(L"BUTTON",L"Reset",BRIGHTNESSRESET,518,524,62,30,WS_TABSTOP|BS_OWNERDRAW);
    control(L"BUTTON",L"Include microphone audio",MICROPHONE,24,564,280,30,WS_TABSTOP|BS_AUTOCHECKBOX);
    SendDlgItemMessageW(windowHandle,MICROPHONE,BM_SETCHECK,settings.microphone?BST_CHECKED:BST_UNCHECKED,0);
    std::vector<std::wstring> micNames; int micIndex=settings.micId.empty()?0:-1;
    for(size_t i=0;i<microphones.size();++i) { micNames.push_back(microphones[i].name); if(microphones[i].id==settings.micId) micIndex=(int)i; }
    if(micNames.empty()) { micNames.push_back(L"No microphone detected"); micIndex=0; }
    combo(MICDEVICE,310,564,270,micNames,micIndex);
    EnableWindow(GetDlgItem(windowHandle,MICDEVICE),settings.microphone&&!microphones.empty());
    control(L"BUTTON",L"Include system audio",SYSTEMAUDIO,24,600,280,28,WS_TABSTOP|BS_AUTOCHECKBOX);
    SendDlgItemMessageW(windowHandle,SYSTEMAUDIO,BM_SETCHECK,settings.systemAudio?BST_CHECKED:BST_UNCHECKED,0);
    label(L"Save folder",24,640); control(L"EDIT",settings.folder.c_str(),FOLDER,24,664,454,28,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL);
    control(L"BUTTON",L"Browse...",BROWSE,486,663,94,30,WS_TABSTOP|BS_OWNERDRAW);
    label(L"GLOBAL HOTKEYS",24,714); label(L"Start / Stop",24,742,270); label(L"Save replay",310,742,270);
    for(int i=0;i<2;++i) { auto h=control(HOTKEY_CLASSW,L"",hotkeyControls[i],24+i*286,766,270,30,WS_TABSTOP|WS_BORDER); SendMessageW(h,HKM_SETHOTKEY,settings.keys[i],0); }
    control(L"BUTTON",L"Open save folder",OPEN,24,818,270,36,WS_TABSTOP|BS_OWNERDRAW);
    control(L"BUTTON",L"About",ABOUT,310,818,270,36,WS_TABSTOP|BS_OWNERDRAW);
    control(L"STATIC",(L"v"+updater::widen(PLASTUMREC_VERSION)).c_str(),UPDATESTATUS,24,870,556,24,SS_LEFTNOWORDWRAP|SS_ENDELLIPSIS);
    control(L"STATIC",replayActive?L"Replay ready. Press Start to begin.":L"Ready. Press Record to begin.",STATUS,24,904,556,52);
    EnableWindow(GetDlgItem(windowHandle,SAVE),FALSE); refreshModeUI();
}
LRESULT CALLBACK wndProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    try {
        if(msg==WM_NOTIFY && lp) {
            auto header=reinterpret_cast<NMHDR*>(lp);
            if(header->idFrom==BRIGHTNESS && header->code==NM_CUSTOMDRAW) {
                auto& d=*reinterpret_cast<NMCUSTOMDRAW*>(lp);
                if(d.dwDrawStage==CDDS_PREPAINT) { FillRect(d.hdc,&d.rc,darkBackground); return CDRF_NOTIFYITEMDRAW; }
                if(d.dwDrawStage==CDDS_ITEMPREPAINT) {
                    bool enabled=IsWindowEnabled(header->hwndFrom)!=FALSE;
                    if(d.dwItemSpec==TBCD_CHANNEL || d.dwItemSpec==TBCD_THUMB) {
                        COLORREF color=d.dwItemSpec==TBCD_CHANNEL?RGB(73,77,83):enabled?RGB(224,47,63):RGB(100,105,113);
                        HBRUSH brush=CreateSolidBrush(color); auto oldBrush=SelectObject(d.hdc,brush),oldPen=SelectObject(d.hdc,GetStockObject(NULL_PEN));
                        RoundRect(d.hdc,d.rc.left,d.rc.top,d.rc.right,d.rc.bottom,6,6);
                        SelectObject(d.hdc,oldBrush); SelectObject(d.hdc,oldPen); DeleteObject(brush);
                        if(d.dwItemSpec==TBCD_THUMB && GetFocus()==header->hwndFrom) { RECT focus=d.rc; InflateRect(&focus,2,2); DrawFocusRect(d.hdc,&focus); }
                    }
                    return CDRF_SKIPDEFAULT;
                }
                return CDRF_DODEFAULT;
            }
        }
        if(msg==WM_HSCROLL && lp && (HWND)lp==GetDlgItem(h,BRIGHTNESS)) {
            if(shuttingDown || !IsWindowEnabled((HWND)lp)) return 0;
            int value=std::clamp(int(SendMessageW((HWND)lp,TBM_GETPOS,0,0)),25,200);
            setText(BRIGHTNESSVALUE,std::to_wstring(value)+L"%");
            settingsPending=true; SetTimer(h,2,200,nullptr); return 0;
        }
        if(msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLOREDIT || msg==WM_CTLCOLORLISTBOX || msg==WM_CTLCOLORBTN) {
            bool field=msg==WM_CTLCOLOREDIT || msg==WM_CTLCOLORLISTBOX;
            wchar_t cls[64]; GetClassNameW((HWND)lp,cls,64); if(wcscmp(cls,L"Edit")==0 || wcscmp(cls,HOTKEY_CLASSW)==0) field=true;
            SetTextColor((HDC)wp,IsWindowEnabled((HWND)lp)?RGB(223,226,231):RGB(123,128,137)); SetBkColor((HDC)wp,field?RGB(45,47,51):RGB(30,31,34)); return (LRESULT)(field?darkField:darkBackground);
        }
        if(msg==WM_MEASUREITEM) { ((MEASUREITEMSTRUCT*)lp)->itemHeight=24; return TRUE; }
        if(msg==WM_DRAWITEM) {
            auto& d=*(DRAWITEMSTRUCT*)lp;
            if(d.CtlType==ODT_COMBOBOX) {
                FillRect(d.hDC,&d.rcItem,darkField); SetBkMode(d.hDC,TRANSPARENT); SetTextColor(d.hDC,(d.itemState&ODS_DISABLED)?RGB(123,128,137):RGB(230,232,236));
                int item=d.itemID==(UINT)-1?(int)SendMessageW(d.hwndItem,CB_GETCURSEL,0,0):(int)d.itemID;
                std::wstring text;
                if(item>=0) { auto length=SendMessageW(d.hwndItem,CB_GETLBTEXTLEN,item,0); if(length>=0 && length<65536) { text.resize(size_t(length)+1); SendMessageW(d.hwndItem,CB_GETLBTEXT,item,(LPARAM)text.data()); text.resize(size_t(length)); } }
                RECT r=d.rcItem; r.left+=6; auto old=SelectObject(d.hDC,uiFont); DrawTextW(d.hDC,text.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS); SelectObject(d.hDC,old);
                if(d.itemState&ODS_SELECTED) FrameRect(d.hDC,&d.rcItem,(HBRUSH)GetStockObject(GRAY_BRUSH));
            } else if(d.CtlID==REPLAY) {
                FillRect(d.hDC,&d.rcItem,darkBackground);
                auto oldPen=SelectObject(d.hDC,GetStockObject(NULL_PEN));
                HBRUSH track=CreateSolidBrush(RGB(45,47,51)); auto oldBrush=SelectObject(d.hDC,track);
                RoundRect(d.hDC,0,0,d.rcItem.right,d.rcItem.bottom,16,16);
                bool disabled=(d.itemState&ODS_DISABLED)!=0;
                int middle=d.rcItem.right/2; RECT active{replayActive?middle:4,4,replayActive?d.rcItem.right-4:middle,d.rcItem.bottom-4};
                HBRUSH selected=CreateSolidBrush(disabled?RGB(61,64,69):replayActive?RGB(18,109,128):RGB(178,39,55));
                SelectObject(d.hDC,selected); RoundRect(d.hDC,active.left,active.top,active.right,active.bottom,12,12);
                SelectObject(d.hDC,oldBrush); SelectObject(d.hDC,oldPen); DeleteObject(track); DeleteObject(selected);
                SetBkMode(d.hDC,TRANSPARENT); auto oldFont=SelectObject(d.hDC,titleFont);
                for(int side=0;side<2;++side) {
                    RECT r{side?middle:0,0,side?d.rcItem.right:middle,d.rcItem.bottom};
                    SetTextColor(d.hDC,disabled?RGB(130,135,143):bool(side)==replayActive?RGB(255,255,255):RGB(166,173,184));
                    DrawTextW(d.hDC,side?L"Replay mode":L"Record mode",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
                }
                SelectObject(d.hDC,oldFont);
                if(d.itemState&ODS_FOCUS) { RECT focus=d.rcItem; InflateRect(&focus,-3,-3); DrawFocusRect(d.hDC,&focus); }
            } else if(d.CtlID==BRAND) { FillRect(d.hDC,&d.rcItem,darkBackground); drawBrand(d.hDC); } else drawButton(d); return TRUE;
        }
        if(msg==WM_REPLAYSAVED) { if(!shuttingDown) saveToast::show(double(wp)/1000); return 0; }
        if(msg==WM_CREATE) { windowHandle=h; createUI(); return 0; }
        if(msg==WM_COMMAND || msg==WM_HOTKEY) {
            if(shuttingDown) return 0;
            if(msg==WM_HOTKEY && wp!=1 && wp!=3) return 0;
            int id=msg==WM_HOTKEY?(wp==1?RECORD:SAVE):LOWORD(wp);
            if((id==RECORD || id==STOP || id==SAVE || id==REPLAY) && commandPending) return 0;
            if(id==STOP && !captureActive) return 0;
            if(id==SAVE && (!replayActive || !bufferAvailable)) return 0;
            if(id==GAMEAPP || id==GAMEREFRESH) {
                if(captureActive || commandPending || !IsWindowEnabled(GetDlgItem(h,id))) return 0;
                if(id==GAMEREFRESH || HIWORD(wp)==CBN_DROPDOWN) refreshGameTargets();
                else if(HIWORD(wp)==CBN_SELCHANGE) rememberGameSelection();
                return 0;
            }
            if(id==BRIGHTNESSRESET) {
                if(!IsWindowEnabled(GetDlgItem(h,BRIGHTNESSRESET))) return 0;
                SendDlgItemMessageW(h,BRIGHTNESS,TBM_SETPOS,TRUE,100); setText(BRIGHTNESSVALUE,L"100%");
                autoApplySettings(); return 0;
            }
            if(msg==WM_COMMAND && engine) {
                UINT event=HIWORD(wp);
                bool instant=(id==MICROPHONE || id==SYSTEMAUDIO) && event==BN_CLICKED;
                instant=instant || ((id==FPS || id==QUALITY || id==RESOLUTION || id==MICDEVICE) && event==CBN_SELCHANGE);
                if(id==MICROPHONE && event==BN_CLICKED) EnableWindow(GetDlgItem(h,MICDEVICE),SendDlgItemMessageW(h,MICROPHONE,BM_GETCHECK,0,0)==BST_CHECKED&&!microphones.empty());
                if(instant) { autoApplySettings(); return 0; }
                if((id==DURATION || id==FOLDER || id==HKREC || id==HKSAVE) && event==EN_CHANGE) {
                    settingsPending=true; SetTimer(h,2,500,nullptr); return 0;
                }
            }
            if(id==ABOUT) {
                auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(204),RT_RCDATA);
                std::wstring body=L"PlastumRec — standalone native recorder\n\nH.265 GPU encoding, microphone AAC audio, replay in RAM.\nSettings and requested MP4s are saved. Updates use temporary EXE files. Game capture extracts a temporary helper DLL.\nReplay has a 512 MB RAM limit.\n\n";
                if(resource) { auto bytes=(const char*)LockResource(LoadResource(nullptr,resource)); body+=wide(std::string(bytes,SizeofResource(nullptr,resource))); }
                MessageBoxW(h,body.c_str(),L"About PlastumRec",MB_OK); return 0;
            }
            if(id==RECORD || id==STOP || id==SAVE || id==REPLAY) {
                if(id==REPLAY) rememberMode(!replayActive);
                id=captureAction(id);
                if(id==RECORD) {
                    gamecapture::Target target{}; if(settings.gameCapture) target=selectedGameTarget();
                    applySettings(false);
                    if(settings.gameCapture) { settings.gameWindow=target.window; settings.gamePid=target.pid; settings.gameProcessStarted=target.processStarted; }
                }
                for(int button:{RECORD,SAVE,REPLAY,BROWSE,FOLDER,DURATION,FPS,QUALITY,HKREC,HKSAVE,RESOLUTION,MICROPHONE,MICDEVICE,SYSTEMAUDIO,GAMEAPP,GAMEREFRESH,BRIGHTNESS,BRIGHTNESSVALUE,BRIGHTNESSRESET}) EnableWindow(GetDlgItem(h,button),FALSE);
                commandPending=true; engine->send(id,id==RECORD?settings:Settings{}); setText(STATUS,L"Working...");
            } else if(id==BROWSE) browse(); else if(id==OPEN) { fs::create_directories(settings.folder); ShellExecuteW(h,L"open",settings.folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL); }
            return 0;
        }
        if(msg==WM_UPDATE) {
            std::unique_ptr<Update> u((Update*)lp); setText(STATUS,u->text);
            replayActive=u->replay; captureActive=u->recording; bufferAvailable=u->buffered; commandPending=false;
            fpsOverlay::tick(captureActive);
            if(!shuttingDown) {
                EnableWindow(GetDlgItem(h,RECORD),!u->busy); EnableWindow(GetDlgItem(h,SAVE),u->replay&&u->buffered&&!u->busy); EnableWindow(GetDlgItem(h,REPLAY),!u->busy);
                refreshModeUI();
                for(int id:{BROWSE,FOLDER,DURATION,FPS,QUALITY,HKREC,HKSAVE,RESOLUTION,MICROPHONE,SYSTEMAUDIO,BRIGHTNESS,BRIGHTNESSVALUE,BRIGHTNESSRESET}) EnableWindow(GetDlgItem(h,id),!u->busy);
                EnableWindow(GetDlgItem(h,DURATION),!u->busy&&replayActive);
                EnableWindow(GetDlgItem(h,MICDEVICE),!u->busy&&SendDlgItemMessageW(h,MICROPHONE,BM_GETCHECK,0,0)==BST_CHECKED&&!microphones.empty());
                for(int id:{GAMEAPP,GAMEREFRESH}) EnableWindow(GetDlgItem(h,id),!u->busy&&!captureActive);
            } return 0;
        }
        if(msg==WM_TIMER && wp==2) { KillTimer(h,2); settingsPending=false; autoApplySettings(); return 0; }
        if(msg==WM_TIMER && wp==1) { fpsOverlay::tick(captureActive); pollUpdates(); return 0; }
        if(msg==WM_DISPLAYCHANGE) { fpsOverlay::position(); saveToast::position(); return 0; }
        if(msg==WM_CLOSE) { if(!shuttingDown) { if(settingsPending) { try { applySettings(false); } catch(...) {} } KillTimer(h,2); shuttingDown=true; EnableWindow(h,FALSE); setText(STATUS,L"Finishing recordings before closing..."); engine->send(-1); } return 0; }
        if(msg==WM_EXITREADY) { if(wp) MessageBoxW(h,L"The requested MP4 could not be finalized. It may be incomplete. No temporary or recovery files were created.",L"Recording needs recovery",MB_OK|MB_ICONWARNING); DestroyWindow(h); return 0; }
        if(msg==WM_DESTROY) { for(int i=1;i<=3;++i) UnregisterHotKey(h,i); PostQuitMessage(0); return 0; }
    } catch(const std::exception& e) { MessageBoxW(h,wide(e.what()).c_str(),L"PlastumRec",MB_OK|MB_ICONERROR); }
    return DefWindowProcW(h,msg,wp,lp);
}
void pollUpdates() {
    if(shuttingDown) return;
    if(updateCheck.valid() && updateCheck.wait_for(0ms)==std::future_status::ready) {
        readyUpdate=updateCheck.get();
        setText(UPDATESTATUS,L"v"+updater::widen(PLASTUMREC_VERSION)+L" - "+(readyUpdate.message=="Up to date"?L"Up to date":readyUpdate.path.empty()?L"Check unavailable; restart to retry":L"Update downloaded"));
    }
    if(!readyUpdate.path.empty()) {
        if(captureActive || bufferAvailable || commandPending || settingsPending) {
            setText(UPDATESTATUS,L"Update ready; waiting for idle recorder."); return;
        }
        if(updater::beginInstall(readyUpdate,updater::executable())) {
            setText(UPDATESTATUS,L"Installing update and restarting...");
            SendMessageW(windowHandle,WM_CLOSE,0,0);
        } else { setText(UPDATESTATUS,L"Update could not start. Restart to retry."); readyUpdate={}; }
        return;
    }
    if(!startupUpdateStarted) {
        startupUpdateStarted=true;
        auto target=updater::executable();
        setText(UPDATESTATUS,L"Checking GitHub for updates...");
        updateCheck=std::async(std::launch::async,[target]{return updater::check(target);});
    }
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR commandLine,int show) {
    // Packaging verification runs the actual release EXE without touching the
    // user's running instance, settings, hotkeys or startup updater.
    if(commandLine && std::wstring(commandLine)==L"--self-check") {
        for(int id:{201,203,204,205}) {
            auto resource=FindResourceW(instance,MAKEINTRESOURCEW(id),RT_RCDATA);
            if(!resource || !SizeofResource(instance,resource)) return 2;
            if(id==205) {
                auto bytes=static_cast<const BYTE*>(LockResource(LoadResource(instance,resource)));
                DWORD size=SizeofResource(instance,resource);
                if(!bytes || size<sizeof(IMAGE_DOS_HEADER)) return 3;
                IMAGE_DOS_HEADER dos{}; memcpy(&dos,bytes,sizeof(dos));
                if(dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<0 ||
                   uint64_t(dos.e_lfanew)+sizeof(IMAGE_NT_HEADERS64)>size) return 3;
                IMAGE_NT_HEADERS64 pe{}; memcpy(&pe,bytes+dos.e_lfanew,sizeof(pe));
                if(pe.Signature!=IMAGE_NT_SIGNATURE || pe.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
                   !(pe.FileHeader.Characteristics&IMAGE_FILE_DLL) || pe.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 3;
            }
        }
        return FindResourceW(instance,MAKEINTRESOURCEW(202),RT_GROUP_ICON)?0:4;
    }
    if(updater::installerMode()) return 0;
    HANDLE singleInstance=CreateMutexW(nullptr,TRUE,L"Local\\PlastumRec.SingleInstance");
    if(GetLastError()==ERROR_ALREADY_EXISTS) { HWND existing=FindWindowW(L"PlastumRecWindow",nullptr); if(existing) { ShowWindow(existing,SW_RESTORE); SetForegroundWindow(existing); } if(singleInstance) CloseHandle(singleInstance); return 0; }
    updater::cleanup();
    gamecapture::cleanup();
    SetProcessDPIAware(); CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput graphicsStartup; Gdiplus::GdiplusStartup(&graphicsToken,&graphicsStartup,nullptr);
    loadBrandImage(201,bannerStream,headerBanner); loadBrandImage(203,logoStream,brandLogo); enumerateMicrophones();
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES}; InitCommonControlsEx(&cc);
    wchar_t exe[32768]; GetModuleFileNameW(nullptr,exe,32768); appDir=fs::path(exe).parent_path(); configPath=appDir/L"plastumrec.ini";
    wchar_t folder[32768]; GetPrivateProfileStringW(L"Settings",L"Folder",(appDir/L"Captures").c_str(),folder,32768,configPath.c_str()); settings.folder=folder;
    auto get=[](const wchar_t* key,int value) { return (int)GetPrivateProfileIntW(L"Settings",key,value,configPath.c_str()); };
    settings.seconds=std::clamp(get(L"Seconds",120),4,3600); settings.fps=get(L"FPS",30);
    if(std::find(std::begin(frameRates),std::end(frameRates),settings.fps)==std::end(frameRates)) settings.fps=30;
    settings.resolution=std::clamp(get(L"Resolution",0),0,4); settings.microphone=get(L"Microphone",0)!=0; settings.systemAudio=get(L"SystemAudio",1)!=0;
    wchar_t mic[4096]; GetPrivateProfileStringW(L"Settings",L"MicId",L"",mic,4096,configPath.c_str()); settings.micId=mic;
    settings.quality=get(L"Quality",26); if(settings.quality!=22 && settings.quality!=30) settings.quality=26;
    settings.brightness=loadBrightnessSetting();
    loadModeAndKeys(settings); replayActive=settings.replayMode;
    settings.gameCapture=true; loadGamePreference();
    WNDCLASSEXW wc{}; wc.cbSize=sizeof(wc); wc.lpfnWndProc=wndProc; wc.hInstance=instance; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(202)); wc.hbrBackground=darkBackground; wc.lpszClassName=L"PlastumRecWindow"; RegisterClassExW(&wc);
    RECT rect{0,0,uiWidth,uiHeight}; AdjustWindowRectEx(&rect,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,FALSE,0);
    HWND h=CreateWindowExW(0,wc.lpszClassName,L"PlastumRec",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,nullptr);
    if(!h) return 1;
    BOOL dark=TRUE; DwmSetWindowAttribute(h,20,&dark,sizeof(dark));
    engine=std::make_unique<Engine>(settings);
    if(!registerKeys(settings)) setText(STATUS,L"Hotkeys unavailable. Choose unused combinations.");

    ShowWindow(h,show); UpdateWindow(h); fpsOverlay::create(instance); SetTimer(h,1,1000,nullptr); pollUpdates();
    MSG msg; while(GetMessageW(&msg,nullptr,0,0)>0) { if(!IsDialogMessageW(h,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
    engine.reset(); fpsOverlay::destroy(); saveToast::destroy(); DeleteObject(darkBackground); DeleteObject(darkField); DeleteObject(uiFont); DeleteObject(titleFont); headerBanner.reset(); brandLogo.reset();
    if(bannerStream) bannerStream->Release(); if(logoStream) logoStream->Release();
    Gdiplus::GdiplusShutdown(graphicsToken); CoUninitialize(); if(singleInstance) CloseHandle(singleInstance); return 0;
}
