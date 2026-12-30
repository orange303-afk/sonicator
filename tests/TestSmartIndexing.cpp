#include "core/dsp/FeatureExtractorV2.h"
#include <juce_cryptography/juce_cryptography.h>
#include "core/dsp/AnalysisHandoff.h"
#include "core/indexing/IndexingService.h"
#include <cstdio>
#include "core/settings/AppSettings.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/interfaces/catch_interfaces_config.hpp>
#include <catch2/internal/catch_context.hpp>
#include "core/smart/SmartAnalysisService.h"
#include "core/smart/SmartResolver.h"
#include "core/smart/RhythmCandidates.h"
#include "TestHelpers.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
using namespace sonicator;
namespace {
struct Bytes
{
    std::vector<juce::uint8> v;
    void ascii(const juce::String& s) { v.insert(v.end(), s.toRawUTF8(), s.toRawUTF8() + s.getNumBytesAsUTF8()); }
    void u16le(juce::uint16 x) { v.push_back(x & 0xff); v.push_back(x >> 8); }
    void u32le(juce::uint32 x) { for (int i = 0; i < 4; ++i) v.push_back((x >> (8 * i)) & 0xff); }
    void f32le(float x) { juce::uint32 b; std::memcpy(&b, &x, 4); u32le(b); }
    void f64(double x) { juce::uint64 b; std::memcpy(&b, &x, 8); for (int i = 0; i < 8; ++i) v.push_back((b >> (8 * i)) & 0xff); }
};
void chunk(Bytes& out, const char* id, Bytes payload)
{
    out.ascii(id); out.u32le((juce::uint32) payload.v.size());
    out.v.insert(out.v.end(), payload.v.begin(), payload.v.end());
    if (payload.v.size() & 1) out.v.push_back(0);
}
juce::File writeAcidWav(TestDirectory& t, const juce::String& name, float tempo)
{
    Bytes fmt; fmt.u16le(1); fmt.u16le(1); fmt.u32le(44100); fmt.u32le(88200); fmt.u16le(2); fmt.u16le(16);
    Bytes data; data.v.resize(4000, 0);
    Bytes acid; acid.u32le(0); acid.u16le(60); acid.u16le(0); acid.u32le(0);
    acid.u32le(8); acid.u16le(4); acid.u16le(4); acid.f32le(tempo);
    Bytes body; chunk(body, "fmt ", fmt); chunk(body, "data", data); chunk(body, "acid", acid);
    Bytes file; file.ascii("RIFF"); file.u32le((juce::uint32) body.v.size() + 4); file.ascii("WAVE");
    file.v.insert(file.v.end(), body.v.begin(), body.v.end());
    auto path = t.dir.getChildFile(name);
    path.replaceWithData(file.v.data(), file.v.size());
    return path;
}
juce::File writeAsd(TestDirectory& t, const juce::String& name, double seconds)
{
    Bytes b;
    auto marker = [&](int index, double s, double beats)
    {
        b.ascii("WarpMarker"); b.u32le((juce::uint32) index); b.f64(s); b.f64(beats);
    };
    marker(0, 0.0, 0.0);
    marker(1, seconds, seconds * 2.0); // 120 BPM
    Bytes file;
    file.v.push_back(6); file.v.push_back('I'); file.u16le(3); file.u32le(0); file.u32le(1); file.u16le(0);
    file.u32le(12345); file.ascii("SampleData");
    file.v.insert(file.v.end(), b.v.begin(), b.v.end());
    auto path = t.dir.getChildFile(name);
    path.replaceWithData(file.v.data(), file.v.size());
    return path;
}
SampleRecord recordFor(const juce::File& file)
{
    SampleRecord r;
    r.filePath = file.getFullPathName(); r.fileName = file.getFileName();
    r.fileSize = file.getSize(); r.dateModified = file.getLastModificationTime().toMilliseconds();
    r.fileHash = "h"; r.version = basicFeaturesVersion;
    return r;
}
}
TEST_CASE("The service collects name, WAV and ASD candidates for one file", "[smart][service]")
{
    TestDirectory t;
    auto wav = writeAcidWav(t, "kick_128bpm.wav", 120.0f);
    auto asd = writeAsd(t, "kick_128bpm.wav.asd", 2.0);
    REQUIRE(asd.existsAsFile());
    auto record = recordFor(wav);
    auto candidates = SmartAnalysisService::collectCandidates(record);
    auto result = resolveSmart(candidates);
    REQUIRE(result.bpmState == SmartState::Conflicting);
    REQUIRE(result.bpm == Catch::Approx(120.0)); // ACID outranks the file name
    REQUIRE(result.explanation.contains("filename=128"));
    REQUIRE(result.explanation.contains("asd_warp=120"));
}
TEST_CASE("The background job stores results and inputs for every sample", "[smart][service]")
{
    TestDirectory t;
    auto wav = writeAcidWav(t, "bass_90bpm.wav", 140.0f);
    Database db(t.dir.getChildFile("smart.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto id = repo.upsert(recordFor(wav));
    REQUIRE(repo.samplesNeedingSmartAnalysis(0, 10).size() == 1);
    SmartAnalysisService service(repo);
    REQUIRE(service.start());
    REQUIRE(service.waitUntilFinished(10000));
    const auto progress = service.progress();
    REQUIRE(progress.processed == 1);
    REQUIRE(progress.failed == 0);
    auto result = repo.smartResult(id);
    REQUIRE(result.has_value());
    REQUIRE(result->hasBpm);
    REQUIRE(result->bpm == Catch::Approx(140.0));
    REQUIRE(result->bpmState == SmartState::Conflicting);
    REQUIRE(repo.samplesNeedingSmartAnalysis(0, 10).empty());
    auto inputs = repo.smartInputs(id);
    REQUIRE(inputs.size() == 1);
    REQUIRE(inputs.front().kind == "audio");
}
TEST_CASE("A changed sidecar is detected and refreshSample rewrites the result", "[smart][service]")
{
    TestDirectory t;
    auto wav = writeAcidWav(t, "loop.wav", 120.0f);
    auto asd = writeAsd(t, "loop.wav.asd", 2.0);
    Database db(t.dir.getChildFile("smart-refresh.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto id = repo.upsert(recordFor(wav));
    SmartAnalysisService service(repo);
    REQUIRE(service.refreshSample(id));
    auto stored = repo.smartInputs(id);
    REQUIRE(stored.size() == 2);
    auto current = SmartAnalysisService::currentInputs(*repo.findById(id));
    REQUIRE_FALSE(SmartAnalysisService::inputsDiffer(stored, current));
    // Append bytes: the sidecar changed even though the audio did not.
    asd.appendData("\0\0\0\0", 4);
    auto changed = SmartAnalysisService::currentInputs(*repo.findById(id));
    REQUIRE(SmartAnalysisService::inputsDiffer(stored, changed));
    REQUIRE(service.refreshSample(id));
    REQUIRE_FALSE(SmartAnalysisService::inputsDiffer(repo.smartInputs(id),
                                                     SmartAnalysisService::currentInputs(*repo.findById(id))));
}
TEST_CASE("Reanalysed audio invalidates the stored smart result but keeps overrides", "[smart][service]")
{
    TestDirectory t;
    auto wav = writeAcidWav(t, "snare.wav", 100.0f);
    Database db(t.dir.getChildFile("smart-invalidate.sqlite"));
    SampleRepository repo(db); repo.createTables();
    auto record = recordFor(wav);
    const auto id = repo.upsert(record);
    SmartAnalysisService service(repo);
    REQUIRE(service.refreshSample(id));
    REQUIRE(repo.smartResult(id).has_value());
    SmartOverride overrideValue; overrideValue.numericValue = 90.0;
    repo.setSmartOverride(id, SmartField::Bpm, overrideValue);
    record.duration = 1.0;
    repo.upsert(record);
    // The previous completed generation is retained but marked stale; it is never presented as
    // current, and a manual override is untouched by the invalidation.
    auto stale = repo.smartResult(id);
    REQUIRE(stale.has_value());
    REQUIRE(stale->pipelineState == SmartPipelineState::Stale);
    REQUIRE(stale->bpm == Catch::Approx(90.0)); // the manual override is still effective
    REQUIRE(repo.smartOverrides(id).count(SmartField::Bpm) == 1);
}
TEST_CASE("Folder smart analysis covers the subtree only and keeps measured features", "[smart][folders]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("lib/Drums");
    const auto fileA = t.wave("lib/Drums/kick 120bpm.wav");
    const auto fileB = t.wave("lib/Drums/deep/snare.wav");
    const auto outside = t.wave("lib/Other/pad.wav");
    Database db(t.dir.getChildFile("smart-folder.sqlite")); SampleRepository repo(db); repo.createTables();
    auto add = [&](const juce::File& f)
    {
        SampleRecord r; r.filePath = f.getFullPathName(); r.fileName = f.getFileName();
        r.fileHash = "measured-" + f.getFileName(); r.duration = 1.25;
        r.version = basicFeaturesVersion;
        return repo.upsert(r);
    };
    const auto idA = add(fileA), idB = add(fileB), idOutside = add(outside);
    const auto keep = repo.createTag("Keep", 0xff445566);
    REQUIRE(repo.assignTag({ idA }, keep) == 1);
    repo.setStarred({ idA }, true);
    SmartAnalysisService smart(repo);
    REQUIRE(smart.startFolder(folder.getFullPathName()));
    REQUIRE(smart.waitUntilFinished(15000));
    const auto p = smart.progress();
    REQUIRE(p.processed == 2);
    REQUIRE(p.total == 2);
    REQUIRE(repo.smartResult(idA).has_value());
    REQUIRE(repo.smartResult(idB).has_value());
    REQUIRE_FALSE(repo.smartResult(idOutside).has_value());
    REQUIRE(repo.smartResult(idA)->bpm == Catch::Approx(120.0));
    // Smart analysis never rewrites measured features or the content hash.
    const auto stored = repo.findById(idA);
    REQUIRE(stored->duration == Catch::Approx(1.25));
    REQUIRE(stored->fileHash == "measured-kick 120bpm.wav");
    REQUIRE(stored->version == basicFeaturesVersion);
    REQUIRE(stored->starred);
    REQUIRE(repo.tagsForSample(idA).size() == 1);
    const auto revision = repo.smartRevision(idA);
    REQUIRE(smart.startFolder(folder.getFullPathName()));
    REQUIRE(smart.waitUntilFinished(15000));
    CHECK(smart.progress().processed == 2);
    CHECK(smart.progress().reused == 0);
    CHECK(repo.smartRevision(idA) == revision + 1);
}
TEST_CASE("Folder analysis of an empty subtree completes with no work", "[smart][folders][empty]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("smart-empty.sqlite")); SampleRepository repo(db); repo.createTables();
    SmartAnalysisService smart(repo);
    REQUIRE(smart.startFolder(t.dir.getChildFile("lib/none").getFullPathName()));
    REQUIRE(smart.waitUntilFinished(10000));
    REQUIRE(smart.progress().processed == 0);
    REQUIRE(smart.progress().stage == SmartStage::Complete);
}

namespace {
juce::File writeClickLoop(TestDirectory& t, const juce::String& name, double bpm, double seconds)
{
    juce::AudioBuffer<float> audio(1, (int) std::llround(seconds * 44100.0));
    audio.clear();
    const double interval = 60.0 / bpm;
    for (double time = 0.05; time < seconds; time += interval)
    {
        const int start = (int) std::llround(time * 44100.0);
        for (int i = 0; i < 1058 && start + i < audio.getNumSamples(); ++i)
        {
            const double x = (double) i / 44100.0;
            audio.addSample(0, start + i,
                            (float) (0.8 * std::exp(-x / 0.03)
                                     * std::sin(2.0 * juce::MathConstants<double>::pi * 1200.0 * x)));
        }
    }
    const auto file = t.dir.getChildFile(name);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> stream(file.createOutputStream());
    if (stream == nullptr) return file;
    auto* writer = wav.createWriterFor(stream.get(), 44100.0, 1, 16, {}, 0);
    if (writer == nullptr) return file;
    stream.release();
    writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples());
    delete writer;
    return file;
}
} // namespace

TEST_CASE("A rhythmic WAV gets DSP structure and tempo through the smart pipeline",
          "[smart][service][dsp]")
{
    TestDirectory t;
    auto wav = writeClickLoop(t, "drum_pattern.wav", 120.0, 4.0);
    REQUIRE(wav.getSize() > 0);
    auto candidates = SmartAnalysisService::collectCandidates(recordFor(wav));
    auto result = resolveSmart(candidates);
    REQUIRE(result.structureSource == "dsp");
    REQUIRE(result.structure == "loop");
    REQUIRE(result.structureState == SmartState::Resolved);
    REQUIRE(result.hasBpm);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.02));
    REQUIRE(result.bpmSource == "dsp");
    REQUIRE(result.bpmState == SmartState::Resolved);
    REQUIRE(result.explanation.contains("confidence"));
}
TEST_CASE("A one-shot WAV gets a structure but no DSP tempo", "[smart][service][dsp]")
{
    TestDirectory t;
    auto wav = t.dir.getChildFile("kick_hit.wav");
    juce::AudioBuffer<float> audio(1, 2 * 44100);
    audio.clear();
    for (int i = 0; i < 2205; ++i)
    {
        const double x = (double) i / 44100.0;
        audio.setSample(0, 4410 + i,
                        (float) (0.8 * std::exp(-x / 0.03)
                                 * std::sin(2.0 * juce::MathConstants<double>::pi * 900.0 * x)));
    }
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::FileOutputStream> out(wav.createOutputStream());
    REQUIRE(out != nullptr);
    auto* writer = wavFormat.createWriterFor(out.get(), 44100.0, 1, 16, {}, 0);
    REQUIRE(writer != nullptr);
    out.release();
    REQUIRE(writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()));
    delete writer;
    auto result = resolveSmart(SmartAnalysisService::collectCandidates(recordFor(wav)));
    REQUIRE(result.structureSource == "dsp");
    REQUIRE(result.structure == "one-shot");
    REQUIRE_FALSE(result.hasBpm);
    // A one-shot may carry its pack's tempo in the name, but the field itself does not apply.
    REQUIRE(result.bpmState == SmartState::NotApplicable);
}

namespace {
// A WAV that carries both a real click pattern and ACID tempo metadata, used to prove that the
// metadata answer suppresses the expensive DSP pass.
juce::File writeAcidClickWav(TestDirectory& t, const juce::String& name, float tempo,
                             double clickBpm, double seconds)
{
    juce::AudioBuffer<float> audio(1, (int) std::llround(seconds * 44100.0));
    audio.clear();
    const double interval = 60.0 / clickBpm;
    for (double time = 0.05; time < seconds; time += interval)
    {
        const int start = (int) std::llround(time * 44100.0);
        for (int i = 0; i < 1058 && start + i < audio.getNumSamples(); ++i)
        {
            const double x = (double) i / 44100.0;
            audio.addSample(0, start + i,
                            (float) (0.8 * std::exp(-x / 0.03)
                                     * std::sin(2.0 * juce::MathConstants<double>::pi * 1200.0 * x)));
        }
    }
    Bytes data;
    data.v.reserve((size_t) audio.getNumSamples() * 2);
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        const int value = (int) std::lround(
            juce::jlimit(-1.0f, 1.0f, audio.getSample(0, i)) * 32767.0f);
        data.u16le((juce::uint16) value);
    }
    Bytes fmt; fmt.u16le(1); fmt.u16le(1); fmt.u32le(44100); fmt.u32le(88200);
    fmt.u16le(2); fmt.u16le(16);
    Bytes acid; acid.u32le(0); acid.u16le(60); acid.u16le(0); acid.u32le(0);
    acid.u32le(8); acid.u16le(4); acid.u16le(4); acid.f32le(tempo);
    Bytes body; chunk(body, "fmt ", fmt); chunk(body, "data", data); chunk(body, "acid", acid);
    Bytes file; file.ascii("RIFF"); file.u32le((juce::uint32) body.v.size() + 4); file.ascii("WAVE");
    file.v.insert(file.v.end(), body.v.begin(), body.v.end());
    auto path = t.dir.getChildFile(name);
    path.replaceWithData(file.v.data(), file.v.size());
    return path;
}
} // namespace

TEST_CASE("Rhythm analysis is requested only without a usable metadata tempo", "[smart][dsp]")
{
    REQUIRE(needsRhythmAnalysis({}));
    SmartCandidate bpm;
    bpm.field = SmartField::Bpm;
    bpm.source = "wav_acid";
    bpm.numericValue = 120.0;
    bpm.status = CandidateStatus::Valid;
    REQUIRE_FALSE(needsRhythmAnalysis({ bpm }));
    bpm.status = CandidateStatus::Invalid;
    REQUIRE(needsRhythmAnalysis({ bpm }));
    bpm.status = CandidateStatus::Valid;
    bpm.numericValue = 900.0;
    REQUIRE(needsRhythmAnalysis({ bpm }));
}
TEST_CASE("A metadata tempo suppresses the DSP rhythm pass", "[smart][service][dsp]")
{
    TestDirectory t;
    auto wav = writeAcidClickWav(t, "drum_groove_metadata.wav", 120.0f, 120.0, 4.0);
    auto candidates = SmartAnalysisService::collectCandidates(recordFor(wav));
    REQUIRE(std::none_of(candidates.begin(), candidates.end(), [](const SmartCandidate& c)
    {
        return c.source == "dsp"
            && (c.field == SmartField::Bpm || c.field == SmartField::Structure);
    }));
    auto result = resolveSmart(candidates);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
    REQUIRE(result.bpmSource == "wav_acid");
    REQUIRE(result.structure.isEmpty());
}

TEST_CASE("Cancelled folder analysis resumes from committed results after reopening the catalog",
          "[smart][folders][resume]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("samples");
    const auto catalog = t.dir.getChildFile("resume.sqlite");
    std::vector<juce::File> sources;
    std::vector<int64_t> ids, revisions;
    {
        Database db(catalog);
        SampleRepository repo(db);
        repo.createTables();
        for (int i = 0; i < 80; ++i)
        {
            const auto wav = t.wave("samples/kick_" + juce::String(i) + ".wav", 200.0 + i);
            sources.push_back(wav);
            SampleRecord record;
            record.filePath = wav.getFullPathName();
            record.fileName = wav.getFileName();
            record.version = basicFeaturesVersion;
            ids.push_back(repo.upsert(record));
        }
        SmartAnalysisService smart(repo);
        REQUIRE(smart.startFolder(folder.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
        const auto started = juce::Time::getMillisecondCounter();
        while (smart.progress().running && smart.progress().processed == 0
               && juce::Time::getMillisecondCounter() - started < 15000)
            juce::Thread::sleep(1);
        smart.setPaused(true);
        smart.cancel();
        REQUIRE(smart.waitUntilFinished(15000));
        REQUIRE(smart.progress().cancelled);
        for (auto id : ids) revisions.push_back(repo.smartRevision(id));
    }
    const auto finished = std::count_if(revisions.begin(), revisions.end(), [](auto revision) { return revision > 0; });
    REQUIRE(finished > 0);
    REQUIRE(finished < (int)ids.size());

    // A changed file and a newly added sidecar invalidate completed generations.
    const auto changed = std::find_if(revisions.begin(), revisions.end(), [](auto revision) { return revision > 0; })
                       - revisions.begin();
    t.wave("samples/" + sources[(size_t)changed].getFileName(), 330.0, 1, 55125);
    {
        Database reopened(catalog);
        SampleRepository repo(reopened);
        SmartAnalysisService resumed(repo);
        REQUIRE(resumed.startFolder(folder.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
        REQUIRE(resumed.waitUntilFinished(30000));
        REQUIRE(resumed.progress().stage == SmartStage::Complete);
        CHECK(resumed.progress().failed == 0);
        CHECK(resumed.progress().reused == finished - 1);
        CHECK(resumed.progress().processed == (int)ids.size() - finished + 1);
        for (size_t i = 0; i < ids.size(); ++i)
            CHECK(repo.smartRevision(ids[i]) == revisions[i] + (revisions[i] == 0 || i == (size_t)changed ? 1 : 0));

        const auto sidecar = sources.front().getSiblingFile(sources.front().getFileName() + ".asd");
        const auto prior = repo.smartRevision(ids.front());
        REQUIRE(writeAsd(t, "samples/" + sidecar.getFileName(), 2.0) == sidecar);
        REQUIRE(resumed.startFolder(folder.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
        REQUIRE(resumed.waitUntilFinished(15000));
        CHECK(resumed.progress().processed == 1);
        CHECK(resumed.progress().reused == (int)ids.size() - 1);
        CHECK(repo.smartRevision(ids.front()) == prior + 1);
    }
}

TEST_CASE("Folder analysis pauses after publishing in a separate process", "[.full-scan-resume-child]")
{
    const auto name = Catch::getCurrentContext().getConfig()->name();
    const juce::File catalog(juce::String::fromUTF8(name.data(), (int)name.size()));
    Database db(catalog);
    SampleRepository repo(db);
    SmartAnalysisService smart(repo);
    const auto folder = catalog.getParentDirectory().getChildFile("samples");
    REQUIRE(smart.startFolder(folder.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
    const auto started = juce::Time::getMillisecondCounter();
    while (smart.progress().running && smart.progress().processed == 0
           && juce::Time::getMillisecondCounter() - started < 15000)
        juce::Thread::sleep(1);
    smart.setPaused(true);
    REQUIRE(smart.progress().processed > 0);
    REQUIRE(smart.progress().running);
    REQUIRE(catalog.getSiblingFile("checkpoint.ready").replaceWithText("ready"));
    juce::Thread::sleep(15000);
}

TEST_CASE("Folder analysis reuses committed results after a process is killed", "[smart][folders][resume]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile("interrupted.sqlite");
    const auto folder = t.dir.getChildFile("samples");
    std::vector<int64_t> ids;
    {
        Database db(catalog);
        SampleRepository repo(db);
        repo.createTables();
        for (int i = 0; i < 80; ++i)
            ids.push_back(repo.upsert(recordFor(t.wave("samples/kick_" + juce::String(i) + ".wav"))));
    }

    const auto executable = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    juce::ChildProcess child;
    REQUIRE(child.start({ executable.getFullPathName(), "[.full-scan-resume-child]", "--name",
                          catalog.getFullPathName() }));
    const auto marker = catalog.getSiblingFile("checkpoint.ready");
    const auto started = juce::Time::getMillisecondCounter();
    while (child.isRunning() && marker.loadFileAsString() != "ready"
           && juce::Time::getMillisecondCounter() - started < 18000)
        juce::Thread::sleep(20);
    const bool ready = marker.loadFileAsString() == "ready";
    const bool killed = child.kill();
    const bool exited = child.waitForProcessToFinish(3000);
    REQUIRE(ready);
    REQUIRE(killed);
    REQUIRE(exited);

    Database reopened(catalog);
    SampleRepository repo(reopened);
    std::vector<int64_t> revisions;
    for (auto id : ids) revisions.push_back(repo.smartRevision(id));
    const auto saved = std::count_if(revisions.begin(), revisions.end(), [](auto revision) { return revision > 0; });
    REQUIRE(saved > 0);
    REQUIRE(saved < (int)ids.size());

    SmartAnalysisService resumed(repo);
    REQUIRE(resumed.startFolder(folder.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
    REQUIRE(resumed.waitUntilFinished(30000));
    CHECK(resumed.progress().reused == saved);
    CHECK(resumed.progress().processed == (int)ids.size() - saved);
    CHECK(resumed.progress().failed == 0);
    for (size_t i = 0; i < ids.size(); ++i)
        CHECK(repo.smartRevision(ids[i]) == juce::jmax<int64_t>(1, revisions[i]));
}

TEST_CASE("Parallel extraction preserves ordered publications and metadata", "[smart][workers]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("workers.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    std::vector<int64_t> ids;
    std::vector<SmartResult> expected;
    for (int i = 0; i < 17; ++i)
    {
        const auto wav = t.wave("samples/tone_" + juce::String(i) + ".wav", 200.0 + 25 * i, 1, 12000 + i * 1200);
        ids.push_back(repo.upsert(recordFor(wav)));
    }
    SmartAnalysisService serial(repo, 1);
    for (const auto id : ids)
    {
        REQUIRE(serial.refreshSample(id));
        expected.push_back(repo.smartResult(id).value());
    }
    SmartAnalysisService parallel(repo, 4);
    REQUIRE(parallel.startSelected(ids));
    REQUIRE(parallel.waitUntilFinished(30000));
    REQUIRE(parallel.progress().failed == 0);
    REQUIRE(parallel.progress().processed == (int)ids.size());
    int64_t last = 0;
    for (size_t i = 0; i < ids.size(); ++i)
    {
        const auto actual = repo.smartResult(ids[i]).value();
        CHECK(actual.generation > last);
        last = actual.generation;
        CHECK(actual.revision == expected[i].revision + 1);
        CHECK(actual.type == expected[i].type);
        CHECK(actual.structure == expected[i].structure);
        CHECK(actual.bpm == expected[i].bpm);
        CHECK(actual.keyTonic == expected[i].keyTonic);
        CHECK(actual.keyMode == expected[i].keyMode);
        CHECK(actual.pitchMidi == expected[i].pitchMidi);
        CHECK(actual.pitchCents == expected[i].pitchCents);
        CHECK(actual.pipelineState == SmartPipelineState::Complete);
    }
}

TEST_CASE("Parallel incremental analysis pauses publication and drains all batches", "[smart][workers]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("batches.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    std::vector<int64_t> ids;
    for (int i = 0; i < 70; ++i)
        ids.push_back(repo.upsert(recordFor(t.wave("hit_" + juce::String(i) + ".wav", 250 + i, 1, 16000))));
    SmartAnalysisService smart(repo);
    REQUIRE(smart.start());
    smart.setPaused(true);
    juce::Thread::sleep(100);
    const auto paused = smart.progress();
    CHECK(paused.running);
    CHECK(paused.paused);
    juce::Thread::sleep(100);
    CHECK(smart.progress().processed == paused.processed);
    CHECK(smart.progress().clock.elapsed() == paused.clock.elapsed());
    smart.setPaused(false);
    REQUIRE(smart.waitUntilFinished(30000));
    CHECK(smart.progress().processed == (int)ids.size());
    CHECK(smart.progress().failed == 0);
    CHECK(smart.progress().verified == (int)ids.size());
    CHECK(smart.progress().verificationTotal == (int)ids.size());
    CHECK(smart.progress().total == (int)ids.size());
    for (auto id : ids) CHECK(repo.smartRevision(id) == 1);

    // A verification-only run can finish while the inspector is submitting a request.
    REQUIRE(smart.start());
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + 5000;
    while (smart.progress().running && smart.progress().stage != SmartStage::Verifying
           && juce::Time::getMillisecondCounterHiRes() < deadline)
        juce::Thread::yield();
    REQUIRE(smart.requestSample(ids.front()));
    REQUIRE(smart.waitUntilFinished(15000));
    CHECK(repo.smartRevision(ids.front()) == 2);

    // Lower the worker limit with a batch in flight. All results must publish once.
    smart.setWorkerLimit(8);
    REQUIRE(smart.startSelected(ids));
    const auto limitDeadline = juce::Time::getMillisecondCounterHiRes() + 5000;
    while (smart.progress().running && smart.progress().processed == 0
           && juce::Time::getMillisecondCounterHiRes() < limitDeadline)
        juce::Thread::yield();
    smart.setWorkerLimit(1);
    REQUIRE(smart.waitUntilFinished(30000));
    REQUIRE(smart.progress().stage == SmartStage::Complete);
    CHECK(smart.progress().processed == (int)ids.size());
    CHECK(smart.progress().failed == 0);
    for (auto id : ids) CHECK(repo.smartRevision(id) == (id == ids.front() ? 3 : 2));

    // Cancel with an unconsumed second batch. A stale queued ID must not swallow a retry.
    REQUIRE(smart.startSelected(ids));
    smart.setPaused(true);
    smart.cancel();
    REQUIRE(smart.waitUntilFinished(15000));
    REQUIRE(smart.progress().cancelled);
    const auto revision = repo.smartRevision(ids.back());
    REQUIRE(smart.requestSample(ids.back()));
    REQUIRE(smart.waitUntilFinished(15000));
    CHECK(smart.progress().processed == 1);
    CHECK(repo.smartRevision(ids.back()) == revision + 1);
}

TEST_CASE("Metadata retry leaves previously successful revisions alone", "[smart][scan-issues]")
{
    using Load = AppSettings::Load;
    for (auto load : { Load::Eco, Load::Balanced, Load::Performance, Load::Custom, Load::Unlimited })
    {
        CAPTURE((int)load);
        TestDirectory t;
        Database db(t.dir.getChildFile("retry.sqlite"));
        SampleRepository repo(db);
        repo.createTables();
        const auto good = repo.upsert(recordFor(t.wave("ok.wav")));
        const auto file = t.wave("restore.wav");
        const auto missing = repo.upsert(recordFor(file));
        REQUIRE(file.deleteFile());
        SmartAnalysisService smart(repo);
        AppSettings settings;
        settings.analysisLoad = load;
        settings.customWorkers = 3;
        smart.setWorkerLimit(settings.analysisWorkers());
        REQUIRE(smart.startSelected({good, missing}));
        REQUIRE(smart.waitUntilFinished(30000));
        REQUIRE(smart.issues.count() == 1);
        CHECK(smart.issues.list().front().path == file.getFullPathName());
        REQUIRE(repo.smartRevision(good) == 1);
        t.wave("restore.wav");
        REQUIRE(smart.retryFailed());
        REQUIRE(smart.waitUntilFinished(30000));
        CHECK(smart.progress().processed == 1);
        CHECK(smart.progress().failed == 0);
        CHECK(repo.smartRevision(good) == 1);
        CHECK(repo.smartRevision(missing) == 1);
        CHECK(smart.issues.count() == 0);
        CHECK_FALSE(smart.retryFailed());
    }
}

TEST_CASE("Folder resume accounts for Sound Design and preserves overrides", "[smart][resume][p2]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto file = t.wave("Footsteps/Concrete/walk_03.wav");
    SampleRecord row;
    row.filePath = file.getFullPathName();
    row.fileName = file.getFileName();
    row.format = "WAV";
    const auto id = repo.upsert(row);
    SmartAnalysisService smart(repo);
    const auto resume = [&]
    {
        REQUIRE(smart.startFolder(t.dir.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
        REQUIRE(smart.waitUntilFinished(10000));
        REQUIRE(smart.progress().failed == 0);
    };
    resume();
    REQUIRE(repo.ucsCategory(id).isEmpty());
    smart.setCategoryInference(true);
    resume();
    CHECK(smart.progress().processed == 1);
    CHECK(repo.ucsCategory(id) == "FEETHmn");
    resume();
    CHECK(smart.progress().reused == 1);
    repo.setUcsCategoryPairs({ { id, "ANMLDog" } }, SampleRepository::UcsSource::manual);
    smart.setCategoryInference(false);
    resume();
    smart.setCategoryInference(true);
    resume();
    CHECK(repo.ucsCategory(id) == "ANMLDog");
}

TEST_CASE("Smart requests leave unfinished discoveries for the indexer", "[smart][input-batch]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto file = t.wave("pending.wav");
    REQUIRE(repo.publishDiscovered({recordFor(file)}) == 1);
    const auto row = repo.findByPath(file.getFullPathName());
    REQUIRE(row);
    SmartAnalysisService smart(repo);
    REQUIRE(smart.startFolder(t.dir.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
    REQUIRE(smart.waitUntilFinished(10000));
    CHECK(smart.progress().total == 0);
    REQUIRE(smart.startSelected({row->id}));
    REQUIRE(smart.waitUntilFinished(10000));
    CHECK(smart.progress().failed == 0);
    CHECK_FALSE(repo.smartResult(row->id).has_value());
    CHECK(repo.smartInputs(row->id).empty());
    REQUIRE(repo.upsert(recordFor(file)) == row->id);
    REQUIRE(smart.start());
    REQUIRE(smart.waitUntilFinished(10000));
    CHECK(repo.smartRevision(row->id) == 1);
}

TEST_CASE("Smart input batches refresh only changed audio and sidecars across boundaries", "[smart][input-batch]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    std::vector<int64_t> ids;
    for (int j = 0; j < 66; ++j)
        ids.push_back(repo.upsert(recordFor(t.wave("hit_" + juce::String(j) + ".wav", 400, 1, 12000))));
    SmartAnalysisService smart(repo);
    const auto run = [&](bool folder, int expected)
    {
        if (folder)
            REQUIRE(smart.startFolder(t.dir.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
        else
            REQUIRE(smart.start());
        REQUIRE(smart.waitUntilFinished(30000));
        const auto p = smart.progress();
        REQUIRE(p.failed == 0);
        REQUIRE(p.verificationFailed == 0);
        CHECK(p.processed == expected);
        if (folder) CHECK(p.reused == 66 - expected);
        else CHECK(p.verified == 66);
    };
    run(false, 66);
    const auto asd = writeAsd(t, "hit_63.wav.asd", 2.0);
    const auto wav = t.wave("hit_64.wav", 480, 1, 18000);
    run(false, 2);
    REQUIRE(repo.smartInputs(ids[63]).size() == 2);
    const auto audio = repo.smartInputs(ids[64]);
    REQUIRE(audio.size() == 1);
    CHECK(audio.front().size == wav.getSize());
    CHECK(audio.front().modified == wav.getLastModificationTime().toMilliseconds());
    run(true, 0);
    REQUIRE(asd.appendData("abc", 3));
    run(true, 1);
    REQUIRE(asd.deleteFile());
    run(false, 1);
    CHECK(repo.smartInputs(ids[63]).size() == 1);
    run(false, 0);
    for (int j = 0; j < 66; ++j)
        CHECK(repo.smartRevision(ids[j]) == (j == 63 ? 4 : j == 64 ? 2 : 1));
}

TEST_CASE("Measure Smart analysis and unchanged input checks", "[.][smart-bench]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("bench.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto source = t.wave("source.wav", 400, 1, 12000);
    const auto root = t.dir.getChildFile("audio");
    root.createDirectory();
    for (int j = 0; j < 512; ++j)
    {
        const auto file = root.getChildFile("hit_" + juce::String(j) + ".wav");
        REQUIRE(source.copyFileTo(file));
        repo.upsert(recordFor(file));
    }
    SmartAnalysisService smart(repo);
    smart.setWorkerLimit(4);
    for (int j = 0; j < 7; ++j)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        if (j % 2 == 0) REQUIRE(smart.start());
        else REQUIRE(smart.startFolder(root.getFullPathName(), SmartAnalysisService::FolderPolicy::Resume));
        REQUIRE(smart.waitUntilFinished(90000));
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        const auto progress = smart.progress();
        REQUIRE(progress.failed == 0);
        REQUIRE(progress.processed == (j == 0 ? 512 : 0));
        REQUIRE((j % 2 == 0 ? progress.verified : progress.reused) == 512);
        std::printf("Smart %s: %.2f ms\n", j == 0 ? "initial" : j % 2 ? "resume" : "verify", elapsed);
    }
}

namespace {
void writeScanFlac(const juce::File& file, int frames)
{
    juce::FlacAudioFormat format;
    std::unique_ptr<juce::OutputStream> stream(file.createOutputStream());
    auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions()
        .withSampleRate(44100).withNumChannels(2).withBitsPerSample(24));
    REQUIRE(writer != nullptr);
    juce::AudioBuffer<float> data(2, frames);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < frames; ++i)
            data.setSample(ch, i, 0.6f * std::sin(i * (ch ? 0.045f : 0.07f)));
    REQUIRE(writer->writeFromAudioSampleBuffer(data, 0, frames));
}
}

TEST_CASE("Index PCM is single use and matches direct Smart decoding", "[smart][handoff]")
{
    TestDirectory t;
    const auto wav = t.wave("source.wav", 400, 2, 64731, true);
    const auto flac = t.dir.getChildFile("source.flac");
    writeScanFlac(flac, 64731);
    for (const auto& file : {wav, flac})
    {
        CAPTURE(file.getFileName());
        for (double seconds : {0.5, 60.0})
        {
            AnalysisHandoff transfer;
            auto record = BasicAnalyzer().analyzeAndHash(file, {}, &transfer);
            REQUIRE(record.error.isEmpty());
            AnalysisAudioOptions options;
            options.maxSeconds = seconds;
            const auto reused = transfer.take(record, options);
            REQUIRE(reused.ok());
            REQUIRE_FALSE(transfer.take(record, options).ok());
            const auto direct = readAnalysisAudio(file, options);
            REQUIRE(direct.ok());
            CHECK(reused.sampleRate == direct.sampleRate);
            CHECK(reused.truncated == direct.truncated);
            REQUIRE(reused.buffer.getNumSamples() == direct.buffer.getNumSamples());
            REQUIRE(reused.buffer.getNumChannels() == 2);
            for (int ch = 0; ch < 2; ++ch)
                CHECK(std::equal(reused.buffer.getReadPointer(ch),
                    reused.buffer.getReadPointer(ch) + reused.buffer.getNumSamples(),
                    direct.buffer.getReadPointer(ch)));
        }
    }
}

TEST_CASE("The scan audio budget and a replaced source force fresh reads", "[smart][handoff]")
{
    TestDirectory t;
    const auto file = t.wave("tone.wav", 310);
    AnalysisHandoff retry(44100 * 4);
    int checks = 0;
    const auto stopped = BasicAnalyzer().analyzeAndHash(file, [&] { return ++checks > 2; }, &retry);
    REQUIRE(stopped.error == "Cancelled");
    auto retried = BasicAnalyzer().analyzeAndHash(file, {}, &retry);
    CHECK(retry.take(retried, {}).ok());
    AnalysisHandoff tiny(512);
    const auto row = BasicAnalyzer().analyzeAndHash(file, {}, &tiny);
    REQUIRE(row.error.isEmpty());
    CHECK_FALSE(tiny.take(row, {}).ok());
    AnalysisHandoff transfer;
    const auto measured = BasicAnalyzer().analyzeAndHash(file, {}, &transfer);
    const auto replacement = t.wave("replacement.wav", 850);
    REQUIRE(replacement.getSize() == file.getSize());
    REQUIRE(replacement.setLastModificationTime(file.getLastModificationTime()));
    REQUIRE(replacement.replaceFileIn(file));
    REQUIRE(file.getLastModificationTime().toMilliseconds() == measured.dateModified);
    CHECK_FALSE(transfer.take(measured, {}).ok());
    AnalysisHandoff other;
    auto stale = BasicAnalyzer().analyzeAndHash(file, {}, &other);
    stale.fileHash = "outdated";
    CHECK_FALSE(other.take(stale, {}).ok());
}

TEST_CASE("Only scans followed by Smart analysis retain PCM", "[smart][handoff]")
{
    TestDirectory t;
    const auto file = t.wave("audio/hit.wav", 400, 1, 12000);
    writeScanFlac(file.getSiblingFile("hit.flac"), 24000);
    t.wave("audio/long.wav", 440, 2, 44100 * 7);
    const auto folder = file.getParentDirectory().getFullPathName();
    Database db(t.dir.getChildFile("capture.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    SmartAnalysisService smart(repo);
    REQUIRE(index.start({folder}));
    REQUIRE(index.waitUntilFinished(10000));
    REQUIRE_FALSE(index.takeSmartAudio());
    for (const bool full : {true, false})
    {
        index.prepareSmartAudio(!full);
        if (full) REQUIRE(index.startSubtree(folder, true, true));
        else REQUIRE(index.start({folder}, true));
        REQUIRE(index.waitUntilFinished(10000));
        auto transfer = index.takeSmartAudio();
        REQUIRE(transfer);
        REQUIRE_FALSE(index.takeSmartAudio());
        if (full) REQUIRE(smart.startFolder(folder, SmartAnalysisService::FolderPolicy::Resume, transfer));
        else REQUIRE(smart.start(transfer));
        REQUIRE(smart.waitUntilFinished(10000));
        CHECK(smart.progress().failed == 0);
        CHECK(transfer->hits() == 2); // FLAC and long WAV, short WAV bypasses capture.
    }
}

TEST_CASE("Measure indexing and automatic Smart analysis together", "[.][handoff-bench]")
{
    TestDirectory t;
    for (bool compressed : {false, true})
    {
        const auto format = juce::String(compressed ? "flac" : "wav");
        const auto root = t.dir.getChildFile(format);
        root.createDirectory();
        const auto source = root.getChildFile("hit." + format);
        if (compressed) writeScanFlac(source, 24000);
        else t.wave("wav/hit.wav", 400, 2, 24000);
        for (int j = 1; j < 256; ++j)
            REQUIRE(source.copyFileTo(root.getChildFile("hit_" + juce::String(j) + "." + format)));
        for (const bool enabled : {false, true, true, false, false, true})
        {
            Database db(t.dir.getNonexistentChildFile("bench", ".sqlite"));
            SampleRepository repo(db);
            repo.createTables();
            IndexingService index(repo);
            SmartAnalysisService smart(repo, 4);
            index.setWorkerLimit(4);
            index.prepareSmartAudio(enabled);
            const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
            const auto start = now();
            REQUIRE(index.start({root.getFullPathName()}));
            REQUIRE(index.waitUntilFinished(60000));
            REQUIRE(index.progress().analyzed == 256);
            const auto indexed = now();
            auto transfer = index.takeSmartAudio();
            REQUIRE(smart.start(transfer));
            REQUIRE(smart.waitUntilFinished(60000));
            const auto finished = now();
            REQUIRE(smart.progress().failed == 0);
            REQUIRE(smart.progress().processed == 256);
            const auto hits = transfer ? transfer->hits() : 0;
            std::printf("%s transfer %d: index %.1f smart %.1f total %.1f hits %d\n",
                        format.toRawUTF8(), (int)enabled, indexed-start, finished-indexed, finished-start, hits);
            CHECK(hits == (enabled && compressed ? 256 : 0));
        }
    }
}

TEST_CASE("Measure scan phases on an existing library in a disposable catalog", "[.][library-throughput]")
{
    const auto path = juce::SystemStats::getEnvironmentVariable("SONICATOR_BENCH_ROOT", {});
    if (path.isEmpty()) SKIP("Set SONICATOR_BENCH_ROOT to a local audio folder");
    REQUIRE(juce::File::isAbsolutePath(path));
    REQUIRE(juce::File(path).isDirectory());
    TestDirectory t;
    Database db(t.dir.getChildFile("measurement.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    const auto workers = analysisWorkerLimit(
        juce::SystemStats::getEnvironmentVariable("SONICATOR_BENCH_WORKERS", "4").getIntValue());
    std::printf("analysis workers %d of %d\n", workers, availableAnalysisWorkers());
    SmartAnalysisService smart(repo, workers);
    index.setWorkerLimit(workers);
    const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    for (int pass = 0; pass < 2; ++pass)
    {
        index.prepareSmartAudio(true);
        const auto start = now();
        REQUIRE(index.start({path}));
        REQUIRE(index.waitUntilFinished(1800000));
        const auto indexed = now();
        REQUIRE_FALSE(index.progress().fatalError);
        REQUIRE_FALSE(index.progress().cancelled);
        auto transfer = index.takeSmartAudio();
        REQUIRE(smart.start(transfer));
        REQUIRE(smart.waitUntilFinished(1800000));
        const auto finished = now();
        REQUIRE(smart.progress().stage == SmartStage::Complete);
        std::printf("index failures %d, verification failures %d, stale %d, reused %d\n",
                    index.progress().failed, smart.progress().verificationFailed,
                    smart.progress().stale, smart.progress().reused);
        const auto issues = index.issues.list();
        if (!issues.empty())
            std::printf("first index issue (%s): %s\n", juce::File(issues.front().path).getFileExtension().toRawUTF8(),
                        issues.front().reason.toRawUTF8());
        std::printf("pass %d index %.1f ms smart %.1f ms total %.1f ms analyzed %d processed %d failed %d hits %d\n",
                    pass, indexed-start, finished-indexed, finished-start, (int)index.progress().analyzed,
                    (int)smart.progress().processed, (int)smart.progress().failed, transfer ? (int)transfer->hits() : 0);
        std::fflush(stdout);
        if (!pass) REQUIRE(index.progress().analyzed > 0);
        else CHECK(index.progress().analyzed == 0);
    }
    // Optional correctness check outside the timed interval. Sort by content,
    // since parallel scans can assign different row IDs to the same files.
    if (juce::SystemStats::getEnvironmentVariable("SONICATOR_BENCH_VECTORS", {}) == "1")
    {
        auto vectors = repo.searchableSampleVectors(FeatureExtractorV2::version());
        std::sort(vectors.begin(), vectors.end(), [](const auto& a, const auto& b)
        {
            return a.fileHash < b.fileHash;
        });
        juce::MemoryBlock bytes;
        for (const auto& v : vectors)
        {
            REQUIRE(v.values.size() == 84);
            bytes.append(v.fileHash.toRawUTF8(), v.fileHash.getNumBytesAsUTF8());
            bytes.append(&v.inBandShare, sizeof(v.inBandShare));
            bytes.append(v.values.data(), v.values.size() * sizeof(float));
        }
        std::printf("vectors %zu digest %s\n", vectors.size(), juce::SHA256(bytes).toHexString().toRawUTF8());
    }
}
