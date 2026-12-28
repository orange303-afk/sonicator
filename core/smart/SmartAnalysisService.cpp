#include "AcousticClassifierService.h"
#include "GenreContextExtractor.h"
#include "SmartAnalysisService.h"
#include "core/jobs/AnalysisPermit.h"
#include "AbletonAsd.h"
#include "AiffMetadata.h"
#include "NameHeuristics.h"
#include "Rex2Metadata.h"
#include "RhythmCandidates.h"
#include "SmartResolver.h"
#include "TonalCandidates.h"
#include "WavMetadata.h"
#include "core/dsp/AnalysisAudio.h"
#include "core/dsp/AnalysisHandoff.h"
#include "core/dsp/FeatureExtractorV2.h"
#include "core/ucs/UcsCatalog.h"
#include "core/ucs/UcsModel.h"
#include "core/smart/SampleClass.h"
#include <algorithm>
#include <chrono>
#include <future>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif
namespace sonicator {
namespace {
constexpr size_t selectedQueueLimit = 10000;
constexpr int batchSize = 64;
bool isAppleDouble(const juce::File& file) { return file.getFileName().startsWith("._"); }
void append(std::vector<SmartCandidate>& destination, std::vector<SmartCandidate> source)
{
    destination.insert(destination.end(), std::make_move_iterator(source.begin()),
                       std::make_move_iterator(source.end()));
}
juce::String fingerprintOf(const SmartInput& input)
{
    return juce::String(input.size) + ":" + juce::String(input.modified);
}
juce::String extractionSourceForCandidate(const juce::String& source, const juce::String& container)
{
    if (source == "filename" || source == "folder" || source == "path") return "name";
    if (source.startsWith("wav_")) return "wav";
    if (source.startsWith("aiff_")) return "aiff";
    if (source.startsWith("rx2_")) return "rx2";
    if (source.startsWith("asd_")) return "asd";
    if (source == "info" || source == "id3" || source == "metadata") return container;
    if (source == "dsp" || source == "dsp_acoustic" || source == "ml_classifier") return "dsp";
    return "other";
}
bool isBroadFolderType(const juce::String& type)
{
    const auto lower = type.trim().toLowerCase();
    return lower == "percussion" || lower == "808" || lower == "cymbal";
}
bool hasContainerTypeMetadata(const std::vector<SmartCandidate>& candidates)
{
    for (const auto& c : candidates)
    {
        if (c.field == SmartField::Type && c.status == CandidateStatus::Valid)
        {
            if (c.source == "wav_inst" || c.source == "wav_smpl"
                || c.source == "aiff_basc"
                || c.source == "rx2_recy" || c.source == "rx2_glob")
                return true;
        }
    }
    return false;
}
// Every candidate carries the file it came from and that file's fingerprint at read time, so the
// inspector can explain provenance and the job can tell whether the value is still current.
void tagProvenance(std::vector<SmartCandidate>& candidates, const SampleRecord& record,
                   const std::vector<SmartInput>& inputs, const juce::String& container)
{
    const SmartInput* audio = nullptr;
    const SmartInput* sidecar = nullptr;
    for (const auto& input : inputs)
    {
        if (input.kind == "audio") audio = &input;
        else if (input.kind == "asd") sidecar = &input;
    }
    for (auto& c : candidates)
    {
        const auto source = extractionSourceForCandidate(c.source, container);
        const SmartInput* input = source == "asd" && sidecar != nullptr ? sidecar : audio;
        if (input == nullptr) { c.inputKind = "audio"; c.inputPath = record.filePath; }
        else { c.inputKind = input->kind; c.inputPath = input->path; c.fingerprint = fingerprintOf(*input); }
        c.extractorId = source;
        c.extractorVersion = source == "dsp" ? smartDspVersion : smartExtractorsVersion;
        if (c.extractedAt == 0) c.extractedAt = juce::Time::currentTimeMillis();
        if (c.rawValue.isEmpty()) c.rawValue = c.detail.isNotEmpty() ? c.detail : c.textValue;
        if (c.limitation.isEmpty())
        {
            if (c.source == "rx2_glob")
                c.limitation = "REX2 preview tempo, not necessarily the original tempo";
            else if (c.source == "asd_warp")
                c.limitation = "warp-marker tempo is not necessarily the original tempo";
            else if (c.source == "wav_smpl" || c.source == "wav_inst")
                c.limitation = "sampler root, never a musical key";
        }
    }
}
} // namespace

SmartAnalysisService::~SmartAnalysisService()
{
    cancel();
    waitForThreadToExit(-1);
}
void SmartAnalysisService::setStage(SmartStage stage, const juce::String& message)
{
    std::lock_guard lock(stateMutex);
    state.stage = stage;
    state.message = message;
}
bool SmartAnalysisService::start(std::shared_ptr<AnalysisHandoff> audio)
{
    if (isThreadRunning()) return false;
    waitForThreadToExit(-1);
    smartAudio = std::move(audio);
    cancelled = false;
    { std::lock_guard lock(pauseMutex); paused = false; }
    {
        std::lock_guard lock(queueMutex);
        queue.clear(); queued.clear();
        mode = Mode::Incremental;
    }
    {
        std::lock_guard lock(stateMutex);
        state = {};
        state.clock.start();
        state.running = true;
        state.stage = SmartStage::Scanning;
        state.message = "Finding missing and stale metadata";
    }
    if (! startThread())
    {
        smartAudio.reset();
        std::lock_guard lock(stateMutex);
        state.clock.pause(true);
        state.running = false;
        state.stage = SmartStage::Failed;
        state.message = "Cannot start smart analysis thread";
        return false;
    }
    return true;
}
bool SmartAnalysisService::startSelected(const std::vector<int64_t>& sampleIds)
{
    if (isThreadRunning()) return false;
    waitForThreadToExit(-1);
    cancelled = false;
    { std::lock_guard lock(pauseMutex); paused = false; }
    const auto visible = repo.nonDiscIds(repo.visibleIds(sampleIds));
    {
        std::lock_guard lock(queueMutex);
        queue.clear(); queued.clear();
        for (auto id : visible)
            if (id > 0 && queued.insert(id).second) queue.push_back(id);
        if (queue.empty()) return false;
        mode = Mode::Selected;
    }
    {
        std::lock_guard lock(stateMutex);
        state = {};
        state.clock.start();
        state.running = true;
        state.stage = SmartStage::Extracting;
        state.total = (int) visible.size();
        state.message = "Analyzing selected samples";
    }
    if (! startThread())
    {
        smartAudio.reset();
        std::lock_guard lock(stateMutex);
        state.clock.pause(true);
        state.running = false;
        state.stage = SmartStage::Failed;
        state.message = "Cannot start smart analysis thread";
        return false;
    }
    return true;
}
bool SmartAnalysisService::startFolder(const juce::String& folder, FolderPolicy policy,
                                       std::shared_ptr<AnalysisHandoff> audio)
{
    return folder.isNotEmpty() && beginFolder(folder, policy, Mode::Folder, std::move(audio));
}

bool SmartAnalysisService::retryFailed()
{
    return issues.count() > 0 && beginFolder({}, FolderPolicy::Reanalyze, Mode::Retry);
}

bool SmartAnalysisService::beginFolder(const juce::String& folder, FolderPolicy policy, Mode requested,
                                       std::shared_ptr<AnalysisHandoff> audio)
{
    if (isThreadRunning()) return false;
    waitForThreadToExit(-1);
    smartAudio = std::move(audio);
    cancelled = false;
    { std::lock_guard lock(pauseMutex); paused = false; }
    {
        std::lock_guard lock(queueMutex);
        queue.clear(); queued.clear();
        mode = requested;
        folderScope = folder;
        folderPolicy = policy;
    }
    {
        std::lock_guard lock(stateMutex);
        state = {};
        state.clock.start();
        state.running = true;
        state.stage = SmartStage::Extracting;
        state.message = "Analyzing folder metadata";
    }
    if (! startThread())
    {
        smartAudio.reset();
        std::lock_guard lock(stateMutex);
        state.clock.pause(true);
        state.running = false;
        state.stage = SmartStage::Failed;
        state.message = "Cannot start smart analysis thread";
        return false;
    }
    return true;
}
bool SmartAnalysisService::requestSample(int64_t sampleId)
{
    if (sampleId <= 0) return false;
    if (repo.visibleIds({ sampleId }).empty()) return false;
    if (const auto record = repo.findById(sampleId); record && record->isDiscEntry()) return false;
    // The final drain holds the same lock through the transition to idle.
    std::lock_guard queueLock(queueMutex);
    {
        std::lock_guard lock(stateMutex);
        if (state.running && cancelled) return false;
        if (queued.count(sampleId) != 0) return true;
        if (queued.size() >= selectedQueueLimit) return false;
        queued.insert(sampleId);
        queue.push_back(sampleId);
        if (state.running)
        {
            ++state.total;
            return true;
        }
    }
    waitForThreadToExit(-1);
    cancelled = false;
    { std::lock_guard lock(pauseMutex); paused = false; }
    mode = Mode::Selected;
    {
        std::lock_guard lock(stateMutex);
        state = {};
        state.clock.start();
        state.running = true;
        state.stage = SmartStage::Extracting;
        state.total = (int)queue.size();
        state.message = "Analyzing selected samples";
    }
    if (! startThread())
    {
        queue.clear();
        queued.clear();
        std::lock_guard lock(stateMutex);
        state.clock.pause(true);
        state.running = false;
        state.stage = SmartStage::Failed;
        state.message = "Cannot start smart analysis thread";
        return false;
    }
    return true;
}
void SmartAnalysisService::cancel()
{
    {
        std::lock_guard lock(pauseMutex);
        cancelled = true;
    }
    pauseCondition.notify_all();
}
void SmartAnalysisService::setPaused(bool value)
{
    { std::lock_guard lock(pauseMutex); paused = value; }
    {
        std::lock_guard lock(stateMutex);
        state.paused = value;
        if (state.running) state.clock.pause(value);
    }
    pauseCondition.notify_all();
}
SmartProgress SmartAnalysisService::progress() const
{
    std::lock_guard lock(stateMutex);
    auto snapshot = state;
    snapshot.activeWorkers = activeWorkers.load();
    return snapshot;
}
bool SmartAnalysisService::checkpoint()
{
    std::unique_lock lock(pauseMutex);
    pauseCondition.wait(lock, [this] { return ! paused || cancelled.load(); });
    return cancelled;
}
bool SmartAnalysisService::takeQueued(int64_t& sampleId)
{
    std::lock_guard lock(queueMutex);
    if (queue.empty()) return false;
    sampleId = queue.front();
    queue.pop_front();
    queued.erase(sampleId);
    return true;
}
bool categoryDismissesType(const ucs::Suggestion& category, const juce::String& typeSource)
{
    if (category.catId.isEmpty()) return false;
    const auto entry = ucs::Catalog::get().find(category.catId);
    if (! entry || entry->category.equalsIgnoreCase("MUSICAL")) return false;
    return typeSource == "user_adaptive" || typeSource == "global_adaptive"
           || typeSource == "global_model" || typeSource == "dsp_acoustic"
           || typeSource == "dsp" || typeSource == "ml_classifier"
           || typeSource == "filename" || typeSource == "folder" || typeSource == "path";
}
SmartCollection SmartAnalysisService::collect(const SampleRecord& record, CancelCheck cancel, AnalysisHandoff* handoff)
{
    SmartCollection out;
    // Cheap and pure: the name and path are already read, and the module decides whether the value
    // is ever written.
    out.category = ucs::inferCategory(record.filePath);
    auto runExtractor = [&](const juce::String& source, auto&& extractor)
    {
        SmartExtraction extraction;
        extraction.source = source;
        extraction.extractorVersion = smartExtractorsVersion;
        extraction.updatedAt = juce::Time::currentTimeMillis();
        try
        {
            auto result = extractor();
            append(out.candidates, std::move(result.candidates));
            if (result.error.isNotEmpty() && out.error.isEmpty()) out.error = result.error;
            extraction.status = result.error.isNotEmpty() ? "error" : "ok";
            extraction.error = result.error;
        }
        catch (const std::exception& e)
        {
            extraction.status = "error";
            extraction.error = juce::String::fromUTF8(e.what());
            if (out.error.isEmpty()) out.error = extraction.error;
        }
        catch (...)
        {
            extraction.status = "error";
            extraction.error = "unknown extractor failure";
            if (out.error.isEmpty()) out.error = extraction.error;
        }
        out.extractions.push_back(std::move(extraction));
    };
    runExtractor("name", [&]()
    {
        struct Result { std::vector<SmartCandidate> candidates; juce::String error; };
        return Result{ extractNameCandidates(record.filePath), {} };
    });
    const juce::File file(record.filePath);
    const auto extension = file.getFileExtension().toLowerCase();
    if (extension == ".wav")
        runExtractor("wav", [&]() { return extractWavMetadata(file); });
    else if (extension == ".aif" || extension == ".aiff" || extension == ".aifc")
        runExtractor("aiff", [&]() { return extractAiffMetadata(file); });
    else if (extension == ".rx2")
        runExtractor("rx2", [&]() { return extractRex2Metadata(file); });
    else
    {
        SmartExtraction extraction;
        extraction.source = "container";
        extraction.extractorVersion = smartExtractorsVersion;
        extraction.status = "unsupported";
        extraction.updatedAt = juce::Time::currentTimeMillis();
        out.extractions.push_back(std::move(extraction));
    }
    const auto sidecar = file.getSiblingFile(file.getFileName() + ".asd");
    if (sidecar.existsAsFile() && ! isAppleDouble(sidecar))
        runExtractor("asd", [&]() { return extractAsdMetadata(sidecar); });
    else
    {
        SmartExtraction extraction;
        extraction.source = "asd";
        extraction.extractorVersion = smartExtractorsVersion;
        extraction.status = "absent";
        extraction.updatedAt = juce::Time::currentTimeMillis();
        out.extractions.push_back(std::move(extraction));
    }
    // Genre is its own field. It is never turned into a sample Type: a "House" folder does not
    // make the kick inside it a "House" sample.
    if (const auto genreCandidates = GenreContextExtractor::candidates(file); ! genreCandidates.empty())
        for (const auto& candidate : genreCandidates)
        {
            auto c = candidate;
            c.extractorVersion = smartExtractorsVersion;
            out.candidates.push_back(std::move(c));
        }
    // One bounded decode feeds both DSP analyses. The rhythm pass still runs only when metadata
    // lacks a tempo (or structure is needed for the pitch gate); the tonal pass applies its own
    // per-field gates. A file that cannot be decoded is recorded as unsupported so the next pass
    // does not retry it as if it failed.
    {
        SmartExtraction extraction;
        extraction.source = "dsp";
        extraction.extractorVersion = smartDspVersion;
        extraction.updatedAt = juce::Time::currentTimeMillis();
        const auto metadataResolved = resolveSmart(out.candidates, {}, out.category.catId);
        const auto metadataType = (metadataResolved.typeState == SmartState::Resolved
                                   && metadataResolved.typeSource.isNotEmpty()
                                   && metadataResolved.typeSource != "path")
                                      ? metadataResolved.type : juce::String();
        const auto metadataStructure = metadataResolved.structureState == SmartState::Resolved
                                           ? metadataResolved.structure : juce::String();
        const auto structureKey = metadataStructure.trim().toLowerCase().replace("_", "-");
        const bool structureOneShot = structureKey == "one-shot" || structureKey == "oneshot"
                                      || structureKey == "one shot";
        const bool needRhythm = needsRhythmAnalysis(out.candidates);
        const bool percussivePath = pathIsPercussive(record.filePath);
        // A Foley effect has no musical key, and a one-shot's name may carry its pack's tempo
        // rather than its own. The resolver enforces both; skipping the work here keeps the pass
        // from measuring something the result will never publish.
        const auto metadataClass = classifySample(metadataStructure, metadataType, out.category.catId);
        const bool needKey = ! hasValidKeyMetadata(out.candidates)
                             && ! typeIsDrum(metadataType) && ! percussivePath
                             && ! structureOneShot && automaticKeyApplies(metadataClass);
        const bool pitchEligible = ! hasValidPitchOrRootMetadata(out.candidates)
                                   && typeAllowsPitch(metadataType) && ! percussivePath;
        // If the structure is unknown and the rhythm pass is not going to run, the file cannot be
        // confirmed as a one-shot; publishing a pitch would be a guess.
        const bool needPitch = pitchEligible
                               && (structureOneShot || (metadataStructure.isEmpty() && needRhythm));
        const bool needAcoustic = ! hasContainerTypeMetadata(out.candidates)
            && (metadataType.isEmpty()
                || (metadataResolved.typeSource == "folder" && isBroadFolderType(metadataType)));
        if (! needRhythm && ! needKey && ! needPitch && ! needAcoustic)
        {
            // Metadata already answers every field the DSP could add. Record that the pass was
            // considered and skipped, rather than pretending it ran.
            extraction.status = "skipped";
            out.extractions.push_back(std::move(extraction));
            return out;
        }
        const auto extension = file.getFileExtension().trimCharactersAtStart(".");
        if (record.isDiscEntry()
            || (! hasDecodableAudioExtension(extension) && ! hasDecodableAudioExtension(record.format)))
        {
            extraction.status = "unsupported";
            out.extractions.push_back(std::move(extraction));
            return out;
        }
        AnalysisAudioOptions audioOptions;
        audioOptions.maxSeconds = needRhythm ? 60.0 : (needKey ? 30.0 : 15.0);
        AnalysisAudio audio;
        if (handoff)
        {
            try { audio = handoff->take(record, audioOptions); }
            catch (const std::bad_alloc&) {} // Optional reuse must not fail the job.
        }
        if (!audio.ok()) audio = readAnalysisAudio(file, audioOptions, cancel);
        else if (cancel && cancel()) { out.error = "Cancelled"; return out; }
        if (! audio.ok())
        {
            extraction.status = audio.error.startsWith("unsupported")
                                    || audio.error.startsWith("empty") ? "unsupported" : "error";
            extraction.error = audio.error;
            if (extraction.status == "error" && out.error.isEmpty()) out.error = audio.error;
            out.extractions.push_back(std::move(extraction));
            return out;
        }

        bool anyRan = false, anyError = false;
        juce::String dspError;

        const bool needUcsAudio = ucs::AudioModel::get().loaded();
        const auto& adaptive = AcousticClassifierService::getSharedAdaptiveClassifier();
        const bool needAdaptiveV2 = adaptive.hasV2TypePrototypes() || adaptive.hasGlobalModel();
        FeatureVectorV2 v2;
        if (needUcsAudio || (needAcoustic && needAdaptiveV2) || record.fileHash.isNotEmpty())
        {
            v2 = FeatureExtractorV2::extract(audio.buffer, audio.sampleRate);
            if (v2.ok() && record.fileHash.isNotEmpty())
            {
                MlFeedbackRepository::SampleVector sv;
                sv.sampleId = record.id;
                sv.fileHash = record.fileHash;
                sv.featureVersion = FeatureExtractorV2::version();
                sv.inBandShare = v2.inBandShare;
                sv.values = v2.values;
                out.sampleVector = std::move(sv);
            }
        }

        if (needUcsAudio)
            out.category = ucs::inferCategory(record.filePath, v2.ok() ? v2.values : std::vector<float>{});

        // Compute rhythm first to share raw spectra, but preserve candidate precedence.
        std::optional<AcousticSpectrum> spectrum;
        RhythmAnalysis rhythmAnalysis;
        if (needRhythm)
        {
            rhythmAnalysis = RhythmAnalyzer::analyze(audio.buffer, audio.sampleRate, {}, cancel, &spectrum);
            if (rhythmAnalysis.error == "Cancelled" || (cancel && cancel()))
            {
                out.error = "Cancelled";
                return out;
            }
        }
        auto acousticCandidates = AcousticClassifierService::analyzeBuffer(
            audio.buffer, audio.sampleRate, file, out.candidates, v2.ok() ? v2.values : std::vector<float>{},
            spectrum ? &*spectrum : nullptr);
        if (! acousticCandidates.empty())
        {
            anyRan = true;
            append(out.candidates, std::move(acousticCandidates));
        }

        if (needRhythm)
        {
            auto rhythm = rhythmCandidatesFrom(
                rhythmAnalysis, audio.truncated,
                (double) audio.buffer.getNumSamples() / audio.sampleRate);
            append(out.candidates, std::move(rhythm.candidates));
            if (rhythm.status == "error")
            {
                anyError = true;
                dspError = rhythm.error;
            }
            else if (rhythm.status == "ok") anyRan = true;
        }
        // Resolve the structure and type again: the rhythm candidates may have settled them.
        const auto resolved = resolveSmart(out.candidates, {}, out.category.catId);
        const auto gatingType = resolved.typeState == SmartState::Resolved
                                    ? resolved.type : juce::String();
        const auto gatingStructure = resolved.structureState == SmartState::Resolved
                                         ? resolved.structure : juce::String();
        if (needKey || needPitch)
        {
            auto tonal = extractTonalCandidates(audio, out.candidates, gatingStructure, gatingType,
                                                record.filePath, cancel);
            append(out.candidates, std::move(tonal.candidates));
            if (tonal.status == "error")
            {
                anyError = true;
                if (dspError.isEmpty()) dspError = tonal.error;
            }
            else if (tonal.status == "ok") anyRan = true;
            if (tonal.error.isNotEmpty() && dspError.isEmpty()) dspError = tonal.error;
        }
        if (anyError)
        {
            extraction.status = "error";
            extraction.error = dspError;
            if (out.error.isEmpty()) out.error = dspError;
        }
        else
        {
            extraction.status = anyRan ? "ok" : "unsupported";
            extraction.error = dspError;
        }
        out.extractions.push_back(std::move(extraction));
    }
    return out;
}
std::vector<SmartCandidate> SmartAnalysisService::collectCandidates(const SampleRecord& record,
                                                                    juce::String* error)
{
    auto collection = collect(record);
    if (error != nullptr) *error = collection.error;
    return collection.candidates;
}
namespace {
bool readStamp(const juce::File& file, int64_t& size, int64_t& modified)
{
   #if JUCE_WINDOWS
    // Same size and millisecond conversion as JUCE's Windows File, in one query.
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.getFullPathName().toWideCharPointer(), GetFileExInfoStandard, &data)
        || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return false;
    size = ((int64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    const auto ticks = ((uint64_t)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime;
    modified = (int64_t)((ticks - 116444736000000000ULL) / 10000);
   #else
    if (!file.existsAsFile()) return false;
    size = file.getSize();
    modified = file.getLastModificationTime().toMilliseconds();
   #endif
    return true;
}

std::vector<SmartInput> readInputs(const juce::String& path, const SampleRecord* fallback = nullptr)
{
    const juce::File audio(path);
    int64_t size = 0, modified = 0;
    if (!readStamp(audio, size, modified))
    {
        if (!fallback) return {};
        size = fallback->fileSize;
        modified = fallback->dateModified;
    }
    std::vector<SmartInput> inputs;
    inputs.reserve(2);
    // Keep the same (kind,path) order as smart_inputs.
    const auto sidecar = audio.getSiblingFile(audio.getFileName() + ".asd");
    int64_t sideSize = 0, sideModified = 0;
    if (!isAppleDouble(sidecar) && readStamp(sidecar, sideSize, sideModified))
        inputs.push_back({"asd", sidecar.getFullPathName(), sideSize, sideModified});
    inputs.push_back({"audio", path, size, modified});
    return inputs;
}

auto checkBatch(const SampleRepository& repo, std::span<const int64_t> ids, size_t offset, bool infer)
{
    return repo.smartRepo().inputChecks(ids.subspan(offset, std::min<size_t>(batchSize, ids.size() - offset)), infer);
}
}

std::vector<SmartInput> SmartAnalysisService::currentInputs(const SampleRecord& record)
{
    return readInputs(record.filePath, &record);
}
bool SmartAnalysisService::inputsDiffer(const std::vector<SmartInput>& stored,
                                        const std::vector<SmartInput>& current)
{
    if (stored.size() != current.size()) return true;
    for (size_t i = 0; i < stored.size(); ++i)
        if (stored[i].kind != current[i].kind || stored[i].path != current[i].path
            || stored[i].size != current[i].size || stored[i].modified != current[i].modified)
            return true;
    return false;
}
namespace
{
// Only decoding and extraction run here. The service thread owns the catalog and
// limits outstanding work, including completed results awaiting publication.
class ExtractionPool
{
public:
    using Task = std::packaged_task<SmartCollection()>;

    ExtractionPool(std::mutex& m, std::condition_variable& cv) : pauseMutex(m), pauseCondition(cv) {}
    bool stoppingWhileLocked() const { return stopping; }

    void start(int count)
    {
        workers.reserve((size_t)count);
        for (int i = 0; i < count; ++i)
        {
            auto worker = std::make_unique<Worker>(*this);
            if (!worker->startThread(juce::Thread::Priority::low)) break;
            workers.push_back(std::move(worker));
        }
    }

    ~ExtractionPool()
    {
        {
            // Also wake paused workers if the coordinator exits through an exception.
            std::scoped_lock lock(mutex, pauseMutex);
            stopping = true;
            tasks.clear();
        }
        ready.notify_all();
        pauseCondition.notify_all();
        for (auto& worker : workers) worker->waitForThreadToExit(-1);
    }

    std::future<SmartCollection> submit(Task task)
    {
        auto result = task.get_future();
        if (workers.empty()) task(); // Single-file work or unavailable worker threads.
        else
        {
            {
                std::lock_guard lock(mutex);
                tasks.push_back(std::move(task));
            }
            ready.notify_one();
        }
        return result;
    }

private:
    struct Worker final : juce::Thread
    {
        explicit Worker(ExtractionPool& p) : Thread("Smart extraction"), pool(p) {}
        void run() override
        {
            for (;;)
            {
                Task task;
                {
                    std::unique_lock lock(pool.mutex);
                    pool.ready.wait(lock, [&] { return pool.stopping || !pool.tasks.empty(); });
                    if (pool.stopping) return;
                    task = std::move(pool.tasks.front());
                    pool.tasks.pop_front();
                }
                task(); // packaged_task forwards exceptions to the service thread.
            }
        }
        ExtractionPool& pool;
    };

    std::vector<std::unique_ptr<Worker>> workers;
    std::deque<Task> tasks;
    std::mutex mutex;
    std::condition_variable ready;
    std::mutex& pauseMutex;
    std::condition_variable& pauseCondition;
    bool stopping = false;
};
}

struct SmartAnalysisService::PendingSample
{
    int64_t id;
    std::optional<SampleRecord> record;
    std::vector<SmartInput> before;
    int64_t revision = 0;
    std::future<SmartCollection> result;
    juce::String error;

    PendingSample(SmartAnalysisService& owner, int64_t sampleId, ExtractionPool& pool)
        : id(sampleId), record(owner.repo.findById(id))
    {
        if (!record || record->isDiscEntry() || record->missing || record->version == pendingAnalysisVersion) return;
        before = readInputs(record->filePath);
        if (before.empty()) return;
        {
            std::lock_guard lock(owner.stateMutex);
            owner.state.stage = SmartStage::Extracting;
            owner.state.current = record->fileName;
        }
        revision = owner.repo.smartRevision(id);
        result = pool.submit(ExtractionPool::Task([source = *record, &owner, &pool]
        {
            if (!owner.isThreadRunning())
            {
                ScanIssues::Watch watch(owner.issues, source.filePath);
                return collect(source, [&] { watch.beat(); return owner.cancelled.load(); });
            }
            AnalysisPermit permit(owner.pauseMutex, owner.pauseCondition, owner.paused,
                                  owner.workerLimit, owner.activeWorkers);
            const auto stop = [&] { return owner.cancelled || pool.stoppingWhileLocked(); };
            if (permit.shouldStop(stop)) return SmartCollection{};
            ScanIssues::Watch watch(owner.issues, source.filePath);
            return collect(source, [&] { return permit.shouldStop(stop, &watch); }, owner.smartAudio.get());
        }));
    }
};

bool SmartAnalysisService::processSample(int64_t sampleId, const juce::String& catalogPath)
{
    ExtractionPool inlinePool(pauseMutex, pauseCondition);
    PendingSample sample(*this, sampleId, inlinePool);
    return publishSample(sample, catalogPath);
}

bool SmartAnalysisService::publishSample(PendingSample& sample, const juce::String& catalogPath)
{
    auto& [sampleId, record, before, revision, result, error] = sample;
    if (!result.valid())
    {
        if (record && (record->isDiscEntry() || record->version == pendingAnalysisVersion)) return true;
        error = "Source missing or unavailable. Check the file and rescan";
        return false;
    }
    {
        std::lock_guard lock(stateMutex);
        state.stage = SmartStage::Extracting;
        state.current = record->fileName;
    }
    SmartCollection collection;
    try
    {
        collection = result.get();
    }
    catch (const std::exception& e)
    {
        error = juce::String::fromUTF8(e.what());
        if (!cancelled) repo.markSmartError(sampleId, "extract-exception", error);
        return false;
    }
    if (cancelled || (isThreadRunning() && checkpoint())) return false;
    const auto after = readInputs(record->filePath);
    if (inputsDiffer(before, after))
    {
        // A source changed while it was being read. Publish nothing: the previous completed
        // generation stays, marked stale, and the next pass reads the new contents.
        error = "Source changed during analysis";
        repo.markSmartStale(sampleId);
        std::lock_guard lock(stateMutex);
        ++state.stale;
        return false;
    }
    const auto extension = juce::File(record->filePath).getFileExtension().toLowerCase();
    const auto container = extension == ".wav" ? juce::String("wav")
        : extension == ".rx2" ? juce::String("rx2")
        : (extension == ".aif" || extension == ".aiff" || extension == ".aifc") ? juce::String("aiff")
        : juce::String("container");
    tagProvenance(collection.candidates, *record, before, container);
    const bool anyExtractionWorked = std::any_of(collection.extractions.begin(), collection.extractions.end(),
        [](const SmartExtraction& e) { return e.status == "ok"; });
    if (! anyExtractionWorked && collection.error.isNotEmpty())
    {
        error = collection.error;
        repo.markSmartError(sampleId, "extract-error", collection.error);
        return false;
    }
    // A UCS category is evidence about the family of sound a file belongs to. With the Sound Design
    // module on, such a file is an effect, not an instrument that resembles one: a door slam keeps
    // its category and is typed FX. The old automatic guesses (name, adaptive, acoustic) are
    // removed; explicit container metadata keeps its type through the resolver's priority, and a
    // person's override is applied afterwards.
    const bool infer = categoryInference.load();
    if (infer && collection.category.catId.isNotEmpty())
    {
        const auto entry = ucs::Catalog::get().find(collection.category.catId);
        if (entry && ! entry->category.equalsIgnoreCase("MUSICAL"))
        {
            std::erase_if(collection.candidates, [&](const SmartCandidate& candidate)
            {
                return candidate.field == SmartField::Type
                       && categoryDismissesType(collection.category, candidate.source);
            });
            SmartCandidate fx;
            fx.field = SmartField::Type;
            fx.source = "ucs";
            fx.textValue = "FX";
            fx.detail = "category " + entry->category;
            fx.status = CandidateStatus::Valid;
            fx.extractorId = "ucs";
            fx.extractorVersion = smartExtractorsVersion;
            fx.rawValue = fx.textValue;
            fx.limitation = "sound design category " + entry->category;
            collection.candidates.push_back(std::move(fx));
        }
    }
    SmartPublication publication;
    publication.sampleId = sampleId;
    publication.expectedRevision = revision;
    publication.ucsCategory = collection.category.catId;
    publication.publishInference = infer;
    collection.extractions.push_back({ "sound-design", 1, infer ? "ok" : "absent", {},
                                       juce::Time::currentTimeMillis() });
    publication.candidates = std::move(collection.candidates);
    publication.inputs = after;
    publication.extractions = std::move(collection.extractions);
    publication.catalogPath = catalogPath;
    publication.sampleVector = std::move(collection.sampleVector);
    if (auto& v = publication.sampleVector; v)
    {
        v->sampleId = sampleId;
        if (v->fileHash.isEmpty()) v->fileHash = record->fileHash;
    }
    {
        std::lock_guard lock(stateMutex);
        state.stage = SmartStage::Publishing;
    }
    if (cancelled) return false;
    const auto outcome = repo.publishSmartAnalysis(publication);
    if (! outcome.published)
    {
        error = "Metadata publication refused (" + outcome.reason + ")";
        if (outcome.reason == "revision-changed")
        {
            // A newer result (or an override edit) won the race. Never overwrite it.
            std::lock_guard lock(stateMutex);
            ++state.stale;
            return false;
        }
        repo.markSmartError(sampleId, outcome.reason, "publication refused");
        return false;
    }
    return true;
}
bool SmartAnalysisService::canReuseFolderResult(const SmartMetadataRepository::InputCheck& check)
{
    if (!check.canResume || check.inputs.empty() || inputsDiffer(check.inputs, readInputs(check.path)))
        return false;
    issues.record(check.path, {});
    return true;
}

void SmartAnalysisService::verifySample(int64_t sampleId)
{
    auto record = repo.findById(sampleId);
    if (! record) return;
    const auto stored = repo.smartInputs(sampleId);
    const auto current = currentInputs(*record);
    if (stored.empty() || inputsDiffer(stored, current))
    {
        repo.markSmartStale(sampleId);
        std::lock_guard lock(stateMutex);
        ++state.stale;
    }
}
bool SmartAnalysisService::refreshSample(int64_t sampleId)
{
    if (isThreadRunning()) return false;
    cancelled = false;
    return processSample(sampleId, repo.catalogPath());
}
void SmartAnalysisService::run()
{
    const auto catalogPath = repo.catalogPath();
    std::unique_lock finalDrain(queueMutex, std::defer_lock);
    try
    {
        ExtractionPool pool(pauseMutex, pauseCondition);
        bool started = false;
        const auto processBatch = [&](const std::vector<int64_t>& ids, bool resume)
        {
            std::deque<PendingSample> pending;
            const auto failed = [&](int64_t id, const std::exception& e)
            {
                if (cancelled) return;
                const auto message = juce::String::fromUTF8(e.what());
                if (const auto row = repo.findById(id)) issues.record(row->filePath, message);
                repo.markSmartError(id, "exception", message);
                std::lock_guard lock(stateMutex);
                ++state.processed;
                ++state.failed;
                state.lastError = message;
            };
            const auto publishNext = [&]
            {
                auto& item = pending.front();
                try
                {
                    const bool ok = publishSample(item, catalogPath);
                    if (!cancelled)
                    {
                        if (!ok && item.error.isEmpty()) item.error = "Metadata analysis failed";
                        if (item.record) issues.record(item.record->filePath, item.error);
                        std::lock_guard lock(stateMutex);
                        ++state.processed;
                        if (!ok) { ++state.failed; state.lastError = item.error; }
                    }
                }
                catch (const std::exception& e) { failed(item.id, e); }
                pending.pop_front();
            };
            std::map<int64_t, SmartMetadataRepository::InputCheck> checks;
            for (size_t j = 0; j < ids.size(); ++j)
            {
                if (checkpoint()) return;
                const auto id = ids[j];
                if (resume && j % batchSize == 0)
                    checks = checkBatch(repo, ids, j, categoryInference.load());
                // Don't keep a finished extraction waiting through thousands of cache hits.
                if (resume && !pending.empty())
                {
                    const auto& first = pending.front().result;
                    if (!first.valid() || first.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                        publishNext();
                }
                try
                {
                    if (auto it = checks.find(id); it != checks.end() && canReuseFolderResult(it->second))
                    {
                        std::lock_guard lock(stateMutex);
                        ++state.reused;
                        continue;
                    }
                    if (!started && ids.size() > 1)
                    {
                        pool.start(8);
                        started = true;
                    }
                    pending.emplace_back(*this, id, pool);
                }
                catch (const std::exception& e) { failed(id, e); }
                // Keep short jobs moving behind a slow decoder without increasing the
                // active PCM limit. Drain in input order if the user lowers the limit.
                while (pending.size() >= (size_t)workerLimit.load() * 6)
                {
                    if (checkpoint()) return;
                    publishNext();
                }
            }
            while (!pending.empty() && !checkpoint()) publishNext();
        };
        const auto processQueued = [&]
        {
            while (!cancelled)
            {
                std::vector<int64_t> ids;
                int64_t id = 0;
                while (ids.size() < batchSize && takeQueued(id)) ids.push_back(id);
                if (ids.empty()) break;
                processBatch(ids, false);
            }
        };
        processQueued();
        if (mode == Mode::Retry && !cancelled)
        {
            // Resolve paths on the worker. Row IDs may have changed since the failure.
            const auto retry = issues.list();
            {
                std::lock_guard lock(stateMutex);
                state.total += (int)retry.size();
            }
            std::vector<int64_t> ids;
            for (const auto& issue : retry)
            {
                if (checkpoint()) break;
                const auto row = repo.findByPath(issue.path);
                if (!row || row->isDiscEntry() || repo.visibleIds({row->id}).empty())
                {
                    issues.record(issue.path, "Unavailable in this catalog. Check the file and rescan");
                    std::lock_guard lock(stateMutex);
                    ++state.processed;
                    ++state.failed;
                    continue;
                }
                ids.push_back(row->id);
                if (ids.size() == batchSize) { processBatch(ids, false); ids.clear(); }
            }
            if (!cancelled && !ids.empty()) processBatch(ids, false);
        }
        if (mode == Mode::Folder && ! cancelled)
        {
            setStage(SmartStage::Extracting, "Analyzing catalogued files in folder");
            const auto ids = repo.idsInFolder(folderScope, false, true);
            {
                std::lock_guard lock(stateMutex);
                state.total += (int) ids.size();
            }
            processBatch(ids, folderPolicy == FolderPolicy::Resume);
        }
        if (mode == Mode::Incremental && ! cancelled)
        {
            int staleBeforeVerify = 0;
            for (int pass = 0; pass < 2; ++pass)
            {
                // Collect only IDs in keyset pages (about 2.4 MB for 300k files).
                // This gives each phase a real denominator without a second SQL
                // scan. Audio extraction and publication remain bounded batches.
                const auto worklist = [&](bool verify)
                {
                    setStage(SmartStage::Scanning, verify ? "Finding metadata to verify"
                                                        : "Finding missing and stale metadata");
                    std::deque<std::vector<int64_t>> pages;
                    int64_t lastId = 0;
                    constexpr int pageSize = 1024;
                    while (!checkpoint())
                    {
                        auto ids = verify ? repo.samplesWithSmartResultAfterId(lastId, pageSize)
                                          : repo.samplesNeedingSmartAnalysis(lastId, pageSize);
                        if (ids.empty()) break;
                        lastId = ids.back();
                        pages.push_back(std::move(ids));
                        std::lock_guard lock(stateMutex);
                        (verify ? state.verificationTotal : state.total) += (int) pages.back().size();
                        if (pages.back().size() < pageSize) break;
                    }
                    std::lock_guard lock(stateMutex);
                    state.clock.nextPhase();
                    state.phaseBaseline = state.processed;
                    state.current.clear();
                    return pages;
                };
                auto pending = worklist(false);
                setStage(SmartStage::Extracting, "Analyzing metadata");
                while (!pending.empty() && !checkpoint())
                {
                    const auto& page = pending.front();
                    for (size_t i = 0; i < page.size() && !checkpoint(); i += batchSize)
                    {
                        processQueued();
                        const auto end = std::min(page.size(), i + batchSize);
                        processBatch(std::vector<int64_t>(page.begin() + i, page.begin() + end), false);
                    }
                    pending.pop_front();
                }
                if (pass == 1 || cancelled) break;
                {
                    std::lock_guard lock(stateMutex);
                    staleBeforeVerify = state.stale;
                }
                auto verification = worklist(true);
                setStage(SmartStage::Verifying, "Checking stored metadata against the files");
                while (!verification.empty() && !checkpoint())
                {
                    const auto& ids = verification.front();
                    std::map<int64_t, SmartMetadataRepository::InputCheck> checks;
                    for (size_t j = 0; j < ids.size(); ++j)
                    {
                        if (cancelled || checkpoint()) break;
                        if (j % batchSize == 0)
                            checks = checkBatch(repo, ids, j, categoryInference.load());
                        const auto id = ids[j];
                        try
                        {
                            const auto it = checks.find(id);
                            // Recheck mismatches against fresh catalog state before marking stale.
                            if (it == checks.end() || it->second.inputs.empty()
                                || inputsDiffer(it->second.inputs, readInputs(it->second.path)))
                                verifySample(id);
                        }
                        catch (const std::exception& e)
                        {
                            const auto message = juce::String::fromUTF8(e.what());
                            if (const auto row = repo.findById(id)) issues.record(row->filePath, message);
                            std::lock_guard lock(stateMutex);
                            ++state.verificationFailed;
                            state.lastError = message;
                        }
                        std::lock_guard lock(stateMutex);
                        ++state.verified;
                    }
                    verification.pop_front();
                }
                {
                    std::lock_guard lock(stateMutex);
                    // Nothing changed on disk: one pass was enough.
                    if (state.stale == staleBeforeVerify) break;
                }
            }
        }
        // Requests can arrive during verification or while a previous batch is publishing.
        while (!cancelled)
        {
            processQueued();
            if (cancelled) break;
            finalDrain.lock();
            if (queue.empty()) break;
            finalDrain.unlock();
        }
    }
    catch (const std::exception& e)
    {
        std::lock_guard lock(stateMutex);
        state.stage = SmartStage::Failed;
        state.message = juce::String("Smart analysis stopped: ") + juce::String::fromUTF8(e.what());
        state.lastError = juce::String::fromUTF8(e.what());
    }
    smartAudio.reset();
    if (!finalDrain.owns_lock()) finalDrain.lock();
    queue.clear();
    queued.clear();
    std::lock_guard lock(stateMutex);
    state.clock.pause(true);
    state.running = false;
    state.paused = false;
    state.current.clear();
    if (cancelled)
    {
        state.cancelled = true;
        state.stage = SmartStage::Cancelled;
        state.message = "Smart analysis cancelled";
    }
    else if (state.stage != SmartStage::Failed)
    {
        state.stage = SmartStage::Complete;
        state.message = mode == Mode::Selected ? "Selected samples analyzed"
            : (mode == Mode::Folder ? "Folder analysis complete" : "Smart analysis complete");
    }
}
} // namespace sonicator
