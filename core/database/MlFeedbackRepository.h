#pragma once
#include "Database.h"
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace sonicator {

class MlFeedbackRepository
{
public:
    struct SampleVector
    {
        int64_t sampleId = 0;
        juce::String fileHash;
        int featureVersion = 0;
        float inBandShare = 0.0f;
        std::vector<float> values;
    };

    enum class FeedbackOrigin { user, approved, autoTag, legacy };

    struct FeedbackRecord
    {
        int64_t sampleId = 0;
        juce::String fileHash;
        juce::String targetType;
        // True only when a person set or corrected the Type field.
        bool typeConfirmed = false;
        juce::StringArray tags;
        // Tags with explicit per-sample evidence.
        juce::StringArray confirmedTags;
        bool tagsConfirmed = false;
        std::vector<float> features;
        int featureSchema = 1;
        std::vector<float> featuresV2;
        int64_t updatedAt = 0;
    };

    struct ContributionRecord
    {
        juce::String recordId;       // stable per row; a correction reuses it
        juce::String targetType;
        bool typeConfirmed = false;  // true only when a person set the type
        bool withdrawn = false;      // latest version cleared every confirmed label
        juce::StringArray tags;
        std::vector<float> features;
        int featureSchema = 1;
        std::vector<float> featuresV2;
        juce::String key;            // empty when unknown
        double bpm = 0.0;
        bool hasBpm = false;
        int64_t updatedAt = 0;
    };

    explicit MlFeedbackRepository(Database& d) : db(d) {}

    std::map<int64_t, std::vector<float>> feedbackV2() const;
    void storeSampleVector(const SampleVector&);
    void storeSampleVectors(const std::vector<SampleVector>&);
    std::vector<SampleVector> searchableSampleVectors(int featureVersion) const;
    std::optional<SampleVector> sampleVector(int64_t sampleId) const;
    std::vector<int64_t> sampleIdsMissingVector(int featureVersion, int limit = 128,
                                                int64_t afterId = 0) const;
    std::vector<int64_t> sampleIdsToDescribe(int featureVersion,
                                             const juce::String& folder,
                                             const juce::String& structure) const;
    int countSearchableSamples() const;

    void recordFeedback(int64_t sampleId, const juce::String& targetType,
                        const juce::StringArray& tags, const std::vector<float>& features,
                        FeedbackOrigin origin);
    void setFeedbackV2(int64_t sampleId, const std::vector<float>& features);
    std::optional<FeedbackRecord> feedbackForSample(int64_t sampleId) const;
    bool refreshFeedbackAudio(int64_t sampleId, const juce::String& fileHash,
                              const std::vector<float>& featuresV1,
                              const std::vector<float>& featuresV2);
    bool hasUserFeedback(int64_t sampleId) const;
    void touchFeedback(const std::vector<int64_t>& sampleIds);
    void removeFeedback(int64_t sampleId);
    std::vector<FeedbackRecord> allFeedback() const;
    std::optional<FeedbackRecord> feedbackFor(int64_t sampleId) const;
    std::vector<ContributionRecord> contributionRecords(int64_t afterUpdatedAt, int limit) const;
    int64_t contributionWatermark() const;
    void setContributionWatermark(int64_t value);

private:
    Database& db;
};

} // namespace sonicator
