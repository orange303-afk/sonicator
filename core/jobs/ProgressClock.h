#pragma once
#include <juce_core/juce_core.h>

namespace sonicator
{
// Updated under the owning service mutex. Accumulate active time only, including
// jobs that finish between two UI polls. All timestamps are monotonic milliseconds.
struct ProgressClock
{
    static double now() { return juce::Time::getMillisecondCounterHiRes(); }
    void start(double at = now()) { accumulated = phaseStart = 0; since = at; }
    void pause(bool paused, double at = now())
    {
        if (paused && since >= 0) { accumulated += at - since; since = -1; }
        else if (!paused && since < 0) since = at;
    }
    void nextPhase(double at = now()) { phaseStart = elapsed(at); }
    double elapsed(double at = now()) const
    {
        return (accumulated + (since >= 0 ? at - since : 0)) / 1000.0;
    }
    double phaseSeconds(double at = now()) const { return elapsed(at) - phaseStart; }

private:
    double since = -1, accumulated = 0, phaseStart = 0;
};
}
