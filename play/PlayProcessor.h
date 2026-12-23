#pragma once
#include "play/dsp/PlayAssetLoader.h"
#include "play/dsp/PlayEngine.h"
#include "play/state/PlayParameters.h"
#include "play/state/PlayPresetStore.h"
#include "play/state/PlayState.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

namespace sonicator::play {

class PlayProcessor final : public juce::AudioProcessor,
                            private juce::AudioProcessorValueTreeState::Listener,
                            private juce::AsyncUpdater
{
public:
    static inline constexpr const char* productName = "SONICATOR Play";

    PlayProcessor();
    PlayProcessor(juce::File databaseFile, juce::File settingsFile, juce::File presetDir = {});
    ~PlayProcessor() override;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return productName; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return productName; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& parameters() noexcept { return apvts; }
    PlayEngine& engine() noexcept { return playEngine; }
    PlayPresetStore& presetStore() noexcept { return presets; }
    const juce::File& databaseFile() const noexcept { return database; }
    const juce::File& settingsFile() const noexcept { return settings; }

    // Async asset loading & editing (message thread only).
    void requestLoadFile(const juce::File& file, int subIndex = 0, int sampleIndex = 0,
                         bool keepUserSlices = false, bool preserveUserParams = false,
                         bool mergeStereoPairs = true);
    void selectProgram(int programIndex);
    void selectInstrumentSample(int sampleIndex);
    void selectTrackerSlot(int slotIndex);

    // Non-destructive envelope & slice management (message thread only).
    void setCatalogStar(int64_t id, bool starred, std::function<void(juce::String)> done);
    void setMseg(OneshotMseg, bool publish = true, int expectedGeneration = -1);
    void setSingleEnvelope(const EnvelopeCurve& env);
    EnvelopeCurve singleEnvelope() const;
    void redetectSlices(float sensitivityPercent);
    void setCustomSliceStarts(const std::vector<int64_t>& starts);
    void setSliceEnvelope(int sliceIndex, const EnvelopeCurve& env);
    void selectSlice(int sliceIndex);
    std::vector<SliceRegion> sliceRegions() const;
    int selectedSlice() const;

    // Presets (never modifies original files).
    bool savePreset(const juce::String& name, juce::String& error);
    bool loadPreset(const juce::File& file, juce::String& error);
    void resetToInit();

    std::shared_ptr<const LoadedPlayAsset> currentAsset() const;
    PlayExtraState extraState() const;
    void updateWindowSize(int width, int height);
    void updateSidebarWidth(int width);
    void updateBrowserContext(const juce::String& folder, const juce::String& search, bool starredOnly,
                              const std::vector<int64_t>& tagIds = {},
                              const juce::String& type = {},
                              const juce::StringArray& categories = {},
                              const juce::String& categoryLabel = {});
    void updateBrowserFilterFlags(bool hideEmpty, bool hideDuplicates, bool mergeStereoPairs,
                                  bool showLoops, bool showOneShots);
    void updateBrowserSplitters(float libFrac, float favFrac,
                                bool libCollapsed = false, bool favCollapsed = false);
    void updateBrowserFileLimit(int limit);

    juce::String lastStatusMessage() const;
    int stateGeneration() const;
    int assetGeneration() const;
    bool isLoading() const noexcept { return loadingFlag.load(std::memory_order_acquire); }

private:
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;
    void handleAssetLoaded(PlayLoadResult result);
    void publishCurrentSlices();
    void setModeParam(PlayMode mode);
    void syncVelSensToMatrix();
    void syncStartRandToMatrix();
    void syncMatrixToLinkedParams();
    void migrateLegacyModParamsToMatrix();

    juce::ThreadPool starWriter {1};
    juce::File database;
    juce::File settings;
    PlayPresetStore presets;
    juce::AudioProcessorValueTreeState apvts;
    params::CachedAtomics cachedParams;
    PlayEngine playEngine;
    PlayAssetLoader loader;

    mutable juce::CriticalSection stateLock;
    PlayExtraState extra;
    std::shared_ptr<const LoadedPlayAsset> loadedAsset;
    std::vector<SliceRegion> currentSlices;
    juce::String statusMessage { juce::String::fromUTF8("Ready \xe2\x80\x94 pick a sample from the library or drop an audio/instrument file") };
    int stateGen = 0;
    int assetGen = 0;
    bool pendingKeepUserSlices = false;
    bool pendingPreserveUserParams = false;
    std::atomic<bool> loadingFlag { false };
    std::atomic<bool> suppressSliceAutoRedetect { false };
    std::atomic<bool> suppressModLinkSync { false };
    std::atomic<uint32_t> pendingAsyncFlags { 0 };
    std::atomic<float> pendingSliceSens { 55.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PlayProcessor)
};

} // namespace sonicator::play
