// FishModel.cpp
// 魚のメッシュの手続き的生成と、泳ぎアニメーションのベイク。
#include "FishModel.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

using namespace DirectX;

namespace
{
    // ---------------------------------------------------------------------
    // 魚の寸法 (ローカル座標: +Z = 頭の向き, +Y = 上, +X = 右。全長はおよそ 1)
    // ---------------------------------------------------------------------
    constexpr float kNoseZ = 0.42f;       // 鼻先の Z 座標
    constexpr float kBodyLength = 0.75f;  // 鼻先から尾の付け根までの長さ
    constexpr float kHalfHeight = 0.13f;  // 胴体の高さの半分 (最大値)
    constexpr float kHalfWidth = 0.055f;  // 胴体の幅の半分 (最大値)

    constexpr uint32_t kRingCount = 28;     // 胴体の体軸方向の分割数
    constexpr uint32_t kSegmentCount = 16;  // 胴体の断面 (楕円) の分割数

    // 体軸上の位置 s と Z 座標の相互変換 (s = 0 が鼻先、1 が尾の付け根。尾びれでは 1 を超える)
    float BodyZ(float s) { return kNoseZ - s * kBodyLength; }
    float BodyS(float z) { return (kNoseZ - z) / kBodyLength; }

    // 胴体の太さ (0〜1)。鼻先は丸く、全長の 3 割あたりが最も太く、尾に向かって細くなる。
    float BodyProfile(float s)
    {
        s = std::clamp(s, 0.0f, 1.0f);
        return std::sin(XM_PI * std::pow(s, 0.55f));
    }

    // 泳ぎの動き: 体軸の横方向 (X) のずれ。
    // 頭から尾へ伝わる波 (進行波) で、尾に近いほど振幅が大きい。phase は 0〜1 で 1 周期。
    float SwimOffset(float s, float phase)
    {
        const float amplitude = 0.012f + 0.075f * s * s;
        const float waveCount = 0.85f;  // 体に乗っている波の数
        return amplitude * std::sin(XM_2PI * (phase - waveCount * s));
    }

    // レスト姿勢 (変形前の形) の頂点を、指定した位相の泳ぎ姿勢へ変形する。
    XMFLOAT3 DeformSwim(const XMFLOAT3& rest, float phase)
    {
        const float s = BodyS(rest.z);
        const float offset = SwimOffset(s, phase);

        // 体軸の傾き (数値微分) から断面の横方向ベクトルを求め、断面を体軸に垂直なまま保つ。
        // 単純に X をずらすだけだと、大きく曲がったところで胴体が痩せて見えてしまう。
        const float ds = 1.0e-3f;
        const float slope = (SwimOffset(s + ds, phase) - SwimOffset(s - ds, phase)) / (2.0f * ds);
        const float length = std::sqrt(slope * slope + kBodyLength * kBodyLength);
        const float tangentX = slope / length;  // 体軸の接線 (尾へ向かう向き)
        const float tangentZ = -kBodyLength / length;
        const float sideX = -tangentZ;          // 接線に垂直な横方向 (静止時は +X)
        const float sideZ = tangentX;

        return XMFLOAT3(offset + rest.x * sideX, rest.y, rest.z + rest.x * sideZ);
    }

    // メッシュ組み立て用の作業データ
    struct MeshBuilder
    {
        std::vector<XMFLOAT3> restPositions;  // レスト姿勢の位置 (ベイクの入力)
        std::vector<FishVertex> vertices;     // 静的な頂点属性
        std::vector<uint16_t> indices;

        uint16_t AddVertex(const XMFLOAT3& restPosition, const XMFLOAT4& attribute)
        {
            if (restPositions.size() >= 0xFFFF)
            {
                throw std::runtime_error("頂点数が 16 ビットインデックスの上限を超えました");
            }
            restPositions.push_back(restPosition);
            vertices.push_back(FishVertex{attribute});
            return static_cast<uint16_t>(restPositions.size() - 1);
        }

        // 三角形は「表側から見て時計回り」に並べる (D3D12 の既定の表面)。
        // 左手座標系では、このとき外積 (b - a) x (c - a) が表側を向く。
        void AddTriangle(uint16_t a, uint16_t b, uint16_t c)
        {
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(c);
        }
    };

    // 胴体: 鼻先と尾の先を極とする、楕円断面の回転体
    void AddBody(MeshBuilder& mesh)
    {
        const uint16_t nose = mesh.AddVertex({0.0f, 0.0f, BodyZ(0.0f)}, {0.0f, 0.0f, 0.0f, 0.0f});

        std::vector<uint16_t> rings;
        rings.reserve((kRingCount - 1) * kSegmentCount);
        for (uint32_t i = 1; i < kRingCount; ++i)
        {
            // 鼻先の丸みを出すため、頭に近いほど細かく分割する
            const float s = std::pow(static_cast<float>(i) / kRingCount, 1.4f);
            const float profile = BodyProfile(s);
            for (uint32_t j = 0; j < kSegmentCount; ++j)
            {
                const float theta = XM_2PI * static_cast<float>(j) / kSegmentCount;
                const float cosTheta = std::cos(theta);
                const float sinTheta = std::sin(theta);
                const XMFLOAT3 position(kHalfWidth * profile * cosTheta, kHalfHeight * profile * sinTheta, BodyZ(s));
                rings.push_back(mesh.AddVertex(position, {s, cosTheta, sinTheta, 0.0f}));
            }
        }
        const uint16_t tail = mesh.AddVertex({0.0f, 0.0f, BodyZ(1.0f)}, {1.0f, 0.0f, 0.0f, 0.0f});

        auto ring = [&](uint32_t i, uint32_t j) { return rings[(i - 1) * kSegmentCount + (j % kSegmentCount)]; };

        for (uint32_t j = 0; j < kSegmentCount; ++j)
        {
            mesh.AddTriangle(nose, ring(1, j), ring(1, j + 1));
        }
        for (uint32_t i = 1; i + 1 < kRingCount; ++i)
        {
            for (uint32_t j = 0; j < kSegmentCount; ++j)
            {
                const uint16_t a = ring(i, j);
                const uint16_t b = ring(i, j + 1);
                const uint16_t c = ring(i + 1, j);
                const uint16_t d = ring(i + 1, j + 1);
                mesh.AddTriangle(a, c, b);
                mesh.AddTriangle(b, c, d);
            }
        }
        for (uint32_t j = 0; j < kSegmentCount; ++j)
        {
            mesh.AddTriangle(ring(kRingCount - 1, j), tail, ring(kRingCount - 1, j + 1));
        }
    }

    // 格子状に並んだ頂点 (columns x rows) から、薄いひれを両面分作る。
    // 表と裏で頂点を分けておくと法線をそれぞれ正しく計算でき、
    // 背面カリングを有効にしたままでも両側から見えるようになる。
    void AddDoubleSidedGrid(MeshBuilder& mesh, uint32_t columns, uint32_t rows,
                            const std::vector<XMFLOAT3>& positions, const std::vector<XMFLOAT4>& attributes)
    {
        for (int side = 0; side < 2; ++side)
        {
            const uint16_t base = static_cast<uint16_t>(mesh.restPositions.size());
            for (size_t k = 0; k < positions.size(); ++k)
            {
                mesh.AddVertex(positions[k], attributes[k]);
            }

            auto at = [&](uint32_t column, uint32_t row) { return static_cast<uint16_t>(base + row * columns + column); };
            for (uint32_t row = 0; row + 1 < rows; ++row)
            {
                for (uint32_t column = 0; column + 1 < columns; ++column)
                {
                    const uint16_t a = at(column, row);
                    const uint16_t b = at(column + 1, row);
                    const uint16_t c = at(column, row + 1);
                    const uint16_t d = at(column + 1, row + 1);
                    if (side == 0)
                    {
                        mesh.AddTriangle(a, b, c);
                        mesh.AddTriangle(b, d, c);
                    }
                    else  // 裏面は巻き順を逆にする
                    {
                        mesh.AddTriangle(a, c, b);
                        mesh.AddTriangle(b, c, d);
                    }
                }
            }
        }
    }

    // 尾びれ: 上下に二股に分かれた形
    void AddTailFin(MeshBuilder& mesh)
    {
        constexpr uint32_t kColumns = 5;  // 付け根 → 先端
        constexpr uint32_t kRows = 9;     // 下 → 上
        const float baseZ = BodyZ(0.9f);

        std::vector<XMFLOAT3> positions;
        std::vector<XMFLOAT4> attributes;
        for (uint32_t row = 0; row < kRows; ++row)
        {
            const float v = static_cast<float>(row) / (kRows - 1) * 2.0f - 1.0f;  // -1 (下) 〜 +1 (上)
            const float length = 0.16f + 0.14f * std::pow(std::abs(v), 1.5f);    // 上下の端ほど長い
            for (uint32_t column = 0; column < kColumns; ++column)
            {
                const float u = static_cast<float>(column) / (kColumns - 1);     // 0 (付け根) 〜 1 (先端)
                const float z = baseZ - u * length;
                const float y = v * (0.022f + 0.16f * u);
                positions.push_back({0.0f, y, z});
                attributes.push_back({BodyS(z), u, v, 1.0f});
            }
        }
        AddDoubleSidedGrid(mesh, kColumns, kRows, positions, attributes);
    }

    // 背びれ (direction = +1) / しりびれ (direction = -1)
    void AddMedianFin(MeshBuilder& mesh, float sBegin, float sEnd, float height, float direction)
    {
        constexpr uint32_t kColumns = 5;  // 体軸方向 (前 → 後ろ)
        constexpr uint32_t kRows = 3;     // 付け根 → 先端

        std::vector<XMFLOAT3> positions;
        std::vector<XMFLOAT4> attributes;
        for (uint32_t row = 0; row < kRows; ++row)
        {
            const float t = static_cast<float>(row) / (kRows - 1);
            for (uint32_t column = 0; column < kColumns; ++column)
            {
                const float u = static_cast<float>(column) / (kColumns - 1);
                const float s = sBegin + (sEnd - sBegin) * u;
                const float baseY = direction * kHalfHeight * BodyProfile(s) * 0.9f;  // 少し胴体に埋める
                const float finHeight = height * (1.0f - u) + 0.01f;                   // 前が高く後ろが低い
                const float y = baseY + direction * t * finHeight;
                const float z = BodyZ(s) - t * 0.05f;                                   // 先端を後ろへ傾ける
                positions.push_back({0.0f, y, z});
                attributes.push_back({BodyS(z), t, u * 2.0f - 1.0f, 1.0f});
            }
        }
        AddDoubleSidedGrid(mesh, kColumns, kRows, positions, attributes);
    }

    // 胸びれ (side = +1: 右側, -1: 左側)
    void AddPectoralFin(MeshBuilder& mesh, float side)
    {
        constexpr uint32_t kColumns = 3;  // 付け根の前 → 後ろ
        constexpr uint32_t kRows = 3;     // 付け根 → 先端
        constexpr float kBeginS = 0.20f;
        constexpr float kEndS = 0.30f;
        constexpr float kCosTheta = 0.94f;  // 胴体の側面のやや下に付ける
        constexpr float kSinTheta = -0.34f;

        std::vector<XMFLOAT3> positions;
        std::vector<XMFLOAT4> attributes;
        for (uint32_t row = 0; row < kRows; ++row)
        {
            const float t = static_cast<float>(row) / (kRows - 1);
            for (uint32_t column = 0; column < kColumns; ++column)
            {
                const float u = static_cast<float>(column) / (kColumns - 1);
                const float s = kBeginS + (kEndS - kBeginS) * u;
                const float profile = BodyProfile(s);
                const float reach = 0.10f * (1.0f - 0.5f * u);  // 前側ほど長い
                const float x = side * (kHalfWidth * profile * kCosTheta * 0.9f + t * reach * 0.75f);
                const float y = kHalfHeight * profile * kSinTheta - t * reach * 0.35f;
                const float z = BodyZ(s) - t * reach * 0.8f;     // 外側・下・後ろへ伸ばす
                positions.push_back({x, y, z});
                attributes.push_back({BodyS(z), t, u * 2.0f - 1.0f, 1.0f});
            }
        }
        AddDoubleSidedGrid(mesh, kColumns, kRows, positions, attributes);
    }

    // 三角形の面法線を頂点に足し合わせて、頂点法線を求める
    void ComputeNormals(const std::vector<XMFLOAT3>& positions, const std::vector<uint16_t>& indices,
                        std::vector<XMFLOAT3>& normals)
    {
        normals.assign(positions.size(), XMFLOAT3(0.0f, 0.0f, 0.0f));
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            const uint16_t i0 = indices[i];
            const uint16_t i1 = indices[i + 1];
            const uint16_t i2 = indices[i + 2];
            const XMVECTOR p0 = XMLoadFloat3(&positions[i0]);
            const XMVECTOR p1 = XMLoadFloat3(&positions[i1]);
            const XMVECTOR p2 = XMLoadFloat3(&positions[i2]);
            // 外積の長さは三角形の面積に比例するので、そのまま足すと面積で重み付けした平均になる
            const XMVECTOR faceNormal = XMVector3Cross(XMVectorSubtract(p1, p0), XMVectorSubtract(p2, p0));
            for (const uint16_t index : {i0, i1, i2})
            {
                XMStoreFloat3(&normals[index], XMVectorAdd(XMLoadFloat3(&normals[index]), faceNormal));
            }
        }

        for (XMFLOAT3& normal : normals)
        {
            const XMVECTOR n = XMLoadFloat3(&normal);
            const float length = XMVectorGetX(XMVector3Length(n));
            XMStoreFloat3(&normal, length > 1.0e-12f ? XMVectorScale(n, 1.0f / length) : XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f));
        }
    }
} // namespace

FishModel BuildFishModel(uint32_t keyframeCount)
{
    if (keyframeCount < 2)
    {
        throw std::invalid_argument("キーフレーム数は 2 以上にしてください");
    }

    // 1. レスト姿勢のメッシュを作る
    MeshBuilder mesh;
    AddBody(mesh);
    AddTailFin(mesh);
    AddMedianFin(mesh, 0.22f, 0.52f, 0.12f, +1.0f);  // 背びれ
    AddMedianFin(mesh, 0.60f, 0.78f, 0.06f, -1.0f);  // しりびれ
    AddPectoralFin(mesh, +1.0f);                      // 右の胸びれ
    AddPectoralFin(mesh, -1.0f);                      // 左の胸びれ

    FishModel model;
    model.vertices = mesh.vertices;
    model.indices = mesh.indices;

    // 2. 1 周期分の泳ぎを keyframeCount 枚のキーフレームにベイクする
    const uint32_t vertexCount = static_cast<uint32_t>(mesh.restPositions.size());
    VertexAnimationData& animation = model.animation;
    animation.vertexCount = vertexCount;
    animation.keyframeCount = keyframeCount;
    animation.positions.resize(static_cast<size_t>(vertexCount) * keyframeCount);
    animation.normals.resize(static_cast<size_t>(vertexCount) * keyframeCount);

    std::vector<XMFLOAT3> framePositions(vertexCount);
    std::vector<XMFLOAT3> frameNormals;
    for (uint32_t frame = 0; frame < keyframeCount; ++frame)
    {
        // 位相を frame / keyframeCount にしておくと、最後のフレームの次 (位相 1) が
        // 先頭フレーム (位相 0) と一致するので、そのままループ再生できる
        const float phase = static_cast<float>(frame) / static_cast<float>(keyframeCount);
        for (uint32_t v = 0; v < vertexCount; ++v)
        {
            framePositions[v] = DeformSwim(mesh.restPositions[v], phase);
        }
        // 法線も変形後の形から計算し直して、一緒にベイクしておく
        ComputeNormals(framePositions, model.indices, frameNormals);

        const size_t rowOffset = static_cast<size_t>(frame) * vertexCount;
        for (uint32_t v = 0; v < vertexCount; ++v)
        {
            const XMFLOAT3& p = framePositions[v];
            const XMFLOAT3& n = frameNormals[v];
            animation.positions[rowOffset + v] = XMFLOAT4(p.x, p.y, p.z, 1.0f);
            animation.normals[rowOffset + v] = PackedVector::XMHALF4(n.x, n.y, n.z, 0.0f);
        }
    }
    return model;
}
