// Common.hlsli
// 複数のシェーダーで共有する定義。
#ifndef COMMON_HLSLI
#define COMMON_HLSLI

// シーン全体の定数 (C++ 側 Renderer.cpp の SceneConstants と同じレイアウト)
cbuffer SceneConstants : register(b0)
{
    row_major float4x4 gViewProjection;         // ワールド → クリップ空間 (DirectXMath と同じ行優先)
    row_major float4x4 gInverseViewProjection;  // クリップ空間 → ワールド
    float3 gCameraPosition;
    float  gTime;                // シミュレーション時間 [秒]
    float3 gLightDirection;      // 光の進む向き (正規化済み)
    float  gSwimCyclesPerSecond; // 1 秒あたりの泳ぎの周期数
    uint   gKeyframeCount;       // ベイクされたキーフレーム数 (= VAT の高さ)
    uint   gInterpolate;         // 1 ならキーフレーム間を線形補間する
    float2 gPadding;
};

// 魚 1 匹ぶんのパラメーター (C++ 側 Renderer.cpp の FishInstance と同じレイアウト)
struct FishInstance
{
    float  orbitRadius;  // 旋回半径
    float  orbitHeight;  // 泳ぐ高さ
    float  orbitSpeed;   // 旋回の角速度 [rad/s]
    float  orbitPhase;   // 初期角度 [rad]
    float  scale;        // 大きさ
    float  animOffset;   // アニメーションの開始位置 (0〜1 周期)
    float  animSpeed;    // アニメーションの再生速度の倍率
    float  bobPhase;     // 上下にゆらゆら動く位相
    float3 color;        // 体色 (リニア空間)
    float  padding;
};

struct FishVSOutput
{
    float4 position      : SV_Position;
    float3 worldPosition : WORLD_POSITION;
    float3 normal        : NORMAL;
    float4 attribute     : ATTRIBUTE;
    nointerpolation float3 color : COLOR;
};

struct BackgroundVSOutput
{
    float4 position : SV_Position;
    float2 ndc      : NDC;
};

static const float3 kSunColor = float3(1.0, 0.95, 0.85);

// 視線方向に見える水の色。背景と、遠くの魚を溶け込ませるフォグの両方で使う。
float3 WaterColor(float3 direction)
{
    const float3 deep    = float3(0.004, 0.022, 0.055);
    const float3 shallow = float3(0.030, 0.230, 0.380);
    float3 color = lerp(deep, shallow, smoothstep(-0.6, 0.8, direction.y));

    // 水面越しの太陽のにじみ
    const float sun = saturate(dot(direction, -gLightDirection));
    color += kSunColor * (pow(sun, 24.0) * 0.6 + pow(sun, 4.0) * 0.08);
    return color;
}

// 水面から差し込む光のゆらぎ (コースティクス風)
float Caustics(float3 position, float time)
{
    const float a = sin(position.x * 1.7 + time * 1.3) * sin(position.z * 1.9 - time * 1.1);
    const float b = sin((position.x + position.z) * 1.3 + time * 0.7);
    return saturate(0.5 + 0.35 * a + 0.25 * b);
}

// リニア → sRGB (近似)。描画先が UNORM フォーマットなので、シェーダーでガンマ補正する。
float3 LinearToSrgb(float3 color)
{
    return pow(saturate(color), 1.0 / 2.2);
}

#endif // COMMON_HLSLI
