#pragma once
#include "cursor_shaders.hpp"

// Included inside namespace native, after check() and ComPtr are available.
class GpuCursor {
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11ShaderResourceView> image;
    HCURSOR cached=nullptr;
    int width=0,height=0,hotX=0,hotY=0;
    bool load(ID3D11Device* device,HCURSOR handle) {
        ICONINFO icon{}; if(!GetIconInfo(handle,&icon)) return false;
        BITMAP bitmap{}; GetObjectW(icon.hbmColor?icon.hbmColor:icon.hbmMask,sizeof(bitmap),&bitmap);
        width=bitmap.bmWidth; height=icon.hbmColor?bitmap.bmHeight:bitmap.bmHeight/2;
        hotX=(int)icon.xHotspot; hotY=(int)icon.yHotspot;
        if(icon.hbmColor) DeleteObject(icon.hbmColor); if(icon.hbmMask) DeleteObject(icon.hbmMask);
        if(width<=0 || height<=0 || width>1024 || height>1024) return false;
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=width*2; info.bmiHeader.biHeight=-height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        void* bits=nullptr; HDC dc=CreateCompatibleDC(nullptr);
        HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if(!dc || !dib) { if(dib) DeleteObject(dib); if(dc) DeleteDC(dc); return false; }
        HGDIOBJ old=SelectObject(dc,dib);
        auto pixels=static_cast<uint32_t*>(bits);
        for(int y=0;y<height;++y) for(int x=0;x<width*2;++x) pixels[y*width*2+x]=x<width?0xff000000:0xffffffff;
        BOOL black=DrawIconEx(dc,0,0,handle,width,height,0,nullptr,DI_NORMAL);
        BOOL white=DrawIconEx(dc,width,0,handle,width,height,0,nullptr,DI_NORMAL); GdiFlush();
        HRESULT result=E_FAIL;
        if(black && white) {
            D3D11_TEXTURE2D_DESC td{}; td.Width=width*2; td.Height=height; td.MipLevels=1; td.ArraySize=1;
            td.Format=DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count=1; td.Usage=D3D11_USAGE_IMMUTABLE; td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA data{}; data.pSysMem=bits; data.SysMemPitch=width*8;
            ComPtr<ID3D11Texture2D> texture; result=device->CreateTexture2D(&td,&data,&texture);
            if(SUCCEEDED(result)) { image.Reset(); result=device->CreateShaderResourceView(texture.Get(),nullptr,&image); }
        }
        SelectObject(dc,old); DeleteObject(dib); DeleteDC(dc);
        if(FAILED(result)) return false;
        cached=handle; return true;
    }
public:
    void init(ID3D11Device* device) {
        check(device->CreateVertexShader(cursorVertex,sizeof(cursorVertex),nullptr,&vertex),"Create cursor vertex shader");
        check(device->CreatePixelShader(cursorPixel,sizeof(cursorPixel),nullptr,&pixel),"Create cursor pixel shader");
        D3D11_BUFFER_DESC bd{}; bd.ByteWidth=32; bd.Usage=D3D11_USAGE_DEFAULT; bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&bd,nullptr,&constants),"Create cursor geometry buffer");
        D3D11_RASTERIZER_DESC rd{}; rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE;
        check(device->CreateRasterizerState(&rd,&raster),"Create cursor raster state");
    }
    void draw(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11ShaderResourceView* background,ID3D11RenderTargetView* target,const CURSORINFO& cursor,const RECT& desktop,UINT sourceWidth,UINT sourceHeight) {
        if(cursor.hCursor!=cached && !load(device,cursor.hCursor)) return;
        float geometry[]{float(cursor.ptScreenPos.x-desktop.left-hotX),float(cursor.ptScreenPos.y-desktop.top-hotY),float(width),float(height),float(sourceWidth),float(sourceHeight),0,0};
        context->UpdateSubresource(constants.Get(),0,nullptr,geometry,0,0);
        D3D11_VIEWPORT viewport{0,0,float(sourceWidth),float(sourceHeight),0,1};
        context->RSSetViewports(1,&viewport); context->RSSetState(raster.Get());
        context->OMSetRenderTargets(1,&target,nullptr); context->OMSetBlendState(nullptr,nullptr,0xffffffff);
        context->IASetInputLayout(nullptr); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetShader(vertex.Get(),nullptr,0); context->PSSetShader(pixel.Get(),nullptr,0);
        ID3D11Buffer* cb=constants.Get(); context->VSSetConstantBuffers(0,1,&cb); context->PSSetConstantBuffers(0,1,&cb);
        ID3D11ShaderResourceView* views[]{background,image.Get()}; context->PSSetShaderResources(0,2,views);
        context->Draw(4,0);
        ID3D11ShaderResourceView* empty[]{nullptr,nullptr}; context->PSSetShaderResources(0,2,empty); context->OMSetRenderTargets(0,nullptr,nullptr);
    }
};
