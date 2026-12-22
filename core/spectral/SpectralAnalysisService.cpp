#include "SpectralAnalysisService.h"
#include "OverviewParams.h"
#include "core/audio/SonicatorFormats.h"
#include <algorithm>

namespace sonicator
{
namespace
{
// Two workers keep a large selection moving without turning the machine into a space heater.
constexpr int workerCount = 2;

SpectrogramGrid buildOverview(const juce::File& file, const std::atomic<bool>& cancel, ScanIssues::Watch& watch)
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
                              reader->lengthInSamples, params, [&cancel] { return cancel.load(); });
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
    if (worker.joinable()) worker.join();
    std::lock_guard lock(mutex);
    folder = std::move(target);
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

void SpectralAnalysisService::cancel()
{
    cancelling = true;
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
    p.bytes = spectrumCacheBytes(folder);
    const std::lock_guard<std::mutex> guard(mutex);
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
        std::atomic<size_t> next { 0 };
        const auto work = [this, &files, &next]
        {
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
                            return buildOverview(file, cancelling, watch);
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
        const int count = juce::jlimit(1, workerCount, (int)files.size());
        workers.reserve(count);
        try
        {
            for (int i = 0; i < count; ++i) workers.emplace_back(work);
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
    finished = true;
    running = false;
}
} // namespace sonicator
