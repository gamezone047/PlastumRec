#pragma once
#include <windows.h>
#include <commctrl.h>
#include <cstdint>
#include <filesystem>
#include <string>
inline const int frameRates[]={24,30,60,120};
inline const int outputWidths[]={0,1280,1920,2560,3840};
inline const int outputHeights[]={0,720,1080,1440,2160};
struct Settings {
    std::filesystem::path folder;
    int seconds=120, fps=30, quality=26, encoder=0, resolution=0;
    int brightness=100; // Output RGB gain in percent; 100 leaves the picture unchanged.
    bool microphone=false, systemAudio=true, replayMode=false;
    // The UI enables game capture. Desktop mode remains for isolated diagnostics.
    bool gameCapture=false;
    bool forceWindowCopy=false; // Isolated compatibility-backend regression tests.
    HWND gameWindow=nullptr;
    DWORD gamePid=0;
    uint64_t gameProcessStarted=0;
    std::wstring micId;
    WORD keys[2]={MAKEWORD(VK_F9,0),MAKEWORD(VK_F11,0)};
};
