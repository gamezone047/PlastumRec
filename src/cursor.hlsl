// Compiled into cursor_shaders.hpp; no runtime shader compiler or asset files.
cbuffer Geometry : register(b0) { float4 rect; float4 screen; }
Texture2D<float4> desktopImage : register(t0);
Texture2D<float4> pointerImage : register(t1);
struct Vertex { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Vertex vertexMain(uint id : SV_VertexID) {
    Vertex v;
    v.uv=float2(id&1,id>>1);
    float2 pixel=rect.xy+v.uv*rect.zw;
    v.position=float4(pixel.x/screen.x*2-1,1-pixel.y/screen.y*2,0,1);
    return v;
}
float4 pixelMain(Vertex v) : SV_Target {
    int2 p=int2(v.uv*rect.zw);
    float3 black=pointerImage.Load(int3(p,0)).rgb;
    float3 white=pointerImage.Load(int3(p+int2(rect.z,0),0)).rgb;
    float3 background=desktopImage.Load(int3(int2(v.position.xy),0)).rgb;
    // Rendering the pointer against black and white preserves alpha, legacy
    // AND masks and XOR/inverting cursors without reading the desktop on CPU.
    return float4(black+(white-black)*background,1);
}
