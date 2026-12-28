#include "MlFeedbackRepository.h"
#include "CatalogDbInternal.h"
#include "SqliteHelpers.h"
#include "core/smart/KeyNames.h"

namespace sonicator {
namespace {

void bindVector(detail::Statement& s, const MlFeedbackRepository::SampleVector& vector, int64_t now)
{
    s.integer(1, vector.sampleId);
    s.text(2, vector.fileHash);
    s.integer(3, vector.featureVersion);
    s.integer(4, (int64_t) vector.values.size());
    s.real(5, vector.inBandShare);
    s.blob(6, vector.values.data(), (int) (vector.values.size() * sizeof(float)));
    s.integer(7, now);
}

constexpr auto storeVectorSql =
    "INSERT INTO sample_vectors(sample_id,file_hash,feature_version,dimensions,in_band_share,vector,updated_at)"
    " VALUES(?,?,?,?,?,?,?) ON CONFLICT(sample_id) DO UPDATE SET"
    " file_hash=excluded.file_hash, feature_version=excluded.feature_version,"
    " dimensions=excluded.dimensions, in_band_share=excluded.in_band_share,"
    " vector=excluded.vector, updated_at=excluded.updated_at";

const char* feedbackOriginName(MlFeedbackRepository::FeedbackOrigin origin)
{
    switch (origin)
    {
        case MlFeedbackRepository::FeedbackOrigin::user: return "user";
        case MlFeedbackRepository::FeedbackOrigin::approved: return "approved";
        case MlFeedbackRepository::FeedbackOrigin::autoTag: return "auto";
        case MlFeedbackRepository::FeedbackOrigin::legacy: return "legacy";
    }
    return "legacy";
}

MlFeedbackRepository::FeedbackRecord readFeedbackRow(const detail::Statement& s)
{
    MlFeedbackRepository::FeedbackRecord r;
    r.sampleId = s.integer(0);
    r.fileHash = s.text(1);
    r.targetType = s.text(2);
    r.tags.addTokens(s.text(3), ",", "");
    r.tags.trim();
    r.tags.removeEmptyStrings();
    const auto* blobData = reinterpret_cast<const float*>(s.blob(4));
    const int numBytes = s.bytes(4);
    if (blobData != nullptr && numBytes > 0)
    {
        const size_t numFloats = (size_t) numBytes / sizeof(float);
        r.features.assign(blobData, blobData + numFloats);
    }
    r.updatedAt = s.integer(5);
    r.featureSchema = (int) s.integer(6);
    const auto* v2Data = reinterpret_cast<const float*>(s.blob(7));
    const int v2Bytes = s.bytes(7);
    if (v2Data != nullptr && v2Bytes > 0)
    {
        const size_t numFloats = (size_t) v2Bytes / sizeof(float);
        r.featuresV2.assign(v2Data, v2Data + numFloats);
    }
    r.typeConfirmed = s.integer(8) != 0;
    r.confirmedTags.addTokens(s.text(9), ",", "");
    r.confirmedTags.trim();
    r.confirmedTags.removeEmptyStrings();
    r.confirmedTags.sort(true);
    r.tagsConfirmed = s.integer(10) != 0;
    return r;
}

} // namespace

std::map<int64_t, std::vector<float>> MlFeedbackRepository::feedbackV2() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT sample_id, features_v2 FROM ml_feedback_samples WHERE features_v2 IS NOT NULL");
    std::map<int64_t, std::vector<float>> out;
    while (s.step())
    {
        const auto* data = reinterpret_cast<const float*>(s.blob(1));
        const int bytes = s.bytes(1);
        if (data == nullptr || bytes < (int) (sizeof(float) * 84)) continue;
        out[s.integer(0)] = std::vector<float>(data, data + (bytes / (int) sizeof(float)));
    }
    return out;
}

void detail::writeSampleVector(sqlite3* handle, const MlFeedbackRepository::SampleVector& vector,
                               detail::StatementCache* cache)
{
    detail::Statement s(handle, cache, storeVectorSql);
    bindVector(s, vector, juce::Time::currentTimeMillis());
    s.step();
}

void MlFeedbackRepository::storeSampleVector(const SampleVector& vector)
{
    if (vector.sampleId <= 0 || vector.values.empty()) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::writeSampleVector(detail::DatabaseAccess::handle(db), vector);
}

void MlFeedbackRepository::storeSampleVectors(const std::vector<SampleVector>& vectors)
{
    if (vectors.empty()) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(handle, storeVectorSql);
        const auto now = juce::Time::currentTimeMillis();
        for (const auto& vector : vectors)
        {
            if (vector.sampleId <= 0 || vector.values.empty()) continue;
            bindVector(s, vector, now);
            s.step();
            s.reset();
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::vector<MlFeedbackRepository::SampleVector> MlFeedbackRepository::searchableSampleVectors(
    int featureVersion) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    const auto sql = juce::String("SELECT v.sample_id,v.file_hash,v.feature_version,v.in_band_share,v.vector"
                                  " FROM sample_vectors v JOIN samples s ON s.id=v.sample_id WHERE")
        + detail::searchableSampleSql + " AND v.file_hash=s.hash AND v.feature_version=?";
    detail::Statement s(detail::DatabaseAccess::handle(db), sql.toRawUTF8());
    s.integer(1, featureVersion);
    std::vector<SampleVector> out;
    while (s.step())
    {
        const int bytes = s.bytes(4);
        const auto* data = reinterpret_cast<const float*>(s.blob(4));
        if (data == nullptr || bytes <= 0 || bytes % (int) sizeof(float) != 0) continue;
        SampleVector vector;
        vector.sampleId = s.integer(0);
        vector.fileHash = s.text(1);
        vector.featureVersion = (int) s.integer(2);
        vector.inBandShare = (float) s.real(3);
        vector.values.assign(data, data + bytes / (int) sizeof(float));
        out.push_back(std::move(vector));
    }
    return out;
}

std::optional<MlFeedbackRepository::SampleVector> MlFeedbackRepository::sampleVector(int64_t sampleId) const
{
    if (sampleId <= 0) return std::nullopt;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT v.file_hash,v.feature_version,v.in_band_share,v.vector"
        " FROM sample_vectors v JOIN samples s ON s.id=v.sample_id WHERE v.sample_id=?"
        " AND v.file_hash=s.hash");
    s.integer(1, sampleId);
    if (! s.step()) return std::nullopt;
    const int bytes = s.bytes(3);
    const auto* data = reinterpret_cast<const float*>(s.blob(3));
    if (data == nullptr || bytes <= 0 || bytes % (int) sizeof(float) != 0) return std::nullopt;
    SampleVector vector;
    vector.sampleId = sampleId;
    vector.fileHash = s.text(0);
    vector.featureVersion = (int) s.integer(1);
    vector.inBandShare = (float) s.real(2);
    vector.values.assign(data, data + bytes / (int) sizeof(float));
    return vector;
}

std::vector<int64_t> MlFeedbackRepository::sampleIdsMissingVector(int featureVersion, int limit,
                                                                  int64_t afterId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    const auto sql = juce::String("SELECT s.id FROM samples s LEFT JOIN sample_vectors v"
                                  " ON v.sample_id=s.id WHERE") + detail::searchableSampleSql
        + " AND s.id>? AND (v.sample_id IS NULL OR v.file_hash<>s.hash OR v.feature_version<>?)"
          " ORDER BY s.id LIMIT ?";
    detail::Statement s(detail::DatabaseAccess::handle(db), sql.toRawUTF8());
    s.integer(1, afterId);
    s.integer(2, featureVersion);
    s.integer(3, juce::jlimit(1, 4096, limit));
    std::vector<int64_t> ids;
    while (s.step()) ids.push_back(s.integer(0));
    return ids;
}

std::vector<int64_t> MlFeedbackRepository::sampleIdsToDescribe(int featureVersion,
                                                               const juce::String& folder,
                                                               const juce::String& structure) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    juce::String lower, upper;
    if (folder.isNotEmpty())
    {
        const auto range = detail::folderRange(folder);
        lower = range.first;
        upper = range.second;
    }
    const auto wanted = structure.isNotEmpty() ? structure.toLowerCase() : juce::String("\x01");
    const auto sql = juce::String("SELECT s.id FROM samples s"
                                  " LEFT JOIN sample_vectors v ON v.sample_id=s.id"
                                  " LEFT JOIN smart_results sr ON sr.sample_id=s.id WHERE")
        + detail::searchableSampleSql
        + " AND (v.sample_id IS NULL OR v.file_hash<>s.hash OR v.feature_version<>?)"
          " ORDER BY"
          " CASE WHEN s.path>=? AND s.path<? THEN 0 ELSE 1 END,"
          " CASE WHEN lower(COALESCE(sr.structure,''))=? THEN 0 ELSE 1 END,"
          " s.id";
    detail::Statement s(detail::DatabaseAccess::handle(db), sql.toRawUTF8());
    s.integer(1, featureVersion);
    s.text(2, lower);
    s.text(3, upper);
    s.text(4, wanted);
    std::vector<int64_t> ids;
    ids.reserve(4096);
    while (s.step()) ids.push_back(s.integer(0));
    return ids;
}

int MlFeedbackRepository::countSearchableSamples() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        (juce::String("SELECT COUNT(*) FROM samples s WHERE") + detail::searchableSampleSql).toRawUTF8());
    return s.step() ? (int) s.integer(0) : 0;
}

void MlFeedbackRepository::recordFeedback(int64_t sampleId, const juce::String& targetType,
                                          const juce::StringArray& tags, const std::vector<float>& features,
                                          FeedbackOrigin origin)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    juce::String hash;
    {
        detail::Statement s(handle, "SELECT hash FROM samples WHERE id=?");
        s.integer(1, sampleId);
        if (s.step()) hash = s.text(0);
    }
    juce::String existingOrigin;
    {
        detail::Statement s(handle, "SELECT origin FROM ml_feedback_samples WHERE sample_id=?");
        s.integer(1, sampleId);
        if (s.step()) existingOrigin = s.text(0);
    }
    const auto tagsStr = tags.joinIntoString(",");
    const auto tagSchema = origin == FeedbackOrigin::legacy ? 0 : detail::tagHistorySchemaVersion;
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        if (existingOrigin == "user" && origin != FeedbackOrigin::user)
        {
            detail::Statement merge(handle,
                "UPDATE ml_feedback_samples SET tags=?, updated_at=?, tag_history_schema=? WHERE sample_id=?");
            merge.text(1, tagsStr);
            merge.integer(2, juce::Time::currentTimeMillis());
            merge.integer(3, tagSchema);
            merge.integer(4, sampleId);
            merge.step();
            detail::exec(handle, "COMMIT;");
            return;
        }
        detail::Statement s(handle,
            "INSERT INTO ml_feedback_samples (sample_id, file_hash, target_type, tags, features, updated_at, contribution_id, origin, tag_history_schema) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(sample_id) DO UPDATE SET "
            "file_hash=excluded.file_hash, target_type=excluded.target_type, tags=excluded.tags, "
            "features=excluded.features, updated_at=excluded.updated_at, origin=excluded.origin, "
            "tag_history_schema=excluded.tag_history_schema "
            "WHERE ml_feedback_samples.origin NOT IN ('user','approved') OR excluded.origin IN ('user','approved')");
        s.integer(1, sampleId);
        s.text(2, hash);
        s.text(3, targetType.trim());
        s.text(4, tagsStr);
        s.blob(5, features.data(), static_cast<int>(features.size() * sizeof(float)));
        s.integer(6, juce::Time::currentTimeMillis());
        s.text(7, juce::Uuid().toDashedString().toLowerCase());
        s.text(8, feedbackOriginName(origin));
        s.integer(9, tagSchema);
        s.step();
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void MlFeedbackRepository::setFeedbackV2(int64_t sampleId, const std::vector<float>& features)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "UPDATE ml_feedback_samples SET features_v2=?, feature_schema=2, updated_at=? WHERE sample_id=?");
    s.blob(1, features.data(), static_cast<int>(features.size() * sizeof(float)));
    s.integer(2, juce::Time::currentTimeMillis());
    s.integer(3, sampleId);
    s.step();
}

std::optional<MlFeedbackRepository::FeedbackRecord> MlFeedbackRepository::feedbackForSample(
    int64_t sampleId) const
{
    return feedbackFor(sampleId);
}

bool MlFeedbackRepository::refreshFeedbackAudio(int64_t sampleId, const juce::String& fileHash,
                                                const std::vector<float>& featuresV1,
                                                const std::vector<float>& featuresV2)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::Statement s(handle,
        "UPDATE ml_feedback_samples SET file_hash=?, features=?, features_v2=?, feature_schema=2,"
        " updated_at=? WHERE sample_id=?");
    s.text(1, fileHash);
    s.blob(2, featuresV1.data(), (int) (featuresV1.size() * sizeof(float)));
    s.blob(3, featuresV2.data(), (int) (featuresV2.size() * sizeof(float)));
    s.integer(4, juce::Time::currentTimeMillis());
    s.integer(5, sampleId);
    s.step();
    return sqlite3_changes(handle) > 0;
}

bool MlFeedbackRepository::hasUserFeedback(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT 1 FROM ml_feedback_samples WHERE sample_id=? AND origin='user'");
    s.integer(1, sampleId);
    return s.step();
}

void MlFeedbackRepository::touchFeedback(const std::vector<int64_t>& sampleIds)
{
    if (sampleIds.empty()) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(handle,
            "UPDATE ml_feedback_samples SET updated_at=? WHERE sample_id=?");
        const auto now = juce::Time::currentTimeMillis();
        for (const auto id : sampleIds)
        {
            s.reset(); s.integer(1, now); s.integer(2, id); s.step();
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void MlFeedbackRepository::removeFeedback(int64_t sampleId)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    try
    {
        detail::Statement s(detail::DatabaseAccess::handle(db),
            "DELETE FROM ml_feedback_samples WHERE sample_id=?");
        s.integer(1, sampleId);
        s.step();
    }
    catch (...) {}
}

std::vector<MlFeedbackRepository::FeedbackRecord> MlFeedbackRepository::allFeedback() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT sample_id, file_hash, target_type, tags, features, updated_at, feature_schema, features_v2,"
        " EXISTS(SELECT 1 FROM smart_overrides o WHERE o.sample_id=ml_feedback_samples.sample_id"
        " AND o.field='type' AND o.cleared=0 AND o.not_applicable=0 AND o.text_value != ''),"
        " (SELECT group_concat(t.name, ',') FROM ml_tag_evidence e JOIN tags t ON t.id=e.tag_id"
        "  WHERE e.sample_id=ml_feedback_samples.sample_id),"
        " (origin IN ('user','approved') AND tag_history_schema >= 15)"
        " FROM ml_feedback_samples ORDER BY sample_id");
    std::vector<FeedbackRecord> out;
    while (s.step()) out.push_back(readFeedbackRow(s));
    return out;
}

std::optional<MlFeedbackRepository::FeedbackRecord> MlFeedbackRepository::feedbackFor(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT sample_id, file_hash, target_type, tags, features, updated_at, feature_schema, features_v2,"
        " EXISTS(SELECT 1 FROM smart_overrides o WHERE o.sample_id=ml_feedback_samples.sample_id"
        " AND o.field='type' AND o.cleared=0 AND o.not_applicable=0 AND o.text_value != ''),"
        " (SELECT group_concat(t.name, ',') FROM ml_tag_evidence e JOIN tags t ON t.id=e.tag_id"
        "  WHERE e.sample_id=ml_feedback_samples.sample_id),"
        " (origin IN ('user','approved') AND tag_history_schema >= 15)"
        " FROM ml_feedback_samples WHERE sample_id=?");
    s.integer(1, sampleId);
    if (! s.step()) return std::nullopt;
    return readFeedbackRow(s);
}

std::vector<MlFeedbackRepository::ContributionRecord> MlFeedbackRepository::contributionRecords(
    int64_t afterUpdatedAt, int limit) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db), (juce::String(
        "SELECT f.contribution_id, f.target_type, f.features, f.updated_at,"
        " r.key_tonic, r.key_mode, r.bpm, r.has_bpm,"
        " EXISTS(SELECT 1 FROM smart_overrides o WHERE o.sample_id=f.sample_id"
        " AND o.field='type' AND o.cleared=0 AND o.not_applicable=0 AND o.text_value != ''),"
        " CASE WHEN f.tag_history_schema >= ")
        + juce::String(detail::tagHistorySchemaVersion)
        + " THEN (SELECT group_concat(t.name, ',') FROM sample_tags st"
          " JOIN tags t ON t.id=st.tag_id WHERE st.sample_id=f.sample_id) ELSE '' END,"
          " f.feature_schema, f.features_v2"
          " FROM ml_feedback_samples f LEFT JOIN smart_results r ON r.sample_id=f.sample_id"
          " WHERE f.updated_at > ? AND f.origin IN ('user','approved')"
          " ORDER BY f.updated_at, f.sample_id LIMIT ?").toRawUTF8());
    s.integer(1, afterUpdatedAt);
    s.integer(2, juce::jlimit(1, 5000, limit));
    std::vector<ContributionRecord> out;
    while (s.step())
    {
        ContributionRecord r;
        r.recordId = s.text(0);
        if (r.recordId.isEmpty()) continue;
        r.targetType = s.text(1);
        const auto* blobData = reinterpret_cast<const float*>(s.blob(2));
        const int numBytes = s.bytes(2);
        if (blobData != nullptr && numBytes > 0)
        {
            const size_t numFloats = (size_t) numBytes / sizeof(float);
            r.features.assign(blobData, blobData + numFloats);
        }
        r.updatedAt = s.integer(3);
        r.key = keyDisplayName((int) s.integer(4), s.text(5));
        r.bpm = s.real(6);
        r.hasBpm = s.integer(7) != 0 && r.bpm > 0.0;
        r.typeConfirmed = s.integer(8) != 0;
        r.tags.addTokens(s.text(9), ",", "");
        r.tags.trim();
        r.tags.removeEmptyStrings();
        r.tags.sort(true);
        r.withdrawn = ! r.typeConfirmed && r.tags.isEmpty();
        r.featureSchema = (int) s.integer(10);
        const auto* v2Data = reinterpret_cast<const float*>(s.blob(11));
        const int v2Bytes = s.bytes(11);
        if (v2Data != nullptr && v2Bytes > 0)
        {
            const size_t numFloats = (size_t) v2Bytes / sizeof(float);
            r.featuresV2.assign(v2Data, v2Data + numFloats);
        }
        out.push_back(std::move(r));
    }
    return out;
}

int64_t MlFeedbackRepository::contributionWatermark() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT value FROM contribution_state WHERE key='watermark'");
    return s.step() ? s.integer(0) : 0;
}

void MlFeedbackRepository::setContributionWatermark(int64_t value)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "INSERT INTO contribution_state(key,value) VALUES('watermark',?) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value");
    s.integer(1, value);
    s.step();
}

} // namespace sonicator
