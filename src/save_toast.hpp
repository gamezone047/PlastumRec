#pragma once
#include "fps_overlay.hpp"
#include <string>
namespace saveToast {
inline HWND window=nullptr;
inline HFONT font=nullptr;
inline std::wstring message;
inline std::wstring textFor(double seconds) {
    // Round before splitting, so 59.96 seconds displays as 01:00.0.
    int tenths=(int)std::llround(seconds*10); wchar_t text[120];
    swprintf_s(text,L"Replay saved\nDuration: %02d:%02d.%d",tenths/600,(tenths/10)%60,tenths%10); return text;
}
inline LRESULT CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_NCHITTEST) return HTTRANSPARENT;
    if(msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if(msg==WM_TIMER) { ShowWindow(h,SW_HIDE); KillTimer(h,1); return 0; }
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps; auto dc=BeginPaint(h,&ps); RECT r; GetClientRect(h,&r);
        HBRUSH bg=CreateSolidBrush(RGB(38,40,44)); FillRect(dc,&r,bg); DeleteObject(bg);
        SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(115,230,156)); auto old=SelectObject(dc,font);
        InflateRect(&r,-20,-22); DrawTextW(dc,message.c_str(),-1,&r,DT_CENTER|DT_WORDBREAK);
        SelectObject(dc,old); EndPaint(h,&ps); return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
inline void show(double seconds) {
    if(!window) {
        auto instance=GetModuleHandleW(nullptr); WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=procedure; cls.lpszClassName=L"PlastumRecSaved"; RegisterClassW(&cls);
        font=CreateFontW(-23,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TRANSPARENT,cls.lpszClassName,L"Replay saved",WS_POPUP,0,0,380,116,nullptr,nullptr,instance,nullptr);
        SetLayeredWindowAttributes(window,0,245,LWA_ALPHA);
        SetWindowRgn(window,CreateRoundRectRgn(0,0,380,116,16,16),FALSE);
        SetWindowDisplayAffinity(window,0x00000011);
    }
    message=textFor(seconds);
    MONITORINFO monitor{sizeof(monitor)}; GetMonitorInfoW(MonitorFromWindow(fpsOverlay::window,MONITOR_DEFAULTTOPRIMARY),&monitor);
    auto r=monitor.rcMonitor;
    SetWindowPos(window,HWND_TOPMOST,r.left+(r.right-r.left-380)/2,r.top+(r.bottom-r.top-116)/2,380,116,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    InvalidateRect(window,nullptr,TRUE); SetTimer(window,1,3500,nullptr);
}
inline void destroy() { if(window) DestroyWindow(window); if(font) DeleteObject(font); }
}
