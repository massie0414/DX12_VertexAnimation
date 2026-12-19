// BackgroundPS.hlsl
// 視線方向に応じた水中のグラデーションを描く。
#include "Common.hlsli"

float4 main(BackgroundVSOutput input) : SV_Target
{
    // ピクセルの NDC 座標を逆変換して遠方平面上の点を求め、カメラからの視線方向にする
    const float4 farPoint = mul(float4(input.ndc, 1.0, 1.0), gInverseViewProjection);
    const float3 direction = normalize(farPoint.xyz / farPoint.w - gCameraPosition);
    return float4(LinearToSrgb(WaterColor(direction)), 1.0);
}
