// FishVS.hlsl
// 頂点アニメーションテクスチャ (VAT) で魚を動かす頂点シェーダー。
//
//   VAT (Texture2D) のレイアウト:
//
//            U = 頂点番号 (SV_VertexID) →
//          +----+----+----+-----+--------+
//   V = 0  | p0 | p1 | p2 | ... | pN-1   |   ← キーフレーム 0 の全頂点の位置
//   V = 1  | p0 | p1 | p2 | ... | pN-1   |   ← キーフレーム 1
//    ...   |                             |
//   V = F-1|                             |   ← キーフレーム F-1 (次は 0 に戻ってループ)
//          +-----------------------------+
//
//   法線も同じレイアウトの別テクスチャに入っている。
#include "Common.hlsli"

Texture2D<float4> gVatPositions : register(t0);       // 位置 (ローカル座標)
Texture2D<float4> gVatNormals   : register(t1);       // 法線 (ローカル座標)
StructuredBuffer<FishInstance> gInstances : register(t2);

struct VSInput
{
    float4 attribute  : ATTRIBUTE;      // アニメーションしない属性 (模様の計算に使う)
    uint   vertexId   : SV_VertexID;    // 頂点番号 = VAT の U 座標
    uint   instanceId : SV_InstanceID;  // 魚の番号
};

// 魚の位置と向きを求める (円軌道に沿って泳ぎ、上下にもゆらゆら動く)
void ComputeFishFrame(FishInstance fish, float time,
                      out float3 center, out float3 right, out float3 up, out float3 forward)
{
    float s, c;
    sincos(fish.orbitPhase + time * fish.orbitSpeed, s, c);
    const float bob = time * 0.6 + fish.bobPhase;
    center = float3(c * fish.orbitRadius, fish.orbitHeight + sin(bob) * 0.3, s * fish.orbitRadius);

    // 位置を時間で微分した速度ベクトルの向き = 進行方向
    const float speed = fish.orbitRadius * fish.orbitSpeed;
    forward = normalize(float3(-s * speed, cos(bob) * 0.18, c * speed));
    right = normalize(cross(float3(0.0, 1.0, 0.0), forward));
    up = cross(forward, right);
}

FishVSOutput main(VSInput input)
{
    const FishInstance fish = gInstances[input.instanceId];

    // ------------------------------------------------------------------
    // 1. 頂点アニメーション: 再生位置から前後 2 つのキーフレームを選ぶ
    // ------------------------------------------------------------------
    const float cycle = gTime * gSwimCyclesPerSecond * fish.animSpeed + fish.animOffset;
    const float framePosition = frac(cycle) * gKeyframeCount;          // 0 〜 キーフレーム数
    const uint frame0 = min((uint)framePosition, gKeyframeCount - 1);
    const uint frame1 = (frame0 + 1) % gKeyframeCount;                   // 最後の次は先頭に戻る
    const float blend = (gInterpolate != 0) ? saturate(framePosition - (float)frame0) : 0.0;

    // SV_VertexID を U、キーフレーム番号を V として、ベイク済みの位置と法線を読み出して補間する
    const int3 texel0 = int3((int)input.vertexId, (int)frame0, 0);
    const int3 texel1 = int3((int)input.vertexId, (int)frame1, 0);
    const float3 localPosition = lerp(gVatPositions.Load(texel0).xyz, gVatPositions.Load(texel1).xyz, blend);
    const float3 localNormal = normalize(lerp(gVatNormals.Load(texel0).xyz, gVatNormals.Load(texel1).xyz, blend));

    // ------------------------------------------------------------------
    // 2. インスタンスごとの移動: ローカル座標 → ワールド座標
    // ------------------------------------------------------------------
    float3 center, right, up, forward;
    ComputeFishFrame(fish, gTime, center, right, up, forward);
    const float3 worldPosition = center + fish.scale * (localPosition.x * right + localPosition.y * up + localPosition.z * forward);
    const float3 worldNormal = localNormal.x * right + localNormal.y * up + localNormal.z * forward;

    FishVSOutput output;
    output.position = mul(float4(worldPosition, 1.0), gViewProjection);
    output.worldPosition = worldPosition;
    output.normal = worldNormal;
    output.attribute = input.attribute;
    output.color = fish.color;
    return output;
}
