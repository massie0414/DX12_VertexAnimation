// D3DUtil.h
// Direct3D 12 用の小さなヘルパー群。
// d3dx12.h (DirectX-Headers) に頼らず、Windows SDK だけでビルドできるようにしている。
#pragma once

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdio>
#include <stdexcept>
#include <string>

namespace d3dutil
{
    // HRESULT の失敗を表す例外。メッセージは UTF-8。
    class HResultError : public std::runtime_error
    {
    public:
        HResultError(HRESULT hr, const char* expression, const char* file, int line)
            : std::runtime_error(Format(hr, expression, file, line)), m_hr(hr)
        {
        }

        HRESULT Code() const noexcept { return m_hr; }

    private:
        static std::string Format(HRESULT hr, const char* expression, const char* file, int line)
        {
            char buffer[1024];
            std::snprintf(buffer, sizeof(buffer), "Direct3D の呼び出しに失敗しました (HRESULT = 0x%08X)\n\n%s\n\n%s(%d)",
                          static_cast<unsigned int>(hr), expression, file, line);
            return buffer;
        }

        HRESULT m_hr;
    };

    inline D3D12_HEAP_PROPERTIES HeapProperties(D3D12_HEAP_TYPE type)
    {
        D3D12_HEAP_PROPERTIES props = {};
        props.Type = type;
        props.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
        props.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
        props.CreationNodeMask = 1;
        props.VisibleNodeMask = 1;
        return props;
    }

    inline D3D12_RESOURCE_DESC BufferDesc(UINT64 sizeInBytes)
    {
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Alignment = 0;
        desc.Width = sizeInBytes;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        return desc;
    }

    inline D3D12_RESOURCE_DESC Texture2DDesc(DXGI_FORMAT format, UINT64 width, UINT height,
                                             UINT sampleCount = 1,
                                             D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE)
    {
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Alignment = 0;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = sampleCount;
        desc.SampleDesc.Quality = 0;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = flags;
        return desc;
    }

    inline D3D12_RESOURCE_BARRIER TransitionBarrier(ID3D12Resource* resource,
                                                    D3D12_RESOURCE_STATES before,
                                                    D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        barrier.Transition.pResource = resource;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter = after;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        return barrier;
    }

    // ブレンドなし (不透明) の既定ブレンドステート
    inline D3D12_BLEND_DESC OpaqueBlendDesc()
    {
        D3D12_BLEND_DESC desc = {};
        desc.AlphaToCoverageEnable = FALSE;
        desc.IndependentBlendEnable = FALSE;
        for (D3D12_RENDER_TARGET_BLEND_DESC& rt : desc.RenderTarget)
        {
            rt.BlendEnable = FALSE;
            rt.LogicOpEnable = FALSE;
            rt.SrcBlend = D3D12_BLEND_ONE;
            rt.DestBlend = D3D12_BLEND_ZERO;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_ZERO;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt.LogicOp = D3D12_LOGIC_OP_NOOP;
            rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        }
        return desc;
    }

    inline D3D12_RASTERIZER_DESC RasterizerDesc(D3D12_FILL_MODE fillMode, D3D12_CULL_MODE cullMode, bool multisample)
    {
        D3D12_RASTERIZER_DESC desc = {};
        desc.FillMode = fillMode;
        desc.CullMode = cullMode;
        desc.FrontCounterClockwise = FALSE; // 時計回りが表面
        desc.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
        desc.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        desc.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        desc.DepthClipEnable = TRUE;
        desc.MultisampleEnable = multisample ? TRUE : FALSE;
        desc.AntialiasedLineEnable = FALSE;
        desc.ForcedSampleCount = 0;
        desc.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
        return desc;
    }

    inline D3D12_DEPTH_STENCIL_DESC DepthStencilDesc(bool depthEnable, bool depthWrite)
    {
        const D3D12_DEPTH_STENCILOP_DESC stencilOp = {
            D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};

        D3D12_DEPTH_STENCIL_DESC desc = {};
        desc.DepthEnable = depthEnable ? TRUE : FALSE;
        desc.DepthWriteMask = depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        desc.StencilEnable = FALSE;
        desc.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
        desc.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
        desc.FrontFace = stencilOp;
        desc.BackFace = stencilOp;
        return desc;
    }
} // namespace d3dutil

// HRESULT が失敗なら、式・ファイル・行番号付きで例外を投げる
#define THROW_IF_FAILED(expr)                                                  \
    do                                                                         \
    {                                                                          \
        const HRESULT hr_ = (expr);                                            \
        if (FAILED(hr_))                                                       \
        {                                                                      \
            throw ::d3dutil::HResultError(hr_, #expr, __FILE__, __LINE__);     \
        }                                                                      \
    } while (false)
