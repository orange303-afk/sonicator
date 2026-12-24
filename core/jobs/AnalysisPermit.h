#pragma once
#include "ScanIssues.h"
#include <atomic>
#include <condition_variable>
#include <mutex>

namespace sonicator
{
// Share the pause lock so a limit change, cancellation or resume cannot miss a waiter.
class AnalysisPermit
{
public:
    AnalysisPermit(std::mutex& m, std::condition_variable& cv, const bool& p,
                   const std::atomic<int>& limit, std::atomic<int>& active)
        : mutex(m), changed(cv), paused(p), maximum(limit), busy(active) {}
    AnalysisPermit(const AnalysisPermit&) = delete;
    AnalysisPermit& operator=(const AnalysisPermit&) = delete;
    ~AnalysisPermit()
    {
        if (!held) return;
        { std::lock_guard lock(mutex); --busy; }
        changed.notify_one();
    }

    template<class Stop>
    bool shouldStop(Stop stop, ScanIssues::Watch* watch = nullptr)
    {
        std::unique_lock lock(mutex);
        if (held && !paused && busy <= maximum)
        {
            if (watch) watch->beat();
            return stop();
        }
        if (watch) watch->park();
        if (held)
        {
            --busy;
            held = false;
        }
        changed.wait(lock, [&] { return stop() || (!paused && busy < maximum); });
        if (stop()) return true;
        if (watch) watch->beat();
        ++busy;
        held = true;
        return false;
    }

private:
    std::mutex& mutex;
    std::condition_variable& changed;
    const bool& paused;
    const std::atomic<int>& maximum;
    std::atomic<int>& busy;
    bool held = false;
};
}
