#include "TaskbarObstacleScanner.h"
#include <objbase.h>
#include <UIAutomation.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <array>

namespace wbb {
namespace {
using Microsoft::WRL::ComPtr;
bool intersects(RECT a, RECT b) { RECT intersection{}; return IntersectRect(&intersection, &a, &b) != FALSE; }
void scanNative(ObstacleMap& map) {
    constexpr const wchar_t* classes[]{L"TrayNotifyWnd", L"Start", L"MSTaskSwWClass", L"ReBarWindow32"};
    for (const auto name : classes) {
        const auto window = FindWindowExW(map.taskbar, nullptr, name, nullptr);
        RECT rect{};
        if (window && IsWindowVisible(window) && GetWindowRect(window, &rect) &&
            rect.right - rect.left < (map.bounds.right - map.bounds.left) / 2 && intersects(rect, map.bounds))
            map.intervals.push_back({rect.left, rect.right});
    }
}
void scanAutomation(IUIAutomation* automation, ObstacleMap& map) {
    if (!automation) return;
    ComPtr<IUIAutomationElement> root;
    ComPtr<IUIAutomationCondition> all;
    if (FAILED(automation->ElementFromHandle(map.taskbar, &root)) || !root ||
        FAILED(automation->get_ControlViewCondition(&all)) || !all) return;
    ComPtr<IUIAutomationCacheRequest> cache;
    if (FAILED(automation->CreateCacheRequest(&cache)) || !cache) return;
    cache->put_AutomationElementMode(AutomationElementMode_None);
    for (const auto property : {UIA_ControlTypePropertyId, UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId})
        cache->AddProperty(property);
    ComPtr<IUIAutomationElementArray> elements;
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, all.Get(), cache.Get(), &elements)) || !elements) return;
    int length{};
    elements->get_Length(&length);
    length = std::min(length, 350);
    for (int i = 0; i < length; ++i) {
        ComPtr<IUIAutomationElement> e;
        if (FAILED(elements->GetElement(i, &e)) || !e) continue;
        CONTROLTYPEID type{};
        BOOL hidden = FALSE;
        RECT rect{};
        e->get_CachedIsOffscreen(&hidden);
        if (hidden || FAILED(e->get_CachedControlType(&type)) || FAILED(e->get_CachedBoundingRectangle(&rect))) continue;
        constexpr std::array kinds{UIA_ButtonControlTypeId, UIA_SplitButtonControlTypeId, UIA_ImageControlTypeId,
            UIA_TextControlTypeId, UIA_MenuItemControlTypeId, UIA_CheckBoxControlTypeId, UIA_EditControlTypeId,
            UIA_ListItemControlTypeId, UIA_HyperlinkControlTypeId};
        if (std::ranges::find(kinds, type) == kinds.end() || rect.right <= rect.left ||
            rect.right - rect.left >= (map.bounds.right - map.bounds.left) * 3 / 4 || !intersects(rect, map.bounds)) continue;
        map.intervals.push_back({rect.left, rect.right});
        map.ready = true;
    }
}
}
TaskbarObstacleScanner::TaskbarObstacleScanner(HWND owner, UINT message)
    : owner_(owner), message_(message), worker_(&TaskbarObstacleScanner::run, this) {}
TaskbarObstacleScanner::~TaskbarObstacleScanner() {
    { std::scoped_lock lock(mutex_); stop_ = true; }
    updated_.notify_one();
    worker_.join();
}
void TaskbarObstacleScanner::request(HWND taskbar, RECT bounds) {
    { std::scoped_lock lock(mutex_); request_.taskbar = taskbar; request_.bounds = bounds; pending_ = true; }
    updated_.notify_one();
}
ObstacleMap TaskbarObstacleScanner::snapshot() const { std::scoped_lock lock(mutex_); return result_; }
void TaskbarObstacleScanner::run() {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IUIAutomation> automation;
    if (SUCCEEDED(init)) {
        CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
        if (!automation) CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
        ComPtr<IUIAutomation2> settings;
        if (automation && SUCCEEDED(automation.As(&settings))) {
            settings->put_ConnectionTimeout(700);
            settings->put_TransactionTimeout(1000);
        }
    }
    std::unique_lock lock(mutex_);
    while (!stop_) {
        updated_.wait(lock, [&] { return stop_ || pending_; });
        if (stop_) break;
        auto map = request_;
        pending_ = false;
        lock.unlock();
        if (map.taskbar && IsWindow(map.taskbar)) {
            const auto dpi = GetDpiForWindow(map.taskbar);
            scanNative(map);
            scanAutomation(automation.Get(), map);
            // Reserve the weather edge if Explorer briefly exposes only the centered group.
            const auto weatherWidth = MulDiv(56, static_cast<int>(dpi), 96);
            map.intervals.push_back({map.bounds.left, map.bounds.left + weatherWidth});
        }
        lock.lock();
        if (stop_) break;
        result_ = std::move(map);
        PostMessageW(owner_, message_, 0, 0);
    }
    lock.unlock();
    automation.Reset();
    if (SUCCEEDED(init)) CoUninitialize();
}
}
