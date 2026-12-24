#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace sonicator
{
// Per service and catalog. Only failures are retained, never a copy of every
// successful path. A cancelled retry leaves unprocessed failures intact.
class ScanIssues
{
public:
    struct Entry { juce::String path, reason; };
    static constexpr double stallMs = 60000.0;
    static double now() { return juce::Time::getMillisecondCounterHiRes(); }

    void record(const juce::String& path, const juce::String& error)
    {
        if (path.isEmpty()) return;
        const std::lock_guard lock(mutex);
        if (error.isEmpty()) failures.erase(path);
        else failures[path] = error;
    }

    int count() const
    {
        const std::lock_guard lock(mutex);
        return (int) failures.size();
    }

    std::vector<Entry> list() const
    {
        const std::lock_guard lock(mutex);
        std::vector<Entry> out;
        out.reserve(failures.size());
        for (const auto& [path, reason] : failures) out.push_back({path, reason});
        return out;
    }

    void clear()
    {
        const std::lock_guard lock(mutex);
        failures.clear();
    }

    // One scoped registration for each active decoder. Waiting for the writer
    // or a worker slot must not be mistaken for a blocked read.
    class Watch
    {
    public:
        Watch(ScanIssues& owner, const juce::String& file, double at = now())
            : issues(owner), path(file), last(at)
        {
            const std::lock_guard lock(issues.mutex);
            issues.active.insert(this);
        }
        ~Watch()
        {
            const std::lock_guard lock(issues.mutex);
            issues.active.erase(this);
        }
        void beat(double at = now())
        {
            last.store(at, std::memory_order_relaxed);
            waiting = false;
        }
        void park() { waiting = true; }

    private:
        friend class ScanIssues;
        ScanIssues& issues;
        juce::String path;
        std::atomic<double> last;
        std::atomic<bool> waiting { false };
        bool warned = false;
    };

    // Called by the UI timer, independently of decoder threads. Report each
    // unresponsive interval once and withdraw the warning on the next beat.
    juce::StringArray stalled(bool paused, juce::StringArray& newlyStalled, double at = now())
    {
        const std::lock_guard lock(mutex);
        juce::StringArray paths;
        for (auto* job : active)
        {
            if (job->waiting) continue;
            if (paused) job->beat(at);
            const bool overdue = at - job->last.load(std::memory_order_relaxed) >= stallMs;
            if (overdue)
            {
                paths.add(job->path);
                if (!job->warned) newlyStalled.add(job->path);
            }
            job->warned = overdue;
        }
        return paths;
    }

private:
    mutable std::mutex mutex;
    std::map<juce::String, juce::String> failures;
    std::set<Watch*> active;
};
}
