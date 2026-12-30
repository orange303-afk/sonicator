#include "core/jobs/AnalysisWorkers.h"
#include "core/jobs/AnalysisPermit.h"
#include "SpectralAnalysisService.h"
#include "OverviewParams.h"
#include "core/audio/SonicatorFormats.h"
#include "core/database/SampleRepository.h"
#include <algorithm>

namespace sonicator
{
namespace
{
SpectrogramGrid buildOverview(const juce::File& file, const std::atomic<bool>& cancel,
                              ScanIssues::Watch& watch, int workers)
{
    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
        return {};
    const int channels = juce::jlimit(1, 2, (int) reader->numChannels);
    auto* pointer = reader.get();
    const auto read = [pointer, channels, &cancel, &watch](int64_t start, int count, int requested,
                                          juce::AudioBuffer<float>& out)
    {
        watch.beat();
        if (requested != channels) return false;
        out.clear();
        return !cancel.load() && pointer->read(&out, 0, count, start, channels >= 1, channels >= 2);
    };
    const auto params = overviewParams((double) reader->lengthInSamples / reader->sampleRate);
    return computeSpectrogram(read, (int) std::lround(reader->sampleRate), channels, 0,
                              reader->lengthInSamples, params, [&cancel, workers]
                              {
                                  AnalysisPacing::checkpoint(workers);
                                  return cancel.load();
                              });
}
} // namespace

SpectralAnalysisService::SpectralAnalysisService(juce::File cacheFolder)
    : folder(std::move(cacheFolder))
{
}

SpectralAnalysisService::~SpectralAnalysisService()
{
    cancel();
    if (worker.joinable()) worker.join();
}

void SpectralAnalysisService::setCacheFolder(juce::File target)
{
    cancel();
    std::lock_guard lock(mutex);
    // The active worker owns folder through its final summary. Never join a decoder here.
    if (running.load()) nextFolder = std::move(target);
    else folder = std::move(target);
    finished = false;
}

void SpectralAnalysisService::start(std::vector<juce::File> files)
{
    startLoading([files = std::move(files)](const auto&) mutable { return std::move(files); });
}

bool SpectralAnalysisService::retryFailed()
{
    if (isRunning() || issues.count() == 0) return false;
    startLoading([this](const auto& stop)
    {
        std::vector<juce::File> files;
        for (const auto& entry : issues.list())
        {
            if (stop()) break;
            files.emplace_back(entry.path);
        }
        return files;
    });
    return !fatalError.load();
}

void SpectralAnalysisService::startLoading(FileLoader load)
{
    if (running.load()) return;
    if (worker.joinable()) worker.join();
    done = 0;
    total = 0;
    fatalError = false;
    skipped = 0;
    failed = 0;
    cancelling = false;
    {
        const std::lock_guard<std::mutex> guard(mutex);
        current.clear();
        finished = false;
        lastSummary = {};
        lastSummary.clock.start();
    }
    running = true;
    try { worker = std::thread([this, load = std::move(load)]() mutable { run(std::move(load)); }); }
    catch (...)
    {
        const std::lock_guard lock(mutex);
        fatalError = true;
        lastSummary.clock.pause(true);
        lastSummary.fatalError = true;
        finished = true;
        running = false;
    }
}

void SpectralAnalysisService::configure(int workers, const juce::File& catalog, juce::int64 limitBytes)
{
    if (running.load()) return;
    workerCount = analysisWorkerLimit(workers);
    catalogFile = catalog;
    limit = limitBytes;
}

std::shared_ptr<SpectralAnalysisService::SpaceWarning> SpectralAnalysisService::takeWarning()
{
    std::lock_guard lock(mutex);
    if (!waiting || notified || cancelling.load()) return {};
    notified = true;
    return waiting;
}

bool SpectralAnalysisService::checkSpace(const std::vector<juce::File>& files)
{
    if (limit <= 0 || files.empty()) return true;
    auto warning = std::make_shared<SpaceWarning>();
    warning->limit = limit;
    // Count every miss on the worker. Only duration lookups are sampled.
    std::vector<size_t> misses;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (cancelling.load()) return false;
        if (!spectrumCacheIsFresh(files[i], folder)) misses.push_back(i);
    }
    if (misses.empty()) return true;
    const auto count = std::min<size_t>(128, misses.size());
    Database db(catalogFile, Database::AccessMode::readOnly);
    SampleRepository repo(db);
    juce::int64 bytes = 0;
    for (size_t i = 0; i < count; ++i)
    {
        if (cancelling.load()) return false;
        const auto& file = files[misses[i * misses.size() / count]];
        const auto row = repo.findByPath(file.getFullPathName());
        const auto params = overviewParams(row && row->duration > 0 ? row->duration : 5.0);
        // Allow two bytes per cell for the compressed grid and PNG together.
        bytes += 2LL * params.columns * params.rows;
    }
    if (!bytes) return true;
    warning->estimate = (juce::int64)((double)bytes * misses.size() / count);
    warning->used = spectrumCacheBytes(folder);
    auto volume = folder;
    while (!volume.exists() && volume != volume.getParentDirectory()) volume = volume.getParentDirectory();
    warning->free = volume.getBytesFreeOnVolume();
    if (!warning->exceedsLimit() && !warning->exceedsDisk()) return true;
    {
        std::lock_guard lock(mutex);
        if (cancelling.load()) return false;
        waiting = warning;
        notified = false;
        lastSummary.clock.pause(true);
    }
    warning->answered.wait();
    std::lock_guard lock(mutex);
    waiting.reset();
    lastSummary.clock.pause(false);
    return warning->proceed.load() && !cancelling.load();
}

void SpectralAnalysisService::cancel()
{
    cancelling = true;
    std::lock_guard lock(mutex);
    if (waiting) waiting->answer(false);
}

SpectralAnalysisService::Progress SpectralAnalysisService::progress() const
{
    Progress p;
    p.running = running.load();
    p.cancelled = cancelling.load();
    p.fatalError = fatalError.load();
    p.done = done.load();
    p.total = total.load();
    p.skipped = skipped.load();
    p.failed = failed.load();
    const std::lock_guard<std::mutex> guard(mutex);
    p.bytes = spectrumCacheBytes(folder);
    p.clock = lastSummary.clock;
    p.current = current;
    return p;
}

bool SpectralAnalysisService::takeFinished(Progress& summary)
{
    const std::lock_guard<std::mutex> guard(mutex);
    if (! finished) return false;
    finished = false;
    summary = lastSummary;
    return true;
}

void SpectralAnalysisService::run(FileLoader load)
{
    try
    {
        const auto files = load([this] { return cancelling.load(); });
        total = (int)files.size();
        if (!checkSpace(files)) cancelling = true;
        std::atomic<size_t> next { 0 };
        // Bulk spectra use a fixed limit. Gate admission once per thread,
        // then pace inside the spectrogram without locking for each column.
        const int count = juce::jlimit(1, workerCount, (int)files.size());
        std::atomic<int> limit { count }, active { 0 };
        std::mutex admission;
        std::condition_variable changed;
        AnalysisPacing ramp;
        const bool paused = false;
        const auto work = [&, this]
        {
            AnalysisPermit permit(admission, changed, paused, limit, active, ramp);
            if (permit.shouldStop([&] { return cancelling || fatalError || next >= files.size(); })) return;
            for (;;)
            {
                if (cancelling.load() || fatalError.load()) return;
                const auto index = next.fetch_add(1);
                if (index >= files.size()) return;
                const auto& file = files[index];
                {
                    const std::lock_guard<std::mutex> guard(mutex);
                    current = file.getFileName();
                }
                juce::String error;
                try
                {
                    if (spectrumCacheIsFresh(file, folder))
                        ++skipped;
                    else
                    {
                        const auto key = spectrumCacheKey(file);
                        const auto grid = [&]
                        {
                            ScanIssues::Watch watch(issues, file.getFullPathName());
                            AnalysisPacing::checkpoint(count);
                            return buildOverview(file, cancelling, watch, count);
                        }();
                        if (cancelling.load()) return;
                        const auto canPublish = [&] { return !cancelling.load() && key == spectrumCacheKey(file); };
                        if (!grid.valid() || !writeSpectrumCache(file, grid, folder, canPublish)
                            || !spectrumCacheIsFresh(file, folder))
                        {
                            if (cancelling.load()) return;
                            error = !grid.valid() ? "Could not decode audio for spectrum"
                                : "Could not save spectrum. Check the source and cache folder";
                        }
                    }
                }
                catch (const std::exception& e) { error = juce::String::fromUTF8(e.what()); }
                catch (...) { error = "Spectral analysis failed"; }
                if (cancelling.load()) return;
                issues.record(file.getFullPathName(), error);
                if (error.isNotEmpty()) ++failed;
                ++done;
            }
        };

        folder.createDirectory();
        std::vector<std::thread> workers;
        workers.reserve(count);
        try
        {
            for (int i = 0; i < count; ++i) workers.emplace_back([&work, i] { prepareAnalysisWorker(i); work(); });
        }
        catch (...) { fatalError = true; }
        for (auto& thread : workers) thread.join();
    }
    catch (...) { fatalError = true; }

    Progress summary;
    summary.cancelled = cancelling.load();
    summary.fatalError = fatalError.load();
    summary.running = false;
    summary.done = done.load();
    summary.total = total.load();
    summary.skipped = skipped.load();
    summary.failed = failed.load();
    summary.bytes = spectrumCacheBytes(folder);
    const std::lock_guard<std::mutex> guard(mutex);
    current.clear();
    summary.clock = lastSummary.clock;
    summary.clock.pause(true);
    lastSummary = summary;
    if (nextFolder != juce::File())
    {
        folder = nextFolder;
        nextFolder = juce::File();
    }
    finished = true;
    running = false;
}
} // namespace sonicator
