#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <atomic>
#include <dxgi.h>
#include <wrl/client.h>
namespace fpsOverlay {
inline HWND window=nullptr;
inline HFONT font=nullptr;
inline std::atomic<int> captured{0};
inline bool recording=false;
inline int refreshRate=60;
inline LRESULT CALLBACK procedure(HWND h,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_NCHITTEST) return HTTRANSPARENT;
    if(message==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if(message==WM_ERASEBKGND) return 1;
    if(message==WM_PAINT) {
        PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); RECT r; GetClientRect(h,&r);
        FillRect(dc,&r,(HBRUSH)GetStockObject(BLACK_BRUSH));
        auto previous=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT);
        wchar_t value[32]; swprintf_s(value,L"%d",recording?captured.load():refreshRate);
        SetTextColor(dc,RGB(20,20,20)); TextOutW(dc,5,3,value,(int)wcslen(value));
        SetTextColor(dc,recording?RGB(255,45,45):RGB(45,255,65)); TextOutW(dc,3,1,value,(int)wcslen(value));
        SelectObject(dc,previous); EndPaint(h,&ps); return 0;
    }
    return DefWindowProcW(h,message,wp,lp);
}
inline void position(int display) {
    RECT rect{0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<IDXGIOutput> output;
    if(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->EnumAdapters1(0,&adapter)) && SUCCEEDED(adapter->EnumOutputs((UINT)display,&output))) {
        DXGI_OUTPUT_DESC desc{}; output->GetDesc(&desc); rect=desc.DesktopCoordinates;
        DEVMODEW mode{}; mode.dmSize=sizeof(mode);
        if(EnumDisplaySettingsW(desc.DeviceName,ENUM_CURRENT_SETTINGS,&mode) && mode.dmDisplayFrequency>1) refreshRate=(int)mode.dmDisplayFrequency;
    }
    SetWindowPos(window,HWND_TOPMOST,rect.left+8,rect.top+8,112,44,SWP_NOACTIVATE|SWP_SHOWWINDOW);
}
inline void create(HINSTANCE instance,int display) {
    WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=procedure; cls.lpszClassName=L"PlastumRecFPS";
    RegisterClassW(&cls);
    font=CreateFontW(-34,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,NONANTIALIASED_QUALITY,0,L"Consolas");
    window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"PlastumRec FPS",WS_POPUP,8,8,112,44,nullptr,nullptr,instance,nullptr);
    SetLayeredWindowAttributes(window,RGB(0,0,0),255,LWA_COLORKEY);
    SetWindowDisplayAffinity(window,0x00000011); // WDA_EXCLUDEFROMCAPTURE: HUD stays out of saved video.
    position(display); ShowWindow(window,SW_SHOWNOACTIVATE);
}
inline void tick(bool active) {
    recording=active;
    if(!window) return;
    SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    InvalidateRect(window,nullptr,FALSE);
}
inline void destroy() { if(window) DestroyWindow(window); if(font) DeleteObject(font); window=nullptr; font=nullptr; }
}
