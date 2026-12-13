#include <catch2/catch_test_macros.hpp>
#include "core/jobs/JobCoordinator.h"
#include <vector>

TEST_CASE("JobCoordinator enforces write/normalize locks and busy snapshot", "[jobs]")
{
    sonicator::JobCoordinator coordinator;
    bool indexRunning = false, indexPaused = false;
    bool smartRunning = false, smartPaused = false;
    bool splitRunning = false;
    bool batchRunning = false;
    bool vectorRunning = false;
    bool folderGenreRunning = false;

    coordinator.registerJob({
        sonicator::JobId::Indexing, "Indexing",
        [&] { return indexRunning; }, [&] { return indexPaused; }, nullptr,
        [&](bool p) { indexPaused = p; }, [&] { indexRunning = false; },
        true, true, true, true, true
    });
    coordinator.registerJob({
        sonicator::JobId::SmartAnalysis, "SmartAnalysis",
        [&] { return smartRunning; }, [&] { return smartPaused; }, nullptr,
        [&](bool p) { smartPaused = p; }, [&] { smartRunning = false; },
        true, true, true, true, true
    });
    coordinator.registerJob({
        sonicator::JobId::Split, "Split",
        [&] { return splitRunning; }, nullptr, nullptr, nullptr, nullptr,
        false, true, true, true, false
    });
    coordinator.registerJob({
        sonicator::JobId::Batch, "Batch",
        [&] { return batchRunning; }, nullptr, nullptr, nullptr, nullptr,
        false, false, true, false, false
    });
    coordinator.registerJob({
        sonicator::JobId::LibraryVectors, "LibraryVectors",
        [&] { return vectorRunning; }, nullptr, nullptr, nullptr, nullptr,
        false, false, true, true, false
    });
    coordinator.registerJob({
        sonicator::JobId::FolderGenre, "FolderGenre",
        [&] { return folderGenreRunning; }, nullptr, nullptr, nullptr, nullptr,
        false, true, true, false, false
    });

    SECTION("analysisBlocks respects pauseIsEnough and blockingAnalysisJob")
    {
        REQUIRE_FALSE(coordinator.analysisBlocks(false));
        REQUIRE_FALSE(coordinator.analysisBlocks(true));
        REQUIRE_FALSE(coordinator.blockingAnalysisJob(false).has_value());

        indexRunning = true;
        REQUIRE(coordinator.analysisBlocks(false));
        REQUIRE(coordinator.analysisBlocks(true));
        REQUIRE(coordinator.blockingAnalysisJob(true) == sonicator::JobId::Indexing);

        coordinator.pauseAnalysis(sonicator::JobId::Indexing);
        REQUIRE(indexPaused);
        REQUIRE(coordinator.analysisBlocks(false));
        REQUIRE_FALSE(coordinator.analysisBlocks(true));

        indexRunning = false; indexPaused = false;
        smartRunning = true;
        REQUIRE(coordinator.blockingAnalysisJob(false) == sonicator::JobId::SmartAnalysis);
    }

    SECTION("normalizeJobIdle ignores vector description but blocks on writers/analyzers")
    {
        REQUIRE(coordinator.normalizeJobIdle());
        vectorRunning = true;
        REQUIRE(coordinator.normalizeJobIdle());
        splitRunning = true;
        REQUIRE_FALSE(coordinator.normalizeJobIdle());
        splitRunning = false;
        folderGenreRunning = true;
        REQUIRE_FALSE(coordinator.normalizeJobIdle());
    }

    SECTION("busySnapshot disables pause during split and cancel during batch")
    {
        indexRunning = true;
        auto snap = coordinator.busySnapshot();
        REQUIRE(snap.anyBusy);
        REQUIRE(snap.anyPausable);
        REQUIRE(snap.anyCancellable);

        splitRunning = true;
        snap = coordinator.busySnapshot();
        REQUIRE_FALSE(snap.anyPausable);

        splitRunning = false;
        batchRunning = true;
        snap = coordinator.busySnapshot();
        REQUIRE_FALSE(snap.anyCancellable);
    }
}

TEST_CASE("JobCoordinator multi-step pipeline handles completion, skip, and cancellation", "[jobs]")
{
    sonicator::JobCoordinator coordinator;
    std::vector<int> trace;
    bool step1Running = false, step2Running = false, step3Running = false;
    bool step2Cancelled = false;
    bool completed = false, completedCancelled = false;

    std::vector<sonicator::PipelineStep> steps;
    steps.push_back({
        "index",
        [&] { trace.push_back(1); step1Running = true; return true; },
        [&] { return step1Running; },
        [] { return false; },
        {}
    });
    steps.push_back({
        "smart",
        [&] { trace.push_back(2); step2Running = true; return true; },
        [&] { return step2Running; },
        [&] { return step2Cancelled; },
        [&] { trace.push_back(-2); }
    });
    steps.push_back({
        "spectra",
        [&] { trace.push_back(3); step3Running = true; return true; },
        [&] { return step3Running; },
        [] { return false; },
        {}
    });

    SECTION("Normal 3-stage completion")
    {
        REQUIRE(coordinator.startPipeline(steps, [&](bool c) { completed = true; completedCancelled = c; }));
        REQUIRE(coordinator.pipelineRunning());
        coordinator.pollPipeline();
        REQUIRE(trace == std::vector<int>{ 1 });

        step1Running = false;
        coordinator.pollPipeline();
        REQUIRE(trace == std::vector<int>{ 1, 2 });

        step2Running = false;
        coordinator.pollPipeline();
        REQUIRE(trace == std::vector<int>{ 1, 2, 3 });

        step3Running = false;
        coordinator.pollPipeline();
        REQUIRE_FALSE(coordinator.pipelineRunning());
        REQUIRE(completed);
        REQUIRE_FALSE(completedCancelled);
    }

    SECTION("Cancellation at step 2 stops step 3")
    {
        REQUIRE(coordinator.startPipeline(steps, [&](bool c) { completed = true; completedCancelled = c; }));
        step1Running = false;
        coordinator.pollPipeline();
        step2Cancelled = true;
        step2Running = false;
        coordinator.pollPipeline();
        REQUIRE_FALSE(coordinator.pipelineRunning());
        REQUIRE(completed);
        REQUIRE(completedCancelled);
        REQUIRE(trace == std::vector<int>{ 1, 2 });
    }

    SECTION("Step returning false from start skips cleanly to next step")
    {
        steps[1].start = [&] { trace.push_back(20); return false; };
        REQUIRE(coordinator.startPipeline(steps, [&](bool c) { completed = true; completedCancelled = c; }));
        step1Running = false;
        coordinator.pollPipeline();
        REQUIRE(trace == std::vector<int>{ 1, 20, -2, 3 });
        step3Running = false;
        coordinator.pollPipeline();
        REQUIRE(completed);
        REQUIRE_FALSE(completedCancelled);
    }
}
