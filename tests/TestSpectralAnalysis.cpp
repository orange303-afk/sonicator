#include "core/settings/AppSettings.h"
#include "core/spectral/OverviewParams.h"
#include <catch2/catch_test_macros.hpp>
#include "core/spectral/SpectralAnalysisService.h"
#include "TestHelpers.h"
#include "core/database/SampleRepository.h"

using namespace sonicator;

namespace
{
struct CacheFolderScope
{
    explicit CacheFolderScope(const juce::File& folder) { setSpectrumCacheFolderForTest(folder); }
    ~CacheFolderScope() { setSpectrumCacheFolderForTest({}); }
};
} // namespace

TEST_CASE("Spectral analysis caches every file and skips a fresh one", "[spectral][analysis]")
{
    TestDirectory t;
    CacheFolderScope scope(t.dir.getChildFile("spectra"));
    const auto a = t.wave("a.wav", 440.0, 1, 22050);
    const auto b = t.wave("b.wav", 880.0, 1, 22050);
    SpectralAnalysisService service;

    service.start({ a, b });
    REQUIRE(pumpUntil([&] { return ! service.isRunning(); }, 30000));
    SpectralAnalysisService::Progress summary;
    REQUIRE(service.takeFinished(summary));
    REQUIRE(summary.total == 2);
    REQUIRE(summary.done == 2);
    REQUIRE(summary.failed == 0);
    REQUIRE(spectrumCacheIsFresh(a));
    REQUIRE(spectrumCacheIsFresh(b));

    service.start({ a, b });
    REQUIRE(pumpUntil([&] { return ! service.isRunning(); }, 30000));
    REQUIRE(service.takeFinished(summary));
    REQUIRE(summary.skipped == 2);
    REQUIRE(summary.failed == 0);
}

TEST_CASE("A file that cannot be read counts as failed, not as cached", "[spectral][analysis]")
{
    TestDirectory t;
    CacheFolderScope scope(t.dir.getChildFile("spectra"));
    const auto good = t.wave("good.wav", 440.0, 1, 22050);
    const auto missing = t.dir.getChildFile("missing.wav");
    SpectralAnalysisService service;
    service.start({ good, missing });
    REQUIRE(pumpUntil([&] { return ! service.isRunning(); }, 30000));
    SpectralAnalysisService::Progress summary;
    REQUIRE(service.takeFinished(summary));
    REQUIRE(summary.failed == 1);
    REQUIRE(spectrumCacheIsFresh(good));
    REQUIRE_FALSE(spectrumCacheIsFresh(missing));
    REQUIRE(service.issues.count() == 1);
    CHECK(service.issues.list().front().path == missing.getFullPathName());
    const auto newCache = t.dir.getChildFile("new-cache");
    service.setCacheFolder(newCache);
    t.wave("missing.wav");
    REQUIRE(service.retryFailed());
    REQUIRE(pumpUntil([&] { return ! service.isRunning(); }, 30000));
    REQUIRE(service.takeFinished(summary));
    CHECK(summary.total == 1);
    CHECK(summary.failed == 0);
    CHECK(service.issues.count() == 0);
    CHECK_FALSE(spectrumCacheIsFresh(missing));
    CHECK(spectrumCacheIsFresh(missing, newCache));
    CHECK_FALSE(service.retryFailed());
}

TEST_CASE("Spectral space preflight waits for a decision and skips fresh cache hits", "[spectral][analysis-load]")
{
    TestDirectory t;
    CacheFolderScope scope(t.dir.getChildFile("cache"));
    const auto file = t.wave("kick.wav");
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    SampleRecord row;
    row.filePath = file.getFullPathName();
    row.duration = 0.5;
    repo.upsert(row);
    SpectralAnalysisService service;
    service.configure(1, catalog, 1024);
    service.start({file});
    std::shared_ptr<SpectralAnalysisService::SpaceWarning> prompt;
    REQUIRE(pumpUntil([&] { if (!prompt) prompt = service.takeWarning(); return prompt != nullptr; }));
    CHECK(prompt->estimate == 524288);
    CHECK(prompt->exceedsLimit());
    CHECK_FALSE(service.takeWarning());
    CHECK_FALSE(spectrumCacheIsFresh(file));
    SECTION("cancel from the progress bar") { service.cancel(); }
    SECTION("decline") { prompt->answer(false); }
    SECTION("continue and then retry the warm cache")
    {
        prompt->answer(true);
        REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
        REQUIRE(spectrumCacheIsFresh(file));
        service.start({file});
        REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
        CHECK(service.progress().skipped == 1);
        CHECK_FALSE(service.takeWarning());
        return;
    }
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
    CHECK(service.progress().cancelled);
    CHECK_FALSE(spectrumCacheIsFresh(file));
}

TEST_CASE("Disk shortage and cache eviction are independent", "[spectral][analysis-load]")
{
    SpectralAnalysisService::SpaceWarning warning;
    warning.estimate = 100;
    warning.limit = 200;
    warning.free = 99;
    CHECK(warning.exceedsDisk());
    CHECK_FALSE(warning.exceedsLimit());
    warning.free = 100;
    warning.used = 100;
    CHECK_FALSE(warning.exceedsDisk());
    CHECK_FALSE(warning.exceedsLimit());
    warning.used = 101;
    CHECK(warning.exceedsLimit());
    warning.free = -1;
    CHECK_FALSE(warning.exceedsDisk());
}

TEST_CASE("Spectral queue cancellation and loader failures are distinct", "[spectral][scan]")
{
    TestDirectory t;
    SpectralAnalysisService service(t.dir.getChildFile("cache"));
    service.startLoading([](const auto& cancel)
    {
        while (!cancel()) juce::Thread::sleep(1);
        return std::vector<juce::File>{};
    });
    service.cancel();
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
    SpectralAnalysisService::Progress summary;
    REQUIRE(service.takeFinished(summary));
    CHECK(summary.cancelled);
    CHECK_FALSE(summary.fatalError);
    service.startLoading([](const auto&) -> std::vector<juce::File> { throw std::runtime_error("offline"); });
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
    REQUIRE(service.takeFinished(summary));
    CHECK_FALSE(summary.cancelled);
    CHECK(summary.fatalError);
}

TEST_CASE("Relocation returns while the spectral worker is blocked", "[spectral][p2]")
{
    TestDirectory t;
    juce::WaitableEvent entered, release;
    SpectralAnalysisService service(t.dir.getChildFile("old"));
    service.startLoading([&](const auto&)
    {
        entered.signal();
        release.wait(1000);
        return std::vector<juce::File>{};
    });
    REQUIRE(entered.wait(3000));
    const auto next = t.dir.getChildFile("new");
    const auto start = juce::Time::getMillisecondCounterHiRes();
    service.setCacheFolder(next);
    const auto elapsed = juce::Time::getMillisecondCounterHiRes() - start;
    std::printf("Relocation UI: %.2f ms\n", elapsed);
    CHECK(elapsed < 250);
    auto tick = std::make_shared<bool>(false);
    juce::Timer::callAfterDelay(10, [tick] { *tick = true; });
    REQUIRE(pumpUntil([&] { return *tick; }));
    CHECK(service.isRunning());
    release.signal();
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
    const auto file = t.wave();
    service.start({file});
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
    CHECK(spectrumCacheIsFresh(file, next));
}

TEST_CASE("Alternating cache hits cannot hide misses from space preflight", "[spectral][p2]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    const auto hit = t.wave();
    SpectralAnalysisService service(t.dir.getChildFile("cache"));
    service.start({hit});
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
    std::vector<juce::File> queue;
    for (int i = 0; i < 128; ++i)
    {
        queue.push_back(hit);
        queue.push_back(t.wave(juce::String(i) + ".wav", 220, 1, 200));
    }
    service.configure(1, catalog, 1);
    service.start(queue);
    std::shared_ptr<SpectralAnalysisService::SpaceWarning> prompt;
    REQUIRE(pumpUntil([&] { if (!prompt) prompt = service.takeWarning(); return prompt || !service.isRunning(); }, 15000));
    REQUIRE(prompt);
    CHECK(prompt->estimate == 128LL * 2 * overviewParams(5.0).columns * overviewParams(5.0).rows);
    service.cancel();
    REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
}

TEST_CASE("Spectral cancellation and retry respect each analysis load", "[spectral][analysis-load][p2]")
{
    using Load = AppSettings::Load;
    for (const auto load : { Load::Eco, Load::Balanced, Load::Performance, Load::Custom, Load::Unlimited })
    {
        CAPTURE((int)load);
        TestDirectory t;
        AppSettings settings;
        settings.analysisLoad = load;
        settings.customWorkers = 3;
        juce::WaitableEvent entered;
        SpectralAnalysisService service(t.dir.getChildFile("cache"));
        service.configure(settings.analysisWorkers(), {}, 0);
        service.startLoading([&](const auto& stop)
        {
            entered.signal();
            while (!stop()) juce::Thread::sleep(1);
            return std::vector<juce::File>{};
        });
        REQUIRE(entered.wait(3000));
        service.cancel();
        REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
        REQUIRE(service.progress().cancelled);
        const auto missing = t.dir.getChildFile("retry.wav");
        service.start({t.wave("ok.wav"), missing});
        REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
        REQUIRE(service.issues.count() == 1);
        t.wave("retry.wav");
        REQUIRE(service.retryFailed());
        REQUIRE(pumpUntil([&] { return !service.isRunning(); }));
        CHECK(service.progress().total == 1);
        CHECK(service.progress().failed == 0);
        CHECK(service.issues.count() == 0);
    }
}
