#pragma once
#include "fps_overlay.hpp"
#include <string>
#include <cmath>
#include <algorithm>
namespace saveToast {
inline HWND window=nullptr;
inline HFONT font=nullptr;
inline std::wstring message;
inline std::wstring textFor(double seconds) {
    // Round before splitting, so 59.96 seconds displays as 01:00.0.
    int tenths=(int)std::llround(seconds*10); wchar_t text[120];
    swprintf_s(text,L"Replay saved · %02d:%02d.%d",tenths/600,(tenths/10)%60,tenths%10); return text;
}
inline LRESULT CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_NCHITTEST) return HTTRANSPARENT;
    if(msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if(msg==WM_TIMER) { ShowWindow(h,SW_HIDE); KillTimer(h,1); return 0; }
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps; auto dc=BeginPaint(h,&ps); RECT r; GetClientRect(h,&r);
        HBRUSH bg=CreateSolidBrush(RGB(38,40,44)); FillRect(dc,&r,bg); DeleteObject(bg);
        SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(115,230,156)); auto old=SelectObject(dc,font);
        InflateRect(&r,-12,0); DrawTextW(dc,message.c_str(),-1,&r,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        SelectObject(dc,old); EndPaint(h,&ps); return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
inline void position() {
    if(!window) return;
    int width=320;
    HDC dc=GetDC(window);
    if(dc) {
        auto old=SelectObject(dc,font); SIZE text{};
        if(GetTextExtentPoint32W(dc,message.c_str(),int(message.size()),&text)) width=text.cx+24;
        SelectObject(dc,old); ReleaseDC(window,dc);
    }
    // The anchor is independent of visibility, so saving a stopped replay
    // stays in the same place without making the red rec indicator reappear.
    fpsOverlay::position(); auto indicator=fpsOverlay::bounds();
    MONITORINFO monitor{sizeof(monitor)};
    if(GetMonitorInfoW(MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY),&monitor))
        width=std::max(1,std::min(width,int(monitor.rcMonitor.right-indicator.right-20)));
    auto region=CreateRoundRectRgn(0,0,width,44,10,10);
    if(region && !SetWindowRgn(window,region,FALSE)) DeleteObject(region);
    SetWindowPos(window,HWND_TOPMOST,indicator.right+12,indicator.top,width,44,SWP_NOACTIVATE);
}
inline void show(double seconds) {
    if(!window) {
        auto instance=GetModuleHandleW(nullptr); WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=procedure; cls.lpszClassName=L"PlastumRecSaved"; RegisterClassW(&cls);
        font=CreateFontW(-23,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TRANSPARENT,cls.lpszClassName,L"Replay saved",WS_POPUP,0,0,320,44,nullptr,nullptr,instance,nullptr);
        SetLayeredWindowAttributes(window,0,245,LWA_ALPHA);
        SetWindowDisplayAffinity(window,0x00000011);
    }
    message=textFor(seconds); position();
    ShowWindow(window,SW_SHOWNOACTIVATE);
    InvalidateRect(window,nullptr,TRUE); SetTimer(window,1,3500,nullptr);
}
inline void destroy() { if(window) DestroyWindow(window); if(font) DeleteObject(font); window=nullptr; font=nullptr; }
}
