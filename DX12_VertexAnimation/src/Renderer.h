// Renderer.h
// Direct3D 12 による描画。頂点アニメーションテクスチャ (VAT) とインスタンシングで
// 大量の魚を 1 回のドローコールで描画する。
#pragma once

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <DirectXMath.h>

#include <cstdint>
#include <string>
#include <vector>

// 1 フレームの描画に必要なパラメーター (App から渡される)
struct FrameParams
{
    DirectX::XMFLOAT4X4 view = {};
    DirectX::XMFLOAT4X4 projection = {};
    DirectX::XMFLOAT3 cameraPosition = {};
    float time = 0.0f;           // シミュレーション時間 [秒] (一時停止・再生速度を反映済み)
    uint32_t instanceCount = 1;  // 描画する魚の数
    bool interpolate = true;     // キーフレーム間を線形補間するか
    bool wireframe = false;      // ワイヤーフレーム表示
    bool vsync = true;           // 垂直同期
};

class Renderer
{
public:
    static constexpr uint32_t kKeyframeCount = 24;       // 1 周期あたりのキーフレーム数 (= VAT の高さ)
    static constexpr float kSwimCyclesPerSecond = 1.5f;  // 再生速度 x1 のときの 1 秒あたりの周期数
    static constexpr uint32_t kMaxInstanceCount = 8192;  // 描画できる魚の最大数

    Renderer(HWND hwnd, uint32_t width, uint32_t height);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void Resize(uint32_t width, uint32_t height);
    void Render(const FrameParams& params);

    const std::wstring& AdapterName() const { return m_adapterName; }
    uint32_t SampleCount() const { return m_sampleCount; }

private:
    static constexpr uint32_t kFrameCount = 2;  // バックバッファ数 (= CPU が先行できるフレーム数)

    // フレームごとに分けて持つリソース (GPU が前のフレームを処理中でも上書きしないため)
    struct FrameContext
    {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> commandAllocator;
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;  // アップロードヒープ (常時マップ)
        void* constantBufferData = nullptr;
        uint64_t fenceValue = 0;  // このフレームの GPU 処理が終わったときのフェンス値
    };

    void CreateDevice();
    void CreateCommandObjects();
    void CreateSwapChain();
    void CreateDescriptorHeaps();
    void CreatePipelineStates();
    void CreateSceneResources();
    void CreateSizeDependentResources();

    Microsoft::WRL::ComPtr<ID3D12Resource> CreateBufferWithData(
        const void* data, uint64_t sizeInBytes,
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& uploadBuffers);
    Microsoft::WRL::ComPtr<ID3D12Resource> CreateTexture2DWithData(
        DXGI_FORMAT format, uint32_t width, uint32_t height, uint32_t bytesPerPixel, const void* data,
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& uploadBuffers);

    uint64_t Signal();
    void WaitForFenceValue(uint64_t value);
    void WaitForGpu();
    UINT SwapChainFlags() const;

    HWND m_hwnd = nullptr;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    std::wstring m_adapterName;
    bool m_tearingSupported = false;
    uint32_t m_sampleCount = 1;  // MSAA のサンプル数 (4 が使えなければ 1)

    // デバイス・コマンド関連
    Microsoft::WRL::ComPtr<IDXGIFactory6> m_factory;
    Microsoft::WRL::ComPtr<ID3D12Device> m_device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_commandQueue;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_commandList;
    Microsoft::WRL::ComPtr<ID3D12Fence> m_fence;
    Microsoft::WRL::Wrappers::Event m_fenceEvent;
    uint64_t m_nextFenceValue = 1;
    FrameContext m_frames[kFrameCount];

    // スワップチェーンと描画先
    Microsoft::WRL::ComPtr<IDXGISwapChain3> m_swapChain;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_backBuffers[kFrameCount];
    uint32_t m_backBufferIndex = 0;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_sceneColor;  // MSAA の描画先 (最後にバックバッファへ Resolve)
    Microsoft::WRL::ComPtr<ID3D12Resource> m_sceneDepth;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_dsvHeap;

    // パイプライン
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_fishPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_fishWireframePipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_backgroundPipeline;

    // 魚のメッシュと頂点アニメーション
    Microsoft::WRL::ComPtr<ID3D12Resource> m_vertexBuffer;    // 静的な頂点属性
    Microsoft::WRL::ComPtr<ID3D12Resource> m_indexBuffer;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_vatPositions;    // VAT: 位置 (幅 = 頂点数, 高さ = キーフレーム数)
    Microsoft::WRL::ComPtr<ID3D12Resource> m_vatNormals;      // VAT: 法線
    Microsoft::WRL::ComPtr<ID3D12Resource> m_instanceBuffer;  // 魚ごとのパラメーター (StructuredBuffer)
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    D3D12_VERTEX_BUFFER_VIEW m_vertexBufferView = {};
    D3D12_INDEX_BUFFER_VIEW m_indexBufferView = {};
    uint32_t m_indexCount = 0;
};
