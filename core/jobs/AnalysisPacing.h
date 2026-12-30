#pragma once
#include "AnalysisWorkers.h"
#include <chrono>
#include <thread>

namespace sonicator
{
// Soft scheduling for offline jobs only. No temperature, power or stability
// assumptions: the requested worker count remains an upper bound.
struct AnalysisPacing
{
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    static constexpr auto step = std::chrono::milliseconds(60);
    static constexpr auto work = std::chrono::milliseconds(40);
    static constexpr auto rest = std::chrono::milliseconds(8);

    static constexpr bool intensive(int workers, int available)
    {
        return workers > 4 || (workers > 1 && workers >= available);
    }

    // Called with the job's pause mutex held. Ramp up in pairs instead of
    // starting all decoders together, including after a live limit increase.
    int allowance(int requested, Time now)
    {
        if (requested != target)
        {
            // Reducing the limit mid-ramp must never accelerate the job.
            admitted = requested > 4 ? std::clamp(admitted, 2, requested) : requested;
            target = requested;
            next = now + step;
        }
        while (admitted < target && now >= next)
        {
            admitted = std::min(target, admitted + 2);
            next += step;
        }
        return admitted;
    }
    Time nextIncrease() const { return next; }

    // Each dedicated worker keeps its own deadline across file boundaries.
    // Short one-shots must not reset the work interval on every new row.
    static void checkpoint(int workers)
    {
        if (!intensive(workers, availableAnalysisWorkers())) return;
        const auto now = Clock::now();
        static thread_local auto deadline = now + work;
        if (now < deadline) return;
        std::this_thread::sleep_for(rest);
        deadline = Clock::now() + work;
    }

private:
    int target = 0, admitted = 0;
    Time next {};
};
}
