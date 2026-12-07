#pragma once
#include "game_protocol.hpp"
#include <d3d11.h>
#include <dxgi.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace gamecapture {
class SourceEnded : public std::runtime_error {
public: explicit SourceEnded(const char* message):std::runtime_error(message) {}
};
struct StartupDiagnostics {
    LONG stage=startupNotStarted;
    LONG presentCalls=0,targetPresentCalls=0,directQueueCalls=0,targetQueueCalls=0,error=0;
    std::string text() const {
        return "stage="+std::to_string(stage)+"; present="+std::to_string(presentCalls)+
            "; target-present="+std::to_string(targetPresentCalls)+"; direct-queue="+std::to_string(directQueueCalls)+
            "; target-queue="+std::to_string(targetQueueCalls)+"; error="+std::to_string(uint32_t(error));
    }
};
inline StartupDiagnostics readStartupDiagnostics(const Shared& info) {
    // These naturally aligned 32-bit volatile reads are atomic on our x64
    // target and also work with read-only diagnostic mappings. The snapshot
    // may span adjacent frames; it is not used to synchronize capture.
    return {info.startupStage,info.presentCalls,info.targetPresentCalls,info.directQueueCalls,info.targetQueueCalls,info.error};
}
inline std::string startupTimeoutMessage(const StartupDiagnostics& d) {
    if(d.stage==startupNotStarted)
        return "The game did not start its capture helper. Keep the game open and try again. It may not allow direct capture.";
    if(d.stage<startupHooksReady)
        return "The game's capture helper did not finish starting. Restart the game and try again.";
    if(!d.presentCalls)
        return "The capture helper started, but no DirectX frames reached it. Bring the game to the foreground and try again.";
    if(!d.targetPresentCalls)
        return "The helper received frames from another game window, but not the selected one. Refresh Application and choose the active game window.";
    if(d.stage==startupWaitingForQueue && !d.targetQueueCalls)
        return "The game is presenting DirectX 12 frames, but its graphics queue is not available for capture.";
    return "The helper received game frames, but could not prepare them for capture. Restart the game and try again.";
}
class StartupError : public std::runtime_error {
public:
    const StartupDiagnostics diagnostics;
    explicit StartupError(StartupDiagnostics value):std::runtime_error(startupTimeoutMessage(value)),diagnostics(value) {}
};
// Persist executablePath as the application's default, never a PID or HWND.
// The remaining fields identify one live instance for this recorder session.
struct Target {
    HWND window=nullptr;
    DWORD pid=0;
    std::wstring title,executablePath,executableName;
    uint64_t processStarted=0;
};
inline bool sameExecutablePath(const std::wstring& left,const std::wstring& right) {
    return !left.empty() && !right.empty() &&
        CompareStringOrdinal(left.c_str(),-1,right.c_str(),-1,TRUE)==CSTR_EQUAL;
}
inline bool allowsWindowCopy(const std::wstring& executablePath) {
    auto name=std::filesystem::path(executablePath).filename().wstring();
    return CompareStringOrdinal(name.c_str(),-1,L"dota2.exe",-1,TRUE)!=CSTR_EQUAL;
}
namespace detail {
using Microsoft::WRL::ComPtr;
struct Handle {
    HANDLE value=nullptr;
    Handle()=default;
    explicit Handle(HANDLE h):value(h) {}
    ~Handle() { reset(); }
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    void reset(HANDLE h=nullptr) { if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); value=h; }
    explicit operator bool() const { return value && value!=INVALID_HANDLE_VALUE; }
};
inline std::string failure(const char* message,DWORD code=GetLastError()) {
    return std::string(message)+" (error "+std::to_string(code)+").";
}
inline std::wstring lower(std::wstring text) {
    std::transform(text.begin(),text.end(),text.begin(),[](wchar_t c){return wchar_t(towlower(c));}); return text;
}
struct Module { std::wstring name,path; uintptr_t address=0; };
inline std::vector<Module> modules(DWORD pid) {
    Handle snapshot;
    for(unsigned attempt=0;attempt<5;++attempt) {
        snapshot.reset(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid));
        if(snapshot || GetLastError()!=ERROR_BAD_LENGTH) break;
    }
    std::vector<Module> result;
    if(!snapshot) return result;
    MODULEENTRY32W entry{}; entry.dwSize=sizeof(entry);
    if(Module32FirstW(snapshot.value,&entry)) do {
        result.push_back({lower(entry.szModule),entry.szExePath,uintptr_t(entry.modBaseAddr)});
    } while(Module32NextW(snapshot.value,&entry));
    return result;
}
inline bool is64Bit(HANDLE process) {
    BOOL wow=FALSE; return IsWow64Process(process,&wow) && !wow;
}
inline bool processIdentity(DWORD pid,std::wstring& path,uint64_t& started) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
    if(!process || WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT) return false;
    wchar_t image[32768]; DWORD length=DWORD(std::size(image));
    FILETIME created{},exited{},kernel{},user{};
    if(!QueryFullProcessImageNameW(process.value,0,image,&length) ||
       !GetProcessTimes(process.value,&created,&exited,&kernel,&user)) return false;
    path.assign(image,length); started=(uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
    return started!=0;
}
inline bool eligible(HWND window,DWORD& pid) {
    if(!IsWindowVisible(window) || GetAncestor(window,GA_ROOT)!=window || GetWindow(window,GW_OWNER) ||
       (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)) return false;
    GetWindowThreadProcessId(window,&pid);
    if(!pid || pid==GetCurrentProcessId()) return false;
    RECT rect{}; if(!GetClientRect(window,&rect) || rect.right<320 || rect.bottom<180) return false;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    if(!process || !is64Bit(process.value)) return false;
    wchar_t path[32768]; DWORD length=DWORD(std::size(path));
    if(!QueryFullProcessImageNameW(process.value,0,path,&length)) return false;
    auto name=lower(std::filesystem::path(std::wstring(path,length)).filename().wstring());
    static const wchar_t* excluded[]={L"explorer.exe",L"dwm.exe",L"shellexperiencehost.exe",L"startmenuexperiencehost.exe",
        L"applicationframehost.exe",L"searchapp.exe",L"searchhost.exe",L"chrome.exe",L"msedge.exe",L"msedgewebview2.exe",
        L"firefox.exe",L"opera.exe",L"brave.exe",L"iexplore.exe",L"steam.exe",L"steamwebhelper.exe",L"battle.net.exe",
        L"agent.exe",L"epicgameslauncher.exe",L"epicwebhelper.exe",L"riotclientservices.exe",L"riotclientux.exe",
        L"discord.exe",L"obs64.exe",L"plastumrec.exe",L"codex.exe",L"code.exe",L"devenv.exe",L"systemsettings.exe",
        L"chatgpt.exe",L"overwolf.exe",L"nvidia overlay.exe",L"powertoys.quickaccess.exe",L"microsoft.media.player.exe",L"calculatorapp.exe"};
    for(auto excludedName:excluded) if(name==excludedName) return false;
    bool dxgi=false,graphics=false;
    for(auto& module:modules(pid)) {
        dxgi=dxgi || module.name==L"dxgi.dll";
        graphics=graphics || module.name==L"d3d11.dll" || module.name==L"d3d12.dll";
    }
    return dxgi && graphics;
}
struct Candidate { HWND window; DWORD pid; uint64_t area; };
inline BOOL CALLBACK enumerate(HWND window,LPARAM parameter) {
    DWORD pid=0;
    if(eligible(window,pid)) {
        RECT r{}; GetClientRect(window,&r); auto area=uint64_t(r.right)*r.bottom;
        auto& candidates=*reinterpret_cast<std::vector<Candidate>*>(parameter);
        for(auto& candidate:candidates) if(candidate.pid==pid) {
            if(area>candidate.area) candidate={window,pid,area}; return TRUE;
        }
        candidates.push_back({window,pid,area});
    }
    return TRUE;
}
inline BOOL CALLBACK enumerateTargets(HWND window,LPARAM parameter) {
    DWORD pid=0;
    if(!eligible(window,pid)) return TRUE;
    Target target; target.window=window; target.pid=pid;
    if(!processIdentity(pid,target.executablePath,target.processStarted)) return TRUE;
    // A window can disappear while processes/modules are being inspected.
    DWORD currentPid=0; GetWindowThreadProcessId(window,&currentPid);
    if(currentPid!=pid || !IsWindowVisible(window)) return TRUE;
    wchar_t title[1024]{}; GetWindowTextW(window,title,int(std::size(title)));
    target.title=title;
    target.executableName=std::filesystem::path(target.executablePath).filename().wstring();
    if(target.title.empty()) target.title=target.executableName;
    reinterpret_cast<std::vector<Target>*>(parameter)->push_back(std::move(target));
    return TRUE;
}
inline std::filesystem::path temporaryRoot() {
    wchar_t value[32768];
    DWORD length=GetEnvironmentVariableW(L"PLASTUMREC_CAPTURE_TEMP",value,DWORD(std::size(value)));
    if(length && length<std::size(value)) return std::filesystem::path(value)/L"PlastumRecCapture";
    length=GetTempPathW(DWORD(std::size(value)),value);
    if(!length || length>=std::size(value)) throw std::runtime_error("Cannot find a temporary folder for game capture.");
    return std::filesystem::path(value)/L"PlastumRecCapture";
}
// Only our one known DLL and empty session directories are ever removed. A
// helper still mapped into a game remains locked and is retried next launch.
inline void cleanupStale(const std::filesystem::path& root) noexcept {
    try {
        std::error_code ec;
        for(std::filesystem::directory_iterator it(root,ec),end; !ec && it!=end;it.increment(ec)) {
            const auto& entry=*it;
            auto name=entry.path().filename().wstring();
            DWORD attributes=GetFileAttributesW(entry.path().c_str());
            if(name.compare(0,8,L"session-") || attributes==INVALID_FILE_ATTRIBUTES ||
               !(attributes&FILE_ATTRIBUTE_DIRECTORY) || (attributes&FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            wchar_t* afterPid=nullptr; unsigned long owner=wcstoul(name.c_str()+8,&afterPid,10);
            if(!owner || !afterPid || *afterPid!=L'-') continue;
            Handle liveOwner(OpenProcess(SYNCHRONIZE,FALSE,DWORD(owner)));
            if((liveOwner && WaitForSingleObject(liveOwner.value,0)==WAIT_TIMEOUT) || (!liveOwner && GetLastError()==ERROR_ACCESS_DENIED)) continue;
            auto file=entry.path()/L"PlastumRecCapture.dll";
            DeleteFileW(file.c_str()); RemoveDirectoryW(entry.path().c_str());
        }
    } catch(...) {}
}
inline bool sameFile(const std::wstring& path,const uint8_t* bytes,DWORD count) {
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file) return false;
    LARGE_INTEGER size{}; if(!GetFileSizeEx(file.value,&size) || size.QuadPart!=count) return false;
    std::array<uint8_t,65536> block{};
    for(DWORD offset=0;offset<count;) {
        DWORD chunk=std::min<DWORD>(DWORD(block.size()),count-offset),read=0;
        if(!ReadFile(file.value,block.data(),chunk,&read,nullptr) || read!=chunk || std::memcmp(block.data(),bytes+offset,chunk)) return false;
        offset+=chunk;
    }
    return true;
}
}

inline void cleanup() noexcept {
    try { detail::cleanupStale(detail::temporaryRoot()); } catch(...) {}
}

inline std::vector<Target> listTargets() {
    std::vector<Target> targets;
    EnumWindows(detail::enumerateTargets,reinterpret_cast<LPARAM>(&targets));
    std::sort(targets.begin(),targets.end(),[](const Target& left,const Target& right) {
        const auto leftTitle=detail::lower(left.title),rightTitle=detail::lower(right.title);
        if(leftTitle!=rightTitle) return leftTitle<rightTitle;
        const auto leftPath=detail::lower(left.executablePath),rightPath=detail::lower(right.executablePath);
        if(leftPath!=rightPath) return leftPath<rightPath;
        if(left.pid!=right.pid) return left.pid<right.pid;
        return uintptr_t(left.window)<uintptr_t(right.window);
    });
    return targets;
}
inline bool validateTarget(const Target& target) {
    if(!target.window || !target.pid || !target.processStarted || target.executablePath.empty()) return false;
    DWORD pid=0;
    if(!detail::eligible(target.window,pid) || pid!=target.pid) return false;
    std::wstring path; uint64_t started=0;
    if(!detail::processIdentity(pid,path,started) || started!=target.processStarted ||
       !sameExecutablePath(path,target.executablePath)) return false;
    DWORD finalPid=0; GetWindowThreadProcessId(target.window,&finalPid);
    return finalPid==target.pid && IsWindowVisible(target.window);
}

inline HWND selectTarget() {
    DWORD pid=0; HWND foreground=GetForegroundWindow();
    if(detail::eligible(foreground,pid)) return foreground;
    std::vector<detail::Candidate> candidates;
    EnumWindows(detail::enumerate,reinterpret_cast<LPARAM>(&candidates));
    if(candidates.size()==1) return candidates.front().window;
    if(candidates.empty()) throw std::runtime_error("No supported 64-bit DirectX game was found. Open the game, bring it to the foreground, then use the recording hotkey.");
    throw std::runtime_error("More than one graphics application is open. Bring the game you want to record to the foreground, then use the recording hotkey.");
}

class Capture {
    using MicrosoftComPtr=Microsoft::WRL::ComPtr<ID3D11Device>;
    detail::Handle process,mapping;
    HMODULE helperModule=nullptr;
    HHOOK bootstrap=nullptr;
    Shared* info=nullptr;
    HWND target=nullptr;
    DWORD pid=0;
    LONG generation=0;
    uint32_t sourceWidth=0,sourceHeight=0,sourceFormat=0;
    LUID sourceAdapter{};
    LONG64 lastSequence=0;
    LONGLONG firstConsumeQpc=0;
    std::filesystem::path helperFile,helperDirectory;
    MicrosoftComPtr openedDevice;
    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<IDXGIKeyedMutex> mutex;
    };
    std::array<Slot,slotCount> slots;
    static LONG read(volatile LONG* value) { return InterlockedCompareExchange(value,0,0); }
    static LONG64 read64(volatile LONG64* value) { return InterlockedCompareExchange64(value,0,0); }
    void shutdown() noexcept {
        if(info) {
            InterlockedExchange(&info->stop,1);
            const auto until=GetTickCount64()+1500;
            while(read(&info->status)!=stopped && process && WaitForSingleObject(process.value,0)==WAIT_TIMEOUT && GetTickCount64()<until) Sleep(10);
            for(auto& slot:slots) { slot.mutex.Reset(); slot.texture.Reset(); }
            openedDevice.Reset(); UnmapViewOfFile(info); info=nullptr;
        }
        if(bootstrap) { UnhookWindowsHookEx(bootstrap); bootstrap=nullptr; }
        if(helperModule) { FreeLibrary(helperModule); helperModule=nullptr; }
        mapping.reset(); process.reset();
        if(!helperFile.empty()) DeleteFileW(helperFile.c_str());
        if(!helperDirectory.empty()) RemoveDirectoryW(helperDirectory.c_str());
    }
    void loadHelper() {
        HMODULE executable=GetModuleHandleW(nullptr);
        HRSRC resource=FindResourceW(executable,MAKEINTRESOURCEW(resourceId),RT_RCDATA);
        if(!resource) throw std::runtime_error("The embedded game capture helper is missing.");
        DWORD count=SizeofResource(executable,resource); HGLOBAL loaded=LoadResource(executable,resource);
        auto bytes=static_cast<const uint8_t*>(LockResource(loaded));
        if(!bytes || !count) throw std::runtime_error("Cannot read the embedded game capture helper.");
        auto loadedModules=detail::modules(pid);
        std::wstring loadedPath;
        for(auto& module:loadedModules) if(module.name==L"plastumreccapture.dll") {
            if(!detail::sameFile(module.path,bytes,count)) throw std::runtime_error("Restart the game to use this updated capture helper.");
            loadedPath=module.path;
        }
        if(loadedPath.empty()) {
            auto root=detail::temporaryRoot();
            std::error_code ec; std::filesystem::create_directories(root,ec);
            if(ec) throw std::runtime_error("Cannot create the temporary game capture folder.");
            detail::cleanupStale(root);
            for(unsigned attempt=0;attempt<10;++attempt) {
                auto name=L"session-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(attempt);
                helperDirectory=root/name;
                if(CreateDirectoryW(helperDirectory.c_str(),nullptr)) break;
                helperDirectory.clear();
            }
            if(helperDirectory.empty()) throw std::runtime_error("Cannot create a temporary game capture session.");
            helperFile=helperDirectory/L"PlastumRecCapture.dll";
            {
                detail::Handle file(CreateFileW(helperFile.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
                DWORD written=0;
                if(!file || !WriteFile(file.value,bytes,count,&written,nullptr) || written!=count || !FlushFileBuffers(file.value))
                    throw std::runtime_error(detail::failure("Cannot write the temporary game capture helper"));
            }
        }
        // Reinstall the brief bootstrap even when a matching helper is already
        // loaded. Its InitOnce is a no-op for a running worker, but can retry a
        // previous worker-creation failure without loading a second helper.
        const auto loadPath=loadedPath.empty()?helperFile:std::filesystem::path(loadedPath);
        // DllMain is side-effect-free; loading this local copy only resolves
        // the embedded helper's message-hook startup export.
        helperModule=LoadLibraryExW(loadPath.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!helperModule) throw std::runtime_error(detail::failure("Cannot load the game capture helper"));
        // The normal application path uses a thread-specific Windows hook,
        // without remote allocation, memory writes or remote threads.
        auto procedure=reinterpret_cast<HOOKPROC>(GetProcAddress(helperModule,"PlastumRecCaptureHook"));
        if(!procedure) throw std::runtime_error("The game capture helper entry point is missing.");
        DWORD currentPid=0;
        DWORD thread=GetWindowThreadProcessId(target,&currentPid);
        if(!thread || currentPid!=pid || WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT)
            throw std::runtime_error("The selected game closed before capture started.");
        // Some games retrieve only selected queued message ranges. A posted
        // WM_NULL may never be retrieved, so bootstrap with a bounded sent
        // message, dispatched even by a filtered PeekMessage loop.
        bootstrap=SetWindowsHookExW(WH_CALLWNDPROC,procedure,helperModule,thread);
        if(!bootstrap) throw std::runtime_error(detail::failure("The game did not allow its capture helper to start"));
        DWORD_PTR response=0; SetLastError(ERROR_SUCCESS);
        if(!SendMessageTimeoutW(target,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,2000,&response)) {
            DWORD code=GetLastError();
            throw std::runtime_error(detail::failure("The selected game did not respond to capture startup; bring it to the foreground and try again",code?code:ERROR_TIMEOUT));
        }

    }
    void initialize(int fps,DWORD expectedPid,uint64_t expectedStarted) {
        if(!target || !IsWindow(target)) throw std::runtime_error("The selected game window is no longer available.");
        GetWindowThreadProcessId(target,&pid);
        if(!pid || pid==GetCurrentProcessId()) throw std::runtime_error("Select a game window to capture.");
        if(expectedPid && pid!=expectedPid)
            throw std::runtime_error("The selected application changed before capture started. Refresh the Application list and select it again.");
        process.reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
        if(!process) throw std::runtime_error(detail::failure("Cannot access the game; PlastumRec and the game must run with the same permissions"));
        // Keep this process handle for the entire session. A stale HWND/PID
        // selected by the UI must never attach to a replacement application.
        FILETIME created{},exited{},kernel{},user{};
        if(WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT ||
           !GetProcessTimes(process.value,&created,&exited,&kernel,&user))
            throw std::runtime_error("The selected game closed before capture started.");
        const uint64_t started=(uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
        if(expectedStarted && started!=expectedStarted)
            throw std::runtime_error("The selected application restarted before capture began. Refresh the Application list and select it again.");
        if(!detail::is64Bit(process.value)) throw std::runtime_error("Direct game capture currently supports 64-bit games only.");
        wchar_t name[80]; mappingName(name,pid);
        for(unsigned attempt=0;attempt<50;++attempt) {
            mapping.reset(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name));
            if(!mapping) throw std::runtime_error(detail::failure("Cannot create the game capture connection"));
            if(GetLastError()!=ERROR_ALREADY_EXISTS) break;
            mapping.reset(); Sleep(20);
        }
        if(!mapping) throw std::runtime_error("This game already has an active capture session. Stop that session before recording again.");
        info=static_cast<Shared*>(MapViewOfFile(mapping.value,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(!info) throw std::runtime_error(detail::failure("Cannot open the game capture connection"));
        std::memset(info,0,sizeof(*info)); info->version=protocolVersion; info->ownerPid=GetCurrentProcessId();
        info->window=uint64_t(uintptr_t(target)); info->fps=uint32_t(std::clamp(fps,1,120));
        InterlockedExchange64(&info->heartbeat,LONG64(GetTickCount64()));
        loadHelper();
        const auto startedAt=GetTickCount64();
        const auto until=startedAt+10000;
        for(;;) {
            InterlockedExchange64(&info->heartbeat,LONG64(GetTickCount64()));
            LONG status=read(&info->status);
            if(status==capturing && read(&info->generation)>0 && info->slots[0].handle) break;
            if(WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT || !IsWindow(target)) throw std::runtime_error("The game closed before capture started.");
            if(status==unsupported) throw std::runtime_error("This game's rendering format is not supported. Use an SDR DirectX 11 or DirectX 12 game.");
            if(status==failed || status==stopped) throw std::runtime_error(detail::failure("The game's capture helper could not start",DWORD(read(&info->error))));
            // A delivered synchronous bootstrap publishes its first stage
            // immediately; an existing worker polls within 250 ms. Only shorten
            // a completely absent bootstrap, not actual graphics initialization.
            if(GetTickCount64()>=until ||
               (GetTickCount64()-startedAt>=1500 && read(&info->startupStage)==0))
                throw StartupError(readStartupDiagnostics(*info));
            Sleep(10);
        }
        if(bootstrap) { UnhookWindowsHookEx(bootstrap); bootstrap=nullptr; }
        if(helperModule) { FreeLibrary(helperModule); helperModule=nullptr; }
        generation=read(&info->generation); sourceWidth=info->width; sourceHeight=info->height;
        sourceFormat=info->format; sourceAdapter=info->adapter;
        if(!sourceWidth || !sourceHeight) throw std::runtime_error("The game published an invalid capture size.");
    }
public:
    Capture(HWND window,int fps,DWORD expectedPid=0,uint64_t expectedStarted=0):target(window) {
        try { initialize(fps,expectedPid,expectedStarted); } catch(...) { shutdown(); throw; }
    }
    ~Capture() { shutdown(); }
    Capture(const Capture&)=delete;
    Capture& operator=(const Capture&)=delete;
    LUID adapter() const { return sourceAdapter; }
    uint32_t width() const { return sourceWidth; }
    uint32_t height() const { return sourceHeight; }
    uint32_t format() const { return sourceFormat; }
    HWND window() const { return target; }
    void heartbeat() {
        DWORD windowPid=0; GetWindowThreadProcessId(target,&windowPid);
        if(!info || WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT || !IsWindow(target) || windowPid!=pid) throw SourceEnded("The game closed. Recording has stopped.");
        InterlockedExchange64(&info->heartbeat,LONG64(GetTickCount64()));
        LONG status=read(&info->status);
        if(status==failed || status==unsupported || status==stopped) throw SourceEnded("Game capture ended. The recorded video has been kept; press Record to start again.");
        if(status==waiting || read(&info->generation)!=generation || info->width!=sourceWidth || info->height!=sourceHeight || info->format!=sourceFormat)
            throw SourceEnded("The game changed its display or resolution. The recorded video has been kept; press Record to start again.");
    }
    bool copy(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* destination) {
        heartbeat();
        if(!device || !context || !destination) throw std::runtime_error("The game capture destination is unavailable.");
        if(openedDevice.Get()!=device) {
            for(unsigned i=0;i<slotCount;++i) {
                slots[i]={};
                HRESULT hr=device->OpenSharedResource(HANDLE(uintptr_t(info->slots[i].handle)),IID_PPV_ARGS(&slots[i].texture));
                if(SUCCEEDED(hr)) hr=slots[i].texture.As(&slots[i].mutex);
                if(FAILED(hr)) throw SourceEnded("The game's shared capture texture is unavailable. Restart recording.");
                D3D11_TEXTURE2D_DESC desc{}; slots[i].texture->GetDesc(&desc);
                if(desc.Width!=sourceWidth || desc.Height!=sourceHeight || desc.Format!=DXGI_FORMAT(sourceFormat)) throw SourceEnded("The game changed its capture format. Restart recording.");
            }
            openedDevice=device;
        }
        struct Acquired {
            std::array<IDXGIKeyedMutex*,slotCount> mutex{};
            std::array<UINT64,slotCount> releaseKey{};
            ~Acquired() { for(unsigned i=0;i<slotCount;++i) if(mutex[i]) mutex[i]->ReleaseSync(releaseKey[i]); }
            void finish() {
                bool failed=false;
                for(unsigned i=0;i<slotCount;++i) if(mutex[i]) {
                    HRESULT hr=mutex[i]->ReleaseSync(releaseKey[i]); mutex[i]=nullptr;
                    if(FAILED(hr)) failed=true;
                }
                if(failed) throw SourceEnded("The game capture connection was lost. Restart recording.");
            }
        } acquired;
        LARGE_INTEGER now{},frequency{}; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&frequency);
        // Encoder setup may take several frames. Start with an image captured
        // after setup, rather than playing that startup backlog at time zero.
        if(!firstConsumeQpc) firstConsumeQpc=now.QuadPart;
        int oldest=-1; LONG64 sequence=MAXLONGLONG;
        for(unsigned i=0;i<slotCount;++i) {
            HRESULT hr=slots[i].mutex->AcquireSync(1,0);
            if(hr==WAIT_TIMEOUT) continue;
            if(hr!=S_OK) throw SourceEnded("The game's capture texture was lost. Restart recording.");
            acquired.mutex[i]=slots[i].mutex.Get();
            LONG64 current=read64(&info->slots[i].sequence),captured=read64(&info->slots[i].qpc);
            // Preserve a small FIFO when GPU completions arrive in bursts.
            // Taking only the newest frame discarded valid images, followed
            // by repeated images on the next encoder deadline. The three-slot
            // pool bounds latency; discard old frames after a long pause.
            bool stale=current<=lastSequence || captured<firstConsumeQpc || now.QuadPart-captured>frequency.QuadPart/4;
            acquired.releaseKey[i]=stale?0:1;
            if(!stale && current<sequence) { sequence=current; oldest=int(i); }
        }
        if(oldest>=0) {
            context->CopyResource(destination,slots[size_t(oldest)].texture.Get()); context->Flush();
            acquired.releaseKey[size_t(oldest)]=0;
        }
        acquired.finish();
        if(oldest>=0) lastSequence=sequence;
        return oldest>=0;
    }
};
}
