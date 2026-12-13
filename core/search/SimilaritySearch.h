#pragma once
#include "core/database/SampleRepository.h"
#include <juce_events/juce_events.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace sonicator::search {

// The description this feature compares is FeatureExtractorV2's 84 values, the same vector the
// training pipeline uses. Which dimension matters is decided here, not by the extractor: attack and
// the per-band envelopes carry the strongest signal, absolute loudness and duration carry none (a
// one-second kick and a four-second kick can be the same sound), and stereo layout only breaks ties.
using SearchVector = SampleRepository::SampleVector;

// The in-memory comparison set. One index serves one search: it is loaded from the catalog cache,
// extended as the background pass describes more files, and re-ranked after an extension. The
// distance is a weighted mean of squared z-scores, so a dimension the catalog happens not to vary
// in (a fully mono library has one stereo value everywhere) contributes nothing instead of noise.
class SimilarityIndex
{
public:
    static constexpr int dimensions() { return 84; }
    // Every sound inside the shoulder is listed, not the first fifty: these are matched sounds,
    // and a user looking for variations wants all of them. The ceiling only protects the catalog
    // query, which passes the ids as SQL parameters (SQLite allows 32766); it is not a product
    // limit and the caption always shows the real count.
    static constexpr int defaultLimit = 2000;
    // Only sounds that are actually close are listed: within this shoulder of the closest match,
    // and never beyond the absolute cap. A catalog of 300k sounds always has fifty "nearest" ones,
    // and without the shoulder a drum loop was answered with pads, vocals and effects that merely
    // happened to be described first. Measured on 24,904 labelled vectors: the shoulder keeps about
    // ten results per query, 99% of them in the same family, and drops the unrelated tail.
    static constexpr float matchShoulder = 0.10f;
    static constexpr float maxMatchDistance = 0.60f;

    void clear();
    void reserve(size_t capacity);
    void add(SearchVector);
    int size() const { return (int) sampleIds.size(); }
    bool contains(int64_t sampleId) const;
    // Closest first. The query itself is never returned (`excludeSampleId` covers a reference that
    // was dropped in from outside but is also catalogued), and byte-identical copies collapse to
    // the closest one, so a catalog with five copies of a kick does not fill the list with them.
    // An empty result means nothing described so far is close enough to show yet.
    std::vector<int64_t> rank(const SearchVector& query, int limit = defaultLimit,
                              int64_t excludeSampleId = 0) const;
    // The weighted distance between two vectors under this set's normalisation, without the
    // closeness cutoff. Public so the weighting itself can be tested and measured.
    float compare(const SearchVector& a, const SearchVector& b) const;

private:
    std::vector<int64_t> sampleIds;
    std::vector<std::string> fileHashes;
    std::vector<float> inBandShares;
    std::vector<float> values; // flat row-major: sampleIds.size() * dimensions()
    std::unordered_map<int64_t, size_t> positions;
    mutable std::array<double, 84> statMean {};
    mutable std::array<double, 84> statM2 {};
    mutable size_t statCount = 0;
    mutable bool statsDirty = false;
    mutable bool weightsDirty = true;
    mutable std::array<float, 84> scaledWeightFull {};
    mutable std::array<float, 84> scaledWeightLowBand {};
    mutable float invWeightSumFull = 0.0f;
    mutable float invWeightSumLowBand = 0.0f;
    void refreshStatistics() const;
    float distanceToRow(const float* queryValues, bool queryLowBand, size_t row) const;
};

// Progress for the caption under the results. `analysed` counts files that have a vector this
// search could compare; `total` is the part of the catalog the cache may cover. The numbers are
// real work, never a fabricated percentage.
struct SimilarityProgress
{
    bool running = false, complete = false;
    int analysed = 0, total = 0, failed = 0;
    juce::String message;
};

// The background owner. One worker thread lives for the object and restarts its work when a new
// search arrives, so a slow decode can never block the window and a superseded search stops at the
// next file boundary. First results come from the part of the catalog already described; the rest
// is described in small batches while the list stays usable, and an interrupted pass keeps every
// vector it has already written.
class SimilarityService final : private juce::Thread
{
public:
    explicit SimilarityService(SampleRepository& repository);
    ~SimilarityService() override;
    SimilarityService(const SimilarityService&) = delete;
    SimilarityService& operator=(const SimilarityService&) = delete;

    // Latest wins. False when the sample is not in the catalog at all.
    bool start(int64_t querySampleId, int limit = SimilarityIndex::defaultLimit);
    // A reference from outside the catalog, dropped onto the window or chosen in the library menu.
    // The file is described with the same extractor; if it is also catalogued, its own row is left
    // out of the results.
    bool startFile(const juce::File& file, int limit = SimilarityIndex::defaultLimit);
    void stop();
    bool isRunning() const { return running.load(); }
    SimilarityProgress progress() const;
    // Message-thread poll: true once per published result set. `generation` lets a caller ignore a
    // publication that arrived after it had already started a newer search.
    bool takeResult(std::vector<int64_t>& ids, uint64_t& generation) const;
    // The number of the newest publication, so a caller can start from "nothing newer than this".
    uint64_t resultGeneration() const;
    // Describes one catalog file with the shared extractor and fills `out`. Returns an empty string
    // on success, or the reason the file cannot be compared. Exposed for the tests; the worker is
    // the only caller in the application.
    static juce::String describeSample(SampleRepository&, int64_t sampleId, SearchVector& out,
                                       const std::function<bool()>& cancel = {});
    static juce::String describeFile(const juce::File&, const juce::String& fileHash,
                                     SearchVector& out, const std::function<bool()>& cancel = {});

private:
    struct Job
    {
        uint64_t generation = 0;
        int64_t sampleId = 0;
        juce::File file; // set instead of sampleId for a reference outside the catalog
        int limit = SimilarityIndex::defaultLimit;
    };
    void run() override;
    void runJob(const Job&);
    bool abandoned(uint64_t generation) const;
    void publish(uint64_t generation, std::vector<int64_t> ids);
    void setProgress(const SimilarityProgress&);

    SampleRepository& repo;
    mutable std::mutex stateMutex;
    mutable std::condition_variable wake;
    Job job;
    uint64_t jobGeneration = 0;
    uint64_t seenGeneration = 0;
    bool shuttingDown = false;
    std::vector<int64_t> results;
    uint64_t resultsGeneration = 0;
    std::atomic<bool> running { false };
    SimilarityProgress state;
};

} // namespace sonicator::search
