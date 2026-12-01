#include "SimilaritySearch.h"
#include "core/dsp/AnalysisAudio.h"
#include "core/dsp/FeatureExtractorV2.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace sonicator::search {
namespace {

// Ten seconds, the window the training pipeline and the v2 backfill use. A longer file is compared
// by its beginning, which for a sample is the part a user recognises.
constexpr double maxAnalysisSeconds = 10.0;
// Below this share of energy inside the 40..8000 Hz band the spectral half of the vector describes
// the noise floor rather than the sound. Such a pair is compared mostly by the full-band block.
constexpr float lowBandShare = 0.15f;
constexpr int firstSpectralDimension = 14;
constexpr int lastSpectralDimension = 75;
// Re-ranking is cheap but the list must not repaint faster than a person can read it.
constexpr int publishIntervalMs = 500;
constexpr int describeBatch = 64;

std::array<float, SimilarityIndex::dimensions()> makeWeights()
{
    std::array<float, SimilarityIndex::dimensions()> w {};
    // 0..13, full band: shape of the hit, spectral balance, no loudness or duration.
    const float head[] { 1.4f, 1.0f, 1.2f, 0.8f, 1.1f, 1.1f, 1.1f, 1.1f, 1.0f, 0.6f, 0.8f,
                         0.5f, 0.0f, 0.0f };
    for (int i = 0; i < 14; ++i) w[(size_t) i] = head[i];
    // 14..31, spectral shape means and standard deviations. Skewness and kurtosis follow the
    // analysis bin width, so they only nudge.
    const float shape[] { 1.0f, 0.8f, 0.25f, 0.25f, 0.8f, 0.8f, 1.0f, 0.8f, 0.6f };
    for (int i = 0; i < 9; ++i) w[(size_t) (14 + i)] = shape[i];
    for (int i = 0; i < 9; ++i) w[(size_t) (23 + i)] = shape[i] * 0.7f;
    // 32..37, contrast of six octave bands.
    for (int i = 32; i < 38; ++i) w[(size_t) i] = 1.0f;
    // 38..63, MFCC. The timbre workhorse.
    for (int i = 38; i < 51; ++i) w[(size_t) i] = 1.2f;
    for (int i = 51; i < 64; ++i) w[(size_t) i] = 0.8f;
    // 64..75, per-band envelopes. The low and mid bands carry the body, air carries the sizzle.
    const float band[] { 1.0f, 0.9f, 0.7f, 0.45f };
    const float part[] { 1.3f, 1.0f, 0.8f };
    for (int b = 0; b < 4; ++b)
        for (int p = 0; p < 3; ++p)
            w[(size_t) (64 + b * 3 + p)] = band[b] * part[p];
    // 76..83, harmonic balance, rhythm and stereo.
    w[76] = 1.0f; w[77] = 1.0f;
    w[78] = 0.6f; w[79] = 0.5f; w[80] = 0.4f; w[81] = 0.4f;
    w[82] = 0.15f; w[83] = 0.15f;
    return w;
}

} // namespace

void SimilarityIndex::clear()
{
    entries.clear();
    positions.clear();
    mean.clear();
    deviation.clear();
    statisticsFor = 0;
}

void SimilarityIndex::add(SearchVector vector)
{
    if ((int) vector.values.size() != dimensions()) return;
    const auto found = positions.find(vector.sampleId);
    if (found != positions.end())
    {
        entries[found->second] = std::move(vector);
        statisticsFor = 0;
        return;
    }
    positions[vector.sampleId] = entries.size();
    entries.push_back(std::move(vector));
    statisticsFor = 0;
}

bool SimilarityIndex::contains(int64_t sampleId) const
{
    return positions.find(sampleId) != positions.end();
}

void SimilarityIndex::refreshStatistics() const
{
    if (statisticsFor == entries.size() && ! mean.empty()) return;
    mean.assign(dimensions(), 0.0f);
    deviation.assign(dimensions(), 0.0f);
    if (entries.empty())
    {
        statisticsFor = 0;
        return;
    }
    for (const auto& entry : entries)
        for (int i = 0; i < dimensions(); ++i) mean[(size_t) i] += entry.values[(size_t) i];
    const auto count = (float) entries.size();
    for (auto& value : mean) value /= count;
    std::vector<float> squares(dimensions(), 0.0f);
    for (const auto& entry : entries)
        for (int i = 0; i < dimensions(); ++i)
        {
            const auto margin = entry.values[(size_t) i] - mean[(size_t) i];
            squares[(size_t) i] += margin * margin;
        }
    for (int i = 0; i < dimensions(); ++i)
        deviation[(size_t) i] = std::sqrt(squares[(size_t) i] / count);
    statisticsFor = entries.size();
}

float SimilarityIndex::distance(const SearchVector& query, const SearchVector& candidate) const
{
    static const auto weights = makeWeights();
    const bool unreliable = query.inBandShare < lowBandShare || candidate.inBandShare < lowBandShare;
    float total = 0.0f, weightSum = 0.0f;
    for (int i = 0; i < dimensions(); ++i)
    {
        float weight = weights[(size_t) i];
        if (weight <= 0.0f) continue;
        if (unreliable && i >= firstSpectralDimension && i <= lastSpectralDimension) weight *= 0.25f;
        const auto spread = deviation[(size_t) i];
        // A dimension this catalog does not vary in says nothing about similarity.
        if (! (spread > 1e-4f)) continue;
        const auto delta = (query.values[(size_t) i] - candidate.values[(size_t) i]) / spread;
        total += weight * delta * delta;
        weightSum += weight;
    }
    return weightSum > 0.0f ? total / weightSum : 0.0f;
}

float SimilarityIndex::compare(const SearchVector& a, const SearchVector& b) const
{
    if ((int) a.values.size() != dimensions() || (int) b.values.size() != dimensions())
        return maxMatchDistance * 2.0f;
    refreshStatistics();
    return distance(a, b);
}

std::vector<int64_t> SimilarityIndex::rank(const SearchVector& query, int limit,
                                          int64_t excludeSampleId) const
{
    std::vector<int64_t> out;
    if ((int) query.values.size() != dimensions() || limit <= 0) return out;
    refreshStatistics();
    struct Hit
    {
        float distance = 0.0f;
        int64_t id = 0;
        juce::String hash;
    };
    std::vector<Hit> hits;
    hits.reserve(entries.size());
    for (const auto& entry : entries)
    {
        if (entry.sampleId == query.sampleId || entry.sampleId == excludeSampleId) continue;
        hits.push_back({ distance(query, entry), entry.sampleId, entry.fileHash });
    }
    if (hits.empty()) return out;
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b)
    {
        if (a.distance != b.distance) return a.distance < b.distance;
        return a.id < b.id;
    });
    // A nearest neighbour always exists; a close sound often does not. Everything past the
    // shoulder is simply the least unrelated file in a large library, and listing it makes a drum
    // loop look as if pads and vocals were its neighbours.
    if (hits.front().distance > maxMatchDistance) return out;
    const auto cutoff = std::min(maxMatchDistance, hits.front().distance + matchShoulder);
    std::set<juce::String> seenHashes;
    for (const auto& hit : hits)
    {
        if (hit.distance > cutoff) break;
        // Byte-identical copies share a hash: the closest one stands for the group.
        if (hit.hash.isNotEmpty() && ! seenHashes.insert(hit.hash).second) continue;
        out.push_back(hit.id);
        if ((int) out.size() >= limit) break;
    }
    return out;
}

juce::String SimilarityService::describeFile(const juce::File& file, const juce::String& fileHash,
                                             SearchVector& out, const std::function<bool()>& cancel)
{
    if (cancel && cancel()) return "Cancelled";
    AnalysisAudioOptions options;
    options.maxSeconds = maxAnalysisSeconds;
    const auto audio = readAnalysisAudio(file, options, cancel);
    if (! audio.ok()) return audio.error.isNotEmpty() ? audio.error : juce::String("The file could not be decoded");
    const auto vector = FeatureExtractorV2::extract(audio.buffer, audio.sampleRate);
    if (! vector.ok())
        return vector.error.isNotEmpty() ? vector.error : juce::String("The file has no usable sound");
    out.fileHash = fileHash;
    out.featureVersion = FeatureExtractorV2::version();
    out.inBandShare = vector.inBandShare;
    out.values = vector.values;
    return {};
}

juce::String SimilarityService::describeSample(SampleRepository& repo, int64_t sampleId,
                                               SearchVector& out, const std::function<bool()>& cancel)
{
    const auto record = repo.findById(sampleId);
    if (! record) return "The sample is not in the catalog";
    const juce::File file(record->filePath);
    if (! file.existsAsFile()) return "The file is not on disk";
    const auto error = describeFile(file, record->fileHash, out, cancel);
    if (error.isNotEmpty()) return error;
    out.sampleId = sampleId;
    return {};
}

SimilarityService::SimilarityService(SampleRepository& repository) : Thread("Find similar"), repo(repository)
{
    startThread();
}

SimilarityService::~SimilarityService()
{
    stop();
    {
        std::lock_guard lock(stateMutex);
        shuttingDown = true;
    }
    wake.notify_all();
    stopThread(-1);
}

bool SimilarityService::start(int64_t querySampleId, int limit)
{
    if (querySampleId <= 0) return false;
    if (! repo.findById(querySampleId).has_value()) return false;
    {
        std::lock_guard lock(stateMutex);
        job = { ++jobGeneration, querySampleId, {}, juce::jmax(1, limit) };
        state = {};
        state.running = true;
        running = true;
    }
    wake.notify_all();
    return true;
}

bool SimilarityService::startFile(const juce::File& file, int limit)
{
    if (! file.existsAsFile() || ! FileScanner::isSupportedFormat(file)) return false;
    {
        std::lock_guard lock(stateMutex);
        job = { ++jobGeneration, 0, file, juce::jmax(1, limit) };
        state = {};
        state.running = true;
        running = true;
    }
    wake.notify_all();
    return true;
}

void SimilarityService::stop()
{
    {
        std::lock_guard lock(stateMutex);
        // A newer generation is how a running job is told to stop at the next file boundary; no
        // one publishes a result for it.
        ++jobGeneration;
        job = {};
        seenGeneration = jobGeneration;
        state.running = false;
        running = false;
    }
    wake.notify_all();
}

bool SimilarityService::abandoned(uint64_t generation) const
{
    std::lock_guard lock(stateMutex);
    return shuttingDown || generation != jobGeneration;
}

SimilarityProgress SimilarityService::progress() const
{
    std::lock_guard lock(stateMutex);
    return state;
}

void SimilarityService::publish(uint64_t generation, std::vector<int64_t> ids)
{
    std::lock_guard lock(stateMutex);
    if (shuttingDown || generation != jobGeneration) return;
    results = std::move(ids);
    ++resultsGeneration;
}

uint64_t SimilarityService::resultGeneration() const
{
    std::lock_guard lock(stateMutex);
    return resultsGeneration;
}

bool SimilarityService::takeResult(std::vector<int64_t>& ids, uint64_t& generation) const
{
    std::lock_guard lock(stateMutex);
    if (resultsGeneration == generation) return false;
    ids = results;
    generation = resultsGeneration;
    return true;
}

void SimilarityService::setProgress(const SimilarityProgress& value)
{
    std::lock_guard lock(stateMutex);
    state = value;
}

void SimilarityService::run()
{
    std::unique_lock lock(stateMutex);
    for (;;)
    {
        wake.wait(lock, [this] { return shuttingDown || jobGeneration != seenGeneration; });
        if (shuttingDown) return;
        seenGeneration = jobGeneration;
        const auto current = job;
        lock.unlock();
        // An exception may not leave the thread: the window would lose the process. A failed pass
        // reports its reason in the caption and leaves every vector it already stored intact.
        try
        {
            runJob(current);
        }
        catch (const std::exception& e)
        {
            SimilarityProgress failed;
            failed.message = juce::String::fromUTF8(e.what());
            if (failed.message.isEmpty()) failed.message = "The search could not continue";
            setProgress(failed);
        }
        catch (...)
        {
            SimilarityProgress failed;
            failed.message = "The search could not continue";
            setProgress(failed);
        }
        lock.lock();
        // A newer job has its own state and sets `running` itself; this one only clears its own.
        if (jobGeneration == current.generation)
        {
            running = false;
            state.running = false;
        }
    }
}

void SimilarityService::runJob(const Job& current)
{
    const auto version = FeatureExtractorV2::version();
    const auto isAbandoned = [this, &current] { return abandoned(current.generation); };

    SimilarityProgress progress;
    progress.running = true;
    progress.total = repo.countSearchableSamples();
    setProgress(progress);

    SimilarityIndex index;
    for (auto& vector : repo.searchableSampleVectors(version)) index.add(std::move(vector));
    progress.analysed = index.size();
    setProgress(progress);

    // The query vector: from the cache when the file is unchanged, otherwise measured now. A file
    // that cannot be decoded ends the search with a reason instead of an empty list. A reference
    // dropped in from outside has no catalog row of its own, but may still be catalogued under the
    // same path: that row is then left out of the results.
    SearchVector query;
    int64_t excludeId = current.sampleId;
    juce::String queryFolder, queryStructure;
    if (current.file != juce::File())
    {
        const auto error = describeFile(current.file, {}, query, isAbandoned);
        if (isAbandoned()) return;
        if (error.isNotEmpty())
        {
            progress.running = false;
            progress.message = error;
            setProgress(progress);
            return;
        }
        query.sampleId = 0;
        if (const auto record = repo.findByPath(current.file.getFullPathName()))
            excludeId = record->id;
        queryFolder = current.file.getParentDirectory().getFullPathName();
    }
    else
    {
        if (const auto cached = repo.sampleVector(current.sampleId))
            if (cached->featureVersion == version
                && (int) cached->values.size() == SimilarityIndex::dimensions())
                query = *cached;
        if (query.values.empty())
        {
            const auto error = describeSample(repo, current.sampleId, query, isAbandoned);
            if (isAbandoned()) return;
            if (error.isNotEmpty())
            {
                progress.running = false;
                progress.message = error;
                setProgress(progress);
                return;
            }
        }
        // The query's folder and the same confirmed shape come before the rest of the catalog, so
        // a drum-loop query meets drum loops within seconds instead of whatever happens to sit
        // first in the library. The scope is still the whole catalog.
        if (const auto record = repo.findById(current.sampleId))
            queryFolder = juce::File(record->filePath).getParentDirectory().getFullPathName();
        if (const auto displays = repo.smartDisplays({ current.sampleId });
            displays.find(current.sampleId) != displays.end())
            queryStructure = displays.at(current.sampleId).structure;
    }

    auto lastPublishMs = juce::Time::getMillisecondCounter();
    auto publishNow = [&](bool force)
    {
        if (isAbandoned()) return;
        const auto now = juce::Time::getMillisecondCounter();
        if (! force && now - lastPublishMs < (juce::uint32) publishIntervalMs) return;
        lastPublishMs = now;
        publish(current.generation, index.rank(query, current.limit, excludeId));
    };
    publishNow(true);

    std::set<int64_t> failedIds;
    // Descriptions are written in small transactions: one commit per file would cost more than the
    // decode on a large library, and a cancelled pass still keeps what it already described.
    std::vector<SearchVector> pending;
    auto flushPending = [&]
    {
        if (pending.empty()) return;
        repo.storeSampleVectors(pending);
        pending.clear();
    };
    const auto queue = repo.sampleIdsToDescribe(version, queryFolder, queryStructure);
    for (size_t position = 0; position < queue.size(); ++position)
    {
        if (isAbandoned()) { flushPending(); return; }
        const auto id = queue[position];
        // Another search may have described it meanwhile, and a file that would not decode is not
        // tried again by this pass.
        if (index.contains(id) || failedIds.count(id) != 0) continue;
        SearchVector vector;
        const auto error = describeSample(repo, id, vector, isAbandoned);
        if (isAbandoned()) { flushPending(); return; }
        if (error.isNotEmpty())
        {
            failedIds.insert(id);
            ++progress.failed;
            continue;
        }
        index.add(vector);
        pending.push_back(std::move(vector));
        if (pending.size() >= 16) flushPending();
        progress.analysed = index.size();
        if ((position + 1) % describeBatch == 0)
        {
            flushPending();
            setProgress(progress);
            publishNow(false);
        }
    }
    flushPending();
    publishNow(true);
    progress.running = false;
    progress.complete = true;
    progress.analysed = index.size();
    setProgress(progress);
}

} // namespace sonicator::search
