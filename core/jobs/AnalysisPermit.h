#pragma once
#include "ScanIssues.h"
#include "AnalysisPacing.h"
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
                   const std::atomic<int>& limit, std::atomic<int>& active, AnalysisPacing& pacing)
        : mutex(m), changed(cv), paused(p), maximum(limit), busy(active), ramp(pacing) {}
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
        // Never delay the UI's pause/limit/cancel operations by holding this lock.
        AnalysisPacing::checkpoint(maximum.load());
        std::unique_lock lock(mutex);
        if (held && !paused && busy <= ramp.allowance(maximum, AnalysisPacing::Clock::now()))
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
        for (;;)
        {
            if (stop()) return true;
            if (paused)
            {
                // Time spent parked must not count towards a full-speed resume.
                ramp = {};
                changed.wait(lock);
                continue;
            }
            const int allowed = ramp.allowance(maximum, AnalysisPacing::Clock::now());
            if (busy < allowed) break;
            if (allowed < maximum)
                changed.wait_until(lock, ramp.nextIncrease());
            else
                changed.wait(lock);
        }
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
    AnalysisPacing& ramp;
    bool held = false;
};
}
