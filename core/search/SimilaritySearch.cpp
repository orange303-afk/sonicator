#include "SimilaritySearch.h"
#include "core/dsp/AnalysisAudio.h"
#include "core/dsp/FeatureExtractorV2.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string_view>
#include <unordered_set>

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
    sampleIds.clear();
    fileHashes.clear();
    inBandShares.clear();
    values.clear();
    positions.clear();
    statMean.fill(0.0);
    statM2.fill(0.0);
    statCount = 0;
    statsDirty = false;
    weightsDirty = true;
    scaledWeightFull.fill(0.0f);
    scaledWeightLowBand.fill(0.0f);
    invWeightSumFull = 0.0f;
    invWeightSumLowBand = 0.0f;
}

void SimilarityIndex::reserve(size_t capacity)
{
    sampleIds.reserve(capacity);
    fileHashes.reserve(capacity);
    inBandShares.reserve(capacity);
    values.reserve(capacity * (size_t) dimensions());
    positions.reserve(capacity);
}

void SimilarityIndex::add(SearchVector vector)
{
    if ((int) vector.values.size() != dimensions()) return;
    const auto found = positions.find(vector.sampleId);
    if (found != positions.end())
    {
        const size_t idx = found->second;
        fileHashes[idx] = vector.fileHash.toStdString();
        inBandShares[idx] = vector.inBandShare;
        std::copy_n(vector.values.data(), dimensions(), values.data() + idx * (size_t) dimensions());
        statsDirty = true;
        weightsDirty = true;
        return;
    }
    const size_t idx = sampleIds.size();
    sampleIds.push_back(vector.sampleId);
    fileHashes.push_back(vector.fileHash.toStdString());
    inBandShares.push_back(vector.inBandShare);
    values.insert(values.end(), vector.values.begin(), vector.values.end());
    positions.emplace(vector.sampleId, idx);
    if (! statsDirty)
    {
        ++statCount;
        const double invN = 1.0 / (double) statCount;
        for (int i = 0; i < dimensions(); ++i)
        {
            const double x = (double) vector.values[(size_t) i];
            const double delta = x - statMean[(size_t) i];
            statMean[(size_t) i] += delta * invN;
            statM2[(size_t) i] += delta * (x - statMean[(size_t) i]);
        }
    }
    weightsDirty = true;
}

bool SimilarityIndex::contains(int64_t sampleId) const
{
    return positions.find(sampleId) != positions.end();
}

void SimilarityIndex::refreshStatistics() const
{
    if (! weightsDirty && ! statsDirty) return;
    if (sampleIds.empty())
    {
        statMean.fill(0.0);
        statM2.fill(0.0);
        statCount = 0;
        statsDirty = false;
        scaledWeightFull.fill(0.0f);
        scaledWeightLowBand.fill(0.0f);
        invWeightSumFull = 0.0f;
        invWeightSumLowBand = 0.0f;
        weightsDirty = false;
        return;
    }
    if (statsDirty)
    {
        statMean.fill(0.0);
        statM2.fill(0.0);
        const size_t n = sampleIds.size();
        for (size_t row = 0; row < n; ++row)
        {
            const float* rowVals = values.data() + row * (size_t) dimensions();
            for (int i = 0; i < dimensions(); ++i)
                statMean[(size_t) i] += (double) rowVals[i];
        }
        const double invN = 1.0 / (double) n;
        for (int i = 0; i < dimensions(); ++i)
            statMean[(size_t) i] *= invN;
        for (size_t row = 0; row < n; ++row)
        {
            const float* rowVals = values.data() + row * (size_t) dimensions();
            for (int i = 0; i < dimensions(); ++i)
            {
                const double margin = (double) rowVals[i] - statMean[(size_t) i];
                statM2[(size_t) i] += margin * margin;
            }
        }
        statCount = n;
        statsDirty = false;
    }
    static const auto weights = makeWeights();
    const double invN = 1.0 / (double) statCount;
    float sumFull = 0.0f;
    float sumLow = 0.0f;
    for (int i = 0; i < dimensions(); ++i)
    {
        const float w = weights[(size_t) i];
        const float spread = std::sqrt((float) (statM2[(size_t) i] * invN));
        // A dimension this catalog does not vary in says nothing about similarity.
        if (w <= 0.0f || ! (spread > 1e-4f))
        {
            scaledWeightFull[(size_t) i] = 0.0f;
            scaledWeightLowBand[(size_t) i] = 0.0f;
            continue;
        }
        const float invVar = 1.0f / (spread * spread);
        scaledWeightFull[(size_t) i] = w * invVar;
        sumFull += w;
        const float lowW = (i >= firstSpectralDimension && i <= lastSpectralDimension)
            ? w * 0.25f : w;
        scaledWeightLowBand[(size_t) i] = lowW * invVar;
        sumLow += lowW;
    }
    invWeightSumFull = sumFull > 0.0f ? 1.0f / sumFull : 0.0f;
    invWeightSumLowBand = sumLow > 0.0f ? 1.0f / sumLow : 0.0f;
    weightsDirty = false;
}

float SimilarityIndex::distanceToRow(const float* queryValues, bool queryLowBand, size_t row) const
{
    const bool unreliable = queryLowBand || inBandShares[row] < lowBandShare;
    const float* sw = unreliable ? scaledWeightLowBand.data() : scaledWeightFull.data();
    const float invSum = unreliable ? invWeightSumLowBand : invWeightSumFull;
    const float* candidate = values.data() + row * (size_t) dimensions();
    float total = 0.0f;
    for (int i = 0; i < dimensions(); ++i)
    {
        const float delta = queryValues[i] - candidate[i];
        total += sw[i] * delta * delta;
    }
    return total * invSum;
}

float SimilarityIndex::compare(const SearchVector& a, const SearchVector& b) const
{
    if ((int) a.values.size() != dimensions() || (int) b.values.size() != dimensions())
        return maxMatchDistance * 2.0f;
    refreshStatistics();
    const bool unreliable = a.inBandShare < lowBandShare || b.inBandShare < lowBandShare;
    const float* sw = unreliable ? scaledWeightLowBand.data() : scaledWeightFull.data();
    const float invSum = unreliable ? invWeightSumLowBand : invWeightSumFull;
    float total = 0.0f;
    for (int i = 0; i < dimensions(); ++i)
    {
        const float delta = a.values[(size_t) i] - b.values[(size_t) i];
        total += sw[i] * delta * delta;
    }
    return total * invSum;
}

std::vector<int64_t> SimilarityIndex::rank(const SearchVector& query, int limit,
                                          int64_t excludeSampleId) const
{
    std::vector<int64_t> out;
    if ((int) query.values.size() != dimensions() || limit <= 0 || sampleIds.empty()) return out;
    refreshStatistics();
    struct Hit
    {
        float distance = 0.0f;
        size_t row = 0;
    };
    const bool queryLowBand = query.inBandShare < lowBandShare;
    const float* queryPtr = query.values.data();
    const size_t n = sampleIds.size();
    std::vector<Hit> hits;
    hits.reserve(std::min<size_t>(n, (size_t) limit * 4));
    float bestDist = maxMatchDistance + 1.0f;
    float runningCutoff = maxMatchDistance;
    for (size_t row = 0; row < n; ++row)
    {
        const int64_t id = sampleIds[row];
        if (id == query.sampleId || id == excludeSampleId) continue;
        const float dist = distanceToRow(queryPtr, queryLowBand, row);
        if (dist > runningCutoff) continue;
        hits.push_back({ dist, row });
        if (dist < bestDist)
        {
            bestDist = dist;
            runningCutoff = std::min(maxMatchDistance, bestDist + matchShoulder);
        }
    }
    if (hits.empty() || bestDist > maxMatchDistance) return out;
    const float cutoff = std::min(maxMatchDistance, bestDist + matchShoulder);
    hits.erase(std::remove_if(hits.begin(), hits.end(),
                              [cutoff](const Hit& h) { return h.distance > cutoff; }),
               hits.end());
    std::sort(hits.begin(), hits.end(), [this](const Hit& a, const Hit& b)
    {
        if (a.distance != b.distance) return a.distance < b.distance;
        return sampleIds[a.row] < sampleIds[b.row];
    });
    std::unordered_set<std::string_view> seenHashes;
    out.reserve(std::min<size_t>(hits.size(), (size_t) limit));
    for (const auto& hit : hits)
    {
        const auto& hash = fileHashes[hit.row];
        // Byte-identical copies share a hash: the closest one stands for the group.
        if (! hash.empty() && ! seenHashes.insert(std::string_view(hash)).second) continue;
        out.push_back(sampleIds[hit.row]);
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
    auto cachedVectors = repo.searchableSampleVectors(version);
    index.reserve(cachedVectors.size());
    for (auto& vector : cachedVectors) index.add(std::move(vector));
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
