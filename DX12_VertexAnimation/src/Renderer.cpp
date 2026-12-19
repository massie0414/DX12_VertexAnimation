// Renderer.cpp
// Direct3D 12 の初期化と描画。
//
// 描画の流れ (1 フレーム):
//   1. 背景 (水中のグラデーション) を全画面三角形で描く
//   2. 魚を DrawIndexedInstanced 1 回で描く
//        頂点シェーダーが SV_VertexID とキーフレーム番号で VAT から位置・法線を読み出し、
//        前後のキーフレームを補間する (= 頂点アニメーション)
//   3. MSAA の描画結果をバックバッファへ Resolve して Present
#include "Renderer.h"

#include "D3DUtil.h"
#include "FishModel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <random>

// ビルド時に FxCompile (DXC) がシェーダーをコンパイルして生成するヘッダー。
// バイトコードが配列として埋め込まれるので、実行時にシェーダーファイルは不要。
#include "BackgroundPS.h"
#include "BackgroundVS.h"
#include "FishPS.h"
#include "FishVS.h"

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace
{
    constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr DXGI_FORMAT kSceneColorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;
    constexpr DXGI_FORMAT kVatPositionFormat = DXGI_FORMAT_R32G32B32A32_FLOAT;
    constexpr DXGI_FORMAT kVatNormalFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    constexpr uint32_t kPreferredSampleCount = 4;
    constexpr float kClearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};

    // ルートシグネチャのパラメーター番号
    enum RootParameter : UINT
    {
        RootParameterSceneConstants = 0,  // b0     : シーン定数 (ルート CBV)
        RootParameterVertexAnimation,     // t0〜t2 : VAT 位置 / VAT 法線 / インスタンス (ディスクリプタテーブル)
        RootParameterCount
    };

    // SRV ヒープ内の並び (シェーダーのレジスター番号と一致させる)
    enum SrvSlot : UINT
    {
        SrvSlotVatPositions = 0,  // t0
        SrvSlotVatNormals,        // t1
        SrvSlotInstances,         // t2
        SrvSlotCount
    };

    // Common.hlsli の cbuffer SceneConstants と同じレイアウト
    struct SceneConstants
    {
        XMFLOAT4X4 viewProjection;
        XMFLOAT4X4 inverseViewProjection;
        XMFLOAT3 cameraPosition;
        float time;
        XMFLOAT3 lightDirection;
        float swimCyclesPerSecond;
        uint32_t keyframeCount;
        uint32_t interpolate;
        float padding[2];
    };
    static_assert(sizeof(SceneConstants) % 16 == 0, "cbuffer のサイズは 16 バイトの倍数にする");
    constexpr UINT kConstantBufferSize =
        (sizeof(SceneConstants) + D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT - 1) &
        ~(D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT - 1);

    // Common.hlsli の struct FishInstance と同じレイアウト
    struct FishInstance
    {
        float orbitRadius;  // 旋回半径
        float orbitHeight;  // 泳ぐ高さ
        float orbitSpeed;   // 旋回の角速度 [rad/s]
        float orbitPhase;   // 初期角度 [rad]
        float scale;        // 大きさ
        float animOffset;   // アニメーションの開始位置 (0〜1 周期)
        float animSpeed;    // アニメーションの再生速度の倍率
        float bobPhase;     // 上下にゆらゆら動く位相
        XMFLOAT3 color;     // 体色 (リニア空間)
        float padding;
    };
    static_assert(sizeof(FishInstance) == 48, "HLSL 側の StructuredBuffer と同じサイズにする");

    // 魚の群れのパラメーターを生成する (固定シードなので毎回同じ配置になる)
    std::vector<FishInstance> GenerateSchool(uint32_t count)
    {
        std::mt19937 rng(20261219u);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        auto range = [&](float minValue, float maxValue) { return minValue + (maxValue - minValue) * unit(rng); };

        const XMFLOAT3 palette[] = {
            {1.00f, 0.42f, 0.10f},  // オレンジ
            {1.00f, 0.80f, 0.15f},  // 黄色
            {0.15f, 0.50f, 1.00f},  // 青
            {0.95f, 0.35f, 0.55f},  // ピンク
            {0.70f, 0.80f, 0.90f},  // 銀色
        };
        std::uniform_int_distribution<size_t> pickColor(0, std::size(palette) - 1);

        std::vector<FishInstance> school(count);
        for (FishInstance& fish : school)
        {
            constexpr float kMinRadius = 2.5f;
            constexpr float kMaxRadius = 11.0f;
            // 半径の 2 乗を一様にすると、円環の中に面積あたり均一に散らばる
            fish.orbitRadius = std::sqrt(range(kMinRadius * kMinRadius, kMaxRadius * kMaxRadius));
            fish.orbitHeight = range(-3.0f, 3.0f);
            const float swimSpeed = range(1.0f, 1.6f);  // 泳ぐ速さ [単位/秒]
            fish.orbitSpeed = swimSpeed / fish.orbitRadius;
            fish.orbitPhase = range(0.0f, XM_2PI);
            fish.scale = range(0.55f, 0.9f);
            fish.animOffset = unit(rng);  // 全員が同じポーズにならないよう、再生位置をずらす
            fish.animSpeed = swimSpeed / 1.3f * range(0.95f, 1.05f);  // 速く泳ぐ魚ほど速く尾を振る
            fish.bobPhase = range(0.0f, XM_2PI);
            const XMFLOAT3& base = palette[pickColor(rng)];
            const float brightness = range(0.85f, 1.1f);
            fish.color = XMFLOAT3(base.x * brightness, base.y * brightness, base.z * brightness);
            fish.padding = 0.0f;
        }
        return school;
    }
} // namespace

Renderer::Renderer(HWND hwnd, uint32_t width, uint32_t height)
    : m_hwnd(hwnd), m_width(std::max(width, 1u)), m_height(std::max(height, 1u))
{
    CreateDevice();
    CreateCommandObjects();
    CreateSwapChain();
    CreateDescriptorHeaps();
    CreatePipelineStates();
    CreateSceneResources();
    CreateSizeDependentResources();
}

Renderer::~Renderer()
{
    // GPU がまだ使っているリソースを解放しないよう、すべての処理の完了を待つ
    if (m_commandQueue && m_fence && m_fenceEvent.IsValid())
    {
        const uint64_t value = m_nextFenceValue++;
        if (SUCCEEDED(m_commandQueue->Signal(m_fence.Get(), value)) &&
            SUCCEEDED(m_fence->SetEventOnCompletion(value, m_fenceEvent.Get())))
        {
            WaitForSingleObjectEx(m_fenceEvent.Get(), INFINITE, FALSE);
        }
    }
}

// ---------------------------------------------------------------------------
// 初期化
// ---------------------------------------------------------------------------

void Renderer::CreateDevice()
{
    UINT factoryFlags = 0;
#if defined(_DEBUG)
    // デバッグレイヤー: API の誤用を Visual Studio の出力ウィンドウに報告してくれる。
    // (Windows の「グラフィックス ツール」が入っていない環境では有効にできないので無視する)
    {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        {
            debug->EnableDebugLayer();
            factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
        }
    }
#endif

    if (FAILED(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory))))
    {
        THROW_IF_FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&m_factory)));
    }

    // 可変リフレッシュレート対応ディスプレイ向けのティアリング許可 (VSync OFF 時に使う)
    BOOL allowTearing = FALSE;
    if (SUCCEEDED(m_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing))))
    {
        m_tearingSupported = (allowTearing == TRUE);
    }

    // 高性能な GPU から順に、Direct3D 12 (機能レベル 11.0 以上) を作れるものを探す
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0;
         m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
         ++i)
    {
        DXGI_ADAPTER_DESC1 desc = {};
        THROW_IF_FAILED(adapter->GetDesc1(&desc));
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        {
            continue;
        }
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device))))
        {
            m_adapterName = desc.Description;
            break;
        }
    }

    if (!m_device)
    {
        // ハードウェアが見つからなければ、ソフトウェアラスタライザー (WARP) で動かす
        ComPtr<IDXGIAdapter> warpAdapter;
        THROW_IF_FAILED(m_factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter)));
        THROW_IF_FAILED(D3D12CreateDevice(warpAdapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)));
        m_adapterName = L"WARP (ソフトウェア)";
    }

#if defined(_DEBUG)
    // デバッガー上で実行しているときは、エラーの発生箇所でブレークする
    ComPtr<ID3D12InfoQueue> infoQueue;
    if (IsDebuggerPresent() && SUCCEEDED(m_device.As(&infoQueue)))
    {
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
    }
#endif

    // 4x MSAA が使えるか確認する (色と深度の両方)
    auto supportsSampleCount = [&](DXGI_FORMAT format, uint32_t sampleCount) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels = {};
        levels.Format = format;
        levels.SampleCount = sampleCount;
        levels.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
        return SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels))) &&
               levels.NumQualityLevels > 0;
    };
    if (supportsSampleCount(kSceneColorFormat, kPreferredSampleCount) &&
        supportsSampleCount(kDepthFormat, kPreferredSampleCount))
    {
        m_sampleCount = kPreferredSampleCount;
    }
}

void Renderer::CreateCommandObjects()
{
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    THROW_IF_FAILED(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_commandQueue)));

    const D3D12_HEAP_PROPERTIES uploadHeap = d3dutil::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC constantBufferDesc = d3dutil::BufferDesc(kConstantBufferSize);
    for (FrameContext& frame : m_frames)
    {
        THROW_IF_FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                         IID_PPV_ARGS(&frame.commandAllocator)));
        THROW_IF_FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &constantBufferDesc,
                                                          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                          IID_PPV_ARGS(&frame.constantBuffer)));
        const D3D12_RANGE noRead = {0, 0};  // CPU からは読み出さない
        THROW_IF_FAILED(frame.constantBuffer->Map(0, &noRead, &frame.constantBufferData));
    }

    // コマンドリストは記録中の状態で作成される。最初は初期化時のアップロードに使う。
    THROW_IF_FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_frames[0].commandAllocator.Get(),
                                                nullptr, IID_PPV_ARGS(&m_commandList)));

    THROW_IF_FAILED(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
    m_fenceEvent.Attach(CreateEventExW(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE));
    if (!m_fenceEvent.IsValid())
    {
        THROW_IF_FAILED(HRESULT_FROM_WIN32(GetLastError()));
    }
}

UINT Renderer::SwapChainFlags() const
{
    return m_tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
}

void Renderer::CreateSwapChain()
{
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width = m_width;
    desc.Height = m_height;
    desc.Format = kBackBufferFormat;
    desc.Stereo = FALSE;
    desc.SampleDesc.Count = 1;  // フリップモデルのスワップチェーンは MSAA にできないので、別のテクスチャで MSAA 描画する
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kFrameCount;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = SwapChainFlags();

    ComPtr<IDXGISwapChain1> swapChain;
    THROW_IF_FAILED(m_factory->CreateSwapChainForHwnd(m_commandQueue.Get(), m_hwnd, &desc, nullptr, nullptr, &swapChain));
    // Alt+Enter による排他フルスクリーンへの切り替えは使わない
    THROW_IF_FAILED(m_factory->MakeWindowAssociation(m_hwnd, DXGI_MWA_NO_ALT_ENTER));
    THROW_IF_FAILED(swapChain.As(&m_swapChain));
}

void Renderer::CreateDescriptorHeaps()
{
    // バックバッファへは Resolve / Copy で書き込むだけなので、RTV は MSAA 用の 1 つで足りる
    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = 1;
    THROW_IF_FAILED(m_device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap)));

    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.NumDescriptors = 1;
    THROW_IF_FAILED(m_device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap)));

    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
    srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.NumDescriptors = SrvSlotCount;
    srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    THROW_IF_FAILED(m_device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&m_srvHeap)));
}

void Renderer::CreatePipelineStates()
{
    // ---- ルートシグネチャ ----
    //   [0] b0     : シーン定数 (ルート CBV)
    //   [1] t0〜t2 : VAT 位置テクスチャ / VAT 法線テクスチャ / インスタンスバッファ (頂点シェーダーのみ)
    D3D12_DESCRIPTOR_RANGE srvRange = {};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = SrvSlotCount;
    srvRange.BaseShaderRegister = 0;
    srvRange.RegisterSpace = 0;
    srvRange.OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER parameters[RootParameterCount] = {};
    parameters[RootParameterSceneConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[RootParameterSceneConstants].Descriptor.ShaderRegister = 0;
    parameters[RootParameterSceneConstants].Descriptor.RegisterSpace = 0;
    parameters[RootParameterSceneConstants].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    parameters[RootParameterVertexAnimation].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[RootParameterVertexAnimation].DescriptorTable.NumDescriptorRanges = 1;
    parameters[RootParameterVertexAnimation].DescriptorTable.pDescriptorRanges = &srvRange;
    parameters[RootParameterVertexAnimation].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.NumParameters = RootParameterCount;
    rootSignatureDesc.pParameters = parameters;
    rootSignatureDesc.NumStaticSamplers = 0;  // テクスチャは Load で読むのでサンプラーは不要
    rootSignatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                              D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                              D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                              D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    const HRESULT serializeResult =
        D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error);
    if (FAILED(serializeResult))
    {
        const std::string message = error ? static_cast<const char*>(error->GetBufferPointer()) : "unknown error";
        throw std::runtime_error("ルートシグネチャのシリアライズに失敗しました: " + message);
    }
    THROW_IF_FAILED(m_device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
                                                  IID_PPV_ARGS(&m_rootSignature)));

    // ---- 魚のパイプライン ----
    // 頂点バッファにはアニメーションしない属性だけを入れる。
    // 位置と法線は頂点シェーダーが SV_VertexID を使って VAT から読み出す。
    const D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        {"ATTRIBUTE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
    desc.pRootSignature = m_rootSignature.Get();
    desc.VS = {g_FishVS, sizeof(g_FishVS)};
    desc.PS = {g_FishPS, sizeof(g_FishPS)};
    desc.BlendState = d3dutil::OpaqueBlendDesc();
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState = d3dutil::RasterizerDesc(D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_BACK, m_sampleCount > 1);
    desc.DepthStencilState = d3dutil::DepthStencilDesc(true, true);
    desc.InputLayout = {inputLayout, static_cast<UINT>(std::size(inputLayout))};
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = kSceneColorFormat;
    desc.DSVFormat = kDepthFormat;
    desc.SampleDesc.Count = m_sampleCount;
    desc.SampleDesc.Quality = 0;
    THROW_IF_FAILED(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_fishPipeline)));

    desc.RasterizerState.FillMode = D3D12_FILL_MODE_WIREFRAME;
    THROW_IF_FAILED(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_fishWireframePipeline)));

    // ---- 背景のパイプライン (頂点バッファなしの全画面三角形) ----
    desc.VS = {g_BackgroundVS, sizeof(g_BackgroundVS)};
    desc.PS = {g_BackgroundPS, sizeof(g_BackgroundPS)};
    desc.InputLayout = {nullptr, 0};
    desc.RasterizerState = d3dutil::RasterizerDesc(D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE, m_sampleCount > 1);
    desc.DepthStencilState = d3dutil::DepthStencilDesc(false, false);
    THROW_IF_FAILED(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_backgroundPipeline)));
}

ComPtr<ID3D12Resource> Renderer::CreateBufferWithData(const void* data, uint64_t sizeInBytes,
                                                      std::vector<ComPtr<ID3D12Resource>>& uploadBuffers)
{
    const D3D12_HEAP_PROPERTIES defaultHeap = d3dutil::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_HEAP_PROPERTIES uploadHeap = d3dutil::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = d3dutil::BufferDesc(sizeInBytes);

    // バッファは COMMON 状態で作成する (コピー時に COPY_DEST へ暗黙的に昇格される)
    ComPtr<ID3D12Resource> buffer;
    THROW_IF_FAILED(m_device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&buffer)));

    ComPtr<ID3D12Resource> upload;
    THROW_IF_FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)));

    void* mapped = nullptr;
    const D3D12_RANGE noRead = {0, 0};
    THROW_IF_FAILED(upload->Map(0, &noRead, &mapped));
    std::memcpy(mapped, data, static_cast<size_t>(sizeInBytes));
    upload->Unmap(0, nullptr);

    m_commandList->CopyBufferRegion(buffer.Get(), 0, upload.Get(), 0, sizeInBytes);
    uploadBuffers.push_back(upload);  // GPU のコピーが終わるまで解放しない
    return buffer;
}

ComPtr<ID3D12Resource> Renderer::CreateTexture2DWithData(DXGI_FORMAT format, uint32_t width, uint32_t height,
                                                         uint32_t bytesPerPixel, const void* data,
                                                         std::vector<ComPtr<ID3D12Resource>>& uploadBuffers)
{
    const D3D12_HEAP_PROPERTIES defaultHeap = d3dutil::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_HEAP_PROPERTIES uploadHeap = d3dutil::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = d3dutil::Texture2DDesc(format, width, height);

    ComPtr<ID3D12Resource> texture;
    THROW_IF_FAILED(m_device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture)));

    // テクスチャのアップロードでは、行ごとのピッチを 256 バイト境界に揃える必要がある
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT rowCount = 0;
    UINT64 rowSizeInBytes = 0;
    UINT64 totalBytes = 0;
    m_device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, &rowCount, &rowSizeInBytes, &totalBytes);

    const D3D12_RESOURCE_DESC uploadDesc = d3dutil::BufferDesc(totalBytes);
    ComPtr<ID3D12Resource> upload;
    THROW_IF_FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc,
                                                      D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)));

    void* mapped = nullptr;
    const D3D12_RANGE noRead = {0, 0};
    THROW_IF_FAILED(upload->Map(0, &noRead, &mapped));
    const size_t sourcePitch = static_cast<size_t>(width) * bytesPerPixel;
    const auto* source = static_cast<const uint8_t*>(data);
    auto* destination = static_cast<uint8_t*>(mapped) + footprint.Offset;
    for (UINT row = 0; row < rowCount; ++row)
    {
        std::memcpy(destination + static_cast<size_t>(row) * footprint.Footprint.RowPitch,
                    source + static_cast<size_t>(row) * sourcePitch, sourcePitch);
    }
    upload->Unmap(0, nullptr);

    D3D12_TEXTURE_COPY_LOCATION copyDestination = {};
    copyDestination.pResource = texture.Get();
    copyDestination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    copyDestination.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION copySource = {};
    copySource.pResource = upload.Get();
    copySource.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    copySource.PlacedFootprint = footprint;

    m_commandList->CopyTextureRegion(&copyDestination, 0, 0, 0, &copySource, nullptr);
    uploadBuffers.push_back(upload);
    return texture;
}

void Renderer::CreateSceneResources()
{
    // 1. 魚のメッシュを作り、泳ぎのアニメーションをキーフレームにベイクする (CPU)
    const FishModel model = BuildFishModel(kKeyframeCount);
    const VertexAnimationData& animation = model.animation;
    if (animation.vertexCount > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)
    {
        throw std::runtime_error("頂点数が多すぎて、VAT (テクスチャの幅) に収まりません");
    }
    m_indexCount = static_cast<uint32_t>(model.indices.size());

    const std::vector<FishInstance> school = GenerateSchool(kMaxInstanceCount);

    // 2. GPU のリソースを作り、アップロード用バッファ経由でデータを転送する
    std::vector<ComPtr<ID3D12Resource>> uploadBuffers;
    m_vertexBuffer = CreateBufferWithData(model.vertices.data(), sizeof(FishVertex) * model.vertices.size(), uploadBuffers);
    m_indexBuffer = CreateBufferWithData(model.indices.data(), sizeof(uint16_t) * model.indices.size(), uploadBuffers);
    m_instanceBuffer = CreateBufferWithData(school.data(), sizeof(FishInstance) * school.size(), uploadBuffers);

    // VAT: 横 = 頂点番号、縦 = キーフレーム番号 の 2D テクスチャ
    m_vatPositions = CreateTexture2DWithData(kVatPositionFormat, animation.vertexCount, animation.keyframeCount,
                                             sizeof(XMFLOAT4), animation.positions.data(), uploadBuffers);
    m_vatNormals = CreateTexture2DWithData(kVatNormalFormat, animation.vertexCount, animation.keyframeCount,
                                           sizeof(PackedVector::XMHALF4), animation.normals.data(), uploadBuffers);

    // コピー先の状態から、描画で読み取る状態へ遷移させる
    const D3D12_RESOURCE_BARRIER barriers[] = {
        d3dutil::TransitionBarrier(m_vertexBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                   D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER),
        d3dutil::TransitionBarrier(m_indexBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER),
        d3dutil::TransitionBarrier(m_instanceBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        d3dutil::TransitionBarrier(m_vatPositions.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        d3dutil::TransitionBarrier(m_vatNormals.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
    };
    m_commandList->ResourceBarrier(static_cast<UINT>(std::size(barriers)), barriers);

    THROW_IF_FAILED(m_commandList->Close());
    ID3D12CommandList* commandLists[] = {m_commandList.Get()};
    m_commandQueue->ExecuteCommandLists(1, commandLists);
    WaitForGpu();  // 転送が終わるまで待ってから、アップロード用バッファを解放する

    // 3. ビューを作る
    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
    m_vertexBufferView.SizeInBytes = static_cast<UINT>(sizeof(FishVertex) * model.vertices.size());
    m_vertexBufferView.StrideInBytes = sizeof(FishVertex);

    m_indexBufferView.BufferLocation = m_indexBuffer->GetGPUVirtualAddress();
    m_indexBufferView.SizeInBytes = static_cast<UINT>(sizeof(uint16_t) * model.indices.size());
    m_indexBufferView.Format = DXGI_FORMAT_R16_UINT;

    const UINT srvSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    auto srvHandle = [&](SrvSlot slot) {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(slot) * srvSize;
        return handle;
    };

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    srvDesc.Format = kVatPositionFormat;
    m_device->CreateShaderResourceView(m_vatPositions.Get(), &srvDesc, srvHandle(SrvSlotVatPositions));
    srvDesc.Format = kVatNormalFormat;
    m_device->CreateShaderResourceView(m_vatNormals.Get(), &srvDesc, srvHandle(SrvSlotVatNormals));

    D3D12_SHADER_RESOURCE_VIEW_DESC instanceSrvDesc = {};
    instanceSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    instanceSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    instanceSrvDesc.Format = DXGI_FORMAT_UNKNOWN;
    instanceSrvDesc.Buffer.FirstElement = 0;
    instanceSrvDesc.Buffer.NumElements = static_cast<UINT>(school.size());
    instanceSrvDesc.Buffer.StructureByteStride = sizeof(FishInstance);
    instanceSrvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
    m_device->CreateShaderResourceView(m_instanceBuffer.Get(), &instanceSrvDesc, srvHandle(SrvSlotInstances));
}

void Renderer::CreateSizeDependentResources()
{
    for (uint32_t i = 0; i < kFrameCount; ++i)
    {
        THROW_IF_FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_backBuffers[i])));
    }
    m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();

    const D3D12_HEAP_PROPERTIES defaultHeap = d3dutil::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);

    // MSAA の描画先
    D3D12_CLEAR_VALUE colorClear = {};
    colorClear.Format = kSceneColorFormat;
    std::copy(std::begin(kClearColor), std::end(kClearColor), colorClear.Color);
    const D3D12_RESOURCE_DESC colorDesc = d3dutil::Texture2DDesc(kSceneColorFormat, m_width, m_height, m_sampleCount,
                                                                 D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    THROW_IF_FAILED(m_device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &colorDesc,
                                                      D3D12_RESOURCE_STATE_RENDER_TARGET, &colorClear,
                                                      IID_PPV_ARGS(&m_sceneColor)));
    m_device->CreateRenderTargetView(m_sceneColor.Get(), nullptr, m_rtvHeap->GetCPUDescriptorHandleForHeapStart());

    // 深度バッファ
    D3D12_CLEAR_VALUE depthClear = {};
    depthClear.Format = kDepthFormat;
    depthClear.DepthStencil.Depth = 1.0f;
    depthClear.DepthStencil.Stencil = 0;
    const D3D12_RESOURCE_DESC depthDesc =
        d3dutil::Texture2DDesc(kDepthFormat, m_width, m_height, m_sampleCount,
                               D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    THROW_IF_FAILED(m_device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &depthDesc,
                                                      D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear,
                                                      IID_PPV_ARGS(&m_sceneDepth)));
    m_device->CreateDepthStencilView(m_sceneDepth.Get(), nullptr, m_dsvHeap->GetCPUDescriptorHandleForHeapStart());
}

// ---------------------------------------------------------------------------
// フレームごとの処理
// ---------------------------------------------------------------------------

void Renderer::Resize(uint32_t width, uint32_t height)
{
    if (width == 0 || height == 0 || (width == m_width && height == m_height))
    {
        return;
    }

    // バックバッファを参照しているリソースをすべて解放してから ResizeBuffers を呼ぶ
    WaitForGpu();
    for (ComPtr<ID3D12Resource>& backBuffer : m_backBuffers)
    {
        backBuffer.Reset();
    }
    m_sceneColor.Reset();
    m_sceneDepth.Reset();

    THROW_IF_FAILED(m_swapChain->ResizeBuffers(kFrameCount, width, height, kBackBufferFormat, SwapChainFlags()));
    m_width = width;
    m_height = height;
    CreateSizeDependentResources();
}

void Renderer::Render(const FrameParams& params)
{
    FrameContext& frame = m_frames[m_backBufferIndex];

    // このフレーム用のリソースを、GPU が前回使い終わるまで待つ
    WaitForFenceValue(frame.fenceValue);

    // ---- 定数バッファの更新 ----
    const XMMATRIX view = XMLoadFloat4x4(&params.view);
    const XMMATRIX projection = XMLoadFloat4x4(&params.projection);
    const XMMATRIX viewProjection = XMMatrixMultiply(view, projection);

    SceneConstants constants = {};
    XMStoreFloat4x4(&constants.viewProjection, viewProjection);
    XMStoreFloat4x4(&constants.inverseViewProjection, XMMatrixInverse(nullptr, viewProjection));
    constants.cameraPosition = params.cameraPosition;
    constants.time = params.time;
    XMStoreFloat3(&constants.lightDirection, XMVector3Normalize(XMVectorSet(0.35f, -1.0f, 0.25f, 0.0f)));
    constants.swimCyclesPerSecond = kSwimCyclesPerSecond;
    constants.keyframeCount = kKeyframeCount;
    constants.interpolate = params.interpolate ? 1u : 0u;
    std::memcpy(frame.constantBufferData, &constants, sizeof(constants));

    // ---- コマンドの記録 ----
    THROW_IF_FAILED(frame.commandAllocator->Reset());
    THROW_IF_FAILED(m_commandList->Reset(frame.commandAllocator.Get(), m_backgroundPipeline.Get()));
    ID3D12GraphicsCommandList* commandList = m_commandList.Get();

    commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    commandList->SetDescriptorHeaps(static_cast<UINT>(std::size(heaps)), heaps);
    commandList->SetGraphicsRootConstantBufferView(RootParameterSceneConstants, frame.constantBuffer->GetGPUVirtualAddress());
    commandList->SetGraphicsRootDescriptorTable(RootParameterVertexAnimation, m_srvHeap->GetGPUDescriptorHandleForHeapStart());

    const D3D12_VIEWPORT viewport = {0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
    const D3D12_RECT scissor = {0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height)};
    commandList->RSSetViewports(1, &viewport);
    commandList->RSSetScissorRects(1, &scissor);

    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    commandList->ClearRenderTargetView(rtv, kClearColor, 0, nullptr);
    commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // 1. 背景: 頂点バッファなしで、頂点シェーダーが SV_VertexID から全画面三角形を作る
    commandList->DrawInstanced(3, 1, 0, 0);

    // 2. 魚: 全インスタンスを 1 回のドローコールで描画する
    commandList->SetPipelineState(params.wireframe ? m_fishWireframePipeline.Get() : m_fishPipeline.Get());
    commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
    commandList->IASetIndexBuffer(&m_indexBufferView);
    const uint32_t instanceCount = std::clamp(params.instanceCount, 1u, kMaxInstanceCount);
    commandList->DrawIndexedInstanced(m_indexCount, instanceCount, 0, 0, 0);

    // 3. MSAA の結果をバックバッファへ解決 (MSAA なしならコピー)
    ID3D12Resource* backBuffer = m_backBuffers[m_backBufferIndex].Get();
    const bool msaa = m_sampleCount > 1;
    const D3D12_RESOURCE_STATES sourceState = msaa ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE;
    const D3D12_RESOURCE_STATES destinationState = msaa ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_COPY_DEST;

    const D3D12_RESOURCE_BARRIER beforeResolve[] = {
        d3dutil::TransitionBarrier(m_sceneColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sourceState),
        d3dutil::TransitionBarrier(backBuffer, D3D12_RESOURCE_STATE_PRESENT, destinationState),
    };
    commandList->ResourceBarrier(static_cast<UINT>(std::size(beforeResolve)), beforeResolve);

    if (msaa)
    {
        commandList->ResolveSubresource(backBuffer, 0, m_sceneColor.Get(), 0, kSceneColorFormat);
    }
    else
    {
        commandList->CopyResource(backBuffer, m_sceneColor.Get());
    }

    const D3D12_RESOURCE_BARRIER afterResolve[] = {
        d3dutil::TransitionBarrier(m_sceneColor.Get(), sourceState, D3D12_RESOURCE_STATE_RENDER_TARGET),
        d3dutil::TransitionBarrier(backBuffer, destinationState, D3D12_RESOURCE_STATE_PRESENT),
    };
    commandList->ResourceBarrier(static_cast<UINT>(std::size(afterResolve)), afterResolve);

    THROW_IF_FAILED(commandList->Close());
    ID3D12CommandList* commandLists[] = {commandList};
    m_commandQueue->ExecuteCommandLists(1, commandLists);

    // ---- 表示 ----
    const UINT syncInterval = params.vsync ? 1u : 0u;
    const UINT presentFlags = (!params.vsync && m_tearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    const HRESULT presentResult = m_swapChain->Present(syncInterval, presentFlags);
    if (presentResult == DXGI_ERROR_DEVICE_REMOVED || presentResult == DXGI_ERROR_DEVICE_RESET)
    {
        // デバイスロスト (ドライバーの更新や TDR など)。このサンプルでは復旧せずに終了する。
        THROW_IF_FAILED(m_device->GetDeviceRemovedReason());
    }
    THROW_IF_FAILED(presentResult);

    frame.fenceValue = Signal();
    m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
}

// ---------------------------------------------------------------------------
// GPU との同期
// ---------------------------------------------------------------------------

uint64_t Renderer::Signal()
{
    const uint64_t value = m_nextFenceValue++;
    THROW_IF_FAILED(m_commandQueue->Signal(m_fence.Get(), value));
    return value;
}

void Renderer::WaitForFenceValue(uint64_t value)
{
    if (m_fence->GetCompletedValue() < value)
    {
        THROW_IF_FAILED(m_fence->SetEventOnCompletion(value, m_fenceEvent.Get()));
        WaitForSingleObjectEx(m_fenceEvent.Get(), INFINITE, FALSE);
    }
}

void Renderer::WaitForGpu()
{
    WaitForFenceValue(Signal());
}
