#include "game_protocol.hpp"
#include "../third_party/minhook/include/MinHook.h"
#include <d3d11.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <algorithm>
#include <new>

using Microsoft::WRL::ComPtr;
using namespace gamecapture;
namespace {
SRWLOCK captureLock=SRWLOCK_INIT, queueLock=SRWLOCK_INIT;
Shared* shared=nullptr;
std::atomic<bool> enabled{false};
std::atomic<bool> observingStartup{false};
std::atomic<uint64_t> targetWindow{0};
thread_local unsigned presenting=0;
thread_local bool presentingTarget=false;
std::array<ComPtr<ID3D12CommandQueue>,8>* queues=nullptr;
using Present=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
using Present1=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*,UINT,UINT,const DXGI_PRESENT_PARAMETERS*);
using Resize=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT,UINT,DXGI_FORMAT,UINT);
using Resize1=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*,UINT,UINT,UINT,DXGI_FORMAT,UINT,const UINT*,IUnknown*const*);
using Execute=void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList*const*);
Present originalPresent=nullptr; Present1 originalPresent1=nullptr;
Resize originalResize=nullptr; Execute originalExecute=nullptr;
Resize1 originalResize1=nullptr;
struct Slot { ComPtr<ID3D11Texture2D> texture, owner; ComPtr<IDXGIKeyedMutex> mutex; HANDLE handle=nullptr; };
struct CaptureState {
    IDXGISwapChain* swap=nullptr;
    ComPtr<ID3D11Device> device, shareDevice;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11On12Device> bridge;
    std::array<Slot,slotCount> slots;
    UINT width=0,height=0; DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    LONG64 sequence=0; LONGLONG last=0;
};
// Do not run Direct3D COM destructors from DLL_PROCESS_DETACH. ExitProcess can
// terminate another thread inside the driver first, making those releases
// deadlock under the loader lock. The worker explicitly resets capture state
// on Stop; Windows reclaims the bounded containers when the game exits.
CaptureState* state=nullptr;
void error(HRESULT hr) {
    if(shared) { InterlockedExchange(&shared->error,LONG(hr)); InterlockedExchange(&shared->status,failed); }
}
bool validFormat(DXGI_FORMAT f) {
    return f==DXGI_FORMAT_R8G8B8A8_UNORM || f==DXGI_FORMAT_B8G8R8A8_UNORM ||
           f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}
DXGI_FORMAT linear(DXGI_FORMAT f) {
    if(f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) return DXGI_FORMAT_R8G8B8A8_UNORM;
    if(f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return DXGI_FORMAT_B8G8R8A8_UNORM;
    return f;
}
bool initialize(IDXGISwapChain* swap) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if(FAILED(swap->GetDesc(&desc)) || uint64_t(uintptr_t(desc.OutputWindow))!=shared->window) return false;
    if(!validFormat(desc.BufferDesc.Format)) { InterlockedExchange(&shared->status,unsupported); return false; }
    CaptureState next;
    HRESULT hr=swap->GetDevice(IID_PPV_ARGS(&next.device));
    if(FAILED(hr)) {
        ComPtr<ID3D12Device> device12;
        if(FAILED(swap->GetDevice(IID_PPV_ARGS(&device12)))) { InterlockedExchange(&shared->status,unsupported); return false; }
        ComPtr<ID3D12CommandQueue> queue;
        AcquireSRWLockShared(&queueLock);
        for(auto& candidate:*queues) if(candidate) {
            ComPtr<ID3D12Device> owner;
            if(SUCCEEDED(candidate->GetDevice(IID_PPV_ARGS(&owner))) && owner.Get()==device12.Get()) { queue=candidate; break; }
        }
        ReleaseSRWLockShared(&queueLock);
        if(!queue) { InterlockedExchange(&shared->startupStage,startupWaitingForQueue); return false; }
        IUnknown* queuePtr=queue.Get();
        hr=D3D11On12CreateDevice(device12.Get(),D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,&queuePtr,1,0,&next.device,&next.context,nullptr);
        if(FAILED(hr)) { error(hr); return false; }
        hr=next.device.As(&next.bridge); if(FAILED(hr)) { error(hr); return false; }
    } else next.device->GetImmediateContext(&next.context);
    ComPtr<IDXGIDevice> dxgi; ComPtr<IDXGIAdapter> adapter;
    hr=next.device.As(&dxgi); if(SUCCEEDED(hr)) hr=dxgi->GetAdapter(&adapter);
    if(FAILED(hr)) { error(hr); return false; }
    DXGI_ADAPTER_DESC adapterDesc{}; adapter->GetDesc(&adapterDesc);
    // Keyed textures originate on a native D3D11 device; 11-on-12 opens them.
    // The game queue copies its backbuffer; the recorder never blocks Present.
    if(next.bridge) {
        hr=D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&next.shareDevice,nullptr,nullptr);
        if(FAILED(hr)) { error(hr); return false; }
    } else next.shareDevice=next.device;
    next.width=desc.BufferDesc.Width; next.height=desc.BufferDesc.Height; next.format=linear(desc.BufferDesc.Format);
    D3D11_TEXTURE2D_DESC td{}; td.Width=next.width; td.Height=next.height; td.MipLevels=td.ArraySize=1;
    td.Format=next.format; td.SampleDesc.Count=1; td.Usage=D3D11_USAGE_DEFAULT;
    td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET; td.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    for(auto& slot:next.slots) {
        hr=next.shareDevice->CreateTexture2D(&td,nullptr,&slot.owner);
        ComPtr<IDXGIResource> resource;
        if(SUCCEEDED(hr)) hr=slot.owner.As(&resource);
        if(SUCCEEDED(hr)) hr=resource->GetSharedHandle(&slot.handle);
        if(SUCCEEDED(hr)) {
            if(next.bridge) hr=next.device->OpenSharedResource(slot.handle,IID_PPV_ARGS(&slot.texture));
            else slot.texture=slot.owner;
        }
        if(SUCCEEDED(hr)) hr=slot.texture.As(&slot.mutex);
        if(FAILED(hr)) { error(hr); return false; }
    }
    next.swap=swap; *state=std::move(next);
    shared->width=state->width; shared->height=state->height; shared->format=uint32_t(state->format); shared->adapter=adapterDesc.AdapterLuid;
    for(unsigned i=0;i<slotCount;++i) {
        shared->slots[i].handle=uint64_t(uintptr_t(state->slots[i].handle));
        InterlockedExchange64(&shared->slots[i].sequence,0); InterlockedExchange64(&shared->slots[i].qpc,0);
    }
    InterlockedIncrement(&shared->generation); InterlockedExchange(&shared->startupStage,startupCapturing); InterlockedExchange(&shared->status,capturing); observingStartup=false;
    return true;
}
void capture(IDXGISwapChain* swap,UINT flags) {
    if(!enabled || presenting || (flags&DXGI_PRESENT_TEST) || !TryAcquireSRWLockExclusive(&captureLock)) return;
    if(!shared || shared->stop || shared->status==failed || shared->status==unsupported || GetTickCount64()-uint64_t(shared->heartbeat)>5000) { ReleaseSRWLockExclusive(&captureLock); return; }
    if(observingStartup) {
        InterlockedIncrement(&shared->presentCalls);
        DXGI_SWAP_CHAIN_DESC presented{};
        if(SUCCEEDED(swap->GetDesc(&presented)) && uint64_t(uintptr_t(presented.OutputWindow))==shared->window)
            InterlockedIncrement(&shared->targetPresentCalls);
    }
    if(state->swap && state->swap!=swap) {
        DXGI_SWAP_CHAIN_DESC desc{};
        if(SUCCEEDED(swap->GetDesc(&desc)) && uint64_t(uintptr_t(desc.OutputWindow))==shared->window) *state=CaptureState{};
    }
    if(!state->swap && !initialize(swap)) { ReleaseSRWLockExclusive(&captureLock); return; }
    if(state->swap!=swap) { ReleaseSRWLockExclusive(&captureLock); return; }
    LARGE_INTEGER now{},frequency{}; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&frequency);
    LONGLONG interval=frequency.QuadPart/std::clamp(shared->fps,1u,120u);
    // Present has small timing jitter. An elapsed-time threshold resets its
    // phase every frame and can accidentally turn 60 Hz into 30 Hz.
    if(state->last && now.QuadPart+frequency.QuadPart/500<state->last) { ReleaseSRWLockExclusive(&captureLock); return; }
    for(unsigned i=0;i<slotCount;++i) {
        auto& slot=state->slots[i];
        HRESULT acquired=slot.mutex->AcquireSync(0,0);
        if(acquired==WAIT_ABANDONED || FAILED(acquired)) { error(acquired==WAIT_ABANDONED?E_FAIL:acquired); break; }
        if(acquired!=S_OK) continue;
        HRESULT hr=S_OK;
        if(state->bridge) {
            ComPtr<IDXGISwapChain3> swap3; ComPtr<ID3D12Resource> buffer12; ComPtr<ID3D11Resource> wrapped;
            hr=swap->QueryInterface(IID_PPV_ARGS(&swap3));
            if(SUCCEEDED(hr)) hr=swap->GetBuffer(swap3->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&buffer12));
            D3D11_RESOURCE_FLAGS flags11{};
            if(SUCCEEDED(hr)) hr=state->bridge->CreateWrappedResource(buffer12.Get(),&flags11,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_PRESENT,IID_PPV_ARGS(&wrapped));
            if(SUCCEEDED(hr)) {
                ID3D11Resource* resource=wrapped.Get(); state->bridge->AcquireWrappedResources(&resource,1);
                state->context->CopyResource(slot.texture.Get(),resource);
                state->bridge->ReleaseWrappedResources(&resource,1);
            }
        } else {
            ComPtr<ID3D11Texture2D> buffer; hr=swap->GetBuffer(0,IID_PPV_ARGS(&buffer));
            if(SUCCEEDED(hr)) {
                D3D11_TEXTURE2D_DESC td{}; buffer->GetDesc(&td);
                if(td.SampleDesc.Count>1) state->context->ResolveSubresource(slot.texture.Get(),0,buffer.Get(),0,state->format);
                else state->context->CopyResource(slot.texture.Get(),buffer.Get());
            }
        }
        state->context->Flush();
        if(SUCCEEDED(hr)) {
            InterlockedExchange64(&shared->slots[i].qpc,now.QuadPart);
            InterlockedExchange64(&shared->slots[i].sequence,++state->sequence);
            HRESULT released=slot.mutex->ReleaseSync(1); if(FAILED(released)) error(released);
            InterlockedIncrement64(&shared->frames);
            state->last=state->last?std::max(state->last+interval,now.QuadPart+interval/2):now.QuadPart+interval;
        } else { slot.mutex->ReleaseSync(0); error(hr); }
        break;
    }
    ReleaseSRWLockExclusive(&captureLock);
}
HRESULT STDMETHODCALLTYPE onPresent(IDXGISwapChain* swap,UINT sync,UINT flags) {
    capture(swap,flags); DXGI_SWAP_CHAIN_DESC desc{}; swap->GetDesc(&desc);
    bool previous=presentingTarget; presentingTarget=uint64_t(uintptr_t(desc.OutputWindow))==targetWindow.load();
    ++presenting; HRESULT hr=originalPresent(swap,sync,flags); --presenting; presentingTarget=previous; return hr;
}
HRESULT STDMETHODCALLTYPE onPresent1(IDXGISwapChain1* swap,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS* params) {
    capture(swap,flags); DXGI_SWAP_CHAIN_DESC desc{}; swap->GetDesc(&desc);
    bool previous=presentingTarget; presentingTarget=uint64_t(uintptr_t(desc.OutputWindow))==targetWindow.load();
    ++presenting; HRESULT hr=originalPresent1(swap,sync,flags,params); --presenting; presentingTarget=previous; return hr;
}
HRESULT STDMETHODCALLTYPE onResize(IDXGISwapChain* swap,UINT count,UINT w,UINT h,DXGI_FORMAT format,UINT flags) {
    AcquireSRWLockExclusive(&captureLock);
    if(state->swap==swap) { *state=CaptureState{}; if(shared) InterlockedExchange(&shared->status,waiting); }
    ReleaseSRWLockExclusive(&captureLock);
    AcquireSRWLockExclusive(&queueLock); for(auto& q:*queues) q.Reset(); ReleaseSRWLockExclusive(&queueLock);
    return originalResize(swap,count,w,h,format,flags);
}
HRESULT STDMETHODCALLTYPE onResize1(IDXGISwapChain3* swap,UINT count,UINT w,UINT h,DXGI_FORMAT format,UINT flags,const UINT* masks,IUnknown*const* presentQueues) {
    AcquireSRWLockExclusive(&captureLock);
    if(state->swap==swap) { *state=CaptureState{}; if(shared) InterlockedExchange(&shared->status,waiting); }
    ReleaseSRWLockExclusive(&captureLock);
    AcquireSRWLockExclusive(&queueLock); for(auto& q:*queues) q.Reset(); ReleaseSRWLockExclusive(&queueLock);
    return originalResize1(swap,count,w,h,format,flags,masks,presentQueues);
}
void STDMETHODCALLTYPE onExecute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* lists) {
    // DXGI submits its presentation work on the swap chain's actual queue.
    // Observe that queue instead of guessing among the game's compute queues.
    bool targeted=presentingTarget && presenting && enabled;
    bool observe=observingStartup;
    bool direct=(targeted || observe) && queue->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_DIRECT;
    if(observe && direct && TryAcquireSRWLockShared(&captureLock)) {
        if(shared) {
            InterlockedIncrement(&shared->directQueueCalls);
            if(presentingTarget && presenting) InterlockedIncrement(&shared->targetQueueCalls);
        }
        ReleaseSRWLockShared(&captureLock);
    }
    if(targeted && direct && TryAcquireSRWLockExclusive(&queueLock)) {
        bool known=false; for(auto& q:*queues) if(q.Get()==queue) known=true;
        if(!known) for(auto& q:*queues) if(!q) { q=queue; break; }
        ReleaseSRWLockExclusive(&queueLock);
    }
    originalExecute(queue,count,lists);
}
bool installHooks() {
    WNDCLASSW cls{}; cls.hInstance=GetModuleHandleW(nullptr); cls.lpfnWndProc=DefWindowProcW; cls.lpszClassName=L"PlastumRecHookProbe";
    RegisterClassW(&cls);
    HWND window=CreateWindowW(cls.lpszClassName,L"",WS_POPUP,0,0,2,2,nullptr,nullptr,cls.hInstance,nullptr);
    if(!window) return false;
    DXGI_SWAP_CHAIN_DESC desc{}; desc.BufferDesc.Width=desc.BufferDesc.Height=2; desc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount=2; desc.OutputWindow=window; desc.Windowed=TRUE; desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<ID3D11Device> device; ComPtr<IDXGISwapChain> swap;
    HRESULT hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&swap,&device,nullptr,nullptr);
    bool ok=false;
    if(SUCCEEDED(hr) && MH_Initialize()==MH_OK) {
        auto table=*reinterpret_cast<void***>(swap.Get());
        ok=MH_CreateHook(table[8],reinterpret_cast<void*>(onPresent),reinterpret_cast<void**>(&originalPresent))==MH_OK &&
           MH_CreateHook(table[13],reinterpret_cast<void*>(onResize),reinterpret_cast<void**>(&originalResize))==MH_OK;
        ComPtr<IDXGISwapChain1> swap1;
        if(ok && SUCCEEDED(swap.As(&swap1))) {
            auto t=*reinterpret_cast<void***>(swap1.Get());
            ok=MH_CreateHook(t[22],reinterpret_cast<void*>(onPresent1),reinterpret_cast<void**>(&originalPresent1))==MH_OK;
        }
        ComPtr<IDXGISwapChain3> swap3;
        if(ok && SUCCEEDED(swap.As(&swap3))) {
            auto t=*reinterpret_cast<void***>(swap3.Get());
            ok=MH_CreateHook(t[39],reinterpret_cast<void*>(onResize1),reinterpret_cast<void**>(&originalResize1))==MH_OK;
        }
        ComPtr<ID3D12Device> device12; ComPtr<ID3D12CommandQueue> queue;
        if(ok && SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device12)))) {
            D3D12_COMMAND_QUEUE_DESC qd{};
            if(SUCCEEDED(device12->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)))) {
                auto t=*reinterpret_cast<void***>(queue.Get());
                ok=MH_CreateHook(t[10],reinterpret_cast<void*>(onExecute),reinterpret_cast<void**>(&originalExecute))==MH_OK;
            }
        }
    }
    swap.Reset(); device.Reset(); DestroyWindow(window); UnregisterClassW(cls.lpszClassName,cls.hInstance);
    return ok;
}
DWORD WINAPI worker(void*) {
    wchar_t name[80]; mappingName(name,GetCurrentProcessId());
    HANDLE initial=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    if(initial) {
        auto info=static_cast<Shared*>(MapViewOfFile(initial,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(info) { if(info->version==protocolVersion) InterlockedExchange(&info->startupStage,startupWorkerStarted); UnmapViewOfFile(info); }
        CloseHandle(initial);
    }
    state=new(std::nothrow) CaptureState;
    queues=new(std::nothrow) std::array<ComPtr<ID3D12CommandQueue>,8>;
    if(!state || !queues) { delete state; delete queues; state=nullptr; queues=nullptr; return 1; }
    bool installed=installHooks();
    for(;;) {
        HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
        if(!mapping) { Sleep(250); continue; }
        auto info=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        DWORD targetPid=0; if(info) GetWindowThreadProcessId(HWND(uintptr_t(info->window)),&targetPid);
        if(!info || info->version!=protocolVersion || targetPid!=GetCurrentProcessId() || info->stop || GetTickCount64()-uint64_t(info->heartbeat)>5000) {
            if(info) UnmapViewOfFile(info); CloseHandle(mapping); Sleep(250); continue;
        }
        AcquireSRWLockExclusive(&captureLock); shared=info; targetWindow=info->window; ReleaseSRWLockExclusive(&captureLock);
        if(installed && MH_EnableHook(MH_ALL_HOOKS)==MH_OK) { InterlockedExchange(&info->startupStage,startupHooksReady); observingStartup=true; enabled=true; }
        else { error(E_FAIL); }
        HANDLE owner=OpenProcess(SYNCHRONIZE,FALSE,info->ownerPid);
        while(owner && !info->stop && GetTickCount64()-uint64_t(info->heartbeat)<=5000 && WaitForSingleObject(owner,100)==WAIT_TIMEOUT) {}
        enabled=false; observingStartup=false; targetWindow=0; if(installed) MH_DisableHook(MH_ALL_HOOKS);
        AcquireSRWLockExclusive(&captureLock); *state=CaptureState{}; shared=nullptr; ReleaseSRWLockExclusive(&captureLock);
        AcquireSRWLockExclusive(&queueLock); for(auto& q:*queues) q.Reset(); ReleaseSRWLockExclusive(&queueLock);
        InterlockedExchange(&info->status,stopped); if(owner) CloseHandle(owner);
        UnmapViewOfFile(info); CloseHandle(mapping);
        // Stay dormant until the game exits: unloading while another thread is
        // returning through a detour would be unsafe. No frame work occurs idle.
        Sleep(250);
    }
}
}
// The exported Windows message hook only bootstraps the frame producer. It
// never inspects or stores message contents; all input is passed through.
namespace {
INIT_ONCE started=INIT_ONCE_STATIC_INIT;
BOOL CALLBACK startWorker(PINIT_ONCE,void*,void**) {
    wchar_t name[80]; mappingName(name,GetCurrentProcessId());
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    if(!mapping) return FALSE;
    auto info=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
    DWORD pid=0,targetThread=info?GetWindowThreadProcessId(HWND(uintptr_t(info->window)),&pid):0;
    bool valid=info && info->version==protocolVersion && !info->stop &&
        pid==GetCurrentProcessId() && targetThread==GetCurrentThreadId() &&
        info->ownerPid && GetTickCount64()-uint64_t(info->heartbeat)<=5000;
    HANDLE owner=valid?OpenProcess(SYNCHRONIZE,FALSE,info->ownerPid):nullptr;
    valid=valid && owner && WaitForSingleObject(owner,0)==WAIT_TIMEOUT;
    if(owner) CloseHandle(owner);
    if(valid) InterlockedExchange(&info->startupStage,startupBootstrapEntered);
    if(info) UnmapViewOfFile(info); CloseHandle(mapping);
    if(!valid) { SetLastError(ERROR_INVALID_DATA); return FALSE; }
    HMODULE self=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&startWorker),&self)) return FALSE;
    HANDLE thread=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
    if(!thread) return FALSE;
    CloseHandle(thread); return TRUE;
}
}
extern "C" __declspec(dllexport) LRESULT CALLBACK PlastumRecCaptureHook(int code,WPARAM wp,LPARAM lp) {
    if(code>=0) InitOnceExecuteOnce(&started,startWorker,nullptr,nullptr);
    return CallNextHookEx(nullptr,code,wp,lp);
}
BOOL WINAPI DllMain(HINSTANCE,DWORD,LPVOID) { return TRUE; }
