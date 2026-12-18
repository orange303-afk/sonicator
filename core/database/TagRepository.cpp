#include "TagRepository.h"
#include "CatalogDbInternal.h"
#include "SqliteHelpers.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sonicator {

namespace {

constexpr const char* tagLabelSuppressionsSchemaSql =
    "CREATE TABLE IF NOT EXISTS ml_tag_label_suppressions ("
    "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
    "label TEXT NOT NULL COLLATE NOCASE,"
    "created_at INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(sample_id, label)) WITHOUT ROWID;";

bool hasTagLabelSuppressionsTableLocked(sqlite3* handle)
{
    detail::Statement s(handle,
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='ml_tag_label_suppressions'");
    return s.step();
}

} // namespace

std::vector<Tag> TagRepository::tags() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT t.id,t.name,t.colour,t.builtin,COUNT(st.sample_id) FROM tags t"
        " LEFT JOIN sample_tags st ON st.tag_id=t.id GROUP BY t.id ORDER BY t.name COLLATE NOCASE");
    std::vector<Tag> out;
    while (s.step()) out.push_back(detail::readTagRow(s, 0, 4));
    return out;
}

std::vector<Tag> TagRepository::tagsForSample(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT t.id,t.name,t.colour,t.builtin FROM tags t JOIN sample_tags st ON st.tag_id=t.id"
        " WHERE st.sample_id=? ORDER BY t.name COLLATE NOCASE");
    s.integer(1, sampleId);
    std::vector<Tag> out;
    while (s.step()) out.push_back(detail::readTagRow(s, 0));
    return out;
}

std::map<int64_t, std::vector<Tag>> TagRepository::tagsForSamples(const std::vector<int64_t>& sampleIds) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    std::map<int64_t, std::vector<Tag>> out;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < sampleIds.size(); start += chunkSize)
    {
        const size_t end = std::min(sampleIds.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        auto sql = "SELECT st.sample_id,t.id,t.name,t.colour,t.builtin FROM sample_tags st"
            " JOIN tags t ON t.id=st.tag_id WHERE st.sample_id IN (" + placeholders + ")"
            " ORDER BY t.name COLLATE NOCASE";
        detail::Statement s(handle, sql.toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, sampleIds[i]);
        while (s.step())
            out[s.integer(0)].push_back(detail::readTagRow(s, 1));
    }
    return out;
}

std::vector<SampleRecord> TagRepository::taggedSamples() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    const auto sql = juce::String("SELECT ") + detail::sampleColumns
        + " FROM samples WHERE id IN (SELECT sample_id FROM sample_tags) ORDER BY id";
    detail::Statement s(detail::DatabaseAccess::handle(db), sql.toRawUTF8());
    std::vector<SampleRecord> out;
    while (s.step()) out.push_back(detail::readSampleRecord(s));
    return out;
}

int64_t TagRepository::createTag(const juce::String& name, uint32_t colour)
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty()) throw std::runtime_error("Tag name cannot be empty");
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    {
        detail::Statement insert(handle, "INSERT OR IGNORE INTO tags(name,colour,builtin) VALUES(?,?,0)");
        insert.text(1, trimmed); insert.integer(2, (int64_t) colour); insert.step();
    }
    detail::Statement select(handle, "SELECT id FROM tags WHERE name=?");
    select.text(1, trimmed);
    if (! select.step()) throw std::runtime_error("Cannot create tag");
    return select.integer(0);
}

void TagRepository::setTagColour(int64_t tagId, uint32_t colour)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db), "UPDATE tags SET colour=? WHERE id=?");
    s.integer(1, (int64_t) colour); s.integer(2, tagId); s.step();
}

bool TagRepository::renameTag(int64_t tagId, const juce::String& name)
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty()) return false;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::Statement s(handle, "UPDATE OR IGNORE tags SET name=? WHERE id=?");
    s.text(1, trimmed); s.integer(2, tagId); s.step();
    if (sqlite3_changes(handle) <= 0) return false;
    detail::Statement touch(handle,
        "UPDATE ml_feedback_samples SET updated_at=? WHERE sample_id IN"
        " (SELECT sample_id FROM sample_tags WHERE tag_id=?)");
    touch.integer(1, juce::Time::currentTimeMillis());
    touch.integer(2, tagId);
    touch.step();
    return true;
}

void TagRepository::deleteTag(int64_t tagId)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    std::vector<int64_t> affected;
    {
        detail::Statement s(handle, "SELECT sample_id FROM sample_tags WHERE tag_id=?");
        s.integer(1, tagId);
        while (s.step()) affected.push_back(s.integer(0));
    }
    detail::Statement s(handle, "DELETE FROM tags WHERE id=?");
    s.integer(1, tagId); s.step();
    detail::Statement touch(handle, "UPDATE ml_feedback_samples SET updated_at=? WHERE sample_id=?");
    const auto now = juce::Time::currentTimeMillis();
    for (const auto id : affected)
    {
        touch.reset(); touch.integer(1, now); touch.integer(2, id); touch.step();
    }
}

void TagRepository::setSampleTag(int64_t sampleId, int64_t tagId, bool assigned)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    if (assigned)
    {
        detail::Statement s(handle, "INSERT OR IGNORE INTO sample_tags(sample_id,tag_id) VALUES(?,?)");
        s.integer(1, sampleId); s.integer(2, tagId); s.step();
    }
    else
    {
        detail::Statement s(handle, "DELETE FROM sample_tags WHERE sample_id=? AND tag_id=?");
        s.integer(1, sampleId); s.integer(2, tagId); s.step();
    }
}

void TagRepository::setSampleTag(const std::vector<int64_t>& sampleIds, int64_t tagId, bool assigned)
{
    if (sampleIds.empty()) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(handle, assigned
            ? "INSERT OR IGNORE INTO sample_tags(sample_id,tag_id) VALUES(?,?)"
            : "DELETE FROM sample_tags WHERE sample_id=? AND tag_id=?");
        for (auto id : sampleIds)
        {
            s.integer(1, id); s.integer(2, tagId); s.step(); s.reset();
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void TagRepository::recordTagEvidence(int64_t sampleId, int64_t tagId, bool confirmed)
{
    recordTagEvidence(std::vector<int64_t>{ sampleId }, tagId, confirmed);
}

void TagRepository::recordTagEvidence(const std::vector<int64_t>& sampleIds, int64_t tagId, bool confirmed)
{
    if (sampleIds.empty() || tagId <= 0) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        juce::String tagName;
        {
            detail::Statement exists(handle, "SELECT name FROM tags WHERE id=?");
            exists.integer(1, tagId);
            if (! exists.step())
            {
                detail::exec(handle, "ROLLBACK;");
                return;
            }
            tagName = exists.text(0);
        }
        detail::Statement link(handle, confirmed
            ? "INSERT OR IGNORE INTO sample_tags(sample_id,tag_id) VALUES(?,?)"
            : "DELETE FROM sample_tags WHERE sample_id=? AND tag_id=?");
        detail::Statement evidence(handle, confirmed
            ? "INSERT INTO ml_tag_evidence(sample_id,tag_id,source,updated_at) VALUES(?,?,?,?)"
              " ON CONFLICT(sample_id,tag_id) DO UPDATE SET source=excluded.source,"
              " updated_at=excluded.updated_at"
            : "DELETE FROM ml_tag_evidence WHERE sample_id=? AND tag_id=?");
        detail::Statement suppress(handle, confirmed
            ? "DELETE FROM ml_tag_suppressions WHERE sample_id=? AND tag_id=?"
            : "INSERT INTO ml_tag_suppressions(sample_id,tag_id,created_at) VALUES(?,?,?)"
              " ON CONFLICT(sample_id,tag_id) DO NOTHING");
        std::optional<detail::Statement> clearLabel;
        if (confirmed && tagName.isNotEmpty() && hasTagLabelSuppressionsTableLocked(handle))
            clearLabel.emplace(handle,
                "DELETE FROM ml_tag_label_suppressions WHERE sample_id=? AND label=?");
        const auto now = juce::Time::currentTimeMillis();
        for (const auto id : sampleIds)
        {
            if (id <= 0) continue;
            link.reset(); link.integer(1, id); link.integer(2, tagId); link.step();
            if (confirmed)
            {
                evidence.reset(); evidence.integer(1, id); evidence.integer(2, tagId);
                evidence.text(3, "user"); evidence.integer(4, now); evidence.step();
                suppress.reset(); suppress.integer(1, id); suppress.integer(2, tagId); suppress.step();
                if (clearLabel.has_value())
                {
                    clearLabel->reset();
                    clearLabel->integer(1, id);
                    clearLabel->text(2, tagName);
                    clearLabel->step();
                }
            }
            else
            {
                evidence.reset(); evidence.integer(1, id); evidence.integer(2, tagId); evidence.step();
                suppress.reset(); suppress.integer(1, id); suppress.integer(2, tagId);
                suppress.integer(3, now); suppress.step();
            }
            detail::refreshFeedbackTagEvidence(handle, id);
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void TagRepository::suppressTag(int64_t sampleId, int64_t tagId)
{
    if (sampleId <= 0 || tagId <= 0) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::Statement exists(handle, "SELECT 1 FROM tags WHERE id=?");
    exists.integer(1, tagId);
    if (! exists.step()) return;
    detail::Statement suppress(handle,
        "INSERT INTO ml_tag_suppressions(sample_id,tag_id,created_at) VALUES(?,?,?)"
        " ON CONFLICT(sample_id,tag_id) DO NOTHING");
    suppress.integer(1, sampleId);
    suppress.integer(2, tagId);
    suppress.integer(3, juce::Time::currentTimeMillis());
    suppress.step();
}

void TagRepository::suppressTagLabel(int64_t sampleId, const juce::String& label)
{
    const auto trimmed = label.trim();
    if (sampleId <= 0 || trimmed.isEmpty()) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, tagLabelSuppressionsSchemaSql);
    detail::Statement suppress(handle,
        "INSERT INTO ml_tag_label_suppressions(sample_id,label,created_at) VALUES(?,?,?)"
        " ON CONFLICT(sample_id,label) DO NOTHING");
    suppress.integer(1, sampleId);
    suppress.text(2, trimmed);
    suppress.integer(3, juce::Time::currentTimeMillis());
    suppress.step();
}

juce::StringArray TagRepository::confirmedTagNames(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT t.name FROM ml_tag_evidence e JOIN tags t ON t.id=e.tag_id"
        " WHERE e.sample_id=? ORDER BY t.name");
    s.integer(1, sampleId);
    juce::StringArray out;
    while (s.step()) out.add(s.text(0));
    return out;
}

std::vector<int64_t> TagRepository::suppressedTagIds(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT tag_id FROM ml_tag_suppressions WHERE sample_id=? ORDER BY tag_id");
    s.integer(1, sampleId);
    std::vector<int64_t> out;
    while (s.step()) out.push_back(s.integer(0));
    return out;
}

juce::StringArray TagRepository::suppressedTagLabels(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    if (! hasTagLabelSuppressionsTableLocked(handle)) return {};
    detail::Statement s(handle,
        "SELECT label FROM ml_tag_label_suppressions WHERE sample_id=? ORDER BY label");
    s.integer(1, sampleId);
    juce::StringArray out;
    while (s.step()) out.add(s.text(0));
    return out;
}

int TagRepository::assignTag(const std::vector<int64_t>& sampleIds, int64_t tagId)
{
    return assignTagBatch(sampleIds, tagId, {}).added;
}

TagRepository::TagAssignmentOutcome TagRepository::assignTagBatch(
    const std::vector<int64_t>& sampleIds, int64_t tagId, const std::function<bool()>& isCancelled,
    bool recordEvidence)
{
    TagAssignmentOutcome outcome;
    if (sampleIds.empty() || tagId <= 0) return outcome;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(handle,
            "INSERT OR IGNORE INTO sample_tags(sample_id,tag_id)"
            " SELECT ?,? WHERE EXISTS(SELECT 1 FROM samples WHERE id=?)");
        detail::Statement evidence(handle,
            "INSERT INTO ml_tag_evidence(sample_id,tag_id,source,updated_at) VALUES(?,?,?,?)"
            " ON CONFLICT(sample_id,tag_id) DO UPDATE SET source=excluded.source,"
            " updated_at=excluded.updated_at");
        detail::Statement unsuppress(handle,
            "DELETE FROM ml_tag_suppressions WHERE sample_id=? AND tag_id=?");
        const auto now = juce::Time::currentTimeMillis();
        for (auto id : sampleIds)
        {
            if (isCancelled && isCancelled())
            {
                detail::exec(handle, "ROLLBACK;");
                outcome.added = 0;
                outcome.cancelled = true;
                return outcome;
            }
            if (id <= 0) continue;
            s.integer(1, id); s.integer(2, tagId); s.integer(3, id); s.step();
            if (sqlite3_changes(handle) > 0) ++outcome.added;
            s.reset();
            if (recordEvidence)
            {
                evidence.reset(); evidence.integer(1, id); evidence.integer(2, tagId);
                evidence.text(3, "user"); evidence.integer(4, now); evidence.step();
                unsuppress.reset(); unsuppress.integer(1, id); unsuppress.integer(2, tagId);
                unsuppress.step();
                detail::refreshFeedbackTagEvidence(handle, id);
            }
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return outcome;
}

TagRepository::TagAssignmentOutcome TagRepository::assignTagPairs(
    const std::vector<TagPair>& pairs, const std::function<bool()>& isCancelled)
{
    TagAssignmentOutcome outcome;
    if (pairs.empty()) return outcome;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(handle,
            "INSERT OR IGNORE INTO sample_tags(sample_id,tag_id)"
            " SELECT ?,? WHERE EXISTS(SELECT 1 FROM samples WHERE id=?)"
            " AND EXISTS(SELECT 1 FROM tags WHERE id=?)");
        for (const auto& pair : pairs)
        {
            if (isCancelled && isCancelled())
            {
                detail::exec(handle, "ROLLBACK;");
                outcome.added = 0;
                outcome.cancelled = true;
                return outcome;
            }
            if (pair.sampleId <= 0 || pair.tagId <= 0) continue;
            s.integer(1, pair.sampleId); s.integer(2, pair.tagId);
            s.integer(3, pair.sampleId); s.integer(4, pair.tagId);
            s.step();
            if (sqlite3_changes(handle) > 0) ++outcome.added;
            s.reset();
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return outcome;
}

TagRepository::TagAssignmentOutcome TagRepository::clearTagsBatch(
    const std::vector<int64_t>& sampleIds, const std::function<bool()>& isCancelled)
{
    TagAssignmentOutcome outcome;
    if (sampleIds.empty()) return outcome;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement list(handle, "SELECT tag_id FROM sample_tags WHERE sample_id=?");
        detail::Statement withdraw(handle, "DELETE FROM ml_tag_evidence WHERE sample_id=? AND tag_id=?");
        detail::Statement suppress(handle,
            "INSERT INTO ml_tag_suppressions(sample_id,tag_id,created_at) VALUES(?,?,?)"
            " ON CONFLICT(sample_id,tag_id) DO NOTHING");
        detail::Statement s(handle, "DELETE FROM sample_tags WHERE sample_id=?");
        const auto now = juce::Time::currentTimeMillis();
        for (auto id : sampleIds)
        {
            if (isCancelled && isCancelled())
            {
                detail::exec(handle, "ROLLBACK;");
                outcome.added = 0;
                outcome.cancelled = true;
                return outcome;
            }
            if (id <= 0) continue;
            std::vector<int64_t> tagIds;
            list.reset(); list.integer(1, id);
            while (list.step()) tagIds.push_back(list.integer(0));
            for (const auto tagId : tagIds)
            {
                withdraw.reset(); withdraw.integer(1, id); withdraw.integer(2, tagId);
                withdraw.step();
                suppress.reset(); suppress.integer(1, id); suppress.integer(2, tagId);
                suppress.integer(3, now); suppress.step();
            }
            s.reset(); s.integer(1, id); s.step();
            const int removed = (int) tagIds.size();
            if (removed > 0) outcome.added += removed;
            if (removed > 0) detail::refreshFeedbackTagEvidence(handle, id);
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return outcome;
}

int TagRepository::countTaggedInFolder(const juce::String& folder) const
{
    if (folder.isEmpty()) return 0;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    auto [lower, upper] = detail::folderRange(folder);
    detail::FilterSql parts;
    parts.where += " AND samples.path>=? AND samples.path<?";
    parts.params.emplace_back(lower); parts.params.emplace_back(upper);
    detail::appendIgnore(parts, detail::ignoredPathsLocked(handle));
    detail::appendStereoVisibility(parts);
    detail::Statement s(handle,
        ("SELECT COUNT(DISTINCT samples.id) FROM samples JOIN sample_tags st ON st.sample_id=samples.id"
         + parts.where).toRawUTF8());
    detail::bindFilter(s, parts);
    return s.step() ? (int) s.integer(0) : 0;
}

int TagRepository::countTaggedSamples(const std::vector<int64_t>& sampleIds) const
{
    if (sampleIds.empty()) return 0;
    auto ids = sampleIds;
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    int count = 0;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        detail::Statement s(handle,
            ("SELECT COUNT(DISTINCT sample_id) FROM sample_tags WHERE sample_id IN ("
             + placeholders + ")").toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        if (s.step()) count += (int) s.integer(0);
    }
    return count;
}

int TagRepository::countWithTagInFolder(const juce::String& folder, int64_t tagId) const
{
    if (folder.isEmpty() || tagId <= 0) return 0;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    auto [lower, upper] = detail::folderRange(folder);
    detail::FilterSql parts;
    parts.where += " AND samples.path>=? AND samples.path<? AND st.tag_id=?";
    parts.params.emplace_back(lower); parts.params.emplace_back(upper);
    parts.params.emplace_back(tagId);
    detail::appendIgnore(parts, detail::ignoredPathsLocked(handle));
    detail::appendStereoVisibility(parts);
    detail::Statement s(handle,
        ("SELECT COUNT(*) FROM samples JOIN sample_tags st ON st.sample_id=samples.id"
         + parts.where).toRawUTF8());
    detail::bindFilter(s, parts);
    return s.step() ? (int) s.integer(0) : 0;
}

void TagRepository::recordRecentTag(int64_t tagId)
{
    if (tagId <= 0) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement exists(handle, "SELECT 1 FROM tags WHERE id=?");
        exists.integer(1, tagId);
        if (! exists.step())
        {
            detail::exec(handle, "COMMIT;");
            return;
        }
        detail::Statement remove(handle, "DELETE FROM recent_tags WHERE tag_id=?");
        remove.integer(1, tagId); remove.step();
        detail::Statement insert(handle,
            "INSERT INTO recent_tags(tag_id,used_at,seq) VALUES(?,?,"
            "COALESCE((SELECT MAX(seq) FROM recent_tags),0)+1)");
        insert.integer(1, tagId); insert.integer(2, juce::Time::currentTimeMillis()); insert.step();
        detail::exec(handle,
            "DELETE FROM recent_tags WHERE tag_id NOT IN"
            "(SELECT tag_id FROM recent_tags ORDER BY seq DESC LIMIT 5);");
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::vector<Tag> TagRepository::recentTags(int limit) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT t.id,t.name,t.colour,t.builtin FROM recent_tags r"
        " JOIN tags t ON t.id=r.tag_id ORDER BY r.seq DESC LIMIT ?");
    s.integer(1, juce::jlimit(0, 5, limit));
    std::vector<Tag> out;
    while (s.step()) out.push_back(detail::readTagRow(s, 0));
    return out;
}

void TagRepository::recordTagUse(int64_t tagId, int64_t nowMs)
{
    if (tagId <= 0) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement exists(handle, "SELECT 1 FROM tags WHERE id=?");
        exists.integer(1, tagId);
        if (! exists.step())
        {
            detail::exec(handle, "COMMIT;");
            return;
        }
        detail::Statement insert(handle,
            "INSERT INTO tag_usage(tag_id,use_count,last_used_at) VALUES(?,1,?)"
            " ON CONFLICT(tag_id) DO UPDATE SET use_count=use_count+1,"
            " last_used_at=excluded.last_used_at");
        insert.integer(1, tagId);
        insert.integer(2, nowMs > 0 ? nowMs : juce::Time::currentTimeMillis());
        insert.step();
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::vector<Tag> TagRepository::rankedTags(int limit, int64_t nowMs) const
{
    struct Row { Tag tag; int useCount = 0; int64_t lastUsed = 0; double score = 0.0; };
    std::vector<Row> rows;
    {
        std::lock_guard lock(detail::DatabaseAccess::mutex(db));
        detail::Statement s(detail::DatabaseAccess::handle(db),
            "SELECT t.id,t.name,t.colour,t.builtin,COUNT(st.sample_id),"
            " COALESCE(u.use_count,0),COALESCE(u.last_used_at,0)"
            " FROM tags t"
            " LEFT JOIN sample_tags st ON st.tag_id=t.id"
            " LEFT JOIN tag_usage u ON u.tag_id=t.id"
            " GROUP BY t.id");
        while (s.step())
        {
            Row row;
            row.tag = detail::readTagRow(s, 0, 4);
            row.useCount = (int) s.integer(5);
            row.lastUsed = s.integer(6);
            rows.push_back(row);
        }
    }
    const int64_t now = nowMs > 0 ? nowMs : juce::Time::currentTimeMillis();
    for (auto& row : rows)
    {
        if (row.useCount <= 0 || row.lastUsed <= 0) { row.score = 0.0; continue; }
        const double ageDays = (double) juce::jmax<int64_t>(0, now - row.lastUsed) / 86'400'000.0;
        row.score = ((double) row.useCount + 0.5) * std::exp2(-ageDays / 30.0);
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b)
    {
        if (a.score != b.score) return a.score > b.score;
        if (a.useCount != b.useCount) return a.useCount > b.useCount;
        return a.tag.name.compareIgnoreCase(b.tag.name) < 0;
    });
    std::vector<Tag> out;
    const int capped = limit > 0 ? juce::jmin(limit, (int) rows.size()) : (int) rows.size();
    out.reserve((size_t) capped);
    for (int i = 0; i < capped; ++i) out.push_back(rows[(size_t) i].tag);
    return out;
}

juce::StringArray TagRepository::builtinTagNames() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db), "SELECT name FROM tags WHERE builtin=1");
    juce::StringArray out;
    while (s.step()) out.add(s.text(0));
    for (const auto& tag : detail::standardTags) out.addIfNotAlreadyThere(tag.name, true);
    for (const auto& tag : detail::schema9Tags) out.addIfNotAlreadyThere(tag.name, true);
    return out;
}

} // namespace sonicator
