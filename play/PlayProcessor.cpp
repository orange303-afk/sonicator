#include "play/PlayProcessor.h"
#include "play/PlayEditor.h"
#include "play/dsp/PlayTransientDetector.h"
#include "core/database/CatalogPaths.h"
#include "core/settings/AppSettings.h"

namespace sonicator::play {
namespace {

juce::File sharedDatabaseFile()
{
    const auto s = SettingsStore(AppSettings::defaultSettingsFile()).load();
    if (s.databasePath.isNotEmpty()) return juce::File(s.databasePath);
    return defaultCatalogFile();
}

} // namespace

PlayProcessor::PlayProcessor()
    : PlayProcessor(sharedDatabaseFile(), AppSettings::defaultSettingsFile(), {})
{
}

PlayProcessor::PlayProcessor(juce::File databaseFile, juce::File settingsFile, juce::File presetDir)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      database(std::move(databaseFile)),
      settings(std::move(settingsFile)),
      presets(presetDir != juce::File() ? std::move(presetDir)
                                        : PlayPresetStore::defaultDirectory(settings)),
      apvts(*this, nullptr, "PARAMETERS", params::createLayout())
{
    cachedParams.bind(apvts);
    apvts.addParameterListener(params::sliceSensitivity, this);
    setPlayConfigDetails(0, 2, 44100.0, 512);

    loader.onLoaded = [this](PlayLoadResult res)
    {
        handleAssetLoaded(std::move(res));
    };
}

PlayProcessor::~PlayProcessor()
{
    apvts.removeParameterListener(params::sliceSensitivity, this);
    cancelPendingUpdate();
    loader.onLoaded = nullptr;
    loader.cancelAll();
}

void PlayProcessor::parameterChanged(const juce::String& parameterID, float newValue)
{
    if (parameterID == params::sliceSensitivity && ! suppressSliceAutoRedetect.load(std::memory_order_acquire))
    {
        pendingSliceSens.store(newValue, std::memory_order_release);
        triggerAsyncUpdate();
    }
}

void PlayProcessor::handleAsyncUpdate()
{
    if (suppressSliceAutoRedetect.load(std::memory_order_acquire)) return;
    redetectSlices(pendingSliceSens.load(std::memory_order_acquire));
}

void PlayProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    setRateAndBufferSizeDetails(sampleRate, maximumExpectedSamplesPerBlock);
    playEngine.prepare(sampleRate, maximumExpectedSamplesPerBlock);
}

void PlayProcessor::releaseResources()
{
    playEngine.release();
}

bool PlayProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

double PlayProcessor::getTailLengthSeconds() const
{
    const auto p = cachedParams.snapshot();
    if (p.mode == PlayMode::Instrument) return 2.5 + std::max(0.0f, p.instRelease) * 1.5;
    return std::max(0.5, (double) p.ampReleaseSec);
}

void PlayProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    const auto runtime = cachedParams.snapshot();
    playEngine.processBlock(buffer, midiMessages, runtime);
    midiMessages.clear();
}

juce::AudioProcessorEditor* PlayProcessor::createEditor()
{
    return new PlayEditor(*this);
}

void PlayProcessor::setModeParam(PlayMode mode)
{
    if (auto* p = apvts.getParameter(params::mode))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) mode));
}

void PlayProcessor::requestLoadFile(const juce::File& file, int subIndex, int sampleIndex,
                                    bool keepUserSlices, bool preserveUserParams)
{
    if (! file.existsAsFile())
    {
        const juce::ScopedLock sl(stateLock);
        statusMessage = "File not found: " + file.getFileName();
        ++assetGen;
        return;
    }
    {
        const juce::ScopedLock sl(stateLock);
        pendingKeepUserSlices = keepUserSlices;
        pendingPreserveUserParams = preserveUserParams;
        statusMessage = "Loading " + file.getFileName() + "...";
    }
    loadingFlag.store(true, std::memory_order_release);
    loader.requestLoad(file, database, subIndex, sampleIndex);
}

void PlayProcessor::selectProgram(int programIndex)
{
    juce::File file;
    {
        const juce::ScopedLock sl(stateLock);
        if (loadedAsset == nullptr || ! loadedAsset->isInstrument) return;
        file = loadedAsset->file;
    }
    requestLoadFile(file, programIndex, 0, false);
}

void PlayProcessor::selectInstrumentSample(int sampleIndex)
{
    std::shared_ptr<const LoadedPlayAsset> next;
    {
        const juce::ScopedLock sl(stateLock);
        if (loadedAsset == nullptr || ! loadedAsset->isInstrument) return;
        if (sampleIndex < 0 || sampleIndex >= (int) loadedAsset->sources.size()) return;
        auto copy = std::make_shared<LoadedPlayAsset>(*loadedAsset);
        copy->selectedSourceIndex = sampleIndex;
        copy->primaryAudio = copy->sources[(size_t) sampleIndex];
        copy->primaryPeaks = copy->sourcePeaks[(size_t) sampleIndex];
        for (const auto& z : copy->zones)
        {
            if (z.sourceIndex == sampleIndex)
            {
                copy->nativeRootKey = z.rootKey;
                copy->hasNativeLoop = z.looping;
                copy->nativeLoopStart = z.loopStart;
                copy->nativeLoopEnd = z.loopEnd;
                break;
            }
        }
        loadedAsset = copy;
        extra.sampleIndex = sampleIndex;
        next = copy;
        ++assetGen;
    }
    playEngine.publishAsset(std::move(next));
}

void PlayProcessor::selectTrackerSlot(int slotIndex)
{
    juce::File file;
    {
        const juce::ScopedLock sl(stateLock);
        if (loadedAsset == nullptr || ! loadedAsset->isTrackerModule) return;
        file = loadedAsset->file;
    }
    requestLoadFile(file, slotIndex, slotIndex, false);
}

void PlayProcessor::handleAssetLoaded(PlayLoadResult result)
{
    loadingFlag.store(false, std::memory_order_release);
    if (! result.ok || result.asset == nullptr)
    {
        const juce::ScopedLock sl(stateLock);
        statusMessage = result.error.isNotEmpty() ? result.error : "Could not load file";
        ++assetGen;
        return;
    }

    auto asset = result.asset;
    bool keepSlices = false;
    bool preserveParams = false;
    PlayExtraState snapshotExtra;
    float sens = 55.0f;
    if (auto* sp = apvts.getRawParameterValue(params::sliceSensitivity))
        sens = sp->load();

    std::vector<SliceRegion> newSlices;
    {
        const juce::ScopedLock sl(stateLock);
        keepSlices = pendingKeepUserSlices && ! extra.sliceStarts.empty();
        preserveParams = pendingPreserveUserParams;
        pendingKeepUserSlices = false;
        pendingPreserveUserParams = false;
        snapshotExtra = extra;
    }

    if (! asset->isInstrument && asset->primaryAudio != nullptr)
    {
        if (keepSlices)
        {
            newSlices = buildSliceRegions(asset->primaryAudio->frames,
                                          snapshotExtra.sliceStarts,
                                          &snapshotExtra.sliceEnvelopes);
        }
        else if (! asset->nativeSliceStarts.empty())
        {
            newSlices = buildSliceRegions(asset->primaryAudio->frames, asset->nativeSliceStarts);
        }
        else
        {
            const auto detected = ! asset->transientNovelty.points.empty()
                ? selectSliceStartsFromNovelty(*asset->primaryAudio, asset->transientNovelty, sens,
                                               asset->firstNonSilentFrame, maxPlaySlices)
                : detectSliceStarts(*asset->primaryAudio, sens, maxPlaySlices);
            newSlices = buildSliceRegions(asset->primaryAudio->frames, detected);
        }
    }

    const bool switchToInstrument = asset->isInstrument;
    const bool hasNativeRexSlices = ! asset->nativeSliceStarts.empty() && ! keepSlices;
    const bool hasNativeLoop = asset->hasNativeLoop && ! asset->isInstrument && ! keepSlices;

    {
        const juce::ScopedLock sl(stateLock);
        loadedAsset = asset;
        currentSlices = newSlices;
        extra.sourcePath = asset->file.getFullPathName();
        extra.subIndex = asset->subProgramIndex;
        extra.sampleIndex = asset->selectedSourceIndex;
        if (! keepSlices)
        {
            extra.selectedSlice = 0;
            extra.sliceStarts.clear();
            extra.sliceEnvelopes.clear();
            for (const auto& r : currentSlices)
            {
                extra.sliceStarts.push_back(r.startFrame);
                extra.sliceEnvelopes.push_back(r.envelope);
            }
        }
        const auto sep = juce::String::fromUTF8(" \xc2\xb7 ");
        statusMessage = asset->displayName + sep + asset->formatLabel;
        if (asset->isInstrument)
            statusMessage << sep << juce::String((int) asset->zones.size()) << " zones";
        else if (asset->primaryAudio != nullptr)
        {
            const double sec = (double) asset->primaryAudio->frames / std::max(1.0, (double) asset->primaryAudio->sampleRate);
            statusMessage << sep << juce::String(sec, 2) << "s" << sep
                          << juce::String(asset->primaryAudio->sampleRate) << " Hz";
        }
        ++assetGen;
    }

    if (switchToInstrument)
        setModeParam(PlayMode::Instrument);
    else if (hasNativeRexSlices)
        setModeParam(PlayMode::Slice);
    else if (cachedParams.snapshot().mode == PlayMode::Instrument)
        setModeParam(hasNativeLoop ? PlayMode::Loop : PlayMode::Oneshot);

    if (! preserveParams && ! asset->isInstrument && asset->primaryAudio != nullptr && asset->primaryAudio->frames > 0)
    {
        const float autoStartNorm = juce::jlimit(
            0.0f, 0.95f,
            (float) ((double) asset->firstNonSilentFrame / (double) asset->primaryAudio->frames));
        if (auto* p = apvts.getParameter(params::startPos))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(autoStartNorm));
        if (auto* p = apvts.getParameter(params::endPos))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(1.0f));
        if (! hasNativeLoop)
        {
            if (auto* p = apvts.getParameter(params::loopStart))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(autoStartNorm));
            if (auto* p = apvts.getParameter(params::loopEnd))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(1.0f));
        }
    }

    if (hasNativeLoop && asset->primaryAudio != nullptr && asset->primaryAudio->frames > 0)
    {
        const float ls = (float) ((double) asset->nativeLoopStart / (double) asset->primaryAudio->frames);
        const float le = (float) ((double) asset->nativeLoopEnd / (double) asset->primaryAudio->frames);
        if (auto* p = apvts.getParameter(params::loopStart))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(juce::jlimit(0.0f, 0.95f, ls)));
        if (auto* p = apvts.getParameter(params::loopEnd))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(juce::jlimit(0.05f, 1.0f, le)));
    }

    playEngine.publishAsset(asset);
    publishCurrentSlices();
}

void PlayProcessor::publishCurrentSlices()
{
    auto snap = std::make_shared<SliceTableSnapshot>();
    {
        const juce::ScopedLock sl(stateLock);
        snap->singleSampleEnvelope = extra.singleEnvelope;
        snap->singleSampleEnvelope.sanitise();
        snap->count = (int) std::min<size_t>(currentSlices.size(), maxPlaySlices);
        for (int i = 0; i < snap->count; ++i)
        {
            snap->slices[(size_t) i] = currentSlices[(size_t) i];
            snap->slices[(size_t) i].envelope.sanitise();
        }
    }
    playEngine.publishSlices(std::move(snap));
}

void PlayProcessor::setSingleEnvelope(const EnvelopeCurve& env)
{
    EnvelopeCurve clean = env;
    clean.sanitise();
    {
        const juce::ScopedLock sl(stateLock);
        extra.singleEnvelope = clean;
    }
    publishCurrentSlices();
}

EnvelopeCurve PlayProcessor::singleEnvelope() const
{
    const juce::ScopedLock sl(stateLock);
    return extra.singleEnvelope;
}

void PlayProcessor::redetectSlices(float sensitivityPercent)
{
    std::shared_ptr<const LoadedPlayAsset> asset;
    {
        const juce::ScopedLock sl(stateLock);
        asset = loadedAsset;
    }
    if (asset == nullptr || asset->isInstrument || asset->primaryAudio == nullptr) return;

    const auto starts = ! asset->transientNovelty.points.empty()
        ? selectSliceStartsFromNovelty(*asset->primaryAudio, asset->transientNovelty,
                                       sensitivityPercent, asset->firstNonSilentFrame, maxPlaySlices)
        : detectSliceStarts(*asset->primaryAudio, sensitivityPercent, maxPlaySlices);
    auto regions = buildSliceRegions(asset->primaryAudio->frames, starts);
    {
        const juce::ScopedLock sl(stateLock);
        currentSlices = std::move(regions);
        extra.sliceStarts.clear();
        extra.sliceEnvelopes.clear();
        for (const auto& r : currentSlices)
        {
            extra.sliceStarts.push_back(r.startFrame);
            extra.sliceEnvelopes.push_back(r.envelope);
        }
        extra.selectedSlice = juce::jlimit(0, juce::jmax(0, (int) currentSlices.size() - 1), extra.selectedSlice);
        ++assetGen;
    }
    publishCurrentSlices();
}

void PlayProcessor::setCustomSliceStarts(const std::vector<int64_t>& starts)
{
    std::shared_ptr<const LoadedPlayAsset> asset;
    std::vector<EnvelopeCurve> existingEnvs;
    {
        const juce::ScopedLock sl(stateLock);
        asset = loadedAsset;
        for (const auto& r : currentSlices)
            existingEnvs.push_back(r.envelope);
    }
    if (asset == nullptr || asset->isInstrument || asset->primaryAudio == nullptr || starts.empty())
        return;

    auto regions = buildSliceRegions(asset->primaryAudio->frames, starts, &existingEnvs);
    {
        const juce::ScopedLock sl(stateLock);
        currentSlices = std::move(regions);
        extra.sliceStarts.clear();
        extra.sliceEnvelopes.clear();
        for (const auto& r : currentSlices)
        {
            extra.sliceStarts.push_back(r.startFrame);
            extra.sliceEnvelopes.push_back(r.envelope);
        }
        extra.selectedSlice = juce::jlimit(0, juce::jmax(0, (int) currentSlices.size() - 1), extra.selectedSlice);
        ++assetGen;
    }
    publishCurrentSlices();
}

void PlayProcessor::setSliceEnvelope(int sliceIndex, const EnvelopeCurve& env)
{
    EnvelopeCurve clean = env;
    clean.sanitise();
    {
        const juce::ScopedLock sl(stateLock);
        if (sliceIndex < 0 || sliceIndex >= (int) currentSlices.size()) return;
        currentSlices[(size_t) sliceIndex].envelope = clean;
        if (sliceIndex < (int) extra.sliceEnvelopes.size())
            extra.sliceEnvelopes[(size_t) sliceIndex] = clean;
    }
    publishCurrentSlices();
}

void PlayProcessor::selectSlice(int sliceIndex)
{
    const juce::ScopedLock sl(stateLock);
    if (currentSlices.empty()) { extra.selectedSlice = 0; return; }
    extra.selectedSlice = juce::jlimit(0, (int) currentSlices.size() - 1, sliceIndex);
}

std::vector<SliceRegion> PlayProcessor::sliceRegions() const
{
    const juce::ScopedLock sl(stateLock);
    return currentSlices;
}

int PlayProcessor::selectedSlice() const
{
    const juce::ScopedLock sl(stateLock);
    return extra.selectedSlice;
}

bool PlayProcessor::savePreset(const juce::String& name, juce::String& error)
{
    PlayExtraState snapshot;
    {
        const juce::ScopedLock sl(stateLock);
        snapshot = extra;
        snapshot.presetName = name;
    }
    if (! presets.save(name, snapshot, apvts, error)) return false;
    {
        const juce::ScopedLock sl(stateLock);
        extra.presetName = name;
        statusMessage = "Saved preset: " + name;
        ++stateGen;
    }
    return true;
}

bool PlayProcessor::loadPreset(const juce::File& file, juce::String& error)
{
    PlayExtraState next;
    suppressSliceAutoRedetect.store(true, std::memory_order_release);
    const bool ok = presets.load(file, next, apvts, error);
    suppressSliceAutoRedetect.store(false, std::memory_order_release);
    if (! ok) return false;
    {
        const juce::ScopedLock sl(stateLock);
        next.windowWidth = extra.windowWidth;
        next.windowHeight = extra.windowHeight;
        next.sidebarWidth = extra.sidebarWidth;
        next.browserFolder = extra.browserFolder;
        next.browserSearch = extra.browserSearch;
        next.browserStarredOnly = extra.browserStarredOnly;
        next.browserLibFrac = extra.browserLibFrac;
        next.browserFavFrac = extra.browserFavFrac;
        next.browserTags = extra.browserTags;
        next.browserType = extra.browserType;
        next.browserCategories = extra.browserCategories;
        next.browserCategoryLabel = extra.browserCategoryLabel;
        extra = next;
        statusMessage = "Loaded preset: " + next.presetName;
        ++stateGen;
    }
    publishCurrentSlices();
    if (next.sourcePath.isNotEmpty())
        requestLoadFile(juce::File(next.sourcePath), next.subIndex, next.sampleIndex,
                        ! next.sliceStarts.empty(), true);
    return true;
}

void PlayProcessor::resetToInit()
{
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p))
            rp->setValueNotifyingHost(rp->getDefaultValue());
    {
        const juce::ScopedLock sl(stateLock);
        extra.presetName = "Init";
        extra.singleEnvelope = EnvelopeCurve::makeDefaultOneshot();
        for (auto& r : currentSlices) r.envelope = EnvelopeCurve::makeDefaultSlice();
        extra.sliceEnvelopes.assign(currentSlices.size(), EnvelopeCurve::makeDefaultSlice());
        if (loadedAsset != nullptr && loadedAsset->isInstrument)
            setModeParam(PlayMode::Instrument);
        ++stateGen;
    }
    publishCurrentSlices();
}

std::shared_ptr<const LoadedPlayAsset> PlayProcessor::currentAsset() const
{
    const juce::ScopedLock sl(stateLock);
    return loadedAsset;
}

PlayExtraState PlayProcessor::extraState() const
{
    const juce::ScopedLock sl(stateLock);
    return extra;
}

void PlayProcessor::updateWindowSize(int width, int height)
{
    const juce::ScopedLock sl(stateLock);
    extra.windowWidth = juce::jlimit(PlayExtraState::minimumWidth, PlayExtraState::maximumWidth, width);
    extra.windowHeight = juce::jlimit(PlayExtraState::minimumHeight, PlayExtraState::maximumHeight, height);
}

void PlayProcessor::updateSidebarWidth(int width)
{
    const juce::ScopedLock sl(stateLock);
    extra.sidebarWidth = juce::jlimit(200, 420, width);
}

void PlayProcessor::updateBrowserContext(const juce::String& folder, const juce::String& search, bool starredOnly,
                                         const std::vector<int64_t>& tagIds,
                                         const juce::String& type,
                                         const juce::StringArray& categories,
                                         const juce::String& categoryLabel)
{
    const juce::ScopedLock sl(stateLock);
    extra.browserFolder = folder;
    extra.browserSearch = search;
    extra.browserStarredOnly = starredOnly;
    extra.browserTags = tagIds;
    extra.browserType = type;
    extra.browserCategories = categories;
    extra.browserCategoryLabel = categoryLabel;
}

void PlayProcessor::updateBrowserSplitters(float libFrac, float favFrac)
{
    const juce::ScopedLock sl(stateLock);
    extra.browserLibFrac = juce::jlimit(0.10f, 0.70f, libFrac);
    extra.browserFavFrac = juce::jlimit(0.10f, 0.70f, favFrac);
}

juce::String PlayProcessor::lastStatusMessage() const
{
    const juce::ScopedLock sl(stateLock);
    return statusMessage;
}

int PlayProcessor::stateGeneration() const
{
    const juce::ScopedLock sl(stateLock);
    return stateGen;
}

int PlayProcessor::assetGeneration() const
{
    const juce::ScopedLock sl(stateLock);
    return assetGen;
}

void PlayProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    PlayExtraState snapshot;
    {
        const juce::ScopedLock sl(stateLock);
        snapshot = extra;
    }
    destData = PlayExtraState::serialize(snapshot, apvts.copyState());
}

void PlayProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    PlayExtraState next;
    juce::ValueTree nextApvts;
    if (! PlayExtraState::deserialize(data, sizeInBytes > 0 ? (size_t) sizeInBytes : 0, next, nextApvts))
        return;

    if (nextApvts.isValid())
    {
        suppressSliceAutoRedetect.store(true, std::memory_order_release);
        apvts.replaceState(nextApvts);
        suppressSliceAutoRedetect.store(false, std::memory_order_release);
    }
    {
        const juce::ScopedLock sl(stateLock);
        extra = next;
        ++stateGen;
    }
    publishCurrentSlices();
    if (next.sourcePath.isNotEmpty() && juce::File(next.sourcePath).existsAsFile())
        requestLoadFile(juce::File(next.sourcePath), next.subIndex, next.sampleIndex,
                        ! next.sliceStarts.empty(), true);
}

} // namespace sonicator::play
