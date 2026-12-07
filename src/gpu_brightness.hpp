#pragma once
#include "brightness_shaders.hpp"

// Included inside namespace native, after check() and ComPtr are available.
// The caller bypasses this pass at 100%, and supplies distinct, same-size SDR
// source and target textures when applying brightness. No CPU readback occurs.
class GpuBrightness {
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth;
public:
    void init(ID3D11Device* device) {
        check(device->CreateVertexShader(brightnessVertex,sizeof(brightnessVertex),nullptr,&vertex),"Create brightness vertex shader");
        check(device->CreatePixelShader(brightnessPixel,sizeof(brightnessPixel),nullptr,&pixel),"Create brightness pixel shader");
        D3D11_BUFFER_DESC bd{}; bd.ByteWidth=16; bd.Usage=D3D11_USAGE_DEFAULT; bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&bd,nullptr,&constants),"Create brightness adjustment buffer");
        D3D11_RASTERIZER_DESC rd{}; rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE;
        check(device->CreateRasterizerState(&rd,&raster),"Create brightness raster state");
        D3D11_DEPTH_STENCIL_DESC dd{}; dd.DepthEnable=FALSE; dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc=D3D11_COMPARISON_ALWAYS;
        check(device->CreateDepthStencilState(&dd,&depth),"Create brightness depth state");
    }
    void draw(ID3D11DeviceContext* context,ID3D11ShaderResourceView* source,ID3D11RenderTargetView* target,UINT width,UINT height,int brightness) {
        const float adjustment[]{float(std::clamp(brightness,25,200))/100.0f,0,0,0};
        context->UpdateSubresource(constants.Get(),0,nullptr,adjustment,0,0);
        D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};
        context->RSSetViewports(1,&viewport); context->RSSetState(raster.Get());
        // A previous pass may have used this output as its shader input.
        ID3D11ShaderResourceView* empty=nullptr; context->PSSetShaderResources(0,1,&empty);
        context->OMSetRenderTargets(1,&target,nullptr); context->OMSetBlendState(nullptr,nullptr,0xffffffff);
        context->OMSetDepthStencilState(depth.Get(),0);
        context->IASetInputLayout(nullptr); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->HSSetShader(nullptr,nullptr,0); context->DSSetShader(nullptr,nullptr,0); context->GSSetShader(nullptr,nullptr,0);
        context->VSSetShader(vertex.Get(),nullptr,0); context->PSSetShader(pixel.Get(),nullptr,0);
        ID3D11Buffer* cb=constants.Get(); context->PSSetConstantBuffers(0,1,&cb);
        context->PSSetShaderResources(0,1,&source); context->Draw(3,0);
        // Release both resource bindings before the video processor reads the
        // target or the next frame copies into either texture.
        context->PSSetShaderResources(0,1,&empty); context->OMSetRenderTargets(0,nullptr,nullptr);
        cb=nullptr; context->PSSetConstantBuffers(0,1,&cb);
    }
};
