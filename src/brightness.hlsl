// Compiled into brightness_shaders.hpp; no runtime shader compiler or assets.
cbuffer Adjustment : register(b0) { float4 adjustment; }
Texture2D<float4> sourceImage : register(t0);

float4 vertexMain(uint id : SV_VertexID) : SV_Position {
    // One oversized triangle covers the viewport without a diagonal seam.
    float2 corner=float2((id<<1)&2,id&2);
    return float4(corner.x*2-1,1-corner.y*2,0,1);
}

float4 pixelMain(float4 position : SV_Position) : SV_Target {
    float4 color=sourceImage.Load(int3(int2(position.xy),0));
    // SDR gain keeps black black and preserves the source alpha channel.
    return float4(saturate(color.rgb*adjustment.x),color.a);
}
