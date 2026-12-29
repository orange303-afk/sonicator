#pragma once
#include "Database.h"
#include "MlFeedbackRepository.h"
#include "core/smart/SmartTypes.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace sonicator {
namespace detail { class StatementCache; }

struct FolderGenreAssignment
{
    int total = 0, assigned = 0, conflicts = 0;
};

// One atomic publication of a finished analysis generation.
struct SmartPublication
{
    int64_t sampleId = 0;
    int64_t expectedRevision = 0;      // revision read before the job started
    std::vector<SmartCandidate> candidates;
    std::vector<SmartInput> inputs;
    std::vector<SmartExtraction> extractions;
    // The inferred CatID can be published atomically with the extraction settings.
    juce::String ucsCategory;
    int extractorVersion = smartExtractorsVersion;
    int resolverVersion = smartResolverVersion;
    int dspVersion = smartDspVersion;
    int64_t generation = 0;            // 0 = allocate a new catalog generation
    juce::String catalogPath;          // empty = no catalog guard
    bool publishInference = false;
    std::optional<MlFeedbackRepository::SampleVector> sampleVector;
};

struct SmartPublicationOutcome
{
    bool published = false;
    juce::String reason;               // revision-changed, catalog-changed
    int64_t revision = 0;
    SmartResult result;
};

class SmartMetadataRepository
{
public:
    enum class UcsSource { none = 0, manual = 1, fileName = 2, manualClear = 3, inferred = 4, embedded = 5 };
    struct UcsWriteOutcome { int changed = 0, skipped = 0; bool cancelled = false; };
    struct UcsPair { int64_t sampleId = 0; juce::String catId; };

    explicit SmartMetadataRepository(Database&);
    ~SmartMetadataRepository();

    void replaceSmartCandidates(int64_t sampleId, const std::vector<SmartCandidate>&);
    std::vector<SmartCandidate> smartCandidates(int64_t sampleId) const;
    void setSmartResult(int64_t sampleId, const SmartResult&);
    std::optional<SmartResult> smartResult(int64_t sampleId) const;
    int64_t smartRevision(int64_t sampleId) const;
    SmartPublicationOutcome publishSmartAnalysis(const SmartPublication&);
    void markSmartStale(int64_t sampleId);
    void markSmartError(int64_t sampleId, const juce::String& code, const juce::String& message);
    std::optional<SmartFailure> smartFailure(int64_t sampleId) const;
    void setSmartOverride(int64_t sampleId, SmartField field, const SmartOverride& value);
    FolderGenreAssignment setGenreInFolder(const juce::String& folder, const juce::String& genre,
                                           bool replaceManual = false);
    void clearSmartOverride(int64_t sampleId, SmartField field);
    SmartOverrideMap smartOverrides(int64_t sampleId) const;
    juce::StringArray genreNames() const;
    std::vector<SmartExtraction> smartExtractions(int64_t sampleId) const;
    std::map<int64_t, SmartDisplay> smartDisplays(const std::vector<int64_t>& sampleIds) const;
    void setSmartInputs(int64_t sampleId, const std::vector<SmartInput>&);
    std::vector<SmartInput> smartInputs(int64_t sampleId) const;
    struct InputCheck
    {
        juce::String path;
        std::vector<SmartInput> inputs;
        bool canResume = false;
    };
    // Read a bounded snapshot. Callers probe the filesystem after releasing the DB lock.
    std::map<int64_t, InputCheck> inputChecks(std::span<const int64_t> ids, bool soundDesign) const;
    std::vector<int64_t> samplesNeedingSmartAnalysis(
        int64_t afterId, int limit,
        int extractorVersion = smartExtractorsVersion,
        int resolverVersion = smartResolverVersion,
        int dspVersion = smartDspVersion) const;
    std::vector<int64_t> samplesWithSmartResultAfterId(int64_t afterId, int limit) const;

    std::vector<juce::String> customTypes() const;
    bool addCustomType(const juce::String& name);

    UcsWriteOutcome setUcsCategory(const std::vector<int64_t>& sampleIds, const juce::String& catId,
                                   UcsSource source, const std::function<bool()>& isCancelled = {});
    UcsWriteOutcome setUcsCategoryPairs(const std::vector<UcsPair>& pairs, UcsSource source,
                                        const std::function<bool()>& isCancelled = {});
    std::map<int64_t, juce::String> ucsCategories(const std::vector<int64_t>& sampleIds) const;
    std::map<int64_t, int> ucsSources(const std::vector<int64_t>& sampleIds) const;
    juce::String ucsCategory(int64_t sampleId) const;
    int ucsSource(int64_t sampleId) const;
    bool hasUcsColumns() const;

private:
    Database& db;
    std::unique_ptr<detail::StatementCache> writes;
};

} // namespace sonicator
