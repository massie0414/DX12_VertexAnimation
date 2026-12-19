// App.cpp
#include "App.h"

#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <stdexcept>

using namespace DirectX;

namespace
{
    constexpr wchar_t kWindowClassName[] = L"DX12VertexAnimationWindow";
    constexpr wchar_t kWindowTitle[] = L"DX12 頂点アニメーション (VAT)";
    constexpr int kInitialClientWidth = 1280;
    constexpr int kInitialClientHeight = 720;

    // カメラの初期値
    constexpr float kDefaultCameraYaw = -0.6f;
    constexpr float kDefaultCameraPitch = 0.22f;
    constexpr float kDefaultCameraDistance = 16.0f;

    // 1 キーフレーム分の時間 (再生速度 x1 の場合)。一時停止中のコマ送りに使う。
    constexpr double kKeyframeDuration = 1.0 / (static_cast<double>(Renderer::kSwimCyclesPerSecond) * Renderer::kKeyframeCount);
} // namespace

App::App(HINSTANCE instance) : m_instance(instance)
{
    ResetCamera();

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = nullptr;  // 背景は Direct3D で描くので GDI では塗らない
    windowClass.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&windowClass))
    {
        throw std::runtime_error("ウィンドウクラスの登録に失敗しました");
    }

    // 高 DPI 環境でも同じ見た目の大きさになるよう、DPI に合わせてウィンドウサイズを決める
    const UINT dpi = GetDpiForSystem();
    RECT rect = {0, 0, MulDiv(kInitialClientWidth, static_cast<int>(dpi), 96), MulDiv(kInitialClientHeight, static_cast<int>(dpi), 96)};
    AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);

    // m_hwnd は WM_NCCREATE の処理の中で設定される
    if (!CreateWindowExW(0, kWindowClassName, kWindowTitle, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                         rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, this) ||
        !m_hwnd)
    {
        throw std::runtime_error("ウィンドウの作成に失敗しました");
    }

    RECT client = {};
    GetClientRect(m_hwnd, &client);
    m_width = static_cast<uint32_t>(std::max<LONG>(client.right - client.left, 1));
    m_height = static_cast<uint32_t>(std::max<LONG>(client.bottom - client.top, 1));
    m_renderer = std::make_unique<Renderer>(m_hwnd, m_width, m_height);
}

App::~App()
{
    m_renderer.reset();  // ウィンドウより先に Direct3D のオブジェクトを破棄する
    if (m_hwnd)
    {
        DestroyWindow(m_hwnd);
    }
    UnregisterClassW(kWindowClassName, m_instance);
}

int App::Run(int showCommand)
{
    ShowWindow(m_hwnd, showCommand);

    using Clock = std::chrono::steady_clock;
    Clock::time_point previous = Clock::now();
    MSG message = {};
    while (message.message != WM_QUIT)
    {
        if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        else if (m_minimized)
        {
            // 最小化中は描画せず、次のメッセージが来るまで眠る
            WaitMessage();
            previous = Clock::now();
        }
        else
        {
            const Clock::time_point now = Clock::now();
            // ウィンドウのドラッグ中などで間が空いても、時間が大きく飛ばないようにする
            const float deltaSeconds = std::min(std::chrono::duration<float>(now - previous).count(), 0.1f);
            previous = now;

            Update(deltaSeconds);
            m_renderer->Render(BuildFrameParams());
            UpdateWindowTitle(deltaSeconds);
        }

        if (m_pendingException)
        {
            std::rethrow_exception(m_pendingException);
        }
    }
    return static_cast<int>(message.wParam);
}

LRESULT CALLBACK App::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        auto* app = static_cast<App*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }

    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!app)
    {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        app->m_hwnd = nullptr;
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    // 例外を Win32 のコールバックの外へ飛ばさないよう、ここで捕まえてメッセージループで投げ直す
    try
    {
        return app->HandleMessage(message, wParam, lParam);
    }
    catch (...)
    {
        app->m_pendingException = std::current_exception();
        return 0;
    }
}

LRESULT App::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
        {
            m_minimized = true;
        }
        else
        {
            m_minimized = false;
            m_width = LOWORD(lParam);
            m_height = HIWORD(lParam);
            // 枠のドラッグ中は何度も呼ばれるので、ドラッグが終わってからまとめてサイズを変える
            if (!m_inSizeMove && m_renderer)
            {
                m_renderer->Resize(m_width, m_height);
            }
        }
        return 0;

    case WM_ENTERSIZEMOVE:
        m_inSizeMove = true;
        return 0;

    case WM_EXITSIZEMOVE:
        m_inSizeMove = false;
        if (m_renderer)
        {
            m_renderer->Resize(m_width, m_height);
        }
        return 0;

    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {320, 240};
        return 0;

    case WM_DPICHANGED:
    {
        // 別の DPI のモニターへ移動したら、Windows が提案するサイズに合わせる
        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_KEYDOWN:
        OnKeyDown(wParam, (lParam & (1 << 30)) != 0);
        return 0;

    case WM_LBUTTONDOWN:
        m_dragging = true;
        m_lastMouse = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        SetCapture(m_hwnd);
        return 0;

    case WM_LBUTTONUP:
        ReleaseCapture();
        return 0;

    case WM_CAPTURECHANGED:
        m_dragging = false;
        return 0;

    case WM_MOUSEMOVE:
        if (m_dragging)
        {
            const POINT position = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            m_cameraYaw -= static_cast<float>(position.x - m_lastMouse.x) * 0.005f;
            m_cameraPitch = std::clamp(m_cameraPitch + static_cast<float>(position.y - m_lastMouse.y) * 0.005f, -1.45f, 1.45f);
            m_lastMouse = position;
        }
        return 0;

    case WM_MOUSEWHEEL:
    {
        const float notches = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
        m_cameraDistance = std::clamp(m_cameraDistance * std::pow(0.88f, notches), 3.0f, 80.0f);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(m_hwnd, message, wParam, lParam);
}

void App::OnKeyDown(WPARAM key, bool isRepeat)
{
    // ← / → : 一時停止中のコマ送り (押しっぱなしで連続して送る)
    if (key == VK_LEFT || key == VK_RIGHT)
    {
        if (m_paused)
        {
            m_time += (key == VK_RIGHT) ? kKeyframeDuration : -kKeyframeDuration;
        }
        return;
    }

    if (isRepeat)
    {
        return;  // それ以外は切り替え操作なので、キーリピートは無視する
    }

    switch (key)
    {
    case VK_ESCAPE:
        PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
        break;
    case VK_SPACE:
        m_paused = !m_paused;
        break;
    case VK_UP:
        m_playbackSpeed = std::min(m_playbackSpeed * 2.0f, 8.0f);
        break;
    case VK_DOWN:
        m_playbackSpeed = std::max(m_playbackSpeed * 0.5f, 1.0f / 16.0f);
        break;
    case VK_ADD:
    case VK_OEM_PLUS:
        m_instanceCount = std::min(m_instanceCount * 2, Renderer::kMaxInstanceCount);
        break;
    case VK_SUBTRACT:
    case VK_OEM_MINUS:
        m_instanceCount = std::max(m_instanceCount / 2, 1u);
        break;
    case 'I':
        m_interpolate = !m_interpolate;
        break;
    case 'W':
        m_wireframe = !m_wireframe;
        break;
    case 'V':
        m_vsync = !m_vsync;
        break;
    case 'R':
        ResetCamera();
        break;
    default:
        break;
    }
}

void App::ResetCamera()
{
    m_cameraYaw = kDefaultCameraYaw;
    m_cameraPitch = kDefaultCameraPitch;
    m_cameraDistance = kDefaultCameraDistance;
}

void App::Update(float deltaSeconds)
{
    if (!m_paused)
    {
        m_time += static_cast<double>(deltaSeconds) * m_playbackSpeed;
    }
}

FrameParams App::BuildFrameParams() const
{
    const float cosPitch = std::cos(m_cameraPitch);
    const XMVECTOR target = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    const XMVECTOR direction = XMVectorSet(cosPitch * std::sin(m_cameraYaw), std::sin(m_cameraPitch),
                                           -cosPitch * std::cos(m_cameraYaw), 0.0f);
    const XMVECTOR eye = XMVectorAdd(target, XMVectorScale(direction, m_cameraDistance));
    const float aspect = static_cast<float>(std::max(m_width, 1u)) / static_cast<float>(std::max(m_height, 1u));

    FrameParams params;
    XMStoreFloat4x4(&params.view, XMMatrixLookAtLH(eye, target, XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)));
    XMStoreFloat4x4(&params.projection, XMMatrixPerspectiveFovLH(XMConvertToRadians(55.0f), aspect, 0.1f, 300.0f));
    XMStoreFloat3(&params.cameraPosition, eye);
    params.time = static_cast<float>(m_time);
    params.instanceCount = m_instanceCount;
    params.interpolate = m_interpolate;
    params.wireframe = m_wireframe;
    params.vsync = m_vsync;
    return params;
}

void App::UpdateWindowTitle(float deltaSeconds)
{
    ++m_fpsFrames;
    m_fpsElapsed += deltaSeconds;
    if (m_fpsElapsed < 0.25f)
    {
        return;
    }
    m_fps = static_cast<float>(m_fpsFrames) / m_fpsElapsed;
    m_fpsFrames = 0;
    m_fpsElapsed = 0.0f;

    // 基準の魚 (再生速度の倍率 1、開始位置 0) が、いまどのキーフレームを再生しているか
    const double cycle = m_time * Renderer::kSwimCyclesPerSecond;
    const double keyframe = (cycle - std::floor(cycle)) * Renderer::kKeyframeCount;

    wchar_t title[512];
    swprintf_s(title,
               L"%ls | 魚 %u 匹 | %.1f FPS | キーフレーム %5.2f / %u | 速度 x%g%ls | 補間 %ls | VSync %ls | MSAA x%u | %ls",
               kWindowTitle, m_instanceCount, m_fps, keyframe, Renderer::kKeyframeCount, m_playbackSpeed,
               m_paused ? L" [一時停止]" : L"", m_interpolate ? L"ON" : L"OFF", m_vsync ? L"ON" : L"OFF",
               m_renderer->SampleCount(), m_renderer->AdapterName().c_str());
    SetWindowTextW(m_hwnd, title);
}
