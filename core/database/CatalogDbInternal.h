#pragma once
#include "CatalogSchema.h"
#include "Database.h"
#include "LibraryQuery.h"
#include "MlFeedbackRepository.h"
#include "SampleRecord.h"
#include "SqliteHelpers.h"
#include "core/smart/SmartTypes.h"
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace sonicator::detail {

struct DatabaseAccess
{
    static sqlite3* handle(Database& db) noexcept { return db.handle; }
    static sqlite3* handle(const Database& db) noexcept { return db.handle; }
    static std::mutex& mutex(const Database& db) noexcept { return db.mutex; }
};

inline constexpr auto sampleColumns =
    "id,path,name,hash,format,error,size,modified,analyzed,duration,rate,bits,channels,version,"
    "peak,rms,centroid,rolloff,flatness,missing,starred,compatibility,container_path,disc_entry,"
    "disc_parent,disc_partner,disc_path,is_link,created";

inline constexpr int schemaVersion = catalogSchemaVersion;

// Tag history started at schema 15 and must not follow later database bumps.
inline constexpr int tagHistorySchemaVersion = 15;

// Rows the find-similar cache may cover. The same clause is used by the vector reader, the missing
// list and the count, so "analysed N of M" and the ranking cannot disagree about what is searchable.
inline constexpr const char* searchableSampleSql =
    " s.ignored=0 AND s.missing=0 AND s.container_path='' AND s.version NOT IN (-1,-2)"
    " AND s.compatibility NOT IN (2,3)"
    " AND NOT EXISTS(SELECT 1 FROM stereo_pairs p WHERE p.sample_id=s.id AND p.is_representative=0)";

struct StandardTag
{
    const char* name;
    uint32_t colour;
};

inline constexpr std::array<StandardTag, 27> standardTags {{
    { "Kick", 0xffe05a5a }, { "Snare", 0xffe08a45 }, { "Clap", 0xffe0b84a },
    { "Hat", 0xffd7dd6a }, { "Percussion", 0xff8fd06a }, { "Bass", 0xff4fb8c8 },
    { "Sub", 0xff4f8fd0 }, { "Lead", 0xff7a6aea }, { "Pad", 0xffa96ae0 },
    { "Synth", 0xff956fee },
    { "Keys", 0xffd06ab8 }, { "Guitar", 0xffd06a7a }, { "Vocal", 0xff6ad0a0 },
    { "FX", 0xff8a8f9c }, { "Loop", 0xff9ad06a }, { "One-shot", 0xffc8a06a },
    { "Crash", 0xffe07a4a }, { "Ride", 0xffd9b45a }, { "Tom", 0xff9ac06a },
    { "Rim", 0xffc0a06a }, { "Fill", 0xffb0b0b0 }, { "Riser", 0xff6ac0d0 },
    { "Downfilter", 0xff7a8ad0 }, { "Upfilter", 0xffb07ad0 }, { "Snap", 0xffe09a6a },
    { "Shaker", 0xffc8d06a }, { "Tamb", 0xffe0c05a }
}};

// Added by schema 9. An upgrade inserts only these, so a user-deleted older tag is not recreated.
inline constexpr std::array<StandardTag, 11> schema9Tags {{
    { "Crash", 0xffe07a4a }, { "Ride", 0xffd9b45a }, { "Tom", 0xff9ac06a },
    { "Rim", 0xffc0a06a }, { "Fill", 0xffb0b0b0 }, { "Riser", 0xff6ac0d0 },
    { "Downfilter", 0xff7a8ad0 }, { "Upfilter", 0xffb07ad0 }, { "Snap", 0xffe09a6a },
    { "Shaker", 0xffc8d06a }, { "Tamb", 0xffe0c05a }
}};

struct FilterSql
{
    juce::String where = " WHERE 1";
    std::vector<std::variant<juce::String, int64_t, double>> params;
};

SampleRecord readSampleRecord(const Statement& s);
Tag readTagRow(const Statement& s, int offset, int countColumn = -1);

juce::String nativePath(const juce::String& path);
juce::String nativeFolder(const juce::String& path);
std::pair<juce::String, juce::String> folderRange(const juce::String& folder);
juce::String parentPath(const juce::String& path);
std::pair<juce::String, int> makePairKey(const SampleRecord& record);

juce::String escapeLike(const juce::String& value);
juce::juce_wchar foldCase(juce::juce_wchar c);
juce::String foldForSearch(const juce::String& text);
juce::String computeSearchKey(const juce::String& name, const juce::String& path);

std::vector<IgnoredPath> ignoredPathsLocked(sqlite3* handle);
void appendIgnore(FilterSql& target, const std::vector<IgnoredPath>& ignored);
void appendStereoVisibility(FilterSql& target);
int bindFilter(Statement& statement, const FilterSql& sql);

juce::String effectiveTypeSql();
juce::String effectiveBpmSql();
juce::String effectiveKeyTonicSql();
juce::String effectiveKeyModeSql();
juce::String effectiveGenreSql();
juce::String effectiveStructureSql();

void rememberGenre(sqlite3* db, const juce::String& text);

SmartOverrideMap readSmartOverrides(sqlite3* h, int64_t sampleId, StatementCache* cache = nullptr);
std::vector<SmartCandidate> readSmartCandidates(sqlite3* h, int64_t sampleId);
std::vector<SmartInput> readSmartInputs(sqlite3* h, int64_t sampleId);
std::vector<SmartExtraction> readSmartExtractions(sqlite3* h, int64_t sampleId);
std::optional<SmartResult> readSmartResult(sqlite3* h, int64_t sampleId);

void writeSampleVector(sqlite3*, const MlFeedbackRepository::SampleVector&, StatementCache* = nullptr);
void writeSmartCandidates(sqlite3* h, int64_t sampleId, const std::vector<SmartCandidate>& candidates, StatementCache* cache = nullptr);
void writeSmartInputs(sqlite3* h, int64_t sampleId, const std::vector<SmartInput>& inputs, StatementCache* cache = nullptr);
void writeSmartExtractions(sqlite3* h, int64_t sampleId, const std::vector<SmartExtraction>& extractions, StatementCache* cache = nullptr);
void refreshEffectiveValues(sqlite3* h, int64_t sampleId, StatementCache* cache = nullptr);
void writeSmartResult(sqlite3* h, int64_t sampleId, const SmartResult& r, StatementCache* cache = nullptr);
int64_t nextSmartGeneration(sqlite3* h, StatementCache* cache = nullptr);
void clearSmartFailure(sqlite3* h, int64_t sampleId, StatementCache* cache = nullptr);
void writeSmartFailure(sqlite3* h, int64_t sampleId, const juce::String& code, const juce::String& message);
SmartResult resolvedFromStored(sqlite3* h, int64_t sampleId, bool* found);
void refreshCategoryEffectiveValues(sqlite3* h, int64_t sampleId);

void refreshFeedbackTagEvidence(sqlite3* handle, int64_t sampleId);

void clearInapplicableFieldValues(sqlite3* h);
void normaliseCatalogPaths(sqlite3* handle);
void ensureColumn(sqlite3* handle, const char* table, const char* column, const char* definition);
void backupDatabase(sqlite3* source, const juce::File& destination);

bool hasMetaFlagLocked(sqlite3* handle, const char* key);
void setMetaFlagLocked(sqlite3* handle, const char* key, int64_t value);
bool hasReadyEffStructureLocked(sqlite3* handle);
bool hasSearchFtsTableLocked(sqlite3* handle);
bool hasReadySearchFtsLocked(sqlite3* handle);
void upsertSearchFtsLocked(sqlite3* handle, int64_t id, const juce::String& key);
void deleteSearchFtsByIdLocked(sqlite3* handle, int64_t id);
void deleteSearchFtsByPathLocked(sqlite3* handle, const juce::String& path);
void deleteSearchFtsByContainerLocked(sqlite3* handle, const juce::String& containerPath);

} // namespace sonicator::detail
