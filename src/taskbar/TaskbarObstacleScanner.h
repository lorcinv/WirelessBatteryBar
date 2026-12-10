#pragma once
#include "TaskbarLayout.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace wbb {
struct ObstacleMap {
    HWND taskbar{};
    RECT bounds{};
    std::vector<Interval> intervals;
    bool ready{};
};
class TaskbarObstacleScanner {
public:
    TaskbarObstacleScanner(HWND owner, UINT message);
    ~TaskbarObstacleScanner();
    void request(HWND taskbar, RECT bounds);
    ObstacleMap snapshot() const;
private:
    void run();
    HWND owner_;
    UINT message_;
    mutable std::mutex mutex_;
    std::condition_variable updated_;
    ObstacleMap request_, result_;
    bool pending_{}, stop_{};
    std::thread worker_;
};
}
