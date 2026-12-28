#pragma once
#include "AnalysisAudio.h"
#include "core/database/SampleRecord.h"
#include <map>
#include <mutex>

namespace sonicator {
// One indexing run, then a single consuming Smart job. No disk cache or global state.
class AnalysisHandoff
{
public:
    explicit AnalysisHandoff(int64_t bytes = 64ll * 1024 * 1024) : remaining(bytes) {}
    struct Prefix
    {
        AnalysisAudio audio;
        juce::String identity, hash;
        int64_t bytes = 0, modified = 0;
    };
    static juce::String sourceIdentity(const juce::File&);
    // Bound probes even when the remaining space cannot fit another prefix.
    bool tryProbe()
    {
        std::lock_guard lock(mutex);
        if (probes == 0 || remaining <= 0 || misses >= 16) return false;
        --probes;
        return true;
    }
    Prefix reserve(const SampleRecord&, int64_t frames);
    void commit(const SampleRecord&, Prefix&&);
    void discard(Prefix&);
    AnalysisAudio take(const SampleRecord&, const AnalysisAudioOptions&);
    int hits() const { return consumed.load(); }
private:
    std::mutex mutex;
    int64_t remaining;
    int probes = 2048, misses = 0;
    std::map<juce::String, Prefix> prefixes;
    std::atomic<int> consumed { 0 };
};
} // namespace sonicator
