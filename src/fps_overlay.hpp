#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <wrl/client.h>
namespace fpsOverlay {
inline HWND window=nullptr;
inline HFONT font=nullptr;
inline bool recording=false;
inline LRESULT CALLBACK procedure(HWND h,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_NCHITTEST) return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if(message==WM_ERASEBKGND) return 1;
    if(message==WM_PAINT) {
        PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); RECT r; GetClientRect(h,&r);
        FillRect(dc,&r,(HBRUSH)GetStockObject(BLACK_BRUSH));
        auto previous=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT);
        const wchar_t* value=L"rec";
        SetTextColor(dc,RGB(20,20,20)); TextOutW(dc,5,3,value,(int)wcslen(value));
        SetTextColor(dc,RGB(255,45,45)); TextOutW(dc,3,1,value,(int)wcslen(value));
        SelectObject(dc,previous); EndPaint(h,&ps); return 0;
    }
    return DefWindowProcW(h,message,wp,lp);
}
inline RECT bounds() {
    MONITORINFO info{sizeof(info)}; info.rcMonitor={0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY),&info);
    int width=72;
    if(font) {
        HDC dc=GetDC(nullptr);
        if(dc) {
            auto old=SelectObject(dc,font); SIZE text{};
            if(GetTextExtentPoint32W(dc,L"rec",3,&text)) width=text.cx+8;
            SelectObject(dc,old); ReleaseDC(nullptr,dc);
        }
    }
    return {info.rcMonitor.left+8,info.rcMonitor.top+8,info.rcMonitor.left+8+width,info.rcMonitor.top+52};
}
inline void position() {
    auto r=bounds();
    RECT current{};
    if(window && (!GetWindowRect(window,&current) || !EqualRect(&r,&current)))
        SetWindowPos(window,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE);
}
inline void create(HINSTANCE instance) {
    recording=false;
    WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=procedure; cls.lpszClassName=L"PlastumRecRecordingIndicator";
    RegisterClassW(&cls);
    font=CreateFontW(-34,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,NONANTIALIASED_QUALITY,0,L"Consolas");
    window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"PlastumRec rec",WS_POPUP,8,8,112,44,nullptr,nullptr,instance,nullptr);
    SetLayeredWindowAttributes(window,RGB(0,0,0),255,LWA_COLORKEY);
    SetWindowDisplayAffinity(window,0x00000011); // WDA_EXCLUDEFROMCAPTURE: HUD stays out of saved video.
    position(); ShowWindow(window,SW_HIDE);
}
inline void tick(bool active) {
    if(recording==active) return;
    recording=active;
    if(!window) return;
    if(!active) { ShowWindow(window,SW_HIDE); return; }
    position();
    // The topmost style persists. Re-raising/repainting this unchanged HUD
    // every second needlessly disturbs fullscreen composition.
    ShowWindow(window,SW_SHOWNOACTIVATE);
    InvalidateRect(window,nullptr,FALSE);
}
inline void destroy() { if(window) DestroyWindow(window); if(font) DeleteObject(font); window=nullptr; font=nullptr; recording=false; }
}
