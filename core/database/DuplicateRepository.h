#pragma once
#include "Database.h"
#include "SampleRecord.h"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace sonicator {

class DuplicateRepository
{
public:
    struct DuplicateInfo
    {
        int groupSize = 0;
        int64_t representativeId = 0;
        juce::String representativePath;
    };

    struct DuplicateMember
    {
        int64_t id = 0;
        juce::String path;
        int64_t size = 0;
        bool missing = false;
    };

    struct DuplicateGroup
    {
        juce::String hash;
        int64_t size = 0;
        std::vector<DuplicateMember> members;
    };

    explicit DuplicateRepository(Database& d) : db(d) {}

    static void updateDuplicateRepresentativesLocked(sqlite3* handle,
                                                   const std::vector<int64_t>& sampleIds);
    void updateDuplicateRepresentative(int64_t sampleId);
    void updateDuplicateRepresentatives(const std::vector<int64_t>& sampleIds);

    bool refreshDuplicates(const std::function<bool()>& cancel = {});
    std::map<int64_t, int> duplicateCounts(const std::vector<int64_t>& sampleIds) const;
    std::optional<DuplicateInfo> duplicateInfo(int64_t sampleId) const;
    std::vector<SampleRecord> duplicateMembers(int64_t sampleId) const;
    std::vector<DuplicateGroup> duplicateGroups(int maxGroups = 500) const;
    void refreshDuplicateHashes(const juce::StringArray& hashes);
    std::map<int64_t, juce::String> stereoPairPartners(const std::vector<int64_t>& ids) const;

private:
    Database& db;
};

} // namespace sonicator
