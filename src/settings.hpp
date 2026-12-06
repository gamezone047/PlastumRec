#pragma once
#include <windows.h>
#include <commctrl.h>
#include <filesystem>
#include <string>
inline const int frameRates[]={24,30,60,120};
inline const int outputWidths[]={0,1280,1920,2560,3840};
inline const int outputHeights[]={0,720,1080,1440,2160};
struct Settings {
    std::filesystem::path folder;
    int seconds=120, fps=30, quality=26, display=0, encoder=0, resolution=0;
    bool microphone=false;
    std::wstring micId;
    WORD keys[3]={MAKEWORD(VK_F9,HOTKEYF_CONTROL|HOTKEYF_SHIFT),MAKEWORD(VK_F10,HOTKEYF_CONTROL|HOTKEYF_SHIFT),MAKEWORD(VK_F11,HOTKEYF_CONTROL|HOTKEYF_SHIFT)};
};
