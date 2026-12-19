// App.h
// ウィンドウ・入力・カメラ・時間の管理を担当するアプリケーションクラス。
#pragma once

#include "Renderer.h"

#include <windows.h>

#include <cstdint>
#include <exception>
#include <memory>

class App
{
public:
    explicit App(HINSTANCE instance);
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // メッセージループを回し、終了コードを返す
    int Run(int showCommand);

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OnKeyDown(WPARAM key, bool isRepeat);
    void ResetCamera();
    void Update(float deltaSeconds);
    FrameParams BuildFrameParams() const;
    void UpdateWindowTitle(float deltaSeconds);

    HINSTANCE m_instance = nullptr;
    HWND m_hwnd = nullptr;
    std::unique_ptr<Renderer> m_renderer;
    std::exception_ptr m_pendingException;  // ウィンドウプロシージャ内で発生した例外

    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_minimized = false;
    bool m_inSizeMove = false;

    // シミュレーション
    double m_time = 0.0;           // シミュレーション時間 [秒]
    float m_playbackSpeed = 1.0f;  // 再生速度の倍率
    bool m_paused = false;
    bool m_interpolate = true;     // キーフレーム間の補間
    bool m_wireframe = false;
    bool m_vsync = true;
    uint32_t m_instanceCount = 1024;

    // カメラ (原点を注視するオービットカメラ)
    float m_cameraYaw = 0.0f;
    float m_cameraPitch = 0.0f;
    float m_cameraDistance = 0.0f;
    bool m_dragging = false;
    POINT m_lastMouse = {};

    // FPS 計測
    float m_fpsElapsed = 0.0f;
    uint32_t m_fpsFrames = 0;
    float m_fps = 0.0f;
};
