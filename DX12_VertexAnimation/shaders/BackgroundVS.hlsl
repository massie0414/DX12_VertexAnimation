// BackgroundVS.hlsl
// 頂点バッファを使わず、画面全体を覆う大きな三角形を 1 枚作る。
#include "Common.hlsli"

BackgroundVSOutput main(uint vertexId : SV_VertexID)
{
    // vertexId: 0 → (-1, 1), 1 → (3, 1), 2 → (-1, -3)  (画面 [-1, 1] を完全に覆う)
    const float2 uv = float2((float)((vertexId << 1) & 2), (float)(vertexId & 2));

    BackgroundVSOutput output;
    output.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    output.ndc = output.position.xy;
    return output;
}
