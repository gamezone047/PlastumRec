#pragma once
#include <windows.h>
#include <cstdint>
#include <cwchar>

namespace gamecapture {
constexpr uint32_t protocolVersion=1;
constexpr int resourceId=205;
constexpr unsigned slotCount=3;
enum Status : LONG { waiting=0, capturing=1, unsupported=2, failed=3, stopped=4 };
// CPU state is published with Interlocked operations. Each shared GPU texture
// has a keyed mutex: producer key 0 -> consumer key 1 -> producer key 0.
struct alignas(8) FrameSlot {
    uint64_t handle;
    volatile LONG64 sequence;
    volatile LONG64 qpc;
};
struct alignas(8) Shared {
    uint32_t version;
    DWORD ownerPid;
    uint64_t window;
    uint32_t fps;
    volatile LONG stop;
    volatile LONG status;
    volatile LONG error;
    volatile LONG64 heartbeat;
    volatile LONG generation;
    uint32_t width,height,format;
    LUID adapter;
    FrameSlot slots[slotCount];
    volatile LONG64 frames;
};
inline void mappingName(wchar_t (&value)[80],DWORD pid) {
    swprintf_s(value,L"Local\\PlastumRecGameCapture_v1_%lu",pid);
}
}
