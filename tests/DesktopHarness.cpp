// Passive observer on the interactive desktop. UI input stays in Computer Use.
// This helper launches the requested CLI mode, records Win32/DWM facts, and
// captures the actual composited desktop into the requested local evidence files.
#include <windows.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <algorithm>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
bool capture(RECT box, const fs::path& file) {
    const int width = box.right - box.left, height = box.bottom - box.top;
    if (width <= 0 || height <= 0) return false;
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width; info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    void* pixels{}; HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    const auto old = SelectObject(dc, bitmap);
    const bool copied = BitBlt(dc, 0, 0, width, height, screen, box.left, box.top, SRCCOPY | CAPTUREBLT) != FALSE;
    auto* bytes = static_cast<unsigned char*>(pixels);
    for (size_t at = 3; at < static_cast<size_t>(width) * height * 4; at += 4) bytes[at] = 255;
    ComPtr<IWICImagingFactory> wic; ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder; ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    bool saved = copied && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(width, height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
        SUCCEEDED(frame->WritePixels(height, width * 4, width * height * 4, bytes)) &&
        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    SelectObject(dc, old); DeleteObject(bitmap); DeleteDC(dc); ReleaseDC(nullptr, screen);
    return saved;
}
std::string boxJson(RECT r) {
    return "[" + std::to_string(r.left) + "," + std::to_string(r.top) + "," + std::to_string(r.right) + "," + std::to_string(r.bottom) + "]";
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t module[32768]{}; GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)));
    const auto root = fs::path(module).parent_path().parent_path().parent_path();
    const auto evidence = root / L"verification";
    std::ifstream modeFile(evidence / L"desktop_mode.txt");
    std::string mode; std::getline(modeFile, mode);
    const auto exe = root / L"dist" / L"WirelessBatteryBar" / L"WirelessBatteryBar.exe";
    std::wstring command = L"\"" + exe.wstring() + L"\"";
    if (mode == "measure") command += L" --measure \"" + (evidence / L"metrics.txt").wstring() + L"\"";
    STARTUPINFOW start{sizeof(start)}; PROCESS_INFORMATION process{};
    std::ofstream log(evidence / L"ui_smoke.txt", std::ios::app);
    log << "Desktop observer start, mode=" << mode << "\n";
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &start, &process)) {
        log << "Launch failed: " << GetLastError() << "\n"; return 1;
    }
    CloseHandle(process.hThread);
    std::string previous;
    const auto started = GetTickCount64();
    bool quitting = false;
    while (GetTickCount64() - started < 900000) {
        const auto bar = FindWindowW(L"WirelessBatteryBar.Taskbar", nullptr);
        const auto flyout = FindWindowW(L"WirelessBatteryBar.Flyout", nullptr);
        HWND tooltip{};
        for (auto next = FindWindowExW(nullptr, nullptr, L"WirelessBatteryBar.Tooltip", nullptr); next;
             next = FindWindowExW(nullptr, next, L"WirelessBatteryBar.Tooltip", nullptr))
            if (IsWindowVisible(next)) { tooltip = next; break; }
        RECT barBox{}, flyoutBox{}, tooltipBox{}, taskbarBox{};
        GetWindowRect(bar, &barBox); GetWindowRect(flyout, &flyoutBox); GetWindowRect(tooltip, &tooltipBox);
        GetWindowRect(FindWindowW(L"Shell_TrayWnd", nullptr), &taskbarBox);
        const auto foreground = GetForegroundWindow();
        wchar_t fgClass[128]{}; GetClassNameW(foreground, fgClass, 128);
        int backdrop{}, corners{};
        if (flyout) {
            DwmGetWindowAttribute(flyout, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
            DwmGetWindowAttribute(flyout, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        }
        std::string state = "{\"pid\":" + std::to_string(process.dwProcessId) +
            ",\"foreground\":" + std::to_string(reinterpret_cast<uintptr_t>(foreground)) +
            ",\"flyout\":" + std::to_string(reinterpret_cast<uintptr_t>(flyout)) +
            ",\"foregroundEqualsFlyout\":" + (flyout && foreground == flyout ? "true" : "false") +
            ",\"barVisible\":" + (bar && IsWindowVisible(bar) ? "true" : "false") +
            ",\"barRect\":" + boxJson(barBox) + ",\"flyoutRect\":" + boxJson(flyoutBox) +
            ",\"tooltipVisible\":" + (tooltip ? "true" : "false") + ",\"tooltipRect\":" + boxJson(tooltipBox) +
            ",\"taskbarRect\":" + boxJson(taskbarBox) + ",\"backdrop\":" + std::to_string(backdrop) +
            ",\"corners\":" + std::to_string(corners) + "}";
        if (state != previous) {
            std::ofstream snapshot(evidence / L"desktop_state.json"); snapshot << state;
            log << GetTickCount64() - started << "ms " << state << "\n"; log.flush(); previous = state;
        }
        std::ifstream request(evidence / L"desktop_capture.txt"); std::string shot; std::getline(request, shot); request.close();
        if (!shot.empty()) {
            std::ofstream clear(evidence / L"desktop_capture.txt", std::ios::trunc); clear.close();
            if (shot == "quit") {
                if (const auto host = FindWindowW(L"WirelessBatteryBar.Host", nullptr)) PostMessageW(host, WM_CLOSE, 0, 0);
                quitting = true;
            } else {
                RECT area = flyoutBox;
                if (shot == "live_taskbar") area = {taskbarBox.left, taskbarBox.top - 12, taskbarBox.right, taskbarBox.bottom};
                else {
                    if (tooltip) UnionRect(&area, &area, &tooltipBox);
                    InflateRect(&area, shot == "live_flyout_over_app" ? 90 : 15, 15);
                    RECT screen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                        GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                        GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
                    IntersectRect(&area, &area, &screen);
                }
                const auto file = evidence / (shot + ".png");
                log << "Capture " << shot << ": " << (capture(area, file) ? "PASS" : "FAIL") << "\n"; log.flush();
            }
        }
        if (WaitForSingleObject(process.hProcess, 100) == WAIT_OBJECT_0) {
            DWORD code{}; GetExitCodeProcess(process.hProcess, &code);
            log << "Observed application exit=" << code << "\n"; log.flush(); break;
        }
        if (quitting && GetTickCount64() - started > 0) { /* keep observing through full process exit */ }
    }
    CloseHandle(process.hProcess); CoUninitialize(); return 0;
}
