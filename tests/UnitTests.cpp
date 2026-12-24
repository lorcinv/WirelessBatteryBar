#include "core/AlertManager.h"
#include "core/BatteryService.h"
#include "core/ConfigStore.h"
#include "providers/AtkBitmouseProvider.h"
#include "providers/BluetoothPnpProvider.h"
#include "providers/HidProtocols.h"
#include "taskbar/TaskbarLayout.h"
#include "providers/XpPenAck05Provider.h"
#include "ui/CardLayout.h"
#include "ui/SvgIcons.h"
#include "ui/FlyoutWindow.h"
#include "ui/ThemeColors.h"
#include <dwmapi.h>
#include <fstream>
#include <iostream>
#include <numeric>
#include <condition_variable>

using namespace wbb;
namespace wbb {
// Exercise production update()/applyBackdrop()/position(), using an unshown test window.
// No settings are written and no input is sent to the user's desktop.
struct FlyoutWindowTest {
    static bool create(FlyoutWindow& f) {
        f.anchor_ = {400, 600, 600, 630};
        f.window_ = CreateWindowExW(WS_EX_TOOLWINDOW, L"WirelessBatteryBar.Flyout", L"v3 regression",
            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), &f);
        if (!f.window_) return false;
        f.update();
        return true;
    }
    static auto counts(const FlyoutWindow& f) { return std::pair{f.backdropApplications_, f.boundsChanges_}; }
    static RECT bounds(const FlyoutWindow& f) { return f.lastBounds_; }
};
}
namespace {
int failed = 0, passed = 0;
void check(bool condition, const char* description) {
    if (condition) ++passed;
    else { ++failed; std::cerr << "FAIL: " << description << '\n'; }
}
void protocols() {
    using namespace protocol;
    auto atk = bitmouseRequest(7);
    check(atk[0] == 8 && atk[1] == 0x7D && atk[2] == 0x72 && atk[5] == 1 && atk[6] == 7 && atk[7] == 1 &&
          atk[63] == 0, "BITMOUSE 64 byte query");
    check(bitmouseRequest(0x0F)[1] == 0x85, "BITMOUSE charge checksum");
    std::array<Byte, 8> answer{8, 0x72, 0, 5, 0, 7, 1, 63};
    check(bitmouseReply(answer, 7) == 63, "BITMOUSE level");
    answer[7] = 0;
    check(bitmouseReply(answer, 7) == 0, "BITMOUSE zero is valid");
    answer[2] = 0xFF;
    check(!bitmouseReply(answer, 7) && bitmouseMatches(answer, 7), "BITMOUSE explicit device error");
    answer[2] = 0; answer[5] = 0x0F; answer[7] = 1;
    check(bitmouseReply(answer, 0x0F) == 1 && !bitmouseReply(answer, 7), "BITMOUSE charge and mismatched command");
    check(!bitmouseReply(Packet(answer).first(7), 0x0F), "BITMOUSE rejects short reply");
    HidCollection device{};
    device.vid = 0x373B; device.pid = 0x1216; device.page = 0xFF05; device.usage = 1; device.input = device.output = 64;
    check(AtkBitmouseProvider::matches(device), "MADLIONS exact vendor collection");
    device.usage = 2;
    check(!AtkBitmouseProvider::matches(device), "MADLIONS other collection excluded");
    auto compx = compxRequest(4);
    check(compx[16] == 0x49 && compxRequest(3)[16] == 0x4A, "CompX checksums");
    compx[6] = 95; compx[7] = 1; compx[8] = 0x10; compx[9] = 0x1A; compx[16] = compxChecksum(compx);
    check(compxLevel(compx) == Level(95, true), "CompX level and charge");
    compx[16] ^= 1;
    check(!compxLevel(compx) && !compxLevel(Packet(compx).first(16)), "CompX rejects checksums and short replies");
    auto state = compxRequest(3);
    check(compxLink(state) == false, "CompX disconnected link");
    auto by = byRequest(false);
    check(by[19] == 0x5D && byRequest(true)[19] == 0x5E && !byLevel(by), "AULA BY framing and echo rejection");
    by[2] = 1; by[5] = 38; by[6] = 0x10; by[19] = 0;
    check(byLevel(by) == Level(38, true), "AULA BY deployed zero-checksum variant");
    by[19] = static_cast<Byte>(std::accumulate(by.begin(), by.begin() + 19, 0));
    check(byLevel(by) == Level(38, true), "AULA BY checksummed reply");
    auto razer = razerRequest(0x1F, 0x80);
    check(razer.size() == 91 && razer[89] == (2 ^ 7 ^ 0x80) && !razerValue(razer, 0x1F, 0x80), "Razer request and echo rejection");
    razer[1] = 2; razer[10] = 127; razer[89] ^= 127;
    check(razerValue(razer, 0x1F, 0x80) == 127 && !razerValue(razer, 0x3F, 0x80), "Razer validated data");
    const std::array<Byte, 8> rongyuan{0, 1, 0, 75, 1, 0, 1, 0};
    check(rongyuanLevels(rongyuan) == std::array{-1,75}, "Rongyuan two slot interpretation");
    check(!rongyuanLevels(std::array<Byte, 7>{}), "Rongyuan rejects empty response");
}
void bluetooth() {
    const std::vector<BluetoothNode> nodes{
        {L"vivo TWS 2", L"AA00AA00AA00", L"test", L"Communication.Headset.Bluetooth", 0, false, true, false, true, -1},
        {L"vivo TWS 2 Hands-Free AG", L"aa00aa00aa00", L"", L"", 0, false, true, false, false, 78},
        {L"vivo TWS 2 Avrcp Transport", L"", L"test", L"", 0, false, false, false, false, 42},
        {L"5.2 Qwerty", L"aa00aa00aa01", L"keyboard", L"", 0, true, false, false, true, 100},
        {L"Demo Phone", L"aa00aa00aa02", L"phone", L"Communication.Phone", 0, false, false, false, true, -1},
        {L"Demo Phone", L"aa00aa00aa03", L"phone", L"", 0, true, true, false, true, 51}
    };
    const auto merged = mergeBluetoothNodes(nodes);
    check(merged.size() == 3, "Bluetooth groups by identity across services and profiles");
    auto tws = std::ranges::find_if(merged, [](const auto& d) { return d.reading.kind == DeviceKind::Earbuds; });
    check(tws != merged.end() && tws->reading.name == L"vivo TWS 2" && tws->reading.percent == 78 &&
          tws->reading.link == LinkState::Online, "Bluetooth original name and live battery");
    check(trimBluetoothName(L"vivo TWS 2 Avrcp Transport") == L"vivo TWS 2" &&
        trimBluetoothName(L"vivo TWS 2 Hands-Free") == L"vivo TWS 2", "Bluetooth friendly name suffixes");
    check(classify(L"Shortcut Remote", L"Input.Mouse") == DeviceKind::Remote &&
        classify(L"5.2 Qwerty") == DeviceKind::Keyboard && classify(L"8Bitdo SN30 Pro") == DeviceKind::Gamepad &&
        classify(L"Any model", L"", 0x0200) == DeviceKind::Phone, "Bluetooth classification");
    Config config;
    DeviceState phone({L"p", L"Phone", DeviceKind::Phone});
    applyPreferences(phone, config);
    check(!phone.pinned, "Phones default to hidden");
    config.phones = true;
    applyPreferences(phone, config);
    check(phone.pinned, "Phone can be enabled");
    DeviceReading online{L"device", L"Device", DeviceKind::Mouse, ConnectionKind::Receiver, LinkState::Online, 74};
    auto states = updateDevices({online}, config);
    check(states.size() == 1 && states.front().link == LinkState::Online, "Online device read");
    online.link = LinkState::Sleeping; online.percent = -1;
    states = updateDevices({online}, config);
    check(states.front().percent == 74 && states.front().link == LinkState::Sleeping, "Receiver sleeping with last value");
    states = updateDevices({}, config);
    check(states.front().percent == 74 && states.front().link == LinkState::Offline, "Disconnected devices keep previous value");
    online.link = LinkState::Online; online.percent = 0;
    states = updateDevices({online}, config);
    check(states.front().percent == 0, "Zero replaces cached prior value");
}
void alerts() {
    AlertManager manager;
    DeviceState state({L"item", L"Mouse", DeviceKind::Mouse, ConnectionKind::Receiver, LinkState::Online, 10});
    auto alert = [&](int percent, int threshold = 10) {
        state.percent = percent;
        return !manager.update({state}, threshold).empty();
    };
    check(!alert(10) && alert(9) && !alert(8), "Strict threshold and repeat guard");
    check(!alert(14) && !alert(6), "No reset below threshold plus five");
    check(!alert(15) && alert(9), "15 percent resets 10 percent alert");
    state.charging = true;
    check(!alert(3), "Charging suppressed");
    state.charging = false;
    check(alert(0), "Charging resets and zero can trigger");
    state.link = LinkState::Offline;
    check(!alert(2), "Offline suppressed");
    state.link = LinkState::Online;
    check(alert(2), "Reconnect resets");
    state.pinned = false;
    check(!alert(40) && !alert(2), "Hidden device suppressed");
    state.pinned = true;
    check(!alert(-1) && !alert(20, 20) && alert(19, 20), "Missing level and changed threshold");
    state.approximate = true;
    check(!alert(60, 20) && alert(0, 20), "Reported battery grades participate in recovery");
}
void layout() {
    const Interval bar{0, 1920};
    const std::vector<Interval> taken{{0, 65}, {740, 1175}, {1680, 1920}};
    auto left = placeBar(bar, taken, 8, Anchor::TaskbarLeft, 0, 4, 4, 96);
    check(left.x == 73 && left.visible == 4 && left.width == 468, "Weather and centered start avoidance");
    auto tray = placeBar(bar, taken, 8, Anchor::TrayLeft, 0, 4, 4, 96);
    check(tray.x + tray.width == 1672 && tray.visible == 4, "Tray left anchor");
    auto offset = placeBar(bar, taken, 8, Anchor::TaskbarLeft, 17, 4, 4, 96);
    check(offset.x == 90, "X fine adjustment");
    check(placeBar(bar, taken, 8, Anchor::TaskbarLeft, -999, 4, 4, 96).x == 73, "Offset cannot overlap native control");
    auto highDpi = placeBar(bar, taken, 12, Anchor::TaskbarLeft, 0, 3, 4, 144);
    check(highDpi.width == 525 && highDpi.x == 77, "High DPI layout");
    const std::vector<Interval> narrow{{0, 70}, {440, 780}};
    auto limited = placeBar({0, 780}, narrow, 8, Anchor::TaskbarLeft, 0, 7, 4, 96);
    check(limited.visible == 2 && limited.hidden == 5 && limited.x == 78, "Narrow gap reduces device count and shows overflow");
    auto tiny = placeBar({0, 239}, std::vector<Interval>{{60, 239}}, 8, Anchor::TaskbarLeft, 0, 4, 4, 96);
    check(tiny.compact && tiny.visible == 0 && tiny.width == 42, "Narrow fallback stays clickable");
    check(freeIntervals({0, 100}, std::vector<Interval>{{10, 30}, {29, 40}, {-50, 0}}, 4) ==
        std::vector<Interval>({{4, 6}, {44, 100}}), "Overlapping intervals merge");
    check(placeBar({0, 60}, std::vector<Interval>{{0, 60}}, 8, Anchor::TaskbarLeft, 0, 4, 4, 96).width == 0,
        "Occupied taskbar is not covered");
}
void config() {
    const auto directory = std::filesystem::temp_directory_path() / (L"WirelessBatteryBarTests-" + std::to_wstring(GetCurrentProcessId()));
    const auto path = directory / L"config.json";
    ConfigStore store(path);
    check(store.load() == Config{}, "Configuration defaults");
    Config cfg;
    cfg.lowBatteryThreshold = 20; cfg.offsetX = -14; cfg.anchor = Anchor::TrayLeft; cfg.theme = Theme::Dark;
    cfg.backdrop = true; cfg.offline = false; cfg.phones = true; cfg.startup = true;
    cfg.pollIntervalSeconds = 120;
    cfg.preferences[L"HID->\"鼠标"] = {0, L"别名 \"测试\" / 😀 \t"};
    cfg.history[L"bt:test"] = {L"bt:test", L"蓝牙耳机", DeviceKind::Headset, ConnectionKind::Bluetooth,
        LinkState::Offline, 74, false, true, L"Bluetooth PnP"};
    check(store.save(cfg) && store.load() == cfg, "UTF-8 configuration JSON round trip");
    cfg.offsetX = 3;
    check(store.save(cfg) && store.load() == cfg, "Atomic repeat save");
    for (int interval : {15, 30, 60, 120}) {
        cfg.pollIntervalSeconds = interval;
        check(store.save(cfg) && store.load().pollIntervalSeconds == interval, "Poll interval round trip");
    }
    { std::ofstream file(path); file << "{\"pollIntervalSeconds\":45}"; }
    check(store.load().pollIntervalSeconds == 30, "Invalid interval defaults to 30 seconds");
    { std::ofstream file(path); file << "{\"lowBatteryThreshold\": 13, \"offsetX\": 9999, \"alias.1\":\"\\ud83d\\ude00\"}"; }
    auto valid = store.load();
    check(valid.lowBatteryThreshold == 10 && valid.offsetX == 0 && valid.preferences[L"1"].alias == L"😀",
          "Persisted values validated and Unicode escapes decoded");
    { std::ofstream file(path); file << "{\"lowBatteryThreshold\":"; }
    check(store.load() == Config{}, "Invalid configuration recovers to defaults");
    std::filesystem::remove(path);
    std::filesystem::remove(directory);
}
void v2() {
    const std::array<unsigned char, 12> packet{2, 0xF2, 1, 60, 0};
    auto ack = parseAck05(packet);
    check(ack && ack->percent == 60 && ack->charging == false && ack->link == LinkState::Online, "ACK05 60 percent passive packet");
    for (int percent : {0, 100}) {
        auto p = packet; p[3] = static_cast<unsigned char>(percent); p[4] = 1;
        ack = parseAck05(p);
        check(ack && ack->percent == percent && ack->charging == true, "ACK05 boundary level and charging");
    }
    check(!parseAck05(std::array<unsigned char, 4>{2,0xF2,1,60}) &&
        !parseAck05(std::array<unsigned char, 5>{2,0xF2,1,101,0}) &&
        !parseAck05(std::array<unsigned char, 5>{1,0xF2,1,60,0}), "ACK05 rejects truncated, invalid, unrelated packets");
    ack = parseAck05(std::array<unsigned char, 4>{2,0xF8,2,0});
    check(ack && ack->link == LinkState::Sleeping && !ack->percent, "ACK05 sleep preserves last battery");
    ack = parseAck05(std::array<unsigned char, 4>{2,0xF8,2,1});
    check(ack && ack->link == LinkState::Online && !ack->percent, "ACK05 wake event");
    check(!parseAck05(std::array<unsigned char, 4>{2,0xF8,2,2}), "ACK05 invalid link event rejected");
    for (float tag : {0.f,36.f,65.f,94.f,200.f}) {
        const auto c = cardLayout(388, tag);
        check(c.numberLeft - c.progressRight >= 12 && c.progressRight - c.progressLeft >= 72 &&
            c.numberRight <= 388 - 82 && c.numberRight - c.numberLeft >= 52,
            "100% and approximate 100% reserve full number box plus 12dp, bar at least 72dp");
    }
    Config config;
    DeviceReading old{L"bt:old", L"5.2 Qwerty", DeviceKind::Keyboard, ConnectionKind::Ble, LinkState::Offline, 42};
    DeviceReading recent = old; recent.id = L"bt:new"; recent.percent = 100;
    old.observedAt = 10; recent.observedAt = 20;
    config.history[old.id] = old; config.history[recent.id] = recent;
    auto devices = updateDevices({}, config);
    check(devices.size() == 1 && devices[0].percent == 100 && config.history.size() == 2, "Offline Bluetooth merges newest valid level without deleting source records");
    old.link = recent.link = LinkState::Online;
    devices = updateDevices({old, recent}, config);
    check(devices.size() == 2, "Same-name online Bluetooth identities remain independent");
    Config remote;
    DeviceReading receiver{L"hid:ack", L"Shortcut Remote", DeviceKind::Remote, ConnectionKind::Receiver, LinkState::Online, 60};
    DeviceReading placeholder{L"bt:ack", L"Shortcut Remote", DeviceKind::Remote, ConnectionKind::Ble, LinkState::Offline, -1};
    devices = updateDevices({receiver, placeholder}, remote);
    check(devices.size() == 1 && devices[0].percent == 60, "ACK05 online receiver suppresses empty offline BLE placeholder");
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    SvgIcons icons;
    check(SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf())) && icons.load(factory.Get()),
        "All 15 original embedded SVGs parse to Direct2D geometry");
    for (int i = 0; i < static_cast<int>(Icon::Count); ++i)
        check(icons.shapeCount(static_cast<Icon>(i)) > 0, "Embedded icon has vector geometry");
    std::mutex mutex;
    std::condition_variable completed;
    int callbacks = 0;
    BatteryService service([&] { std::scoped_lock lock(mutex); ++callbacks; completed.notify_all(); },
        [](bool) { return std::vector<DeviceReading>{}; });
    service.start();
    for (int expected : {1, 2}) {
        service.refresh();
        std::unique_lock lock(mutex);
        check(completed.wait_for(lock, std::chrono::seconds(2), [&] { return callbacks >= expected; }),
            "Forced refresh completes even with identical empty readings");
    }
}
void v3() {
    Ack05BatteryState tracker;
    DeviceState remote({L"ack05", L"XPPEN小键盘", DeviceKind::Remote, ConnectionKind::Receiver});
    const auto packet = [&](int percent, bool charging) {
        const std::array<unsigned char, 5> bytes{2, 0xF2, 1, static_cast<unsigned char>(percent),
            static_cast<unsigned char>(charging)};
        tracker.apply(remote, *parseAck05(bytes));
    };
    Config config;
    packet(60, false);
    check(remote.percent == 60 && !remote.charging && !remote.chargingVoltageOnly && remote.preChargePercent == -1,
        "ACK05 unplugged level remains exact");
    updateDevices({remote}, config);
    for (int percent : {80, 99, 0, 99}) {
        packet(percent, true);
        check(remote.charging && remote.chargingVoltageOnly && remote.percent == -1 && remote.preChargePercent == 60,
            "ACK05 80/99 charging voltage never becomes capacity");
        check(percentLabel(remote) == L"充电中" && progressPercent(remote) == 60 && taskbarReading(remote),
            "Unknown charging level remains visible with pre-charge capsule and honest label");
        const auto states = updateDevices({remote}, config);
        check(states.size() == 1 && states[0].percent == -1 && states[0].preChargePercent == 60 && config.history[remote.id].percent == 60,
            "Presentation and persistence never replace real history with charging voltage");
    }
    check(deviceStatus(remote) == L"2.4G · 充电中（充前 60%）" &&
        chargingExplanation(remote).find(L"拔线后自动显示真实电量") != std::wstring::npos &&
        chargingExplanation(remote).find(L"充电前 60%") != std::wstring::npos, "ACK05 status and tooltip explain pre-charge reading");
    AlertManager alerts;
    check(alerts.update({remote}, 20).empty(), "Voltage-only charging cannot trigger low battery alert");
    remote.pinned = false;
    check(!taskbarReading(remote), "Unpinned charging remote remains hidden");
    remote.pinned = true;
    remote.link = LinkState::Offline;
    check(!taskbarReading(remote), "Offline charging remote never appears as online");
    packet(72, false);
    check(remote.percent == 72 && !remote.charging && !remote.chargingVoltageOnly && remote.preChargePercent == -1 &&
        percentLabel(remote) == L"72%", "Unplug immediately restores exact 72 percent");
    packet(99, true);
    check(remote.preChargePercent == 72, "Next charging session remembers updated unplugged capacity");
    packet(100, true);
    check(remote.percent == -1 && remote.charging && remote.chargingVoltageOnly && percentLabel(remote) == L"充电中" &&
        deviceStatus(remote) == L"2.4G · 充电中（充前 72%）", "CV-phase 100 while still charging stays honest charging label");
    packet(80, false);
    check(remote.percent == 80 && !remote.charging && !remote.chargingVoltageOnly && remote.preChargePercent == -1,
        "Unplugging during CV phase reveals real 80 percent immediately");
    packet(100, false);
    check(remote.percent == 100 && !remote.charging && remote.preChargePercent == -1, "True full battery when charging stops");
    packet(0, false); packet(80, true);
    check(remote.preChargePercent == 0 && progressPercent(remote) == 0, "Real pre-charge zero is preserved");
    Ack05BatteryState fresh;
    DeviceReading first;
    fresh.apply(first, *parseAck05(std::array<unsigned char, 5>{2,0xF2,1,99,1}));
    check(first.percent == -1 && first.preChargePercent == -1 && progressPercent(first) == 50 &&
        deviceStatus(first) == L"2.4G · 充电中", "Startup while charging uses neutral capsule without inventing history");
    fresh.apply(first, *parseAck05(std::array<unsigned char, 4>{2,0xF8,2,1}));
    check(first.chargingVoltageOnly && first.percent == -1, "Wake packet does not discard known charging state");
    tracker.apply(remote, *parseAck05(std::array<unsigned char, 4>{2,0xF8,2,0}));
    check(!remote.charging && !remote.chargingVoltageOnly && remote.percent == 0, "Sleep clears charging and retains real prior capacity");
    check(!parseAck05(std::array<unsigned char, 5>{2,0xF2,1,99,2}), "Invalid charging flag rejected");

    Renderer renderer;
    const auto chargingLayout = cardLayout(388, 200, true);
    check(chargingLayout.numberLeft - chargingLayout.progressRight >= 12 &&
        chargingLayout.progressRight > chargingLayout.progressLeft &&
        renderer.textWidth(L"充电中", 15) <= chargingLayout.numberRight - chargingLayout.numberLeft &&
        renderer.textWidth(L"2.4G · 充电中（充前 100%）", 11) <= chargingLayout.tagWidth,
        "Charging card reserves full status, bar, 12dp gap and number area");
    check(renderer.textWidth(L"充电中", 12.5f) < 47 && renderer.textWidth(L"≈100%", 12.5f) < 47,
        "Both taskbar charging text and largest percent fit existing 47dp text area");
    const auto light = colors(false), dark = colors(true);
    check(light.fill.a == .72f && light.hover.a == .90f && dark.fill.a == .085f && dark.hover.a == .15f,
        "v3 light/dark card opacity follows plan");
    packet(60, false); packet(99, true);
    std::vector<DeviceState> devices{remote};
    for (unsigned dpi : {96u,144u,192u}) {
        for (Theme theme : {Theme::Light,Theme::Dark}) {
            config.theme = theme;
            FlyoutView view{devices, config, true};
            Surface surface;
            std::vector<Hit> hits;
            check(surface.resize(MulDiv(388, dpi, 96), MulDiv(static_cast<int>(Renderer::flyoutHeight(view)), dpi, 96)) &&
                renderer.flyout(surface, dpi, view, hits, true), "Charging/settings renderer succeeds at 96/144/192 DPI in both themes");
            check(std::ranges::count_if(hits, [](const Hit& h) { return h.action == Action::Info; }) == 1,
                "Charging card has exactly one explanatory tooltip hit area");
        }
    }
    config.theme = Theme::Light;
    devices.emplace_back(DeviceReading{L"away", L"离线键盘", DeviceKind::Keyboard, ConnectionKind::Ble, LinkState::Offline, 74});
    FlyoutWindow flyout(GetModuleHandleW(nullptr), nullptr, [](const Hit&) {}, devices, config);
    const bool created = FlyoutWindowTest::create(flyout);
    check(created, "Create hidden production flyout for API regression checks");
    if (!created) return;
    const auto initial = FlyoutWindowTest::counts(flyout);
    check(initial == std::pair{1u,1u}, "First window update applies backdrop and bounds once");
    for (int i = 0; i < 10; ++i) {
        config.startup = !config.startup; config.phones = !config.phones;
        config.lowBatteryThreshold = i % 2 ? 10 : 15;
        flyout.update();
    }
    check(FlyoutWindowTest::counts(flyout) == initial, "Same-size checkbox/button updates perform zero DWM/SetWindowPos calls");
    config.offline = false;
    flyout.update();
    check(FlyoutWindowTest::counts(flyout) == std::pair{1u,2u}, "Offline row height change only updates bounds");
    auto before = FlyoutWindowTest::bounds(flyout);
    flyout.update();
    check(FlyoutWindowTest::counts(flyout) == std::pair{1u,2u}, "Repeated polling after resize does not reposition");
    config.theme = Theme::Dark; flyout.update();
    check(FlyoutWindowTest::counts(flyout) == std::pair{2u,2u}, "Real theme change applies material exactly once without repositioning");
    flyout.update();
    check(FlyoutWindowTest::counts(flyout) == std::pair{2u,2u}, "Repeated dark theme update does not reapply material");
    RECT actual{}; GetWindowRect(flyout.hwnd(), &actual);
    check(EqualRect(&before, &actual), "Cached bounds equal actual native window bounds");
    flyout.close();
    check(FlyoutWindowTest::create(flyout) && FlyoutWindowTest::counts(flyout) == std::pair{3u,3u},
        "Recreated window reapplies material and bounds even when theme is unchanged");
}
void visibilityAndZOrder() {
    auto base = [] {
        VisibilityInput in;
        in.monitor = {0, 0, 2560, 1440};
        in.taskbar = {0, 1392, 2560, 1440};
        in.bar = {166, 1400, 400, 1432};
        in.taskbarVisible = true;
        in.taskbarCloaked = false;
        in.taskbarTopmost = true;
        return in;
    };
    auto isAbove = [](HWND target, HWND ref) {
        for (HWND cur = GetWindow(ref, GW_HWNDPREV); cur; cur = GetWindow(cur, GW_HWNDPREV)) {
            if (cur == target) return true;
        }
        return false;
    };

    // 1. Normal desktop
    check(evaluateTaskbarVisible(base()), "Normal desktop keeps bar visible");

    // 2. Maximized normal app in rcWork (not above taskbar)
    check(evaluateTaskbarVisible(base()), "Maximized work-area app keeps bar visible");

    // 3. Fullscreen D3D game
    {
        auto in = base();
        in.qunsD3dFullscreen = true;
        in.foregroundOnTaskbarMonitor = true;
        check(!evaluateTaskbarVisible(in), "D3D fullscreen game on taskbar monitor hides bar");
    }

    // 4. Borderless fullscreen game (QUNS_BUSY + demoted taskbar)
    {
        auto in = base();
        in.qunsBusy = true;
        in.taskbarTopmost = false;
        check(!evaluateTaskbarVisible(in), "Borderless fullscreen game hides bar");
    }

    // 5. Multi-monitor: fullscreen game above taskbar on Monitor 1 while Monitor 2 has focus
    {
        auto in = base();
        in.foregroundCoversMonitor = false;
        in.foregroundOnTaskbarMonitor = false;
        const std::vector<CoveringWindow> above{{{0, 0, 2560, 1440}, false, false, false}};
        in.windowsAboveTaskbar = above;
        check(!evaluateTaskbarVisible(in), "Fullscreen game above Monitor 1 taskbar hides bar even when unfocused");
    }

    // 6. Multi-monitor: fullscreen video on Monitor 2 keeps Monitor 1 bar visible
    {
        auto in = base();
        in.qunsD3dFullscreen = true;
        in.foregroundOnTaskbarMonitor = false;
        in.taskbarTopmost = true;
        check(evaluateTaskbarVisible(in), "Fullscreen video on another monitor keeps primary bar visible");
    }

    // 7. Wide app window covering >=50% of taskbar width and full taskbar height
    {
        auto in = base();
        const std::vector<CoveringWindow> above{{{0, 1392, 1300, 1440}, false, false, false}};
        in.windowsAboveTaskbar = above;
        check(!evaluateTaskbarVisible(in), "Wide window covering taskbar hides bar");
    }

    // 8. Non-slim app window overlapping >=50% of bar rect
    {
        auto in = base();
        const std::vector<CoveringWindow> above{{{160, 900, 320, 1440}, false, false, false}};
        in.windowsAboveTaskbar = above;
        check(!evaluateTaskbarVisible(in), "Non-slim app window covering bar hides bar");
    }

    // 9. Slim taskbar widget beside/near taskbar
    {
        auto in = base();
        const std::vector<CoveringWindow> above{{{160, 1396, 360, 1436}, false, false, true}};
        in.windowsAboveTaskbar = above;
        check(evaluateTaskbarVisible(in), "Slim widget near taskbar does not hide bar");
    }

    // 10. Full-monitor click-through overlay
    {
        auto in = base();
        in.taskbarTopmost = false;
        in.demotedMs = 1000;
        const std::vector<CoveringWindow> above{{{0, 0, 2560, 1440}, false, true, false}};
        in.windowsAboveTaskbar = above;
        check(evaluateTaskbarVisible(in), "Click-through full-monitor overlay does not hide bar");
    }

    // 11. Transient menu / tooltip above taskbar
    {
        auto in = base();
        const std::vector<CoveringWindow> above{{{0, 1200, 2560, 1440}, true, false, false}};
        in.windowsAboveTaskbar = above;
        check(evaluateTaskbarVisible(in), "Transient menu or tooltip above taskbar does not hide bar");
    }

    // 12. Win-key shellSummoned over fullscreen game
    {
        auto in = base();
        in.shellSummoned = true;
        in.qunsD3dFullscreen = true;
        in.taskbarTopmost = false;
        check(evaluateTaskbarVisible(in), "Win-key shell summon keeps bar visible over game taskbar");
    }

    // 13. Brief Win+D demotion vs sustained demotion
    {
        auto in = base();
        in.taskbarTopmost = false;
        in.demotedMs = 300;
        check(evaluateTaskbarVisible(in), "Brief Win+D demotion keeps bar visible");
        in.demotedMs = 800;
        check(!evaluateTaskbarVisible(in), "Sustained taskbar demotion hides bar");
    }

    // 14. Auto-hid / offscreen taskbar and cloaked taskbar
    {
        auto in = base();
        in.taskbar = {0, 1438, 2560, 1486};
        check(!evaluateTaskbarVisible(in), "Auto-hid offscreen taskbar hides bar");
        auto cloaked = base();
        cloaked.taskbarCloaked = true;
        check(!evaluateTaskbarVisible(cloaked), "Cloaked taskbar hides bar");
    }

    // Offscreen Win32 Z-order test for seatAboveTaskbar
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    constexpr wchar_t cls[] = L"WirelessBatteryBar.ZOrderTest";
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = inst;
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);
    auto makeWin = [&](DWORD ex) {
        return CreateWindowExW(ex | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls, L"", WS_POPUP | WS_VISIBLE,
                               -20000, -20000, 100, 40, nullptr, nullptr, inst, nullptr);
    };
    HWND fakeTaskbar = makeWin(WS_EX_TOPMOST);
    HWND fakeTopApp = makeWin(WS_EX_TOPMOST);
    HWND fakeBar = makeWin(WS_EX_TOPMOST);
    check(fakeTaskbar && fakeTopApp && fakeBar, "Offscreen Z-order test windows created");
    if (fakeTaskbar && fakeTopApp && fakeBar) {
        constexpr UINT zFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        SetWindowPos(fakeTaskbar, HWND_TOPMOST, 0, 0, 0, 0, zFlags);
        SetWindowPos(fakeTopApp, HWND_TOPMOST, 0, 0, 0, 0, zFlags);
        SetWindowPos(fakeBar, HWND_TOPMOST, 0, 0, 0, 0, zFlags);
        seatAboveTaskbar(fakeBar, fakeTaskbar, false);
        check(isAbove(fakeBar, fakeTaskbar) && isAbove(fakeTopApp, fakeBar),
              "seatAboveTaskbar places bar strictly between taskbar and topmost app above it");

        SetWindowPos(fakeTaskbar, HWND_NOTOPMOST, 0, 0, 0, 0, zFlags);
        seatAboveTaskbar(fakeBar, fakeTaskbar, false);
        check((GetWindowLongPtrW(fakeBar, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0,
              "seatAboveTaskbar demotes bar when taskbar loses WS_EX_TOPMOST");

        SetWindowPos(fakeTaskbar, HWND_TOPMOST, 0, 0, 0, 0, zFlags);
        SetWindowPos(fakeTopApp, HWND_TOPMOST, 0, 0, 0, 0, zFlags);
        seatAboveTaskbar(fakeBar, fakeTaskbar, false);
        check((GetWindowLongPtrW(fakeBar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0 &&
              isAbove(fakeBar, fakeTaskbar) && isAbove(fakeTopApp, fakeBar),
              "seatAboveTaskbar restores bar topmost band above taskbar and below app above it");
    }
    if (fakeBar) DestroyWindow(fakeBar);
    if (fakeTopApp) DestroyWindow(fakeTopApp);
    if (fakeTaskbar) DestroyWindow(fakeTaskbar);
    UnregisterClassW(cls, inst);
}
}
int main() {
    protocols();
    bluetooth();
    alerts();
    layout();
    config();
    v2();
    v3();
    visibilityAndZOrder();
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
