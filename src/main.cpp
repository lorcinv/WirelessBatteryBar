#include "core/AlertManager.h"
#include "core/BatteryService.h"
#include "core/StartupManager.h"
#include "taskbar/TaskbarBarWindow.h"
#include "ui/FlyoutWindow.h"
#include "ui/TrayAndToast.h"
#include <commctrl.h>
#include <dbt.h>
#include <psapi.h>
#include <roapi.h>
#include <shellapi.h>
#include <fstream>
#include <iomanip>
#include <memory>
#include <objbase.h>

using namespace wbb;
namespace {
constexpr wchar_t HostClass[] = L"WirelessBatteryBar.Host";
constexpr UINT BatteryReady = WM_APP + 1, ObstaclesReady = WM_APP + 2, TrayMessage = WM_APP + 3;
constexpr UINT RefreshTimer = 1, MetricsStart = 2, MetricsEnd = 3, TrayTimer = 4, LayoutTimer = 6, VisibilityTimer = 7;
void output(std::wstring_view value) {
    auto stream = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode{}, count{};
    if (!stream || stream == INVALID_HANDLE_VALUE) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        stream = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (!stream || stream == INVALID_HANDLE_VALUE) return;
    if (GetConsoleMode(stream, &mode)) WriteConsoleW(stream, value.data(), static_cast<DWORD>(value.size()), &count, nullptr);
    else {
        const auto bytes = utf8(value);
        WriteFile(stream, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr);
    }
}
struct Sample {
    ULONGLONG cpu{}, wall{};
    SIZE_T working{}, privateBytes{};
};
Sample sample() {
    FILETIME creation{}, exit{}, kernel{}, user{};
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
    K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
    auto ticks = [](FILETIME time) { return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    return {ticks(kernel) + ticks(user), GetTickCount64(), memory.WorkingSetSize, memory.PrivateUsage};
}
class App {
public:
    App(HINSTANCE instance, std::filesystem::path metrics)
        : instance_(instance), metricPath_(std::move(metrics)), config_(store_.load()) {
        config_.startup = startupEnabled();
        initialSample_ = sample();
    }
    int run(bool showFlyout) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = procedure;
        wc.hInstance = instance_;
        wc.lpszClassName = HostClass;
        if (!RegisterClassExW(&wc)) return 2;
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        showMessage_ = RegisterWindowMessageW(L"WirelessBatteryBar.Show");
        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, HostClass, L"WirelessBatteryBar",
                                WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance_, this);
        if (!hwnd_) return 2;
        INITCOMMONCONTROLSEX common{sizeof(common), ICC_WIN95_CLASSES};
        InitCommonControlsEx(&common);
        scanner_ = std::make_unique<TaskbarObstacleScanner>(hwnd_, ObstaclesReady);
        tray_ = std::make_unique<TrayAndToast>(hwnd_, TrayMessage);
        bar_ = std::make_unique<TaskbarBarWindow>(instance_, hwnd_, [&](RECT anchor) { flyout_->toggle(anchor); },
            [&](POINT p) { menu(p); });
        flyout_ = std::make_unique<FlyoutWindow>(instance_, hwnd_, [&](const Hit& hit) { action(hit); }, devices_, config_);
        service_ = std::make_unique<BatteryService>([hwnd = hwnd_] { PostMessageW(hwnd, BatteryReady, 0, 0); });
        tray_->install();
        DEV_BROADCAST_DEVICEINTERFACE_W filter{};
        filter.dbcc_size = sizeof(filter);
        filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        devNotify_ = RegisterDeviceNotificationW(hwnd_, &filter, DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
        foreground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foreground,
                                      0, 0, WINEVENT_OUTOFCONTEXT);
        moveSizeEnd_ = SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, nullptr, foreground,
                                       0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        minimize_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, foreground,
                                    0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        foregroundHost_ = hwnd_;
        devices_ = updateDevices({}, config_);
        service_->setPollInterval(config_.pollIntervalSeconds);
        service_->start();
        scan(true);
        SetTimer(hwnd_, RefreshTimer, 1000, nullptr);
        SetTimer(hwnd_, VisibilityTimer, 250, nullptr);
        if (!metricPath_.empty()) {
            SetTimer(hwnd_, MetricsStart, 5500, nullptr);
            SetTimer(hwnd_, MetricsEnd, 45500, nullptr);
        }
        if (showFlyout) PostMessageW(hwnd_, showMessage_, 0, 0);
        MSG msg{};
        while (const auto result = GetMessageW(&msg, nullptr, 0, 0)) {
            if (result == -1) { exitCode_ = 2; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (devNotify_) UnregisterDeviceNotification(devNotify_);
        if (foreground_) UnhookWinEvent(foreground_);
        if (moveSizeEnd_) UnhookWinEvent(moveSizeEnd_);
        if (minimize_) UnhookWinEvent(minimize_);
        if (taskbarEvents_) UnhookWinEvent(taskbarEvents_);
        foregroundHost_ = nullptr;
        shellTaskbar_ = nullptr;
        service_.reset();
        flyout_.reset();
        bar_.reset();
        tray_.reset();
        scanner_.reset();
        DestroyWindow(hwnd_);
        return exitCode_;
    }
private:
    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto cs = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        const auto self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        return self ? self->message(hwnd, message, w, l) : DefWindowProcW(hwnd, message, w, l);
    }
    static void CALLBACK foreground(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
        if (foregroundHost_) PostMessageW(foregroundHost_, WM_APP + 4, 0, 0);
    }
    static void CALLBACK shellLayout(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG, DWORD, DWORD) {
        if (!foregroundHost_ || !shellTaskbar_ || !window || object < OBJID_CLIENT ||
            (event != EVENT_OBJECT_REORDER && event != EVENT_OBJECT_LOCATIONCHANGE &&
             event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_HIDE)) return;
        if (window == shellTaskbar_) {
            PostMessageW(foregroundHost_, WM_APP + 4, 0, 0);
            PostMessageW(foregroundHost_, WM_APP + 5, 0, 0);
        } else if (GetAncestor(window, GA_ROOT) == shellTaskbar_) {
            PostMessageW(foregroundHost_, WM_APP + 5, 0, 0);
        }
    }
    void scan(bool force) {
        const auto target = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (target != taskbar_) {
            if (taskbarEvents_) UnhookWinEvent(taskbarEvents_);
            taskbarEvents_ = nullptr;
            shellTaskbar_ = target;
            DWORD process{};
            if (target && GetWindowThreadProcessId(target, &process) && process)
                taskbarEvents_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_LOCATIONCHANGE, nullptr, shellLayout,
                    process, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        }
        RECT bounds{};
        if (target) GetWindowRect(target, &bounds);
        const auto now = GetTickCount64();
        if (force || target != taskbar_ || !EqualRect(&bounds, &bounds_) || now - lastScan_ >= 6000) {
            taskbar_ = target;
            bounds_ = bounds;
            lastScan_ = now;
            scanner_->request(target, bounds);
        }
        sync();
    }
    void sync(bool force = false) {
        auto map = scanner_->snapshot();
        if (map.taskbar != taskbar_ || !EqualRect(&bounds_, &map.bounds)) map = {};
        bar_->sync(map, devices_, config_, force);
        if (flyout_->visible() && fullscreen(taskbar_)) flyout_->close();
    }
    void alerts() {
        for (const auto& d : alert_.update(devices_, config_.lowBatteryThreshold)) {
            tray_->notify(L"「" + d.label() + L"」电量仅剩 " + percentLabel(d) + L"，请尽快充电。");
        }
    }
    void updateDevicesFrom(const std::vector<DeviceReading>& readings) {
        auto history = config_.history;
        devices_ = updateDevices(readings, config_);
        if (history != config_.history) store_.save(config_);
        alerts();
        if (!service_->busy()) flyout_->setRefreshing(false);
        flyout_->update();
        sync();
    }
    void refresh() {
        flyout_->setRefreshing(true);
        service_->refresh();
    }
    void testToast() {
        const auto remaining = config_.lowBatteryThreshold - 1;
        tray_->notify(L"「测试设备」电量仅剩 " + std::to_wstring(remaining) + L"%，请尽快充电。");
    }
    void applyConfig() {
        store_.save(config_);
        service_->setPollInterval(config_.pollIntervalSeconds);
        for (auto& device : devices_) applyPreferences(device, config_);
        alerts();
        sync();
        flyout_->update();
    }
    void action(const Hit& hit) {
        switch (hit.action) {
        case Action::Refresh: refresh(); return;
        case Action::Settings: return;
        case Action::Info: return;
        case Action::Exit: PostQuitMessage(0); return;
        case Action::Test: testToast(); return;
        case Action::Pin:
            for (const auto& d : devices_) if (d.id == hit.id) {
                if (d.kind == DeviceKind::Phone && hit.value) config_.phones = true;
                config_.preferences[hit.id].pin = hit.value;
                break;
            }
            break;
        case Action::Alias:
            for (const auto& d : devices_) if (d.id == hit.id) {
                const auto id = d.id;
                auto alias = flyout_->editAlias(d.name, d.alias);
                if (alias) config_.preferences[id].alias = std::move(*alias);
                else return;
                break;
            }
            break;
        case Action::Threshold: config_.lowBatteryThreshold = hit.value; break;
        case Action::PollInterval: if (validPollInterval(hit.value)) config_.pollIntervalSeconds = hit.value; break;
        case Action::Position: config_.anchor = static_cast<Anchor>(hit.value); break;
        case Action::Offset: config_.offsetX = hit.value == 0 ? 0 : std::clamp(config_.offsetX + hit.value, -1000, 1000); break;
        case Action::Backdrop: config_.backdrop = hit.value != 0; break;
        case Action::Theme: config_.theme = static_cast<Theme>(hit.value); break;
        case Action::Startup:
            if (setStartup(hit.value != 0)) config_.startup = hit.value != 0;
            else MessageBoxW(hwnd_, L"Windows 未保存开机自启设置。", L"WirelessBatteryBar", MB_OK | MB_ICONWARNING);
            break;
        case Action::Offline: config_.offline = hit.value != 0; break;
        case Action::Phones: config_.phones = hit.value != 0; break;
        }
        applyConfig();
    }
    void menu(POINT point) {
        if (point.x == -1 && point.y == -1) GetCursorPos(&point);
        switch (tray_->menu(point, config_)) {
        case MenuCommand::Open: if (!fullscreen(taskbar_)) flyout_->toggle(bar_->anchor()); break;
        case MenuCommand::Refresh: refresh(); break;
        case MenuCommand::Settings:
            if (!fullscreen(taskbar_)) {
                if (!flyout_->visible()) flyout_->toggle(bar_->anchor());
                if (flyout_->visible()) flyout_->toggleSettings();
            }
            break;
        case MenuCommand::Backdrop: config_.backdrop = !config_.backdrop; applyConfig(); break;
        case MenuCommand::Position: config_.anchor = config_.anchor == Anchor::TrayLeft ? Anchor::TaskbarLeft : Anchor::TrayLeft; applyConfig(); break;
        case MenuCommand::Test: testToast(); break;
        case MenuCommand::Exit: PostQuitMessage(0); break;
        }
    }
    void finishMetrics() {
        const auto end = sample();
        const auto delta = end.wall - steady_.wall;
        std::ofstream log(metricPath_, std::ios::binary | std::ios::trunc);
        const auto cpu = static_cast<double>(end.cpu - steady_.cpu) / (static_cast<double>(delta) * 100);
        constexpr double MiB = 1024 * 1024;
        log << std::fixed << std::setprecision(4)
            << "WirelessBatteryBar Release x64 (GUI, flyout closed)\n"
            << "PID: " << GetCurrentProcessId() << "\n"
            << "Taskbar bar visible: " << (bar_->shown() ? "yes" : "no") << "\n"
            << "Device rows in memory: " << devices_.size() << "\n"
            << "Startup (before window creation) Working Set: " << initialSample_.working / MiB << " MiB\n"
            << "Startup (before window creation) Private Bytes: " << initialSample_.privateBytes / MiB << " MiB\n"
            << "Steady Working Set: " << end.working / MiB << " MiB (" << end.working << " bytes)\n"
            << "Steady Private Bytes: " << end.privateBytes / MiB << " MiB (" << end.privateBytes << " bytes)\n"
            << "Idle sampling window: " << delta / 1000.0 << " s\n"
            << "Idle CPU (one logical processor = 100%): " << cpu << "%\n"
            << "Idle CPU (normalized across all logical processors): " << cpu / GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) << "%\n";
        log.close();
        exitCode_ = log ? 0 : 4;
        PostQuitMessage(exitCode_);
    }
    LRESULT message(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        if (msg == taskbarCreated_ && tray_) { tray_->install(); scan(true); return 0; }
        if (msg == showMessage_ && flyout_) { if (!flyout_->visible() && !fullscreen(taskbar_)) flyout_->toggle(bar_->anchor()); return 0; }
        switch (msg) {
        case WM_CLOSE: PostQuitMessage(0); return 0;
        case WM_TIMER:
            if (w == RefreshTimer) { scan(false); tray_->flush(); }
            if (w == VisibilityTimer) {
                if (bar_ && bar_->refreshVisibility()) sync();
                if (flyout_ && flyout_->visible() && !taskbarVisible(taskbar_)) flyout_->close();
            }
            if (w == MetricsStart) { KillTimer(hwnd, MetricsStart); steady_ = sample(); }
            if (w == MetricsEnd) { KillTimer(hwnd, MetricsEnd); finishMetrics(); }
            if (w == TrayTimer) tray_->completed();
            if (w == LayoutTimer) { KillTimer(hwnd, LayoutTimer); scan(true); }
            return 0;
        case TrayMessage:
            switch (LOWORD(l)) {
            case NIN_SELECT: case NIN_KEYSELECT:
                if (!fullscreen(taskbar_)) { SetForegroundWindow(hwnd_); flyout_->toggle(bar_->anchor()); }
                break;
            case WM_CONTEXTMENU: menu({static_cast<short>(LOWORD(w)), static_cast<short>(HIWORD(w))}); break;
            case NIN_BALLOONHIDE: case NIN_BALLOONTIMEOUT: tray_->completed(); break;
            case NIN_BALLOONUSERCLICK:
                tray_->completed();
                if (!flyout_->visible()) { SetForegroundWindow(hwnd_); flyout_->toggle(bar_->anchor()); }
                break;
            }
            return 0;
        case BatteryReady: updateDevicesFrom(service_->snapshot()); return 0;
        case ObstaclesReady: if (scanner_) sync(); return 0;
        case WM_APP + 4:
            if (flyout_) flyout_->foregroundChanged(GetForegroundWindow());
            if (bar_) sync();
            return 0;
        case WM_APP + 5: SetTimer(hwnd, LayoutTimer, 180, nullptr); return 0;
        case WM_DPICHANGED: case WM_DISPLAYCHANGE: if (scanner_) scan(true); return 0;
        case WM_THEMECHANGED: case WM_SETTINGCHANGE:
            if (scanner_) scan(true);
            if (flyout_) flyout_->update();
            return 0;
        case WM_DEVICECHANGE:
            if (service_ && (w == DBT_DEVNODES_CHANGED || w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE))
                service_->refresh(true);
            return TRUE;
        case WM_POWERBROADCAST:
            if (service_ && (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND)) {
                service_->refresh(true);
                scan(true);
            }
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, w, l);
    }
    HINSTANCE instance_;
    HWND hwnd_{}, taskbar_{};
    RECT bounds_{};
    inline static HWND foregroundHost_{}, shellTaskbar_{};
    HWINEVENTHOOK foreground_{}, moveSizeEnd_{}, minimize_{}, taskbarEvents_{};
    HDEVNOTIFY devNotify_{};
    UINT taskbarCreated_{}, showMessage_{};
    ULONGLONG lastScan_{};
    int exitCode_{};
    std::filesystem::path metricPath_;
    Sample initialSample_{}, steady_{};
    ConfigStore store_;
    Config config_;
    AlertManager alert_;
    std::vector<DeviceState> devices_;
    std::unique_ptr<TaskbarObstacleScanner> scanner_;
    std::unique_ptr<TrayAndToast> tray_;
    std::unique_ptr<TaskbarBarWindow> bar_;
    std::unique_ptr<FlyoutWindow> flyout_;
    std::unique_ptr<BatteryService> service_;
};

int probe() {
    const auto init = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(init)) return 2;
    output(L"WirelessBatteryBar --probe (local Windows hardware)\r\n");
    BatteryPoller poller;
    const auto readings = poller.poll([](auto line) { output(std::wstring(line) + L"\r\n"); }, true);
    Config config;
    const auto devices = updateDevices(readings, config);
    output(L"\r\nDevices (offline values are Windows cached data):\r\n");
    for (const auto& d : devices) {
        const wchar_t* state = d.link == LinkState::Online ? L"online" : d.link == LinkState::Sleeping ? L"sleeping / no reply" : L"offline";
        output(L"- " + d.name + L" | " + connectionLabel(d.connection) + L" | " + percentLabel(d) + L" | " + state +
               (d.charging ? L" | charging" : L"") + L" | " + d.source +
               (d.kind == DeviceKind::Phone ? L" | phone, taskbar hidden by default" : L"") + L"\r\n");
    }
    RoUninitialize();
    return 0;
}
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argc{};
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    std::vector<std::wstring> args(argv + 1, argv + argc);
    LocalFree(argv);
    if (args == std::vector<std::wstring>{L"--quit"}) {
        if (auto host = FindWindowW(HostClass, nullptr)) PostMessageW(host, WM_CLOSE, 0, 0);
        return 0;
    }
    if (args == std::vector<std::wstring>{L"--probe"}) return probe();
    if (args.size() == 2 && args[0] == L"--render-preview") {
        const auto init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(init)) return 2;
        const bool result = exportPreviews(args[1]);
        CoUninitialize();
        if (result) output(L"Wrote 5 PNG previews at 192 dpi.\r\n");
        else output(L"Preview export failed.\r\n");
        return result ? 0 : 3;
    }
    const bool show = args == std::vector<std::wstring>{L"--show-flyout"};
    const bool measure = args.size() == 2 && args[0] == L"--measure";
    if (!args.empty() && !show && !measure) {
        output(L"WirelessBatteryBar [--probe | --render-preview <dir> | --show-flyout | --measure <file>]\r\n");
        return 1;
    }
    const auto mutex = CreateMutexW(nullptr, TRUE, L"Local\\WirelessBatteryBar.SingleInstance");
    const auto already = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!mutex) return 2;
    if (already) {
        if (auto window = FindWindowW(HostClass, nullptr); window && !measure)
            PostMessageW(window, RegisterWindowMessageW(L"WirelessBatteryBar.Show"), 0, 0);
        CloseHandle(mutex);
        return measure ? 5 : 0;
    }
    const auto init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = 2;
    if (SUCCEEDED(init)) {
        { App app(instance, measure ? args[1] : std::wstring{}); result = app.run(show); }
        CoUninitialize();
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
