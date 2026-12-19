#pragma once
#include "PlayTypes.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <functional>
#include <memory>

namespace sonicator::play {

struct PlayLoadRequest
{
    uint64_t generation = 0;
    juce::File file;
    int subIndex = 0;         // program index (SF2/KRZ) or sample slot (tracker)
    int sampleIndex = 0;      // previewed source/sample inside instrument
    bool useCatalog = true;
    bool mergeStereoPairs = true;
    juce::File databaseFile;
};

struct PlayLoadResult
{
    uint64_t generation = 0;
    bool ok = false;
    juce::String error;
    std::shared_ptr<const LoadedPlayAsset> asset;
};

// Loads any Sonicator-supported audio file, REX2 loop, tracker module or multi-sample instrument
// strictly off the message and audio threads (latest-wins). Also provides a synchronous helper
// for unit tests and preset restoration.
class PlayAssetLoader final : private juce::Thread
{
public:
    PlayAssetLoader();
    ~PlayAssetLoader() override;

    std::function<void(PlayLoadResult)> onLoaded;

    uint64_t requestLoad(const juce::File& file, const juce::File& databaseFile,
                         int subIndex = 0, int sampleIndex = 0,
                         bool mergeStereoPairs = true);
    void cancelAll();

    static PlayLoadResult loadSynchronously(const PlayLoadRequest& request);

private:
    void run() override;

    juce::CriticalSection lock;
    juce::WaitableEvent wakeup;
    PlayLoadRequest pending;
    bool hasPending = false;
    std::atomic<uint64_t> nextGeneration { 1 };
    std::atomic<uint64_t> latestRequested { 0 };
};

} // namespace sonicator::play
