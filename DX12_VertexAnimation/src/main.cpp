// main.cpp
// エントリーポイント。
#include "App.h"

#include <windows.h>

#include <exception>
#include <string>

namespace
{
    // 例外メッセージ (UTF-8) を MessageBoxW 用のワイド文字列に変換する
    std::wstring Utf8ToWide(const char* text)
    {
        const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
        if (length <= 1)
        {
            return L"不明なエラー";
        }
        std::wstring result(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length);
        result.resize(static_cast<size_t>(length - 1));  // 終端の NUL を除く
        return result;
    }
} // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCommand)
{
    // モニターごとの DPI に対応する (高 DPI 環境でぼやけないように)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    try
    {
        App app(instance);
        return app.Run(showCommand);
    }
    catch (const std::exception& e)
    {
        MessageBoxW(nullptr, Utf8ToWide(e.what()).c_str(), L"DX12 頂点アニメーション - エラー", MB_OK | MB_ICONERROR);
        return -1;
    }
}
