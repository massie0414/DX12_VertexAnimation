// FishModel.h
// 魚のメッシュを手続き的に生成し、泳ぐアニメーションを「頂点アニメーション」として
// キーフレームごとにベイク (焼き込み) する。
//
// 実際のゲーム制作では、Houdini や Blender などの DCC ツールで作ったアニメーション
// (布・破壊・群集など、ボーンでは表現しにくい動き) をオフラインでベイクして使うのが一般的。
// このサンプルでは外部ファイルに頼らないよう、起動時に CPU で同じ形式のデータを作っている。
#pragma once

#include <DirectXMath.h>
#include <DirectXPackedVector.h>

#include <cstdint>
#include <vector>

// アニメーションしない頂点属性 (通常の頂点バッファに入れる)
struct FishVertex
{
    // 胴体: x = 体軸上の位置 s (0 = 鼻先, 1 = 尾の付け根), y = cosθ, z = sinθ (断面上の向き), w = 0
    // ひれ: x = 体軸上の位置 s, y = 付け根からの距離 (0〜1), z = ひれの幅方向の位置, w = 1
    DirectX::XMFLOAT4 attribute;
};

// ベイク済みの頂点アニメーション (Vertex Animation Texture の中身)
//   テクスチャの横方向 (U) = 頂点番号、縦方向 (V) = キーフレーム番号
//   positions[frame * vertexCount + vertex] に、そのフレームでの頂点のローカル座標が入る。
struct VertexAnimationData
{
    uint32_t vertexCount = 0;
    uint32_t keyframeCount = 0;
    std::vector<DirectX::XMFLOAT4> positions;               // R32G32B32A32_FLOAT
    std::vector<DirectX::PackedVector::XMHALF4> normals;    // R16G16B16A16_FLOAT (法線は半精度で十分)
};

struct FishModel
{
    std::vector<FishVertex> vertices;   // 静的な頂点属性
    std::vector<uint16_t> indices;      // 三角形リスト
    VertexAnimationData animation;      // キーフレームごとの位置と法線
};

// 魚のメッシュを生成し、1 周期分の泳ぎを keyframeCount 枚のキーフレームにベイクする。
// 最終フレームの次は先頭フレームにつながる (ループ) ように作られる。
FishModel BuildFishModel(uint32_t keyframeCount);
