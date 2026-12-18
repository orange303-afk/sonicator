#include <catch2/catch_test_macros.hpp>
#include "core/match/MatchedDrag.h"
#include "core/match/MatchBatchService.h"
#include "TestHelpers.h"
#include <atomic>
#include <thread>

using namespace sonicator;

TEST_CASE ("Match off leaves the ordinary drag path alone", "[plugin-match][drag]")
{
    TestDirectory t;
    const auto decision = resolveMatchedDrag (false, 1, true, true,
                                             t.dir.getChildFile ("ready.wav"));
    CHECK (decision.status == MatchedDragDecision::Status::bypass);
    CHECK_FALSE (decision.handled());
    CHECK_FALSE (decision.startsDrag());
    CHECK (decision.file == juce::File());
}

TEST_CASE ("A ready matched result is the file every drag entry point gets",
           "[plugin-match][drag]")
{
    TestDirectory t;
    const auto prepared = t.dir.getChildFile ("prepared.wav");
    prepared.replaceWithText ("audio");
    const auto decision = resolveMatchedDrag (true, 1, true, true, prepared);
    REQUIRE (decision.status == MatchedDragDecision::Status::ready);
    CHECK (decision.startsDrag());
    CHECK (decision.file == prepared);
    CHECK (decision.message.isEmpty());
}

TEST_CASE ("Pending and blocked Match never start a drag", "[plugin-match][drag]")
{
    TestDirectory t;
    auto pending = resolveMatchedDrag (true, 1, true, false, {});
    CHECK (pending.status == MatchedDragDecision::Status::pending);
    CHECK_FALSE (pending.startsDrag());
    CHECK (pending.message.contains ("Preparing"));

    auto batch = resolveMatchedDrag (true, 2, true, true, t.dir.getChildFile ("x.wav"));
    CHECK (batch.status == MatchedDragDecision::Status::blocked);
    CHECK (batch.message == "Select one sample for Match");
    CHECK (batch.file == juce::File());

    auto other = resolveMatchedDrag (true, 1, false, true, t.dir.getChildFile ("x.wav"));
    CHECK (other.status == MatchedDragDecision::Status::blocked);
    CHECK_FALSE (other.startsDrag());

    auto blocked = resolveMatchedDrag (true, 1, true, false, {}, "Host tempo unavailable");
    CHECK (blocked.status == MatchedDragDecision::Status::blocked);
    CHECK (blocked.message == "Host tempo unavailable");

    // A ready flag with a missing file is not a drag either.
    auto missing = resolveMatchedDrag (true, 1, true, true, {});
    CHECK_FALSE (missing.startsDrag());
}

TEST_CASE ("Batch matched drag decision gates on readiness, block reason, and file existence",
           "[plugin-match][drag][batch]")
{
    TestDirectory t;
    const auto a = t.wave ("a.wav");
    const auto b = t.wave ("b.wav");

    const auto off = resolveBatchMatchedDrag (false, true, true, { a.getFullPathName(), b.getFullPathName() });
    CHECK (off.status == BatchMatchedDragDecision::Status::bypass);
    CHECK_FALSE (off.handled());

    const auto blocked = resolveBatchMatchedDrag (true, false, false, {}, "Host tempo unavailable");
    CHECK (blocked.status == BatchMatchedDragDecision::Status::blocked);
    CHECK (blocked.message == "Host tempo unavailable");
    CHECK_FALSE (blocked.startsDrag());

    const auto pending = resolveBatchMatchedDrag (true, true, false, {}, {}, 1, 3);
    CHECK (pending.status == BatchMatchedDragDecision::Status::pending);
    CHECK (pending.message == "Preparing matched batch (1/3)...");
    CHECK_FALSE (pending.startsDrag());

    const auto missingFile = t.dir.getChildFile ("missing.wav");
    const auto missing = resolveBatchMatchedDrag (true, true, true,
                                                  { a.getFullPathName(), missingFile.getFullPathName() });
    CHECK (missing.status == BatchMatchedDragDecision::Status::pending);
    CHECK_FALSE (missing.startsDrag());

    const auto ready = resolveBatchMatchedDrag (true, true, true,
                                                { a.getFullPathName(), b.getFullPathName() });
    REQUIRE (ready.status == BatchMatchedDragDecision::Status::ready);
    CHECK (ready.startsDrag());
    REQUIRE (ready.files.size() == 2);
    CHECK (ready.files[0] == a.getFullPathName());
    CHECK (ready.files[1] == b.getFullPathName());
}

TEST_CASE ("Batch planner handles mixed loops, confirmed one-shots, and explicit blocks",
           "[plugin-match][drag][batch]")
{
    TestDirectory t;
    const auto loopFile = t.wave ("loop.wav", 440.0, 1, 44100 * 4);
    const auto rexFile = t.dir.getChildFile ("beat.rx2");
    rexFile.replaceWithText ("placeholder");
    const auto shotFile = t.wave ("kick.wav", 100.0, 1, 22050);
    const auto bankFile = t.dir.getChildFile ("kit.sf2");
    bankFile.replaceWithText ("bank");

    auto makeRec = [] (int64_t id, const juce::File& file)
    {
        SampleRecord r;
        r.id = id;
        r.filePath = file.getFullPathName();
        r.fileName = file.getFileName();
        return r;
    };

    auto lookup = [&] (const juce::File& file, int64_t& size, int64_t& modified) -> std::optional<MatchSource>
    {
        size = file.getSize();
        modified = file.getLastModificationTime().toMilliseconds();
        if (file == loopFile)
        {
            MatchSource s;
            s.identity = "catalog:1:" + file.getFullPathName();
            s.sourceFrames = 44100 * 4;
            s.sampleRate = 44100.0;
            s.channels = 1;
            s.structure = MatchStructure::loop;
            s.bpm = 120.0;
            s.bpmState = MetadataState::known;
            s.keyTonic = 9;
            s.keyMode = "minor";
            s.keyState = MetadataState::known;
            return s;
        }
        if (file == rexFile)
        {
            MatchSource s;
            s.identity = "catalog:2:" + file.getFullPathName();
            s.sourceFrames = 44100 * 4;
            s.sampleRate = 44100.0;
            s.channels = 2;
            s.structure = MatchStructure::rexLoop;
            s.bpm = 120.0;
            s.bpmState = MetadataState::known;
            return s;
        }
        if (file == shotFile)
        {
            MatchSource s;
            s.identity = "catalog:3:" + file.getFullPathName();
            s.sourceFrames = 22050;
            s.sampleRate = 44100.0;
            s.channels = 1;
            s.structure = MatchStructure::oneShot;
            return s;
        }
        return std::nullopt;
    };

    PluginMatchPreferences bpmPrefs;
    bpmPrefs.matchBpm = true;
    const plugin::HostTempoValue validTempo { true, 128.0, 1 };

    // Loop + REX2 + confirmed one-shot -> 2 transforms + 1 passthrough in selection order.
    const auto mixed = planMatchBatch ({ makeRec (1, loopFile), makeRec (2, rexFile), makeRec (3, shotFile) },
                                       bpmPrefs, validTempo, lookup);
    CHECK_FALSE (mixed.blocked);
    CHECK (mixed.transformCount == 2);
    CHECK (mixed.passthroughCount == 1);
    REQUIRE (mixed.items.size() == 3);
    CHECK (mixed.items[0].kind == MatchBatchItem::Kind::transform);
    CHECK (mixed.items[1].kind == MatchBatchItem::Kind::transform);
    CHECK (mixed.items[2].kind == MatchBatchItem::Kind::passthrough);
    CHECK (mixed.items[2].sourceFile == shotFile);

    // Unsupported item blocks the whole batch explicitly.
    const auto withBank = planMatchBatch ({ makeRec (1, loopFile), makeRec (4, bankFile) },
                                          bpmPrefs, validTempo, lookup);
    CHECK (withBank.blocked);
    CHECK (withBank.blockReason.contains ("kit.sf2"));
    CHECK (withBank.blockReason.contains ("Unsupported"));

    // Invalid host tempo blocks loops cleanly.
    const auto noTempo = planMatchBatch ({ makeRec (1, loopFile), makeRec (2, rexFile) },
                                         bpmPrefs, plugin::HostTempoValue {}, lookup);
    CHECK (noTempo.blocked);
    CHECK (noTempo.blockReason == "Host tempo unavailable");

    // Unknown structure under Match BPM is never passed through silently.
    auto unknownLookup = [&] (const juce::File& file, int64_t& size, int64_t& modified) -> std::optional<MatchSource>
    {
        auto s = lookup (file, size, modified);
        if (s.has_value() && file == loopFile) s->structure = MatchStructure::unknown;
        return s;
    };
    const auto unknownBatch = planMatchBatch ({ makeRec (1, loopFile), makeRec (2, rexFile) },
                                              bpmPrefs, validTempo, unknownLookup);
    CHECK (unknownBatch.blocked);
    CHECK (unknownBatch.blockReason.contains ("structure unknown"));
}

TEST_CASE ("MatchBatchService prepares ordered files, caches hits, and cancels/fails cleanly",
           "[plugin-match][drag][batch]")
{
    TestDirectory t;
    const auto a = t.wave ("one.wav", 440.0, 1, 44100 * 2);
    const auto b = t.wave ("two.wav", 330.0, 1, 44100 * 2);
    const auto exportRoot = t.dir.getChildFile ("exports");

    auto makeItem = [&] (int id, const juce::File& f)
    {
        MatchSource s;
        s.identity = "catalog:" + juce::String (id) + ":" + f.getFullPathName();
        s.sourceFrames = 44100 * 2;
        s.sampleRate = 44100.0;
        s.channels = 1;
        s.structure = MatchStructure::loop;
        s.bpm = 120.0;
        s.bpmState = MetadataState::known;
        PluginMatchPreferences prefs;
        prefs.matchBpm = true;
        const auto plan = resolveMatch (s, prefs, plugin::HostTempoValue { true, 128.0, 1 });
        MatchBatchItem item;
        item.kind = MatchBatchItem::Kind::transform;
        item.sourceFile = f;
        item.source = s;
        item.plan = plan;
        item.sourceSize = f.getSize();
        item.sourceModified = f.getLastModificationTime().toMilliseconds();
        item.key = makeMatchResultKey (s, plan, item.sourceSize, item.sourceModified);
        return item;
    };

    const auto itemA = makeItem (1, a);
    const auto itemB = makeItem (2, b);

    MatchBatchService service;
    MatchBatchRequest req;
    req.batchKey = "batch-test-1";
    req.exportRoot = exportRoot;
    req.items = { itemA, itemB };
    service.submit (req);
    REQUIRE (service.waitUntilFinished (10000));
    const auto state = service.poll();
    REQUIRE (state.status == MatchBatchService::Status::ready);
    REQUIRE (state.files.size() == 2);
    CHECK (juce::File (state.files[0]).existsAsFile());
    CHECK (juce::File (state.files[1]).existsAsFile());
    CHECK (juce::File (state.files[0]).getFileName().contains ("one"));
    CHECK (juce::File (state.files[1]).getFileName().contains ("two"));

    // Plan cache check resolves both files without another render.
    MatchBatchPlan cachedPlan;
    cachedPlan.batchKey = "batch-test-1";
    cachedPlan.items = { itemA, itemB };
    cachedPlan.transformCount = 2;
    juce::StringArray cachedFiles;
    REQUIRE (tryResolveCachedBatch (cachedPlan, exportRoot, cachedFiles));
    CHECK (cachedFiles == state.files);

    // Failure on second item must never publish partial Ready.
    std::atomic<int> calls { 0 };
    MatchBatchService failingService ([&] (const MatchRenderRequest&, CancelCheck) -> MatchRenderResult
    {
        if (++calls == 1)
        {
            MatchRenderResult ok;
            ok.success = true;
            ok.file = a;
            return ok;
        }
        MatchRenderResult fail;
        fail.success = false;
        fail.error = "Disk full";
        return fail;
    });
    MatchBatchRequest failReq;
    failReq.batchKey = "batch-fail";
    failReq.exportRoot = exportRoot;
    failReq.items = { itemA, itemB };
    failingService.submit (failReq);
    REQUIRE (failingService.waitUntilFinished (5000));
    const auto failState = failingService.poll();
    CHECK (failState.status == MatchBatchService::Status::failed);
    CHECK (failState.files.isEmpty());
    CHECK (failState.error.contains ("Disk full"));

    // Latest-wins supersedes an in-flight batch.
    std::atomic<int> entered { 0 };
    MatchBatchService cancelService ([&] (const MatchRenderRequest& r, CancelCheck cancel) -> MatchRenderResult
    {
        ++entered;
        for (int i = 0; i < 100 && ! cancel(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        if (cancel())
        {
            MatchRenderResult c;
            c.cancelled = true;
            return c;
        }
        MatchRenderResult ok;
        ok.success = true;
        ok.file = r.sourceFile;
        return ok;
    });
    MatchBatchRequest firstReq = req;
    firstReq.batchKey = "first-batch";
    cancelService.submit (firstReq);
    for (int i = 0; i < 40 && entered.load() == 0; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    MatchBatchRequest secondReq;
    secondReq.batchKey = "second-batch";
    secondReq.exportRoot = exportRoot;
    secondReq.items = { itemB };
    cancelService.submit (secondReq);
    REQUIRE (cancelService.waitUntilFinished (5000));
    const auto latest = cancelService.poll();
    CHECK (latest.status == MatchBatchService::Status::ready);
    CHECK (latest.batchKey == "second-batch");
    REQUIRE (latest.files.size() == 1);
}
