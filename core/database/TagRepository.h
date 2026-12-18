#pragma once
#include "Database.h"
#include "LibraryQuery.h"
#include "SampleRecord.h"
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace sonicator {

class TagRepository
{
public:
    struct TagAssignmentOutcome
    {
        int added = 0;
        bool cancelled = false;
    };

    struct TagPair
    {
        int64_t sampleId = 0, tagId = 0;
    };

    explicit TagRepository(Database& d) : db(d) {}

    std::vector<Tag> tags() const;
    std::vector<Tag> tagsForSample(int64_t sampleId) const;
    std::map<int64_t, std::vector<Tag>> tagsForSamples(const std::vector<int64_t>& sampleIds) const;
    std::vector<SampleRecord> taggedSamples() const;

    int64_t createTag(const juce::String& name, uint32_t colour);
    void setTagColour(int64_t tagId, uint32_t colour);
    bool renameTag(int64_t tagId, const juce::String& name);
    void deleteTag(int64_t tagId);

    void setSampleTag(int64_t sampleId, int64_t tagId, bool assigned);
    void setSampleTag(const std::vector<int64_t>& sampleIds, int64_t tagId, bool assigned);
    void recordTagEvidence(int64_t sampleId, int64_t tagId, bool confirmed);
    void recordTagEvidence(const std::vector<int64_t>& sampleIds, int64_t tagId, bool confirmed);
    // Records an explicit rejection/suppression of a model suggestion without touching sample_tags
    // or existing ml_tag_evidence (if the tag isn't assigned).
    void suppressTag(int64_t sampleId, int64_t tagId);
    // Records an explicit rejection of a model-proposed label that does not yet have a tag row.
    void suppressTagLabel(int64_t sampleId, const juce::String& label);
    juce::StringArray confirmedTagNames(int64_t sampleId) const;
    std::vector<int64_t> suppressedTagIds(int64_t sampleId) const;
    juce::StringArray suppressedTagLabels(int64_t sampleId) const;

    int assignTag(const std::vector<int64_t>& sampleIds, int64_t tagId);
    TagAssignmentOutcome assignTagBatch(const std::vector<int64_t>& sampleIds, int64_t tagId,
                                        const std::function<bool()>& isCancelled = {},
                                        bool recordEvidence = false);
    TagAssignmentOutcome assignTagPairs(const std::vector<TagPair>& pairs,
                                        const std::function<bool()>& isCancelled = {});
    TagAssignmentOutcome clearTagsBatch(const std::vector<int64_t>& sampleIds,
                                        const std::function<bool()>& isCancelled = {});

    int countTaggedInFolder(const juce::String& folder) const;
    int countTaggedSamples(const std::vector<int64_t>& sampleIds) const;
    int countWithTagInFolder(const juce::String& folder, int64_t tagId) const;

    void recordRecentTag(int64_t tagId);
    std::vector<Tag> recentTags(int limit = 5) const;
    void recordTagUse(int64_t tagId, int64_t nowMs = -1);
    // Tags ordered for the round menu: recent and frequent first.
    std::vector<Tag> rankedTags(int limit = 15, int64_t nowMs = -1) const;
    juce::StringArray builtinTagNames() const;

private:
    Database& db;
};

} // namespace sonicator
