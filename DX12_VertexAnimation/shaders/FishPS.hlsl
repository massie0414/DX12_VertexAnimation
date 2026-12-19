// FishPS.hlsl
// 魚のピクセルシェーダー: 手続き的な模様 + 簡単なライティング + 水中フォグ。
#include "Common.hlsli"

// 胴体の色 (attribute = s, cosθ, sinθ, 0)
float3 BodyAlbedo(float4 attribute, float3 baseColor)
{
    const float s = attribute.x;         // 体軸上の位置 (0 = 鼻先, 1 = 尾の付け根)
    const float cosTheta = attribute.y;  // 断面上の向き (左右)
    const float sinTheta = attribute.z;  // 断面上の向き (上 +1 〜 下 -1)

    // カウンターシェーディング: 背中は濃く、お腹は白っぽく
    const float3 back = baseColor * 0.5;
    const float3 belly = lerp(baseColor, float3(1.0, 1.0, 1.0), 0.65);
    float3 albedo = lerp(belly, back, smoothstep(-0.4, 0.7, sinTheta));

    // 縦じま
    const float stripe = smoothstep(0.30, 0.38, abs(frac(s * 3.2 + 0.1) - 0.5));
    const float stripeMask = smoothstep(0.15, 0.25, s) * (1.0 - smoothstep(0.80, 0.90, s));
    albedo *= lerp(1.0, 0.55, stripe * stripeMask);

    // 目 (左右の側面、鼻先の少し後ろ)
    const float eyeDistance = length(float2((s - 0.10) / 0.035, (sinTheta - 0.25) / 0.26));
    const float onSide = smoothstep(0.3, 0.5, abs(cosTheta));
    const float eyeWhite = (1.0 - smoothstep(0.85, 1.0, eyeDistance)) * onSide;
    const float pupil = (1.0 - smoothstep(0.45, 0.6, eyeDistance)) * onSide;
    albedo = lerp(albedo, float3(0.90, 0.90, 0.85), eyeWhite);
    albedo = lerp(albedo, float3(0.02, 0.02, 0.03), pupil);
    return albedo;
}

// ひれの色 (attribute = s, 付け根からの距離, 幅方向の位置, 1)
float3 FinAlbedo(float4 attribute, float3 baseColor)
{
    const float edge = attribute.y;
    const float across = attribute.z;
    const float rays = 0.85 + 0.15 * sin(across * 28.0);  // ひれの筋 (鰭条)
    return lerp(baseColor, float3(1.0, 1.0, 1.0), 0.25) * rays * lerp(1.0, 0.55, edge);
}

float4 main(FishVSOutput input) : SV_Target
{
    const float3 N = normalize(input.normal);
    const float3 V = normalize(gCameraPosition - input.worldPosition);
    const float3 L = -gLightDirection;

    float3 albedo;
    if (input.attribute.w < 0.5)
    {
        albedo = BodyAlbedo(input.attribute, input.color);
    }
    else
    {
        albedo = FinAlbedo(input.attribute, input.color);
    }

    // ライティング: 拡散 (側面も少し照らすラップライティング) + Blinn-Phong 鏡面反射 + 半球環境光 + リムライト
    const float diffuse = saturate((dot(N, L) + 0.3) / 1.3);
    const float3 H = normalize(L + V);
    const float specular = pow(saturate(dot(N, H)), 40.0) * 0.45;
    const float3 ambient = lerp(float3(0.04, 0.08, 0.11), float3(0.18, 0.32, 0.40), N.y * 0.5 + 0.5);
    const float rim = pow(1.0 - saturate(dot(N, V)), 4.0) * 0.35;
    const float3 sunLight = kSunColor * lerp(0.6, 1.4, Caustics(input.worldPosition, gTime));

    float3 color = albedo * (ambient + diffuse * sunLight) + specular * sunLight + rim * float3(0.15, 0.45, 0.55);

    // 水中フォグ: 遠くの魚ほど水の色に溶け込ませる
    const float viewDistance = length(input.worldPosition - gCameraPosition);
    const float fog = 1.0 - exp(-viewDistance * 0.025);
    color = lerp(color, WaterColor(-V), fog);

    return float4(LinearToSrgb(color), 1.0);
}
