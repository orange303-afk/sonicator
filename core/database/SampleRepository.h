#pragma once
#include "Database.h"
#include "LibraryQuery.h"
#include "SampleRecord.h"
#include "core/smart/SmartTypes.h"
#include <functional>
#include <map>
#include <optional>
#include <vector>
namespace sonicator {
struct PathEntry
{
    int64_t id = 0;
    juce::String path;
    bool missing = false;
    juce::String containerPath;
};
struct DiscIndexState
{
    int64_t imageSize = 0, imageModified = 0, entryCount = 0;
};
struct IgnoredPath
{
    juce::String path;
    bool folder = false;
    int64_t createdAt = 0;
};
// Lock-free matcher shared by the repository, folder tree, file list and scanner.
bool isPathIgnored(const juce::String& path, const std::vector<IgnoredPath>& entries);
struct RootRelocation
{
    juce::String oldRoot, newRoot;
};
struct FolderRemoval
{
    int rowsRemoved = 0;
    bool wasRoot = false;
};
struct FolderGenreAssignment
{
    int total = 0, assigned = 0, conflicts = 0;
};
struct RelocationResult
{
    int64_t movedFiles = 0, conflicts = 0;
};
// A named query in the library sidebar. `filters` is the JSON written by
// core/database/CollectionFilter.h; it is never interpreted by the catalog itself.
struct SavedCollection
{
    int64_t id = 0;
    juce::String name;
    juce::String filters;
    int64_t createdAt = 0, updatedAt = 0;
};
// One atomic publication of a finished analysis generation.
struct SmartPublication
{
    int64_t sampleId = 0;
    int64_t expectedRevision = 0;      // revision read before the job started
    std::vector<SmartCandidate> candidates;
    std::vector<SmartInput> inputs;
    std::vector<SmartExtraction> extractions;
    // The UCS CatID this pass inferred, if any. The category column is written after the result,
    // so the resolver receives it here rather than reading a value that is still the old one.
    juce::String ucsCategory;
    int extractorVersion = smartExtractorsVersion;
    int resolverVersion = smartResolverVersion;
    int dspVersion = smartDspVersion;
    int64_t generation = 0;            // 0 = allocate a new catalog generation
    juce::String catalogPath;          // empty = no catalog guard
};
struct SmartPublicationOutcome
{
    bool published = false;
    juce::String reason;               // revision-changed, catalog-changed
    int64_t revision = 0;
    SmartResult result;
};
class SampleRepository
{
public:
    explicit SampleRepository(Database& d) : db(d) {}
    void createTables();
    // Refuses a catalog that this build must not touch, without creating, migrating or writing
    // anything. The DAW plug-in calls this instead of createTables(): only the application may
    // migrate the shared catalog, so a plug-in can never make the library unreadable to it.
    void requireCompatibleSchema();
    // The schema version stored in the open catalog (0 for an empty or unknown file).
    int schemaVersionOnDisk();
    // Bumped by SQLite whenever another connection commits. Polling it is how a second window
    // notices the application's edits without re-reading the catalog.
    int64_t dataVersion() const;
    int64_t upsert(const SampleRecord&);
    std::optional<SampleRecord> findByPath(const juce::String&) const;
    std::vector<SampleRecord> page(int limit = 10000, int offset = 0) const;
    std::vector<PathEntry> pathsAfterId(int64_t lastId, int limit = 5000) const;
    std::vector<IgnoredPath> ignoredPaths() const;
    // True when the exact path or any ancestor folder is ignored.
    bool isIgnored(const juce::String& path) const;
    // True only when this exact path has its own ignore entry.
    bool hasExactIgnore(const juce::String& path) const;
    void ignorePath(const juce::String& path, bool folder);
    void unignorePath(const juce::String& path);
    int ignorePaths(const std::vector<juce::String>& paths, bool folder = false);
    int unignorePaths(const std::vector<juce::String>& paths);
    // Clears every folder ignore that covers this path (the path itself or an ancestor). Used when
    // the user explicitly adds a folder that a previous Remove had kept out of parent scans.
    int unignoreCoveringFolders(const juce::String& path);
    // Paths with one of the given formats whose stored analysis failed. Used to migrate rows for
    // formats this build no longer accepts.
    std::vector<juce::String> errorPathsWithFormats(const juce::StringArray& formats) const;
    // Deletes catalog rows for paths whose files were removed, together with exact ignore entries.
    void removeByPaths(const juce::StringArray& paths);
    // Marks rows whose file is a symbolic link. One pass over every path in id order, in small
    // transactions so a scan or the UI is not blocked; the completion marker is catalog-local.
    // Returns false when cancelled. Older catalogs need this once before the view can hide links.
    bool refreshSymlinkFlags(const std::function<bool()>& cancel = {});
    bool symlinkFlagsComplete() const;
    // Used by duplicate cleanup: a replaced copy becomes a link, a restored one stops being one.
    void setSymlinkFlags(const juce::StringArray& paths, bool link);
    // Reads each file's own creation time into samples.created for rows that are still zero: a
    // catalog written before the column existed, or a file that has been reanalysed since. One pass
    // in id order with the same chunked transactions as the symlink pass; false when cancelled.
    bool refreshCreatedDates(const std::function<bool()>& cancel = {});
    bool createdDatesComplete() const;
    void setMissing(const std::vector<int64_t>& ids);
    int count(bool includeIgnored = false) const;
    int countInFolder(const juce::String& folder, bool includeDiscContents = true) const;
    std::vector<SampleRecord> pageInFolder(const juce::String& folder, int limit = 10000, int offset = 0) const;
    // Whole-catalog query. Text, folder and tags are combined with AND; the returned total is the
    // full match count, independent of the requested page.
    LibraryPage query(const LibraryFilter&, int limit = 10000, int offset = 0) const;
    // Every matching ID in the same order as query(). Used by the virtual all-on-one-page view.
    std::vector<int64_t> queryIds(const LibraryFilter&) const;
    // Diagnostic: the plan SQLite chooses for the ID query above. Sorts are expected to reach a
    // matching index; a regression here is a whole-catalog temporary sort.
    juce::String explainQueryIds(const LibraryFilter&) const;
    std::vector<SampleRecord> recordsByIds(const std::vector<int64_t>&) const;
    // The subset of ids that is not hidden by an ignore entry, preserving input order.
    std::vector<int64_t> visibleIds(const std::vector<int64_t>& ids) const;
    // Keeps input order; drops rows that live inside disc images.
    std::vector<int64_t> nonDiscIds(const std::vector<int64_t>& ids) const;
    // Representative id -> partner path for every valid mono L/R stereo pair.
    std::map<int64_t, juce::String> stereoPairPartners(const std::vector<int64_t>& ids) const;
    int countHash(const juce::String&) const;
    void addRoot(const juce::String&);
    // Disc-image contents. Rows are ordinary catalog rows with container_path set and a synthetic
    // path; this API keeps them isolated from real-file bookkeeping and stores the image state so
    // an unchanged image is not walked again.
    std::optional<DiscIndexState> discIndexState(const juce::String& imagePath) const;
    // removeMissing=false is used for a partial listing: upsert what was found, keep earlier rows.
    void replaceDiscContents(const juce::String& imagePath, int64_t imageSize, int64_t imageModified,
                             const std::vector<SampleRecord>& rows, bool removeMissing = true);
    void deleteDiscContents(const juce::String& imagePath);
    // Forget that this image was fully walked (used after a partial listing) so a later scan
    // retries it while keeping the rows already found.
    void invalidateDiscState(const juce::String& imagePath);
    // Drops contents of images that are gone, ignored or no longer catalogued. Returns row count.
    int pruneDiscContents();
    // Deletes every catalog row below a folder. A registered root also loses its root entry; any
    // other folder gets an exact ignore entry so a parent rescan does not restore it. Files on
    // disk are never touched.
    FolderRemoval removeFolder(const juce::String& folder);
    // Drops catalog rows for the given format labels, e.g. formats this build no longer indexes.
    int removeSamplesWithFormats(const juce::StringArray& formats);
    juce::StringArray roots() const;
    int countUnderRoot(const juce::String& root) const;
    // Rewrites every sample path below each old root to the matching new root, preserving the
    // relative structure. Runs in one transaction and keeps ids, tags, stars and analysis data.
    RelocationResult relocateRoots(const std::vector<RootRelocation>&);
    // Consistent SQLite backup through the backup API (WAL-safe). The destination must be new.
    void backupTo(const juce::File& destination);
    // True only for an existing SONICATOR catalog (samples and roots tables with a schema version).
    static bool isCatalog(const juce::File& file);
    std::vector<Tag> tags() const;
    std::vector<Tag> tagsForSample(int64_t sampleId) const;
    std::map<int64_t, std::vector<Tag>> tagsForSamples(const std::vector<int64_t>& sampleIds) const;
    // Every file that carries at least one tag, ascending id. The cloud view reads the tagged part
    // of the catalog in one batch; it never pages the table and never queries per file.
    std::vector<SampleRecord> taggedSamples() const;
    // The stored schema-2 vectors, sample id -> 84 floats. They live in the training table because
    // that is where the extractor wrote them; the map reads them, it never writes there.
    std::map<int64_t, std::vector<float>> feedbackV2() const;
    // Find similar keeps a whole-catalog acoustic cache in its own additive table. A vector is tied
    // to the extractor version and to the file hash it was measured from, so a changed file is
    // measured again instead of being compared through a stale description.
    struct SampleVector
    {
        int64_t sampleId = 0;
        juce::String fileHash;
        int featureVersion = 0;
        float inBandShare = 0.0f;
        std::vector<float> values;
    };
    void storeSampleVector(const SampleVector&);
    // One transaction for a batch of descriptions. The background pass writes sixteen at a time so
    // a 100k-file library does not pay a commit per file; a cancelled pass keeps what it stored.
    void storeSampleVectors(const std::vector<SampleVector>&);
    // Vectors that may still be shown and compared: not ignored, not missing, not a container
    // member, not an unsupported asset, not a stale hash, and not the hidden half of a stereo
    // pair. Ranking must never offer a file the list cannot show.
    std::vector<SampleVector> searchableSampleVectors(int featureVersion) const;
    std::optional<SampleVector> sampleVector(int64_t sampleId) const;
    // Rows that still need a vector for this extractor version: none stored, a different file
    // hash, or an older version. Paged by id, so a caller that gives up on a file that will not
    // decode can move past it instead of asking for it again.
    std::vector<int64_t> sampleIdsMissingVector(int featureVersion, int limit = 128,
                                                int64_t afterId = 0) const;
    // The background pass reads its work as one ordered list: the query's own folder first, then
    // rows whose stored program structure matches the query's, then everything else. The order only
    // decides what is described sooner, so a drum-loop query meets drum loops instead of whatever
    // happens to sit first in the catalog; the search scope stays the whole library. The stored
    // structure is a heuristic here, so a manual override is deliberately not consulted.
    std::vector<int64_t> sampleIdsToDescribe(int featureVersion, const juce::String& folder,
                                             const juce::String& structure) const;
    // The catalog rows the cache is allowed to cover, for an honest "analysed N of M" caption.
    int countSearchableSamples() const;
    int64_t createTag(const juce::String& name, uint32_t colour);
    void setTagColour(int64_t tagId, uint32_t colour);
    bool renameTag(int64_t tagId, const juce::String& name);
    void deleteTag(int64_t tagId);
    void setSampleTag(int64_t sampleId, int64_t tagId, bool assigned);
    void setSampleTag(const std::vector<int64_t>& sampleIds, int64_t tagId, bool assigned);
    // Assigns only missing links and returns how many were actually created. Existing links are
    // never removed, so a repeated bulk assignment is idempotent.
    int assignTag(const std::vector<int64_t>& sampleIds, int64_t tagId);
    struct TagAssignmentOutcome { int added = 0; bool cancelled = false; };
    // One transaction. Cancellation before the commit rolls the whole batch back, so a cancelled
    // batch leaves no partial links. Ids that are not in the catalog are skipped, never errors.
    TagAssignmentOutcome assignTagBatch(const std::vector<int64_t>& sampleIds, int64_t tagId,
                                        const std::function<bool()>& isCancelled,
                                        bool recordEvidence = false);
    struct TagPair { int64_t sampleId = 0, tagId = 0; };
    // AutoTag applies one class per file, so a batch may carry different tag ids. Missing samples
    // or tags are skipped; previous batches stay committed when a later batch fails.
    TagAssignmentOutcome assignTagPairs(const std::vector<TagPair>& pairs,
                                        const std::function<bool()>& isCancelled);
    // Removes every tag link in one transaction. Cancellation rolls the batch back. Tag
    // definitions, stars, smart data and recent-tag history are untouched.
    TagAssignmentOutcome clearTagsBatch(const std::vector<int64_t>& sampleIds,
                                        const std::function<bool()>& isCancelled);
    int countTaggedInFolder(const juce::String& folder) const;
    int countTaggedSamples(const std::vector<int64_t>& sampleIds) const;
    // Last explicitly assigned tags, newest first. Stored per catalog; deleted tags fall out of
    // the join and renamed tags keep their current name.
    void recordRecentTag(int64_t tagId);
    std::vector<Tag> recentTags(int limit = 5) const;
    // Personal assignment counter, one row per tag. Explicit user assignments only: AutoTag and
    // Reset tags never touch it, matching the recent-tag rule. The round tag menu ranks by it.
    void recordTagUse(int64_t tagId, int64_t nowMs = -1);
    // Tags ordered for the round menu: recent and frequent first. score = (use_count + 0.5) *
    // 2^(-ageDays/30); tags with no recorded use score 0 and sort by name. nowMs is injectable so
    // tests do not depend on the clock.
    std::vector<Tag> rankedTags(int limit = 15, int64_t nowMs = -1) const;
    // Every catalogued sample inside a folder and its descendants. Separator-aware, independent
    // of search, tags, stars, duplicate filters and pagination. Empty folder means no scope.
    std::vector<int64_t> idsInFolder(const juce::String& folder, bool includeDiscContents = true) const;
    // Physical files below a folder and every subfolder, independent of table filters, pagination
    // and stereo-pair visibility. Container rows are excluded. At most `limit` entries are read,
    // so a caller can detect an oversized folder without loading it. Ignored paths stay in this
    // raw listing; the caller decides how to report them.
    std::vector<PathEntry> physicalPathsInFolder(const juce::String& folder, int limit = 100001) const;
    int countWithTagInFolder(const juce::String& folder, int64_t tagId) const;
    void setStarred(const std::vector<int64_t>& sampleIds, bool starred);
    // Rebuilds the byte-identical duplicate groups (same full SHA-256 and size).
    // Rebuilds duplicate and stereo-pair groups. Pass a cancel check to stop between groups: the
    // whole rebuild is one transaction, so a cancelled pass rolls back and leaves the previous
    // groups in place. Returns false when cancelled (or cancelled before it started).
    bool refreshDuplicates(const std::function<bool()>& cancel = {});
    void updateDuplicateRepresentative(int64_t sampleId);
    void updateDuplicateRepresentatives(const std::vector<int64_t>& sampleIds);
    std::map<int64_t,int> duplicateCounts(const std::vector<int64_t>& sampleIds) const;
    struct DuplicateInfo { int groupSize = 0; int64_t representativeId = 0; juce::String representativePath; };
    std::optional<DuplicateInfo> duplicateInfo(int64_t sampleId) const;
    std::vector<SampleRecord> duplicateMembers(int64_t sampleId) const;
    // Byte-identical groups from the duplicates table, largest first. Members keep path order;
    // the catalog's representative is first. At most `maxGroups` groups are returned.
    struct DuplicateMember { int64_t id = 0; juce::String path; int64_t size = 0; bool missing = false; };
    struct DuplicateGroup { juce::String hash; int64_t size = 0; std::vector<DuplicateMember> members; };
    std::vector<DuplicateGroup> duplicateGroups(int maxGroups = 500) const;
    // Rebuilds only these groups after rows or files changed in them.
    void refreshDuplicateHashes(const juce::StringArray& hashes);
    // Lower-cased name + newline + lower-cased path, used by whole-catalog text search.
    static juce::String searchKey(const juce::String& name, const juce::String& path);
    // Phase 2 smart analysis. Candidates and overrides are stored separately from measured
    // Phase 1 features, so reanalysis never rewrites them and a rescan never clears them.
    void replaceSmartCandidates(int64_t sampleId, const std::vector<SmartCandidate>&);
    std::vector<SmartCandidate> smartCandidates(int64_t sampleId) const;
    void setSmartResult(int64_t sampleId, const SmartResult&);
    std::optional<SmartResult> smartResult(int64_t sampleId) const;
    // Revision of the stored result; 0 when nothing was published yet. A job reads it before
    // analysis and passes it back to publishSmartAnalysis, so a stale job cannot overwrite a
    // newer result.
    int64_t smartRevision(int64_t sampleId) const;
    // Publishes candidates, extractions, input fingerprints and the resolved result in one
    // transaction. Overrides are read inside that transaction and survive untouched.
    SmartPublicationOutcome publishSmartAnalysis(const SmartPublication&);
    // Keeps the last completed values but marks them as not current. Used when a dependency
    // changed during analysis or an extractor version is behind.
    void markSmartStale(int64_t sampleId);
    // Records a structured failure without discarding the previous completed generation.
    void markSmartError(int64_t sampleId, const juce::String& code, const juce::String& message);
    std::optional<SmartFailure> smartFailure(int64_t sampleId) const;
    void setSmartOverride(int64_t sampleId, SmartField field, const SmartOverride&);
    // One-time recursive manual assignment. Ignores table filters; excludes ignored paths but
    // includes hidden stereo partners. A conflicting override blocks ALL writes unless confirmed.
    // One transaction; safe to run on a worker. No audio files or other fields are changed.
    FolderGenreAssignment setGenreInFolder(const juce::String& folder, const juce::String& genre,
                                           bool replaceManual = false);
    void clearSmartOverride(int64_t sampleId, SmartField field);
    SmartOverrideMap smartOverrides(int64_t sampleId) const;
    // Built-in genres followed by remembered manual names, folded-case deduplicated. Catalog-local;
    // clearing/deleting an assignment does not forget its genre. Each menu captures this list.
    juce::StringArray genreNames() const;
    std::vector<SmartExtraction> smartExtractions(int64_t sampleId) const;
    // Effective Type/BPM/Key for a block of rows, with overrides applied. Used by the library
    // columns and the selection status bar; never loads the whole catalog.
    std::map<int64_t, SmartDisplay> smartDisplays(const std::vector<int64_t>& sampleIds) const;
    // Samples whose result is missing, stale, failed or produced by another version, ordered by
    // id. Discovery of changed sidecars happens in the service by comparing fingerprints.
    std::vector<int64_t> samplesNeedingSmartAnalysis(int64_t afterId, int limit,
        int extractorVersion = smartExtractorsVersion,
        int resolverVersion = smartResolverVersion,
        int dspVersion = smartDspVersion) const;
    // Completed results, used by the incremental pass to verify their stored fingerprints.
    std::vector<int64_t> samplesWithSmartResultAfterId(int64_t afterId, int limit) const;
    void setSmartInputs(int64_t sampleId, const std::vector<SmartInput>&);
    std::vector<SmartInput> smartInputs(int64_t sampleId) const;
    std::optional<SampleRecord> findById(int64_t) const;

    // Custom types & ML feedback prototypes
    // Where a feedback row came from. Only `user` and `approved` rows may leave the machine:
    // `approved` is an AutoTag proposal the person reviewed and applied, `autoTag` is the app's
    // own guess, and `legacy` predates the column, so its provenance is unknown.
    enum class FeedbackOrigin { user, approved, autoTag, legacy };
    struct FeedbackRecord
    {
        int64_t sampleId = 0;
        juce::String fileHash;
        juce::String targetType;
        // True only when a person set or corrected the Type field. A resolved type copied into the
        // row by a tag action is carried in targetType for display, but is not evidence.
        bool typeConfirmed = false;
        juce::StringArray tags;
        // Tags with explicit per-sample evidence: the person assigned them or ticked the AutoTag
        // proposal. Inherited catalog tags and unreviewed guesses are not here.
        juce::StringArray confirmedTags;
        // A row written by a person or a reviewed proposal before per-tag evidence existed: its tag
        // list was the evidence. Kept so an upgraded catalog does not lose its tag examples when the
        // evidence table is first populated.
        bool tagsConfirmed = false;
        std::vector<float> features;
        // Schema 16: the v2 vector sits next to the v1 one until a background pass fills it.
        int featureSchema = 1;
        std::vector<float> featuresV2;
        int64_t updatedAt = 0;
    };
    std::vector<juce::String> customTypes() const;
    bool addCustomType(const juce::String& name);
    // Smart collections are additive: the table is created by the application and an older
    // catalog without it simply reports none. The plug-in must not migrate the shared catalog.
    bool hasSavedCollections() const;
    std::vector<SavedCollection> smartCollections() const;
    // Returns the new id, or 0 when the name is empty or already exists.
    int64_t createSavedCollection(const juce::String& name, const juce::String& filters);
    // Rename is refused when the name is empty or belongs to another collection.
    bool renameSavedCollection(int64_t id, const juce::String& name);
    bool deleteSavedCollection(int64_t id);
    void recordFeedback(int64_t sampleId, const juce::String& targetType,
                        const juce::StringArray& tags, const std::vector<float>& features,
                        FeedbackOrigin origin);
    // Stores the featureSchema-2 vector and marks the row as schema 2. The v1 vector stays.
    void setFeedbackV2(int64_t sampleId, const std::vector<float>& features);
    std::optional<FeedbackRecord> feedbackForSample(int64_t sampleId) const;
    // Rewrites the audio-derived columns of an existing feedback row: file hash, v1 vector, v2
    // vector and updated_at. Labels, target type and origin stay untouched. False when no row.
    bool refreshFeedbackAudio(int64_t sampleId, const juce::String& fileHash,
                              const std::vector<float>& featuresV1,
                              const std::vector<float>& featuresV2);
    // True when the row was written by a person; a later machine write leaves it untouched.
    bool hasUserFeedback(int64_t sampleId) const;
    // Marks changed rows so the contribution watermark re-sends their current labels.
    void touchFeedback(const std::vector<int64_t>& sampleIds);
    void removeFeedback(int64_t sampleId);
    // Per-sample tag provenance. An assignment by a person or a reviewed AutoTag proposal records
    // evidence for that one tag and clears its suppression; removing it withdraws the evidence and
    // suppresses the tag so AutoTag does not propose it again. Catalog inheritance and unreviewed
    // suggestions never call these, so they cannot become training examples.
    void recordTagEvidence(int64_t sampleId, int64_t tagId, bool confirmed);
    void recordTagEvidence(const std::vector<int64_t>& sampleIds, int64_t tagId, bool confirmed);
    juce::StringArray confirmedTagNames(int64_t sampleId) const;
    std::vector<int64_t> suppressedTagIds(int64_t sampleId) const;
    std::vector<FeedbackRecord> allFeedback() const;
    // One row of the feedback table for a sample. sample_id is the primary key, so this is a point
    // lookup: per-sample loops must use it instead of scanning allFeedback() once per id, which
    // copies every feature blob for every selected file and holds the catalog lock while it does.
    std::optional<FeedbackRecord> feedbackFor(int64_t sampleId) const;

    // A confirmed sample shaped for the contribution intake: no path, no file hash and no
    // sample id, only what the model learns from.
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
    // Confirmed samples whose feedback changed after `afterUpdatedAt`, oldest first.
    std::vector<ContributionRecord> contributionRecords(int64_t afterUpdatedAt, int limit) const;
    // Per-catalog marker: the highest updatedAt already accepted by the intake, or 0.
    int64_t contributionWatermark() const;
    void setContributionWatermark(int64_t);
    juce::StringArray builtinTagNames() const;

    // Sound Design (UCS categories). A sample carries at most one CatID; the source says who wrote
    // it. `manualClear` is a deliberate removal by a person: it stays as the source so a later
    // file-name import cannot silently restore the value. Manual assignments always win; an import
    // only fills rows whose source is `none`, `fileName` or `inferred`, and the automatic inference
    // never replaces a CatID read from a UCS file name.
    enum class UcsSource { none = 0, manual = 1, fileName = 2, manualClear = 3, inferred = 4 };
    struct UcsWriteOutcome { int changed = 0, skipped = 0; bool cancelled = false; };
    // One transaction, safe on a worker. `catId` is a CatID from the UCS table; an empty value with
    // `manual` records a manual clear. Rows that are not in the catalog are skipped, never errors.
    UcsWriteOutcome setUcsCategory(const std::vector<int64_t>& sampleIds, const juce::String& catId,
                                   UcsSource source, const std::function<bool()>& isCancelled = {});
    struct UcsPair { int64_t sampleId = 0; juce::String catId; };
    // A file-name import reads a different CatID per row, so the plan arrives as pairs. The same
    // precedence rule applies: a row a person assigned or deliberately cleared is never touched.
    UcsWriteOutcome setUcsCategoryPairs(const std::vector<UcsPair>& pairs, UcsSource source,
                                        const std::function<bool()>& isCancelled = {});
    std::map<int64_t, juce::String> ucsCategories(const std::vector<int64_t>& sampleIds) const;
    std::map<int64_t, int> ucsSources(const std::vector<int64_t>& sampleIds) const;
    juce::String ucsCategory(int64_t sampleId) const;
    int ucsSource(int64_t sampleId) const;
    // True when this catalog carries the Sound Design columns. They are additive and only the
    // application's catalog open creates them, so a plug-in that opens a catalog written by an
    // older build must not sort or filter by a column that is not there yet.
    bool hasUcsColumns() const;

    // Identity of the catalog this repository writes to. A background job captures it at start
    // and refuses to publish into a different catalog.
    juce::String catalogPath() const { return db.file().getFullPathName(); }
private:
    std::vector<IgnoredPath> ignoredPathsLocked() const;
    // Caller holds db.mutex and an open transaction.
    void unignorePathLocked(const juce::String& path);
    void updateDuplicateRepresentativesLocked(const std::vector<int64_t>& sampleIds);
    int64_t upsertLocked(const SampleRecord&, const std::vector<IgnoredPath>* ignoredEntries = nullptr);
    std::vector<juce::String> discPathsLocked(const juce::String& imagePath) const;
    Database& db;
};
} // namespace sonicator
