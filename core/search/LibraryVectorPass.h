#pragma once
#include "core/database/SampleRepository.h"
#include <juce_events/juce_events.h>
#include <atomic>
#include <mutex>

namespace sonicator::search {

// Progress for the whole-library description pass. The counts are real files: `processed` is the
// part of the catalog that has a current vector, `total` the part a search may cover.
struct LibraryVectorProgress
{
    bool running = false, complete = false, cancelled = false;
    int total = 0, processed = 0, failed = 0;
    double filesPerSecond = 0.0;
    int etaSeconds = 0;
};

// Describes every searchable catalog row once, in small batches, so Find similar compares the
// whole library instead of the part a search happened to reach first. The work list is whatever
// still lacks a current vector, so a stopped or crashed pass resumes where it left off and keeps
// everything it already wrote. One worker, one file at a time: the message thread and the audio
// thread are never asked to decode anything.
class LibraryVectorPass final : private juce::Thread
{
public:
    explicit LibraryVectorPass(SampleRepository&);
    ~LibraryVectorPass() override;
    LibraryVectorPass(const LibraryVectorPass&) = delete;
    LibraryVectorPass& operator=(const LibraryVectorPass&) = delete;

    // Starts (or continues) the pass. The work list is built on the worker, so this never blocks
    // the window; a catalog that is already described finishes at once with nothing to do.
    void start();
    void cancel();
    bool isRunning() const { return running.load(); }
    LibraryVectorProgress progress() const;
    bool waitUntilFinished(int milliseconds);

private:
    void run() override;
    void setProgress(const LibraryVectorProgress&);

    SampleRepository& repo;
    mutable std::mutex stateMutex;
    LibraryVectorProgress state;
    std::atomic<bool> running { false };
    std::atomic<bool> cancelled { false };
};

} // namespace sonicator::search
