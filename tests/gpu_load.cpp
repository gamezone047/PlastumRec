#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;
namespace {
void check(HRESULT hr,const char* operation) {
    if(FAILED(hr)) { char text[160]; sprintf_s(text,"%s (0x%08lX)",operation,(unsigned long)hr); throw std::runtime_error(text); }
}
int64_t now() { LARGE_INTEGER value; QueryPerformanceCounter(&value); return value.QuadPart; }
const char shader[]=R"HLSL(
cbuffer Work : register(b0) { uint iterations; float phase; float2 padding; };
float4 vertex(uint id : SV_VertexID) : SV_Position {
    float2 uv=float2((id<<1)&2,id&2);
    return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
float4 pixel(float4 position : SV_Position) : SV_Target {
    float3 value=frac(float3(position.xy/2048,phase)*float3(0.73,0.91,0.61));
    [loop] for(uint i=0;i<iterations;++i) {
        value=frac(sin(value.yzx*float3(12.9898,78.233,37.719)+value.zxy+float(i)*0.0001)*43758.5453);
    }
    return float4(value,1);
}
)HLSL";
ComPtr<ID3DBlob> compile(const char* entry,const char* target) {
    ComPtr<ID3DBlob> code,errors;
    HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"PlastumRecGpuLoad",nullptr,nullptr,entry,target,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
    if(FAILED(hr) && errors) fprintf(stderr,"%.*s\n",int(errors->GetBufferSize()),static_cast<const char*>(errors->GetBufferPointer()));
    check(hr,"Compile bounded GPU-load shader"); return code;
}
}

// Development-only offscreen graphics load. By default one batch may be in
// flight; optional "queued" mode uses a fixed two-slot ring to remove idle gaps.
// Each slot has its own constant buffer and query, and is reused only after GPU
// completion. Adaptive work targets ~20 ms/batch, capped at 256 shader steps.
// No window, process priority, GPU priority, system setting or persistent file.
int wmain(int argc,wchar_t** argv) {
    struct Timer { Timer(){timeBeginPeriod(1);} ~Timer(){timeEndPeriod(1);} } timer;
    try {
        int seconds=argc>1?std::clamp(_wtoi(argv[1]),1,300):20;
        bool queued=argc>2 && (_wcsicmp(argv[2],L"queued")==0 || _wcsicmp(argv[2],L"2")==0);
        const unsigned capacity=queued?2u:1u;
        ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Create GPU-load device");
        auto vs=compile("vertex","vs_5_0"),ps=compile("pixel","ps_5_0");
        ComPtr<ID3D11VertexShader> vertex; ComPtr<ID3D11PixelShader> pixel;
        check(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&vertex),"Create GPU-load vertex shader");
        check(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&pixel),"Create GPU-load pixel shader");
        D3D11_TEXTURE2D_DESC td{}; td.Width=td.Height=2048; td.MipLevels=td.ArraySize=1; td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R8G8B8A8_UNORM; td.Usage=D3D11_USAGE_DEFAULT; td.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11RenderTargetView> target;
        check(device->CreateTexture2D(&td,nullptr,&texture),"Create GPU-load render target");
        check(device->CreateRenderTargetView(texture.Get(),nullptr,&target),"Create GPU-load target view");
        D3D11_BUFFER_DESC bd{}; bd.ByteWidth=16; bd.Usage=D3D11_USAGE_DEFAULT; bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_QUERY_DESC qd{}; qd.Query=D3D11_QUERY_EVENT;
        struct Job {
            ComPtr<ID3D11Buffer> constants;
            ComPtr<ID3D11Query> complete;
            int64_t submitted=0;
            uint32_t steps=0;
        };
        std::array<Job,2> jobs;
        for(unsigned i=0;i<capacity;++i) {
            check(device->CreateBuffer(&bd,nullptr,&jobs[i].constants),"Create GPU-load constants");
            check(device->CreateQuery(&qd,&jobs[i].complete),"Create GPU-load completion query");
        }
        ID3D11RenderTargetView* targetPtr=target.Get(); context->OMSetRenderTargets(1,&targetPtr,nullptr);
        D3D11_VIEWPORT viewport{0,0,2048,2048,0,1}; context->RSSetViewports(1,&viewport);
        context->IASetInputLayout(nullptr); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex.Get(),nullptr,0); context->PSSetShader(pixel.Get(),nullptr,0);
        LARGE_INTEGER frequency; QueryPerformanceFrequency(&frequency);
        int64_t start=now(),end=start+int64_t(seconds)*frequency.QuadPart;
        uint32_t steps=8; uint64_t batches=0,submitted=0; double total=0,maxMs=0;
        unsigned head=0,pending=0,peakPending=0;
        printf("READY GPU load: %d seconds, offscreen, at most %u bounded batches in flight\n",seconds,capacity); fflush(stdout);
        while(pending || now()<end) {
            if(pending && (pending==capacity || now()>=end)) {
                auto& job=jobs[head]; unsigned polls=0;
                for(;;) {
                    BOOL done=FALSE;
                    HRESULT hr=context->GetData(job.complete.Get(),&done,sizeof(done),D3D11_ASYNC_GETDATA_DONOTFLUSH);
                    check(hr,"Wait for oldest GPU-load batch");
                    if(hr==S_OK && done) break;
                    if(now()-job.submitted>frequency.QuadPart) throw std::runtime_error("Oldest GPU-load batch exceeded one-second safety limit; stopped submitting work");
                    // Yield CPU while another bounded GPU batch can continue.
                    if((++polls&31)==0) Sleep(1); else SwitchToThread();
                }
                // This is submit-to-completion latency, including earlier work
                // in queued mode. Scale the adaptation target with queue depth.
                double elapsed=double(now()-job.submitted)*1000/frequency.QuadPart;
                total+=elapsed; maxMs=std::max(maxMs,elapsed); ++batches;
                if(elapsed<12*capacity && job.steps<256) steps=std::min(256u,job.steps*2);
                else if(elapsed>35*capacity && job.steps>1) steps=std::max(1u,job.steps/2);
                head=(head+1)%capacity; --pending;
            }
            if(now()>=end) continue;
            auto& job=jobs[(head+pending)%capacity];
            struct { uint32_t iterations; float phase,padding[2]; } values{steps,float(submitted%1000)/1000,{0,0}};
            context->UpdateSubresource(job.constants.Get(),0,nullptr,&values,0,0);
            ID3D11Buffer* constantPtr=job.constants.Get(); context->PSSetConstantBuffers(0,1,&constantPtr);
            job.submitted=now(); job.steps=steps;
            context->Draw(3,0); context->End(job.complete.Get()); context->Flush();
            ++submitted; ++pending; peakPending=std::max(peakPending,pending);
        }
        printf("DONE batches=%llu elapsed=%.3fs meanCompletionLatency=%.2fms maxCompletionLatency=%.2fms finalSteps=%u peakInFlight=%u\n",
               (unsigned long long)batches,double(now()-start)/frequency.QuadPart,batches?total/batches:0,maxMs,steps,peakPending);
        return 0;
    } catch(const std::exception& e) { fprintf(stderr,"GPU-load test stopped: %s\n",e.what()); return 1; }
}
