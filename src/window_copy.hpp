#pragma once
#include "game_capture.hpp"
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace windowcopy {
// PrintWindow is synchronous and may block inside another application. Only
// this detached worker calls it; the recorder consumes completed CPU images.
// A stopped worker owns its state until the call returns, never a raw Capture
// pointer. No thread is terminated and no selected application is modified.
class Capture {
    enum SlotState : unsigned { free=0,writing=1,ready=2,reading=3 };
    enum Failure : unsigned { healthy=0,closed=1,resized=2,copyFailed=3,workerFailed=4 };
    struct Slot {
        HBITMAP bitmap=nullptr;
        void* pixels=nullptr;
        std::atomic<unsigned> state{free};
        std::atomic<uint64_t> sequence{0};
        std::atomic<int64_t> timestamp{0};
    };
    struct State {
        HWND target=nullptr;
        DWORD pid=0;
        uint64_t processStarted=0;
        HANDLE process=nullptr,startup=nullptr,finishedEvent=nullptr,stopEvent=nullptr,consumedEvent=nullptr;
        UINT width=0,height=0;
        int fps=30;
        std::array<Slot,3> slots;
        std::atomic<bool> stop{false},finished{false};
        std::atomic<unsigned> failure{healthy};
        std::atomic<DWORD> error{ERROR_SUCCESS};
        std::atomic<uint64_t> inCallSince{0},frames{0};
        ~State() {
            for(auto& slot:slots) if(slot.bitmap) DeleteObject(slot.bitmap);
            if(process) CloseHandle(process);
            if(startup) CloseHandle(startup);
            if(finishedEvent) CloseHandle(finishedEvent);
            if(stopEvent) CloseHandle(stopEvent);
            if(consumedEvent) CloseHandle(consumedEvent);
        }
    };
    struct Registry { std::mutex mutex; std::vector<std::weak_ptr<State>> workers; };
    static Registry& registry() {
        // Never destroy a registry mutex under CRT shutdown while a stalled
        // detached worker is still alive. Windows reclaims this tiny registry.
        static Registry* value=new Registry;
        return *value;
    }
    std::shared_ptr<State> state;
    uint64_t consumed=0;
    static unsigned sourceStatus(const State& value) {
        DWORD pid=0; GetWindowThreadProcessId(value.target,&pid);
        if(!IsWindow(value.target) || pid!=value.pid || WaitForSingleObject(value.process,0)!=WAIT_TIMEOUT) return closed;
        if(IsIconic(value.target)) return healthy;
        RECT size{};
        if(!GetClientRect(value.target,&size)) return closed;
        return UINT(size.right-size.left)!=value.width || UINT(size.bottom-size.top)!=value.height?resized:healthy;
    }
    static void fail(const std::shared_ptr<State>& value,unsigned reason,DWORD code=ERROR_SUCCESS) noexcept {
        value->error=code; value->failure=reason; SetEvent(value->startup);
    }
    static void throwFailure(unsigned reason,DWORD code) {
        if(reason==closed) throw gamecapture::SourceEnded("The selected game closed. Recording has stopped.");
        if(reason==resized) throw gamecapture::SourceEnded("The game changed its window size. The recorded video has been kept; press Record to start again.");
        auto text=std::string(reason==workerFailed?"The window capture worker could not start":"The selected application stopped providing window images");
        if(code) text+=" (error "+std::to_string(code)+")";
        text+=". The recorded video has been kept; restart recording when the game is ready.";
        throw gamecapture::SourceEnded(text.c_str());
    }
    static void run(std::shared_ptr<State> value) noexcept {
        HDC dc=nullptr;
        HGDIOBJ original=nullptr;
        try {
            dc=CreateCompatibleDC(nullptr);
            if(!dc) { fail(value,workerFailed,GetLastError()); }
            else {
                LARGE_INTEGER frequency{},clock{}; QueryPerformanceFrequency(&frequency); QueryPerformanceCounter(&clock);
                const int64_t interval=std::max<int64_t>(1,frequency.QuadPart/value->fps);
                int64_t next=clock.QuadPart; uint64_t sequence=0,failedSince=0;
                while(!value->stop.load()) {
                    unsigned source=sourceStatus(*value);
                    if(source!=healthy) { fail(value,source); break; }
                    if(IsIconic(value->target) || !IsWindowVisible(value->target)) {
                        if(WaitForSingleObject(value->stopEvent,50)==WAIT_OBJECT_0) break;
                        QueryPerformanceCounter(&clock); next=clock.QuadPart; continue;
                    }
                    // Keep at most one completed image ahead of the recorder.
                    // Encoder backpressure must not keep asking the game to
                    // repaint images that will only be overwritten unread.
                    bool unread=false;
                    for(auto& slot:value->slots) if(slot.state.load()==ready) { unread=true; break; }
                    if(unread) { WaitForSingleObject(value->consumedEvent,50); continue; }
                    QueryPerformanceCounter(&clock);
                    if(clock.QuadPart<next) {
                        DWORD delay=DWORD(std::clamp<int64_t>((next-clock.QuadPart)*1000/frequency.QuadPart,1,50));
                        if(WaitForSingleObject(value->stopEvent,delay)==WAIT_OBJECT_0) break;
                        continue;
                    }
                    Slot* selected=nullptr;
                    for(auto& slot:value->slots) {
                        unsigned expected=free;
                        if(slot.state.compare_exchange_strong(expected,writing)) { selected=&slot; break; }
                    }
                    if(!selected) { if(WaitForSingleObject(value->stopEvent,1)==WAIT_OBJECT_0) break; continue; }
                    HGDIOBJ previous=SelectObject(dc,selected->bitmap);
                    if(!previous || previous==HGDI_ERROR) { selected->state=free; fail(value,workerFailed,GetLastError()); break; }
                    if(!original) original=previous;
                    value->inCallSince=GetTickCount64(); SetLastError(ERROR_SUCCESS);
                    LARGE_INTEGER callStarted{}; QueryPerformanceCounter(&callStarted);
                    BOOL success=PrintWindow(value->target,dc,PW_CLIENTONLY|PW_RENDERFULLCONTENT);
                    DWORD error=success?ERROR_SUCCESS:GetLastError(); GdiFlush();
                    QueryPerformanceCounter(&clock); value->inCallSince=0;
                    // A costly synchronous copy must leave the game time to
                    // render. Never run back-to-back or catch up missed slots:
                    // cap this compatibility path's capture duty to 50%.
                    // Fast copies still meet the selected frame-rate ceiling.
                    const auto recovery=std::max<int64_t>(frequency.QuadPart/1000,clock.QuadPart-callStarted.QuadPart);
                    next=std::max(next+interval,clock.QuadPart+recovery);
                    SelectObject(dc,original);
                    if(value->stop.load()) { selected->state=free; break; }
                    source=sourceStatus(*value);
                    if(source!=healthy) { selected->state=free; fail(value,source); break; }
                    if(!success) {
                        selected->state=free;
                        auto now=GetTickCount64(); if(!failedSince) failedSince=now;
                        if(now-failedSince>=1000) { fail(value,copyFailed,error); break; }
                        continue;
                    }
                    failedSince=0;
                    selected->timestamp=clock.QuadPart; selected->sequence=++sequence;
                    selected->state.store(ready); value->frames.fetch_add(1); SetEvent(value->startup);
                }
            }
        } catch(...) { fail(value,workerFailed,ERROR_GEN_FAILURE); }
        if(dc) { if(original) SelectObject(dc,original); DeleteDC(dc); }
        value->inCallSince=0; value->finished=true;
        SetEvent(value->startup); SetEvent(value->finishedEvent);
    }
public:
    Capture(HWND window,DWORD expectedPid,uint64_t expectedStarted,int fps) {
        auto value=std::make_shared<State>(); value->target=window; value->pid=expectedPid;
        value->processStarted=expectedStarted; value->fps=std::clamp(fps,1,120);
        DWORD pid=0; GetWindowThreadProcessId(window,&pid);
        if(!window || !expectedPid || !expectedStarted || pid!=expectedPid || !IsWindow(window))
            throw std::runtime_error("The selected application changed before window capture started.");
        value->process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);
        FILETIME created{},exited{},kernel{},user{};
        if(!value->process || WaitForSingleObject(value->process,0)!=WAIT_TIMEOUT ||
           !GetProcessTimes(value->process,&created,&exited,&kernel,&user) ||
           ((uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime)!=expectedStarted)
            throw std::runtime_error("The selected application closed or restarted before window capture began.");
        RECT size{};
        if(!GetClientRect(window,&size) || size.right<=size.left || size.bottom<=size.top)
            throw std::runtime_error("The selected application has no capture area.");
        value->width=UINT(size.right-size.left); value->height=UINT(size.bottom-size.top);
        constexpr uint64_t maximumPoolBytes=256ull*1024*1024;
        uint64_t bytes=uint64_t(value->width)*value->height*4;
        if(bytes>maximumPoolBytes/value->slots.size()) throw std::runtime_error("The selected window is too large for the window capture buffer.");
        value->startup=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        value->finishedEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        value->stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        value->consumedEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!value->startup || !value->finishedEvent || !value->stopEvent || !value->consumedEvent) throw std::runtime_error("Cannot create window capture synchronization.");
        {
            auto& entries=registry(); std::lock_guard<std::mutex> lock(entries.mutex);
            entries.workers.erase(std::remove_if(entries.workers.begin(),entries.workers.end(),[](const std::weak_ptr<State>& item) {
                auto old=item.lock(); return !old || old->finished.load();
            }),entries.workers.end());
            for(auto& item:entries.workers) if(auto old=item.lock()) {
                if(old->pid==expectedPid && old->processStarted==expectedStarted)
                    throw std::runtime_error("The previous capture of this application is still finishing. Wait for it to respond, or restart the application.");
            }
            // Bound retained memory even if several different applications
            // stop responding to PrintWindow. Normal recording has one worker.
            if(entries.workers.size()>=2) throw std::runtime_error("Previous window capture workers have not finished. Close their applications or restart PlastumRec before recording again.");
            entries.workers.emplace_back(value);
        }
        BITMAPINFO bitmap{}; bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth=LONG(value->width); bitmap.bmiHeader.biHeight=-LONG(value->height);
        bitmap.bmiHeader.biPlanes=1; bitmap.bmiHeader.biBitCount=32; bitmap.bmiHeader.biCompression=BI_RGB;
        for(auto& slot:value->slots) {
            slot.bitmap=CreateDIBSection(nullptr,&bitmap,DIB_RGB_COLORS,&slot.pixels,nullptr,0);
            if(!slot.bitmap || !slot.pixels) throw std::runtime_error("Cannot allocate window capture images.");
            std::memset(slot.pixels,0,size_t(bytes));
        }
        state=value;
        try {
            std::thread(&Capture::run,value).detach();
            DWORD result=WaitForSingleObject(value->startup,3000);
            if(result!=WAIT_OBJECT_0) throw std::runtime_error("The selected application did not provide a window image within three seconds.");
            auto failure=value->failure.load(); if(failure!=healthy) throwFailure(failure,value->error.load());
            if(!value->frames.load()) throw std::runtime_error("The selected application did not provide a window image.");
        } catch(...) { stop(); throw; }
    }
    Capture(const Capture&)=delete;
    Capture& operator=(const Capture&)=delete;
    ~Capture() { stop(); }
    void stop() noexcept {
        auto value=std::move(state); if(!value) return;
        value->stop=true; SetEvent(value->stopEvent); SetEvent(value->consumedEvent);
        WaitForSingleObject(value->finishedEvent,250);
        // The worker retains value if PrintWindow is still blocked. Its DIBs,
        // process handle and events cannot be freed while it is using them.
    }
    UINT width() const { return state?state->width:0; }
    UINT height() const { return state?state->height:0; }
    HWND window() const { return state?state->target:nullptr; }
    void heartbeat() const {
        if(!state) throw gamecapture::SourceEnded("Window capture has stopped.");
        auto source=sourceStatus(*state); if(source!=healthy) throwFailure(source,ERROR_SUCCESS);
        auto failure=state->failure.load(); if(failure!=healthy) throwFailure(failure,state->error.load());
        auto began=state->inCallSince.load();
        if(began && GetTickCount64()-began>3000)
            throw gamecapture::SourceEnded("The selected application is not responding to window capture. The recorded video has been kept; wait for the application to respond before restarting.");
        if(state->finished.load()) throw gamecapture::SourceEnded("Window capture has stopped.");
    }
    bool copy(ID3D11DeviceContext* context,ID3D11Texture2D* destination) {
        heartbeat();
        if(IsIconic(state->target) || !IsWindowVisible(state->target)) return false;
        if(!context || !destination) throw std::runtime_error("The window capture destination is unavailable.");
        D3D11_TEXTURE2D_DESC desc{}; destination->GetDesc(&desc);
        if(desc.Width!=state->width || desc.Height!=state->height || desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)
            throw std::runtime_error("The window capture destination has an incompatible format.");
        for(unsigned attempt=0;attempt<state->slots.size();++attempt) {
            Slot* selected=nullptr; uint64_t newest=consumed;
            for(auto& slot:state->slots) if(slot.state.load()==ready) {
                auto sequence=slot.sequence.load(); if(sequence>newest) { newest=sequence; selected=&slot; }
            }
            if(!selected) return false;
            unsigned expected=ready; if(!selected->state.compare_exchange_strong(expected,reading)) continue;
            struct Release { Slot* slot; HANDLE consumed; ~Release() { slot->state.store(free); SetEvent(consumed); } } release{selected,state->consumedEvent};
            auto sequence=selected->sequence.load(); if(sequence<=consumed) continue;
            LARGE_INTEGER now{},frequency{}; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&frequency);
            if(now.QuadPart-selected->timestamp.load()>frequency.QuadPart/4) { consumed=sequence; return false; }
            // UpdateSubresource snapshots this CPU input before returning, so
            // the worker may reuse the DIB after the slot is released.
            context->UpdateSubresource(destination,0,nullptr,selected->pixels,state->width*4,0);
            consumed=sequence; return true;
        }
        return false;
    }
};
}
