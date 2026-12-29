#include "SampleRepository.h"
#include "CatalogDbInternal.h"
#include "SearchSyntax.h"
#include "core/ucs/UcsCatalog.h"
#include "PathRelocation.h"
#include "SqliteHelpers.h"
#include <algorithm>
#include <set>
namespace sonicator {
namespace {
using detail::FilterSql;
using detail::appendIgnore;
using detail::appendStereoVisibility;
using detail::bindFilter;
using detail::deleteSearchFtsByContainerLocked;
using detail::deleteSearchFtsByIdLocked;
using detail::deleteSearchFtsByPathLocked;
using detail::effectiveGenreSql;
using detail::effectiveStructureSql;
using detail::foldForSearch;
using detail::folderRange;
using detail::hasMetaFlagLocked;
using detail::hasReadyEffStructureLocked;
using detail::hasReadySearchFtsLocked;
using detail::hasSearchFtsTableLocked;
using detail::setMetaFlagLocked;
using detail::makePairKey;
using detail::nativeFolder;
using detail::nativePath;
using detail::upsertSearchFtsLocked;
constexpr auto& columns = detail::sampleColumns;
inline SampleRecord read(const detail::Statement& s) { return detail::readSampleRecord(s); }
juce::String orderBy(LibrarySort sort, bool ascending)
{
    juce::String column;
    switch (sort)
    {
        case LibrarySort::Format:   column = "samples.format COLLATE NOCASE"; break;
        case LibrarySort::Duration: column = "samples.duration"; break;
        case LibrarySort::Rate:     column = "samples.rate"; break;
        case LibrarySort::Channels: column = "samples.channels"; break;
        case LibrarySort::Size:     column = "samples.size"; break;
        // A catalog row written before the column existed has 0; those rows stay together at the
        // bottom of an ascending sort instead of pretending to be the oldest files on disk.
        case LibrarySort::Created:
            return juce::String("(samples.created<=0) ASC, samples.created ")
                 + (ascending ? "ASC" : "DESC") + ", samples.id ASC";
        case LibrarySort::Status:   column = "samples.error COLLATE NOCASE"; break;
        // Schema 18 keeps the resolved values on the samples row, so the ORDER BY terms below
        // match an index. Ascending sorts are index scans; descending sorts keep the unknown flag
        // ascending (unknown stays last) and use a temporary B-tree for the value terms, which is
        // still far cheaper than the old correlated-subquery form.
        case LibrarySort::Type:
            return juce::String("(samples.eff_type IS NULL) ASC, samples.eff_type COLLATE NOCASE ")
                 + (ascending ? "ASC" : "DESC") + ", samples.id ASC";
        case LibrarySort::Genre:
            return juce::String("(samples.eff_genre IS NULL) ASC, samples.eff_genre COLLATE NOCASE ")
                 + (ascending ? "ASC" : "DESC") + ", samples.id ASC";
        // An empty category sorts with the unknown values, last in both directions.
        case LibrarySort::Category:
            return juce::String("(samples.ucs_category='') ASC, samples.ucs_category COLLATE NOCASE ")
                 + (ascending ? "ASC" : "DESC") + ", samples.id ASC";
        case LibrarySort::Bpm:
            return juce::String("(samples.eff_bpm IS NULL) ASC, samples.eff_bpm ")
                 + (ascending ? "ASC" : "DESC") + ", samples.id ASC";
        case LibrarySort::Key:
            return juce::String("(samples.eff_key_tonic IS NULL) ASC, samples.eff_key_tonic ")
                 + (ascending ? "ASC" : "DESC") + ", samples.eff_key_mode COLLATE NOCASE "
                 + (ascending ? "ASC" : "DESC") + ", samples.id ASC";
        case LibrarySort::Name:
        default:                    column = "samples.name COLLATE NOCASE"; break;
    }
    return column + (ascending ? " ASC" : " DESC") + ", samples.id ASC";
}
// Find similar orders by the position in the result list, not by a column: the ids arrive already
// ranked. A header click in the results view clears the flag, so a user can re-read the same rows
// by name, size or BPM without leaving the set.
juce::String orderClause(const LibraryFilter& filter)
{
    if (filter.similarOrdered && ! filter.idOrder.empty())
    {
        juce::String sql = "CASE samples.id";
        for (size_t i = 0; i < filter.idOrder.size(); ++i)
            sql += " WHEN " + juce::String(filter.idOrder[i]) + " THEN " + juce::String((int) i);
        return sql + " ELSE 2147483647 END, samples.id";
    }
    return orderBy(filter.sort, filter.ascending);
}
using detail::escapeLike;
using TagIndex = std::vector<std::pair<juce::String, int64_t>>;
TagIndex foldedTagIndex(const SampleRepository& repo, const juce::String& text)
{
    TagIndex index;
    if (! text.containsIgnoreCase("tag:")) return index;
    for (const auto& tag : repo.tags()) index.emplace_back(foldForSearch(tag.name), tag.id);
    return index;
}
bool canUseFtsTrigram(const juce::String& folded)
{
    return folded.length() >= 3;
}
juce::String ftsPhrase(const juce::String& folded)
{
    return "\"" + folded.replace("\"", "\"\"") + "\"";
}
FilterSql buildFilterSql(const LibraryFilter& filter, const std::vector<IgnoredPath>& ignored,
                         const TagIndex& tagIndex = {}, bool useFts = false,
                         bool useEffStructure = false)
{
    FilterSql sql;
    auto addText = [&](const juce::String& text, juce::String value)
    {
        sql.where += text; sql.params.emplace_back(std::move(value));
    };
    auto addInt = [&](const juce::String& text, int64_t value)
    {
        sql.where += text; sql.params.emplace_back(value);
    };
    for (const auto& term : parseSearchTerms(filter.text))
    {
        auto like = [&](const juce::String& value) { return "%" + escapeLike(foldForSearch(value)) + "%"; };
        auto escapeGlob = [](const juce::String& value)
        {
            juce::String out;
            for (auto c : value)
            {
                if (c == '*' || c == '?' || c == '[')
                    out += "[" + juce::String::charToString(c) + "]";
                else
                    out += juce::String::charToString(c);
            }
            return out;
        };

        switch (term.kind)
        {
            case SearchKind::Text:
                if (term.negated)
                    addText(" AND samples.search_key NOT LIKE ? ESCAPE '\\'", like(term.text));
                else
                {
                    const auto folded = foldForSearch(term.text);
                    if (useFts && canUseFtsTrigram(folded))
                        addText(" AND samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)",
                                ftsPhrase(folded));
                    addText(" AND samples.search_key LIKE ? ESCAPE '\\'", like(term.text));
                }
                break;
            case SearchKind::ExactPhrase:
                if (term.negated)
                    addText(" AND samples.search_key NOT LIKE ? ESCAPE '\\'", like(term.text));
                else
                {
                    const auto folded = foldForSearch(term.text);
                    if (useFts && canUseFtsTrigram(folded))
                        addText(" AND samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)",
                                ftsPhrase(folded));
                    addText(" AND samples.search_key LIKE ? ESCAPE '\\'", like(term.text));
                }
                break;
            case SearchKind::ExactWord:
            {
                const auto escaped = escapeGlob(term.text.toLowerCase());
                const auto folded = foldForSearch(term.text);
                if (! term.negated && useFts && canUseFtsTrigram(folded))
                    addText(" AND samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)",
                            ftsPhrase(folded));
                juce::String cond =
                    "(lower(samples.name) GLOB ('*[^a-zA-Z0-9]' || ? || '[^a-zA-Z0-9]*')"
                    " OR lower(samples.name) GLOB (? || '[^a-zA-Z0-9]*')"
                    " OR lower(samples.name) GLOB ('*[^a-zA-Z0-9]' || ?)"
                    " OR lower(samples.name) GLOB ?)";
                if (term.negated)
                    sql.where += " AND NOT " + cond;
                else
                    sql.where += " AND " + cond;
                sql.params.emplace_back(escaped);
                sql.params.emplace_back(escaped);
                sql.params.emplace_back(escaped);
                sql.params.emplace_back(escaped);
                break;
            }
            case SearchKind::Glob:
                if (term.negated)
                    addText(" AND samples.name NOT LIKE ? ESCAPE '\\'", globToLike(term.text));
                else
                    addText(" AND samples.name LIKE ? ESCAPE '\\'", globToLike(term.text));
                break;
            case SearchKind::Format:
            case SearchKind::GlobOr:
            {
                juce::String condition;
                for (const auto& value : term.values)
                {
                    if (condition.isNotEmpty()) condition += " OR ";
                    if (term.kind == SearchKind::Format)
                        condition += "(samples.format = ? COLLATE NOCASE OR samples.name LIKE ? ESCAPE '\\')";
                    else
                        condition += "samples.name LIKE ? ESCAPE '\\'";
                }
                if (condition.isEmpty()) break;
                if (term.negated)
                    sql.where += " AND NOT (" + condition + ")";
                else
                    sql.where += " AND (" + condition + ")";
                for (const auto& value : term.values)
                {
                    if (term.kind == SearchKind::Format) sql.params.emplace_back(value);
                    sql.params.emplace_back(term.kind == SearchKind::Format
                                            ? "%." + value : globToLike(value));
                }
                break;
            }
            case SearchKind::TypeOnly:
            {
                // A manual type is the effective type, so it must win over the automatic one.
                juce::String cond =
                    "(EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                    " AND so.field='type' AND so.cleared=0 AND so.text_value=? COLLATE NOCASE)"
                    " OR (NOT EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                    " AND so.field='type') AND EXISTS(SELECT 1 FROM smart_results sr"
                    " WHERE sr.sample_id=samples.id AND sr.type=? COLLATE NOCASE)))";
                const auto tVal = term.typeValue.isNotEmpty() ? term.typeValue : term.text;
                if (term.negated)
                    sql.where += " AND NOT " + cond;
                else
                    sql.where += " AND " + cond;
                sql.params.emplace_back(tVal);
                sql.params.emplace_back(tVal);
                break;
            }
            case SearchKind::GenreOnly:
            {
                const auto expr = effectiveGenreSql();
                juce::String cond = juce::String("(") + expr + " LIKE ? ESCAPE '\\')";
                if (term.negated)
                    sql.where += " AND NOT " + cond;
                else
                    sql.where += " AND " + cond;
                sql.params.emplace_back(like(term.text));
                break;
            }
            case SearchKind::TypeOrText:
            {
                const auto folded = foldForSearch(term.text);
                const bool ftsText = ! term.negated && useFts && canUseFtsTrigram(folded);
                juce::String cond =
                    "((EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                    " AND so.field='type' AND so.cleared=0 AND so.text_value=? COLLATE NOCASE)"
                    " OR (NOT EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                    " AND so.field='type') AND EXISTS(SELECT 1 FROM smart_results sr"
                    " WHERE sr.sample_id=samples.id AND sr.type=? COLLATE NOCASE)))"
                    + juce::String(ftsText
                        ? " OR (samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)"
                          " AND samples.search_key LIKE ? ESCAPE '\\'))"
                        : " OR samples.search_key LIKE ? ESCAPE '\\')");
                const auto tVal = term.typeValue.isNotEmpty() ? term.typeValue : term.text;
                if (term.negated)
                    sql.where += " AND NOT (" + cond + ")";
                else
                    sql.where += " AND " + cond;
                sql.params.emplace_back(tVal);
                sql.params.emplace_back(tVal);
                if (ftsText) sql.params.emplace_back(ftsPhrase(folded));
                sql.params.emplace_back(like(term.text));
                break;
            }
            case SearchKind::KeyOnly:
            case SearchKind::KeyOrText:
            {
                const auto folded = foldForSearch(term.text);
                const bool ftsText = term.kind == SearchKind::KeyOrText
                    && ! term.negated && useFts && canUseFtsTrigram(folded);
                juce::String condition =
                    "EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                    " AND so.field='key' AND so.cleared=0 AND so.numeric_value=?";
                if (term.mode.isNotEmpty()) condition += " AND so.aux_text=?";
                condition += ") OR (NOT EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                             " AND so.field='key') AND EXISTS(SELECT 1 FROM smart_results sr"
                             " WHERE sr.sample_id=samples.id AND sr.key_tonic=?"
                             " AND sr.key_state IN ('resolved','ambiguous','conflicting','default','overridden')";
                if (term.mode.isNotEmpty()) condition += " AND sr.key_mode=?";
                condition += "))";
                if (ftsText)
                    condition += " OR (samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)"
                                 " AND samples.search_key LIKE ? ESCAPE '\\')";
                else if (term.kind == SearchKind::KeyOrText)
                    condition += " OR samples.search_key LIKE ? ESCAPE '\\'";
                sql.where += " AND (" + condition + ")";
                sql.params.emplace_back((int64_t) term.tonic);
                if (term.mode.isNotEmpty()) sql.params.emplace_back(term.mode);
                sql.params.emplace_back((int64_t) term.tonic);
                if (term.mode.isNotEmpty()) sql.params.emplace_back(term.mode);
                if (ftsText) sql.params.emplace_back(ftsPhrase(folded));
                if (term.kind == SearchKind::KeyOrText) sql.params.emplace_back(like(term.text));
                break;
            }
            case SearchKind::UcsCategory:
            {
                // `category:` names a CatID, a category ("foley") or a subcategory ("footsteps").
                // The vocabulary is embedded, so resolution is a pure lookup and the SQL only sees
                // the resulting CatIDs.
                const auto matched = ucs::Catalog::get().resolve(term.text);
                if (matched.isEmpty())
                {
                    if (! term.negated) sql.where += " AND 0";
                    break;
                }
                juce::String condition = "samples.ucs_category IN (";
                for (int i = 0; i < matched.size(); ++i)
                {
                    condition += i == 0 ? "?" : ",?";
                    sql.params.emplace_back(matched[i]);
                }
                condition += ")";
                sql.where += term.negated ? " AND NOT " + condition : " AND " + condition;
                break;
            }
            case SearchKind::TagOnly:
            {
                std::set<int64_t> matched;
                for (const auto& name : term.values)
                {
                    const auto needle = foldForSearch(name);
                    if (needle.isEmpty()) continue;
                    for (const auto& [tagName, tagId] : tagIndex)
                        if (tagName.contains(needle)) matched.insert(tagId);
                }
                // No tag of that name exists: the positive term excludes everything, and the negated
                // one has nothing to exclude. Saying so here keeps the query honest either way.
                if (matched.empty())
                {
                    if (! term.negated) sql.where += " AND 0";
                    break;
                }
                juce::String ids;
                for (auto id : matched) ids += (ids.isEmpty() ? "" : ",") + juce::String(id);
                const auto condition = "EXISTS(SELECT 1 FROM sample_tags st WHERE st.sample_id=samples.id"
                                       " AND st.tag_id IN (" + ids + "))";
                sql.where += term.negated ? " AND NOT " + condition : " AND " + condition;
                break;
            }
            case SearchKind::NameOnly:
                // The first line of search_key is the folded file name; folding happens in C++, so
                // Cyrillic and Greek names match a lowercase query the way they do in a plain word.
                if (term.negated)
                    addText(" AND substr(samples.search_key,1,instr(samples.search_key,char(10))-1)"
                            " NOT LIKE ? ESCAPE '\\'", like(term.text));
                else
                {
                    const auto folded = foldForSearch(term.text);
                    if (useFts && canUseFtsTrigram(folded))
                        addText(" AND samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)",
                                ftsPhrase(folded));
                    addText(" AND substr(samples.search_key,1,instr(samples.search_key,char(10))-1)"
                            " LIKE ? ESCAPE '\\'", like(term.text));
                }
                break;
            case SearchKind::AnyOf:
            {
                juce::String condition;
                juce::String ftsExpr;
                bool allFtsEligible = ! term.negated && useFts && ! term.values.isEmpty();
                for (int i = 0; i < term.values.size(); ++i)
                {
                    if (condition.isNotEmpty()) condition += " OR ";
                    condition += "samples.search_key LIKE ? ESCAPE '\\'";
                    if (allFtsEligible)
                    {
                        const auto folded = foldForSearch(term.values[i]);
                        if (! canUseFtsTrigram(folded))
                            allFtsEligible = false;
                        else
                        {
                            if (ftsExpr.isNotEmpty()) ftsExpr += " OR ";
                            ftsExpr += ftsPhrase(folded);
                        }
                    }
                }
                if (condition.isEmpty()) break;
                if (allFtsEligible)
                    addText(" AND samples.id IN (SELECT rowid FROM samples_fts WHERE samples_fts MATCH ?)",
                            ftsExpr);
                if (term.negated)
                    sql.where += " AND NOT (" + condition + ")";
                else
                    sql.where += " AND (" + condition + ")";
                for (const auto& value : term.values) sql.params.emplace_back(like(value));
                break;
            }
            case SearchKind::Starred:
            {
                const bool wantsStar = term.text == "1";
                if (wantsStar == term.negated) sql.where += " AND samples.starred=0";
                else sql.where += " AND samples.starred=1";
                break;
            }
            case SearchKind::Compare:
            {
                // The effective BPM column already carries a manual override, so a range agrees
                // with the BPM column and its sort.
                juce::String column;
                if (term.numberField == "bpm") column = "samples.eff_bpm";
                else if (term.numberField == "duration") column = "samples.duration";
                else if (term.numberField == "size") column = "samples.size";
                else if (term.numberField == "rate") column = "samples.rate";
                else if (term.numberField == "channels") column = "samples.channels";
                if (column.isEmpty()) break;
                juce::String condition = column + " IS NOT NULL";
                std::vector<double> bounds;
                if (term.hasMinimum)
                {
                    condition += " AND " + column + " >= ?";
                    bounds.push_back(term.minimum);
                }
                if (term.hasMaximum)
                {
                    condition += " AND " + column + " <= ?";
                    bounds.push_back(term.maximum);
                }
                if (term.negated)
                    sql.where += " AND NOT (" + condition + ")";
                else
                    sql.where += " AND (" + condition + ")";
                for (auto bound : bounds) sql.params.emplace_back(bound);
                break;
            }
            case SearchKind::NoteOnly:
                sql.where += " AND (EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                             " AND so.field='root_note' AND so.cleared=0 AND so.numeric_value=?)"
                             " OR (NOT EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
                             " AND so.field='root_note') AND EXISTS(SELECT 1 FROM smart_results sr"
                             " WHERE sr.sample_id=samples.id AND sr.root_note=?"
                             " AND sr.root_state IN ('resolved','conflicting','overridden'))))";
                sql.params.emplace_back((int64_t) term.midi);
                sql.params.emplace_back((int64_t) term.midi);
                break;
        }
    }
    // Find similar searches the whole catalog: the folder is where the user happens to be standing,
    // not a content filter, and the result set is about the sound. Every other filter still applies,
    // so a user can narrow the results with a tag once they have them.
    if (filter.folder.isNotEmpty() && ! filter.similarView)
    {
        auto [lower, upper] = folderRange(filter.folder);
        addText(" AND samples.path>=?", lower);
        addText(" AND samples.path<?", upper);
    }
    if (! filter.includeTags.empty())
    {
        if (! filter.matchAnyTag)
        {
            for (auto id : filter.includeTags)
                addInt(" AND EXISTS(SELECT 1 FROM sample_tags st WHERE st.sample_id=samples.id AND st.tag_id=?)", id);
        }
        else
        {
            juce::String placeholders;
            for (size_t i = 0; i < filter.includeTags.size(); ++i)
            {
                if (i != 0) placeholders += ",";
                placeholders += "?";
                sql.params.emplace_back(filter.includeTags[i]);
            }
            sql.where += " AND EXISTS(SELECT 1 FROM sample_tags st WHERE st.sample_id=samples.id AND st.tag_id IN ("
                + placeholders + "))";
        }
    }
    for (auto id : filter.excludeTags)
        addInt(" AND NOT EXISTS(SELECT 1 FROM sample_tags st WHERE st.sample_id=samples.id AND st.tag_id=?)", id);
    if (filter.starredOnly) sql.where += " AND samples.starred=1";
    // Metadata-only containers have no decoded peak, so "Hide empty" must not hide them. An
    // unsupported or invalid asset is hidden by the same toggle, but unknown (legacy rows,
    // transient I/O, missing files) is never treated as a verdict.
    if (filter.hideEmpty)
        sql.where += " AND (samples.peak>=0.001 OR samples.version IN (-1,-2))"
                     " AND samples.compatibility NOT IN (2,3)";
    if (filter.hideDuplicates)
        sql.where += " AND NOT EXISTS(SELECT 1 FROM duplicates d WHERE d.sample_id=samples.id AND d.is_representative=0)";
    // Type and program structure are whole-catalog filters, so they are applied here rather than
    // on a page: a page that arrives already filtered cannot disagree with the row count.
    if (! filter.categories.empty())
    {
        juce::String placeholders;
        for (size_t i = 0; i < filter.categories.size(); ++i)
        {
            if (i != 0) placeholders += ",";
            placeholders += "?";
            sql.params.emplace_back(filter.categories[i]);
        }
        sql.where += " AND samples.ucs_category IN (" + placeholders + ")";
    }
    if (! filter.types.empty())
    {
        juce::String placeholders;
        for (size_t i = 0; i < filter.types.size(); ++i)
        {
            if (i != 0) placeholders += ",";
            placeholders += "?";
            sql.params.emplace_back(filter.types[i]);
        }
        sql.where += " AND samples.eff_type COLLATE NOCASE IN (" + placeholders + ")";
    }
    // Tempo and key read the schema-18 effective columns, which already apply a manual override
    // over the analyzer's answer, so the filter and the visible cell always agree.
    if (filter.bpmMin > 0.0)
    {
        sql.where += " AND samples.eff_bpm >= ?";
        sql.params.emplace_back(filter.bpmMin);
    }
    if (filter.bpmMax > 0.0)
    {
        sql.where += " AND samples.eff_bpm <= ?";
        sql.params.emplace_back(filter.bpmMax);
    }
    if (filter.keyTonic >= 0)
        addInt(" AND samples.eff_key_tonic = ?", (int64_t) filter.keyTonic);
    if (filter.keyMode.isNotEmpty())
        addText(" AND samples.eff_key_mode = ? COLLATE NOCASE", filter.keyMode);
    if (filter.showLoops != filter.showOneShots)
    {
        // One category asked for: only rows the analyzer confirmed as that one, so an unanswered
        // row never passes as a loop just because it is rhythmic.
        const juce::String expr = useEffStructure ? juce::String("samples.eff_structure")
                                                  : effectiveStructureSql();
        sql.where += " AND " + expr
                   + (filter.showLoops ? " IN ('loop')" : " IN ('one-shot','oneshot')");
    }
    else if (! filter.showLoops)
    {
        // Neither asked for: the rows that are neither, which keeps phrases and unclassified files
        // visible. NULL (no structure at all) is such a row.
        const juce::String expr = useEffStructure ? juce::String("samples.eff_structure")
                                                  : effectiveStructureSql();
        sql.where += " AND COALESCE(" + expr
                   + ", '') NOT IN ('loop','one-shot','oneshot')";
    }
    // Aliases created by duplicate cleanup or present on disk. The flag is written on analysis and
    // by the cleanup itself, so the view needs no per-row stat.
    if (filter.ignoreSymlinks) sql.where += " AND samples.is_link=0";
    if (filter.duplicateHash.isNotEmpty())
        addText(" AND samples.hash=?", filter.duplicateHash);
    // Find similar: the result set is an explicit list of ids, so the page is bounded by it before
    // pagination and the count matches the rows the table will show. An empty list while the first
    // ranking is still being computed shows no rows, never the whole library.
    if (filter.similarView)
    {
        if (filter.idOrder.empty()) sql.where += " AND 0";
        else
        {
            juce::String placeholders;
            for (size_t i = 0; i < filter.idOrder.size(); ++i)
            {
                if (i != 0) placeholders += ",";
                placeholders += "?";
                sql.params.emplace_back(filter.idOrder[i]);
            }
            sql.where += " AND samples.id IN (" + placeholders + ")";
        }
    }
    if (! filter.showIgnored) appendIgnore(sql, ignored);
    if (filter.mergeStereoPairs) appendStereoVisibility(sql);
    return sql;
}
}
juce::String SampleRepository::searchKey(const juce::String& name, const juce::String& path)
{
    return detail::computeSearchKey(name, path);
}
namespace
{
bool isAtOrUnder(const juce::String& path, const juce::String& root)
{
    if (path == root) return true;
    if (path.length() <= root.length() || ! path.startsWith(root)) return false;
    const auto next = path[root.length()];
    return next == '/' || next == '\\';
}
}
bool isPathIgnored(const juce::String& path, const std::vector<IgnoredPath>& entries)
{
    if (entries.empty()) return false;
    // Both sides go through the same normalisation, so an entry written on another system (or by an
    // older build) still hides the row it names on this one.
    const auto candidate = nativeFolder(path);
    for (const auto& entry : entries)
    {
        const auto ignored = nativeFolder(entry.path);
        if (candidate == ignored) return true;
        if (entry.folder && isAtOrUnder(candidate, ignored)) return true;
    }
    return false;
}
void SampleRepository::removeByPaths(const juce::StringArray& paths)
{
    if (paths.isEmpty()) return;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement deleteSample(db.handle, "DELETE FROM samples WHERE path=?");
        detail::Statement deleteContents(db.handle, "DELETE FROM samples WHERE container_path=?");
        detail::Statement deleteState(db.handle, "DELETE FROM disc_index WHERE image_path=?");
        detail::Statement deleteIgnore(db.handle,
            "DELETE FROM ignored_paths WHERE path=? AND is_folder=0");
        for (const auto& path : paths)
        {
            if (path.isEmpty()) continue;
            const auto target = nativePath(path);
            deleteSearchFtsByPathLocked(db.handle, target);
            deleteSearchFtsByContainerLocked(db.handle, target);
            deleteSample.reset(); deleteSample.text(1, target); deleteSample.step();
            deleteContents.reset(); deleteContents.text(1, target); deleteContents.step();
            deleteState.reset(); deleteState.text(1, target); deleteState.step();
            deleteIgnore.reset(); deleteIgnore.text(1, nativeFolder(target)); deleteIgnore.step();
        }
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
bool SampleRepository::refreshSymlinkFlags(const std::function<bool()>& cancel)
{
    const auto cancelled = [&cancel] { return cancel && cancel(); };
    if (cancelled()) return false;
    constexpr int chunk = 2000;
    int64_t lastId = 0;
    for (;;)
    {
        std::vector<std::pair<int64_t, juce::String>> batch;
        {
            std::lock_guard lock(db.mutex);
            detail::Statement s(db.handle,
                "SELECT id,path FROM samples WHERE id>? ORDER BY id LIMIT ?");
            s.integer(1, lastId); s.integer(2, chunk);
            while (s.step()) batch.push_back({ s.integer(0), s.text(1) });
        }
        if (batch.empty()) break;
        // The stat happens outside the catalog lock; the update below is one short transaction.
        std::vector<std::pair<int64_t, int>> states;
        states.reserve(batch.size());
        for (const auto& [id, path] : batch)
        {
            if (cancelled()) return false;
            states.push_back({ id, juce::File(path).isSymbolicLink() ? 1 : 0 });
        }
        {
            std::lock_guard lock(db.mutex);
            detail::exec(db.handle, "BEGIN IMMEDIATE;");
            try
            {
                detail::Statement update(db.handle,
                    "UPDATE samples SET is_link=? WHERE id=? AND is_link<>?");
                for (const auto& [id, link] : states)
                {
                    update.integer(1, link); update.integer(2, id); update.integer(3, link);
                    update.step(); update.reset();
                }
                detail::exec(db.handle, "COMMIT;");
            }
            catch (...)
            {
                try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
                throw;
            }
        }
        lastId = batch.back().first;
    }
    if (cancelled()) return false;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle,
        "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('symlink_flags_v1',1);");
    return true;
}
bool SampleRepository::symlinkFlagsComplete() const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle, "SELECT value FROM smart_meta WHERE key='symlink_flags_v1'");
    return s.step() && s.integer(0) != 0;
}
bool SampleRepository::refreshCreatedDates(const std::function<bool()>& cancel)
{
    const auto cancelled = [&cancel] { return cancel && cancel(); };
    if (cancelled()) return false;
    constexpr int chunk = 2000;
    int64_t lastId = 0;
    for (;;)
    {
        // Only rows that still need the date: a second run after an indexer pass has nothing to do.
        std::vector<std::pair<int64_t, juce::String>> batch;
        {
            std::lock_guard lock(db.mutex);
            detail::Statement s(db.handle,
                "SELECT id,path FROM samples WHERE created=0 AND id>? ORDER BY id LIMIT ?");
            s.integer(1, lastId); s.integer(2, chunk);
            while (s.step()) batch.push_back({ s.integer(0), s.text(1) });
        }
        if (batch.empty()) break;
        // The filesystem call happens outside the catalog lock; the update is one short transaction.
        std::vector<std::pair<int64_t, int64_t>> dates;
        dates.reserve(batch.size());
        for (const auto& [id, path] : batch)
        {
            if (cancelled()) return false;
            const juce::File file(path);
            const auto created = file.existsAsFile() ? file.getCreationTime().toMilliseconds() : 0;
            if (created > 0) dates.push_back({ id, created });
        }
        if (! dates.empty())
        {
            std::lock_guard lock(db.mutex);
            detail::exec(db.handle, "BEGIN IMMEDIATE;");
            try
            {
                detail::Statement update(db.handle,
                    "UPDATE samples SET created=? WHERE id=? AND created=0");
                for (const auto& [id, created] : dates)
                {
                    update.integer(1, created); update.integer(2, id); update.step(); update.reset();
                }
                detail::exec(db.handle, "COMMIT;");
            }
            catch (...)
            {
                try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
                throw;
            }
        }
        lastId = batch.back().first;
    }
    if (cancelled()) return false;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle,
        "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('created_dates_v1',1);");
    return true;
}
bool SampleRepository::createdDatesComplete() const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle, "SELECT value FROM smart_meta WHERE key='created_dates_v1'");
    return s.step() && s.integer(0) != 0;
}
bool SampleRepository::searchIndexComplete() const
{
    std::lock_guard lock(db.mutex);
    return hasReadySearchFtsLocked(db.handle);
}
bool SampleRepository::refreshSearchIndex(const std::function<bool()>& cancel)
{
    const auto cancelled = [&cancel] { return cancel && cancel(); };
    if (cancelled()) return false;
    int64_t lastId = 0;
    {
        std::lock_guard lock(db.mutex);
        if (hasReadySearchFtsLocked(db.handle)) return true;
        if (! hasSearchFtsTableLocked(db.handle)) return false;
        detail::Statement pos(db.handle, "SELECT value FROM smart_meta WHERE key='search_fts_last_id'");
        if (pos.step()) lastId = juce::jmax<int64_t>(0, pos.integer(0));
        if (lastId == 0)
        {
            detail::exec(db.handle, "BEGIN IMMEDIATE; DELETE FROM samples_fts; COMMIT;");
        }
    }
    constexpr int chunk = 4000;
    for (;;)
    {
        if (cancelled()) return false;
        std::vector<std::pair<int64_t, juce::String>> batch;
        {
            std::lock_guard lock(db.mutex);
            detail::Statement s(db.handle,
                "SELECT id,search_key FROM samples WHERE id>? ORDER BY id LIMIT ?");
            s.integer(1, lastId); s.integer(2, chunk);
            while (s.step()) batch.emplace_back(s.integer(0), s.text(1));
        }
        if (batch.empty()) break;
        if (cancelled()) return false;
        {
            std::lock_guard lock(db.mutex);
            detail::exec(db.handle, "BEGIN IMMEDIATE;");
            try
            {
                detail::Statement del(db.handle, "DELETE FROM samples_fts WHERE rowid=?");
                detail::Statement ins(db.handle,
                    "INSERT INTO samples_fts(rowid,search_key) VALUES(?,?)");
                for (const auto& [id, key] : batch)
                {
                    del.reset(); del.integer(1, id); del.step();
                    ins.reset(); ins.integer(1, id); ins.text(2, key); ins.step();
                }
                detail::Statement mark(db.handle,
                    "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('search_fts_last_id',?)");
                mark.integer(1, batch.back().first);
                mark.step();
                detail::exec(db.handle, "COMMIT;");
            }
            catch (...)
            {
                try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
                throw;
            }
        }
        lastId = batch.back().first;
    }
    if (cancelled()) return false;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle,
        "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('search_fts_v1',1);");
    return true;
}
bool SampleRepository::effStructureComplete() const
{
    std::lock_guard lock(db.mutex);
    return hasReadyEffStructureLocked(db.handle);
}
bool SampleRepository::refreshEffStructureChunk(int maxRows)
{
    const int limit = juce::jlimit(1, 20000, maxRows);
    int64_t lastId = 0;
    std::vector<int64_t> chunkIds;
    {
        std::lock_guard lock(db.mutex);
        if (hasReadyEffStructureLocked(db.handle)) return true;
        detail::Statement pos(db.handle, "SELECT value FROM smart_meta WHERE key='eff_structure_last_id'");
        if (pos.step()) lastId = juce::jmax<int64_t>(0, pos.integer(0));
        detail::Statement s(db.handle, "SELECT id FROM samples WHERE id>? ORDER BY id LIMIT ?");
        s.integer(1, lastId); s.integer(2, limit);
        while (s.step()) chunkIds.push_back(s.integer(0));
        if (chunkIds.empty())
        {
            setMetaFlagLocked(db.handle, "eff_structure_v1", 1);
            return true;
        }
    }
    const bool finished = (int) chunkIds.size() < limit;
    const int64_t minId = chunkIds.front();
    const int64_t maxId = chunkIds.back();
    std::lock_guard lock(db.mutex);
    if (hasReadyEffStructureLocked(db.handle)) return true;
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        const auto sql = "UPDATE samples SET eff_structure=" + effectiveStructureSql()
                       + " WHERE id>=? AND id<=?";
        detail::Statement update(db.handle, sql.toRawUTF8());
        update.integer(1, minId); update.integer(2, maxId);
        update.step();
        setMetaFlagLocked(db.handle, "eff_structure_last_id", maxId);
        if (finished)
            setMetaFlagLocked(db.handle, "eff_structure_v1", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return finished;
}
bool SampleRepository::refreshEffStructure(const std::function<bool()>& cancel, int chunkSize)
{
    const auto cancelled = [&cancel] { return cancel && cancel(); };
    if (cancelled()) return false;
    while (! cancelled())
    {
        if (refreshEffStructureChunk(chunkSize))
            return true;
    }
    return false;
}
bool SampleRepository::unsupportedPurgeComplete() const
{
    std::lock_guard lock(db.mutex);
    return hasMetaFlagLocked(db.handle, "purged_unsupported_v1");
}
void SampleRepository::markUnsupportedPurgeComplete()
{
    std::lock_guard lock(db.mutex);
    setMetaFlagLocked(db.handle, "purged_unsupported_v1", 1);
}
void SampleRepository::setSymlinkFlags(const juce::StringArray& paths, const bool link)
{
    if (paths.isEmpty()) return;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(db.handle, "UPDATE samples SET is_link=? WHERE path=?");
        for (const auto& path : paths)
        {
            s.integer(1, link ? 1 : 0); s.text(2, nativePath(path)); s.step(); s.reset();
        }
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
int SampleRepository::schemaVersionOnDisk() { return migratorRepo.schemaVersionOnDisk(); }
int64_t SampleRepository::dataVersion() const { return migratorRepo.dataVersion(); }
void SampleRepository::requireCompatibleSchema() { migratorRepo.requireCompatibleSchema(); }
void SampleRepository::createTables() { migratorRepo.createTables(); }
namespace {
void applyEmbedded(sqlite3* handle, const SampleRecord& row)
{
    if (!row.embeddedUcs) return;
    detail::Statement checked(handle,
        "UPDATE samples SET ucs_checked=1 WHERE path=? AND size=? AND modified=? AND ucs_checked=0");
    const auto path = nativePath(row.filePath);
    checked.text(1, path);
    checked.integer(2, row.fileSize);
    checked.integer(3, row.dateModified);
    checked.step();

    // Refresh smart results only when the category or its provenance actually changed.
    // Manual assignments and explicit clears survive every rescan.
    detail::Statement update(handle,
        "UPDATE samples SET ucs_category=?1, ucs_source=CASE WHEN ?1='' THEN 0 ELSE 5 END"
        " WHERE path=?2 AND size=?3 AND modified=?4 AND"
        " ((ucs_source=5 AND ucs_category<>?1) OR (ucs_source IN (0,2,4) AND ?1<>'')) RETURNING id");
    update.text(1, *row.embeddedUcs);
    update.text(2, path);
    update.integer(3, row.fileSize);
    update.integer(4, row.dateModified);
    if (update.step()) detail::refreshCategoryEffectiveValues(handle, update.integer(0));
}
}

int64_t SampleRepository::upsertLocked(const SampleRecord& r,
                                       const std::vector<IgnoredPath>* cachedIgnores)
{
    const auto filePath = nativePath(r.filePath);
    const auto containerPath = nativePath(r.containerPath);
    const auto localIgnores = cachedIgnores ? std::vector<IgnoredPath>{} : ignoredPathsLocked();
    const auto& entries = cachedIgnores ? *cachedIgnores : localIgnores;
    const bool ignored = isPathIgnored(filePath, entries)
        || (containerPath.isNotEmpty() && isPathIgnored(containerPath, entries));
    const auto [pairKey, pairSide] = makePairKey(r);
    detail::Statement s(db.handle,
        "INSERT INTO samples(path,name,hash,format,error,size,modified,analyzed,duration,rate,bits,channels,version,peak,rms,centroid,rolloff,flatness,missing,search_key,starred,compatibility,ignored,pair_key,pair_side,container_path,disc_entry,disc_parent,disc_partner,disc_path,is_link,created)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(path) DO UPDATE SET "
        "name=excluded.name,hash=excluded.hash,format=excluded.format,error=excluded.error,size=excluded.size,"
        "modified=excluded.modified,analyzed=excluded.analyzed,duration=excluded.duration,rate=excluded.rate,"
        "bits=excluded.bits,channels=excluded.channels,version=excluded.version,peak=excluded.peak,rms=excluded.rms,"
        "centroid=excluded.centroid,rolloff=excluded.rolloff,flatness=excluded.flatness,missing=excluded.missing,"
        "search_key=excluded.search_key,compatibility=excluded.compatibility,ignored=excluded.ignored,"
        "pair_key=excluded.pair_key,pair_side=excluded.pair_side,container_path=excluded.container_path,"
        "disc_entry=excluded.disc_entry,disc_parent=excluded.disc_parent,"
        "disc_partner=excluded.disc_partner,disc_path=excluded.disc_path,is_link=excluded.is_link,"
        // A row analysed before the column existed keeps a zero here; the backfill pass owns the
        // value then, so an upsert must not overwrite a date it did not read.
        "created=CASE WHEN excluded.created>0 THEN excluded.created ELSE samples.created END RETURNING id");
    const auto key = searchKey(r.fileName, filePath);
    s.text(1,filePath); s.text(2,r.fileName); s.text(3,r.fileHash); s.text(4,r.format); s.text(5,r.error);
    s.integer(6,r.fileSize); s.integer(7,r.dateModified); s.integer(8,r.dateAnalyzed);
    s.real(9,r.duration); s.real(10,r.sampleRate); s.integer(11,r.bitsPerSample); s.integer(12,r.numChannels);
    s.integer(13,r.version); s.real(14,r.peakLevel); s.real(15,r.rmsLevel); s.real(16,r.spectralCentroid);
    s.real(17,r.spectralRolloff); s.real(18,r.spectralFlatness); s.integer(19,r.missing ? 1 : 0);
    s.text(20,key); s.integer(21,r.starred ? 1 : 0);
    s.integer(22,(int) r.compatibility); s.integer(23, ignored ? 1 : 0);
    s.text(24, pairKey); s.integer(25, pairSide);
    s.text(26, containerPath); s.text(27, r.discEntry); s.text(28, r.discParent);
    s.text(29, r.discPartner); s.text(30, r.discPath);
    s.integer(31, r.isLink ? 1 : 0);
    s.integer(32, r.dateCreated);
    if (! s.step()) throw std::runtime_error("Insert did not return a sample ID");
    const auto id = s.integer(0);
    upsertSearchFtsLocked(db.handle, id, key);
    applyEmbedded(db.handle, r);
    // Reanalysed audio makes the derived smart result stale; candidates, overrides and the last
    // completed values are kept and the next smart run rebuilds them. The row is not deleted, so
    // the UI can still show the previous value as stale instead of pretending it was never known.
    if (r.containerPath.isEmpty())
    {
        detail::Statement invalidate(db.handle,
            "UPDATE smart_results SET pipeline_state='stale', updated_at=? WHERE sample_id=?");
        invalidate.integer(1, juce::Time::currentTimeMillis());
        invalidate.integer(2, id); invalidate.step();
    }
    return id;
}
int64_t SampleRepository::upsert(const SampleRecord& r)
{
    std::lock_guard lock(db.mutex);
    return upsertLocked(r);
}
namespace {
template <typename Write>
int scanTransaction(sqlite3* handle, Write write)
{
    detail::exec(handle, "BEGIN IMMEDIATE");
    try
    {
        const int count = write();
        detail::exec(handle, "COMMIT");
        return count;
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK"); } catch (...) {}
        throw;
    }
}
}
int SampleRepository::publishDiscovered(const std::vector<SampleRecord>& rows)
{
    if (rows.empty()) return 0;
    std::lock_guard lock(db.mutex);
    return scanTransaction(db.handle, [&]
    {
        const auto ignored = ignoredPathsLocked();
        detail::Statement insert(db.handle,
            "INSERT INTO samples(path,name,hash,format,error,size,modified,analyzed,duration,rate,bits,"
            "channels,version,peak,rms,centroid,rolloff,flatness,missing,search_key,is_link)"
            " VALUES(?,?,'',?,'',?,?,0,0,0,0,0,?,0,0,0,0,0,0,?,?) ON CONFLICT(path) DO NOTHING RETURNING id");
        std::optional<detail::Statement> fts;
        if (hasSearchFtsTableLocked(db.handle))
            fts.emplace(db.handle, "INSERT INTO samples_fts(rowid,search_key) VALUES(?,?)");
        int published = 0;
        for (const auto& row : rows)
        {
            const auto path = nativePath(row.filePath);
            if (isPathIgnored(path, ignored)) continue;
            const auto key = searchKey(row.fileName, path);
            insert.text(1, path); insert.text(2, row.fileName); insert.text(3, row.format);
            insert.integer(4, row.fileSize); insert.integer(5, row.dateModified);
            insert.integer(6, pendingAnalysisVersion); insert.text(7, key); insert.integer(8, row.isLink);
            if (insert.step())
            {
                ++published;
                if (fts)
                {
                    fts->integer(1, insert.integer(0)); fts->text(2, key);
                    fts->step(); fts->reset();
                }
            }
            insert.reset();
        }
        return published;
    });
}
void SampleRepository::backfillEmbeddedUcs(const std::vector<SampleRecord>& rows)
{
    if (rows.empty()) return;
    std::lock_guard lock(db.mutex);
    scanTransaction(db.handle, [&]
    {
        for (const auto& row : rows) applyEmbedded(db.handle, row);
        return (int) rows.size();
    });
}

int SampleRepository::writeAnalysisBatch(const std::vector<SampleRecord>& rows)
{
    if (rows.empty()) return 0;
    std::lock_guard lock(db.mutex);
    return scanTransaction(db.handle, [&]
    {
        const auto ignored = ignoredPathsLocked();
        // Only the existence of a second matching row matters. Counting an entire
        // group for each insertion is quadratic for large sets of identical files.
        // SQLite can otherwise scan every visible row via samples_ignored for each file.
        detail::Statement duplicate(db.handle,
            "SELECT 1 FROM samples INDEXED BY samples_hash WHERE hash=? AND ignored=0 LIMIT 1 OFFSET 1");
        int duplicates = 0;
        for (const auto& row : rows)
        {
            upsertLocked(row, &ignored);
            if (row.fileHash.isEmpty()) continue;
            duplicate.text(1, row.fileHash);
            if (duplicate.step()) ++duplicates;
            duplicate.reset();
        }
        return duplicates;
    });
}
std::optional<SampleRecord> SampleRepository::findByPath(const juce::String& path) const
{
    std::lock_guard lock(db.mutex);
    auto sql = "SELECT " + juce::String(columns) + " FROM samples WHERE path=?";
    detail::Statement s(db.handle, sql.toRawUTF8()); s.text(1,nativePath(path));
    return s.step() ? std::optional<SampleRecord>(read(s)) : std::nullopt;
}
std::vector<SampleRecord> SampleRepository::page(int limit, int offset) const
{
    std::lock_guard lock(db.mutex);
    auto sql = "SELECT " + juce::String(columns) + " FROM samples ORDER BY name COLLATE NOCASE,id LIMIT ? OFFSET ?";
    detail::Statement s(db.handle,sql.toRawUTF8());
    s.integer(1,juce::jlimit(0,50000,limit)); s.integer(2,juce::jmax(0,offset));
    std::vector<SampleRecord> out;
    while (s.step()) out.push_back(read(s));
    return out;
}
std::vector<PathEntry> SampleRepository::pathsAfterId(int64_t lastId, int limit) const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle,
        "SELECT id,path,missing,container_path FROM samples WHERE id>? ORDER BY id LIMIT ?");
    s.integer(1,juce::jmax<int64_t>(0,lastId)); s.integer(2,juce::jlimit(0,50000,limit));
    std::vector<PathEntry> out;
    while (s.step())
        out.push_back({s.integer(0), s.text(1), s.integer(2) != 0, s.text(3)});
    return out;
}
std::vector<std::optional<IndexStamp>> SampleRepository::indexStamps(const std::vector<juce::String>& paths) const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle, "SELECT size,modified,version,missing,error,hash,ucs_checked FROM samples WHERE path=?");
    std::vector<std::optional<IndexStamp>> out(paths.size());
    for (size_t i = 0; i < paths.size(); ++i)
    {
        s.text(1, paths[i]);
        if (s.step())
            out[i] = IndexStamp { s.integer(0), s.integer(1), (int)s.integer(2), s.integer(3) != 0,
                                  s.text(4).isNotEmpty(), s.text(5), s.integer(6) != 0 };
        s.reset();
    }
    return out;
}

std::vector<PathEntry> SampleRepository::pathsInFolderAfter(const juce::String& folder,
                                                            const juce::String& after, int limit) const
{
    std::lock_guard lock(db.mutex);
    auto [lower, upper] = folderRange(folder);
    // Appending a separator to the POSIX root would produce a double slash.
    if (folder == "/") { lower = "/"; upper = "0"; }
   #if JUCE_WINDOWS || JUCE_MAC
    // Keep distinct spellings at a page boundary. The binary tie-breaker matters
    // on case-sensitive volumes mounted on these platforms.
    detail::Statement s(db.handle,
        "SELECT id,path FROM samples WHERE path COLLATE NOCASE>=?1 AND path COLLATE NOCASE<?2"
        " AND (path COLLATE NOCASE>?1 OR path>?1) AND COALESCE(missing,0)=0"
        " AND COALESCE(container_path,'')='' ORDER BY path COLLATE NOCASE,path LIMIT ?3");
   #else
    detail::Statement s(db.handle,
        "SELECT id,path FROM samples WHERE path>? AND path<? AND COALESCE(missing,0)=0"
        " AND COALESCE(container_path,'')='' ORDER BY path LIMIT ?");
   #endif
    s.text(1, after.isEmpty() ? lower : after);
    s.text(2, upper);
    s.integer(3, limit);
    std::vector<PathEntry> rows;
    while (s.step()) rows.push_back({s.integer(0), s.text(1), false, {}});
    return rows;
}

bool SampleRepository::scanMaintenancePending() const
{
    std::lock_guard lock(db.mutex);
    // Older catalogs also need one global pass to initialize stereo pairing.
    detail::Statement s(db.handle,
        "SELECT EXISTS(SELECT 1 FROM smart_meta WHERE key IN ('scan_maintenance_pending','scan_membership_changed'))"
        " OR NOT EXISTS(SELECT 1 FROM smart_meta WHERE key='pair_keys_v2' AND value<>0)");
    return s.step() && s.integer(0) != 0;
}

void SampleRepository::setScanMaintenancePending(bool pending)
{
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, pending
        ? "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('scan_maintenance_pending',1)"
        : "DELETE FROM smart_meta WHERE key='scan_maintenance_pending'");
}

std::vector<IgnoredPath> SampleRepository::ignoredPathsLocked() const
{
    detail::Statement s(db.handle,
        "SELECT path,is_folder,created_at FROM ignored_paths ORDER BY path");
    std::vector<IgnoredPath> out;
    while (s.step())
        out.push_back({ s.text(0), s.integer(1) != 0, s.integer(2) });
    return out;
}
std::vector<IgnoredPath> SampleRepository::ignoredPaths() const
{
    std::lock_guard lock(db.mutex);
    return ignoredPathsLocked();
}
bool SampleRepository::isIgnored(const juce::String& path) const
{
    std::lock_guard lock(db.mutex);
    return isPathIgnored(path, ignoredPathsLocked());
}
bool SampleRepository::hasExactIgnore(const juce::String& path) const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle, "SELECT 1 FROM ignored_paths WHERE path=?");
    s.text(1, nativeFolder(path));
    return s.step();
}
void SampleRepository::ignorePath(const juce::String& path, bool folder)
{
    if (path.isEmpty()) return;
    const auto entry = folder ? nativeFolder(path) : nativePath(path);
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(db.handle,
            "INSERT OR REPLACE INTO ignored_paths(path,is_folder,created_at) VALUES(?,?,?)");
        s.text(1, entry);
        s.integer(2, folder ? 1 : 0);
        s.integer(3, juce::Time::currentTimeMillis());
        s.step();
        if (folder)
        {
            auto [lower, upper] = folderRange(entry);
            detail::Statement u(db.handle, "UPDATE samples SET ignored=1 WHERE path>=? AND path<?");
            u.text(1, lower); u.text(2, upper); u.step();
        }
        else
        {
            // Ignoring a disc image hides the samples it contains as well.
            detail::Statement u(db.handle, "UPDATE samples SET ignored=1 WHERE path=? OR container_path=?");
            u.text(1, entry); u.text(2, entry); u.step();
        }
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
void SampleRepository::unignorePathLocked(const juce::String& path)
{
    const auto entry = nativeFolder(path);
    bool folder = false;
    {
        detail::Statement s(db.handle, "SELECT is_folder FROM ignored_paths WHERE path=?");
        s.text(1, entry);
        if (! s.step()) return;
        folder = s.integer(0) != 0;
    }
    {
        detail::Statement d(db.handle, "DELETE FROM ignored_paths WHERE path=?");
        d.text(1, entry); d.step();
    }
    // A row may still be covered by another entry (an exact file inside an ignored folder, or
    // a nested folder), so recompute the cached flag from the remaining table.
    const auto entries = ignoredPathsLocked();
    std::unique_ptr<detail::Statement> select;
    if (folder)
    {
        auto [lower, upper] = folderRange(entry);
        select = std::make_unique<detail::Statement>(db.handle,
            "SELECT id,path,container_path FROM samples WHERE path>=? AND path<?");
        select->text(1, lower); select->text(2, upper);
    }
    else
    {
        select = std::make_unique<detail::Statement>(db.handle,
            "SELECT id,path,container_path FROM samples WHERE path=? OR container_path=?");
        select->text(1, entry); select->text(2, entry);
    }
    detail::Statement update(db.handle, "UPDATE samples SET ignored=? WHERE id=?");
    while (select->step())
    {
        update.reset();
        const auto container = select->text(2);
        const bool ignored = isPathIgnored(select->text(1), entries)
            || (container.isNotEmpty() && isPathIgnored(container, entries));
        update.integer(1, ignored ? 1 : 0);
        update.integer(2, select->integer(0));
        update.step();
    }
}
void SampleRepository::unignorePath(const juce::String& path)
{
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        unignorePathLocked(path);
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
int SampleRepository::ignorePaths(const std::vector<juce::String>& paths, bool folder)
{
    if (paths.empty()) return 0;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    int changed = 0;
    try
    {
        detail::Statement s(db.handle,
            "INSERT OR REPLACE INTO ignored_paths(path,is_folder,created_at) VALUES(?,?,?)");
        const auto now = juce::Time::currentTimeMillis();
        std::unique_ptr<detail::Statement> uFolder, uFile;
        if (folder)
            uFolder = std::make_unique<detail::Statement>(db.handle,
                "UPDATE samples SET ignored=1 WHERE path>=? AND path<?");
        else
            uFile = std::make_unique<detail::Statement>(db.handle,
                "UPDATE samples SET ignored=1 WHERE path=? OR container_path=?");

        for (const auto& path : paths)
        {
            if (path.isEmpty()) continue;
            const auto entry = folder ? nativeFolder(path) : nativePath(path);
            s.reset();
            s.text(1, entry);
            s.integer(2, folder ? 1 : 0);
            s.integer(3, now);
            s.step();
            if (folder)
            {
                auto [lower, upper] = folderRange(entry);
                uFolder->reset();
                uFolder->text(1, lower); uFolder->text(2, upper); uFolder->step();
            }
            else
            {
                uFile->reset();
                uFile->text(1, entry); uFile->text(2, entry); uFile->step();
            }
            ++changed;
        }
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return changed;
}
int SampleRepository::unignorePaths(const std::vector<juce::String>& paths)
{
    if (paths.empty()) return 0;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    int changed = 0;
    try
    {
        for (const auto& path : paths)
        {
            if (path.isEmpty()) continue;
            unignorePathLocked(path);
            ++changed;
        }
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return changed;
}
int SampleRepository::unignoreCoveringFolders(const juce::String& path)
{
    if (path.isEmpty()) return 0;
    // Separator-agnostic on purpose: the entry may have been written on another system, and the
    // filesystem round trip is neither needed nor safe for a synthetic path.
    const auto folder = nativeFolder(path);
    std::lock_guard lock(db.mutex);
    juce::StringArray targets;
    const std::vector<IgnoredPath> entries = ignoredPathsLocked();
    for (const auto& entry : entries)
        if (entry.folder && pathrelocation::isUnder(folder, entry.path))
            targets.addIfNotAlreadyThere(entry.path);
    if (targets.isEmpty()) return 0;
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        for (const auto& target : targets) unignorePathLocked(target);
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return targets.size();
}
std::vector<juce::String> SampleRepository::errorPathsWithFormats(const juce::StringArray& formats) const
{
    std::vector<juce::String> out;
    if (formats.isEmpty()) return out;
    juce::String placeholders;
    for (int i = 0; i < formats.size(); ++i) placeholders << (i == 0 ? "?" : ",?");
    const auto sql = "SELECT path FROM samples WHERE format COLLATE NOCASE IN (" + placeholders + ") AND error<>''";
    std::lock_guard lock(db.mutex);
    detail::Statement select(db.handle, sql.toRawUTF8());
    for (int i = 0; i < formats.size(); ++i) select.text(i + 1, formats[i]);
    while (select.step()) out.push_back(select.text(0));
    return out;
}
void SampleRepository::setMissing(const std::vector<int64_t>& ids, bool missing)
{
    if (ids.empty()) return;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle,"BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(db.handle, "UPDATE samples SET missing=? WHERE id=?");
        for (auto id : ids) { s.integer(1, missing ? 1 : 0); s.integer(2, id); s.step(); s.reset(); }
        detail::exec(db.handle,"COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle,"ROLLBACK;"); } catch (...) {}
        throw;
    }
}
int SampleRepository::count(bool includeIgnored) const
{
    std::lock_guard lock(db.mutex);
    FilterSql parts;
    if (! includeIgnored) appendIgnore(parts, ignoredPathsLocked());
    appendStereoVisibility(parts);
    detail::Statement s(db.handle, ("SELECT COUNT(*) FROM samples" + parts.where).toRawUTF8());
    bindFilter(s, parts);
    return s.step() ? (int) s.integer(0) : 0;
}
int SampleRepository::countInFolder(const juce::String& folder, bool includeDiscContents) const
{
    if (folder.isEmpty()) return count();
    std::lock_guard lock(db.mutex);
    auto [lower,upper] = folderRange(folder);
    FilterSql parts;
    parts.where += " AND samples.path>=? AND samples.path<?";
    if (! includeDiscContents) parts.where += " AND samples.container_path=''";
    parts.params.emplace_back(lower); parts.params.emplace_back(upper);
    appendIgnore(parts, ignoredPathsLocked());
    appendStereoVisibility(parts);
    detail::Statement s(db.handle, ("SELECT COUNT(*) FROM samples" + parts.where).toRawUTF8());
    bindFilter(s, parts);
    return s.step() ? (int) s.integer(0) : 0;
}
std::vector<SampleRecord> SampleRepository::pageInFolder(const juce::String& folder,int limit,int offset) const
{
    if (folder.isEmpty()) return page(limit,offset);
    std::lock_guard lock(db.mutex);
    auto [lower,upper] = folderRange(folder);
    FilterSql parts;
    parts.where += " AND samples.path>=? AND samples.path<?";
    parts.params.emplace_back(lower); parts.params.emplace_back(upper);
    appendIgnore(parts, ignoredPathsLocked());
    appendStereoVisibility(parts);
    auto sql = "SELECT " + juce::String(columns) + " FROM samples" + parts.where
        + " ORDER BY name COLLATE NOCASE,id LIMIT ? OFFSET ?";
    detail::Statement s(db.handle,sql.toRawUTF8());
    const int next = bindFilter(s, parts);
    s.integer(next, juce::jlimit(0,50000,limit)); s.integer(next + 1, juce::jmax(0,offset));
    std::vector<SampleRecord> records;
    while (s.step()) records.push_back(read(s));
    return records;
}
LibraryPage SampleRepository::query(const LibraryFilter& filter, int limit, int offset) const
{
    // Read before the lock: tags() takes it itself, and a tag term needs the folded names.
    const auto tagIndex = foldedTagIndex(*this, filter.text);
    std::lock_guard lock(db.mutex);
    const auto parts = buildFilterSql(filter, ignoredPathsLocked(), tagIndex,
                                      hasReadySearchFtsLocked(db.handle),
                                      hasReadyEffStructureLocked(db.handle));
    LibraryPage result;
    {
        auto sql = "SELECT COUNT(*) FROM samples" + parts.where;
        detail::Statement s(db.handle, sql.toRawUTF8()); bindFilter(s, parts);
        if (s.step()) result.total = (int) s.integer(0);
    }
    {
        auto sql = "SELECT " + juce::String(columns) + " FROM samples" + parts.where
            + " ORDER BY " + orderClause(filter) + " LIMIT ? OFFSET ?";
        detail::Statement s(db.handle, sql.toRawUTF8());
        const int next = bindFilter(s, parts);
        s.integer(next, limit < 0 ? -1 : juce::jlimit(0, 50000, limit));
        s.integer(next + 1, juce::jmax(0, offset));
        while (s.step()) result.samples.push_back(read(s));
    }
    return result;
}
std::vector<int64_t> SampleRepository::queryIds(const LibraryFilter& filter) const
{
    const auto tagIndex = foldedTagIndex(*this, filter.text);
    std::lock_guard lock(db.mutex);
    const auto parts = buildFilterSql(filter, ignoredPathsLocked(), tagIndex,
                                      hasReadySearchFtsLocked(db.handle),
                                      hasReadyEffStructureLocked(db.handle));
    auto sql = "SELECT samples.id FROM samples" + parts.where
        + " ORDER BY " + orderClause(filter);
    detail::Statement s(db.handle, sql.toRawUTF8()); bindFilter(s, parts);
    std::vector<int64_t> ids;
    while (s.step()) ids.push_back(s.integer(0));
    return ids;
}
juce::String SampleRepository::explainQueryIds(const LibraryFilter& filter) const
{
    const auto tagIndex = foldedTagIndex(*this, filter.text);
    std::lock_guard lock(db.mutex);
    const auto parts = buildFilterSql(filter, ignoredPathsLocked(), tagIndex,
                                      hasReadySearchFtsLocked(db.handle),
                                      hasReadyEffStructureLocked(db.handle));
    auto sql = "EXPLAIN QUERY PLAN SELECT samples.id FROM samples" + parts.where
        + " ORDER BY " + orderClause(filter);
    detail::Statement s(db.handle, sql.toRawUTF8()); bindFilter(s, parts);
    juce::String plan;
    while (s.step())
    {
        if (plan.isNotEmpty()) plan += "\n";
        plan += s.text(3);
    }
    return plan;
}
std::vector<SampleRecord> SampleRepository::recordsByIds(const std::vector<int64_t>& ids) const
{    std::lock_guard lock(db.mutex);
    std::map<int64_t, SampleRecord> byId;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        auto sql = "SELECT " + juce::String(columns) + " FROM samples WHERE id IN (" + placeholders + ")";
        detail::Statement s(db.handle, sql.toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        while (s.step())
        {
            auto record = read(s);
            byId[record.id] = std::move(record);
        }
    }
    std::vector<SampleRecord> out;
    out.reserve(ids.size());
    for (auto id : ids)
    {
        const auto found = byId.find(id);
        if (found != byId.end()) out.push_back(found->second);
    }
    return out;
}
std::vector<int64_t> SampleRepository::visibleIds(const std::vector<int64_t>& ids) const
{
    if (ids.empty()) return {};
    std::lock_guard lock(db.mutex);
    std::set<int64_t> visible;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        detail::Statement s(db.handle,
            ("SELECT id FROM samples WHERE id IN (" + placeholders + ") AND ignored=0"
             " AND id NOT IN (SELECT sample_id FROM stereo_pairs WHERE is_representative=0)").toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        while (s.step()) visible.insert(s.integer(0));
    }
    std::vector<int64_t> out;
    for (auto id : ids)
        if (visible.count(id) != 0) out.push_back(id);
    return out;
}
std::vector<int64_t> SampleRepository::nonDiscIds(const std::vector<int64_t>& ids) const
{
    if (ids.empty()) return {};
    std::lock_guard lock(db.mutex);
    std::set<int64_t> kept;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        detail::Statement s(db.handle,
            ("SELECT id FROM samples WHERE id IN (" + placeholders + ") AND container_path=''").toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        while (s.step()) kept.insert(s.integer(0));
    }
    std::vector<int64_t> out;
    for (auto id : ids) if (kept.count(id) != 0) out.push_back(id);
    return out;
}
std::map<int64_t, juce::String> SampleRepository::stereoPairPartners(const std::vector<int64_t>& ids) const
{
    return duplicatesRepo.stereoPairPartners(ids);
}
int SampleRepository::countHash(const juce::String& hash) const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle, "SELECT COUNT(*) FROM samples INDEXED BY samples_hash WHERE hash=? AND hash<>'' AND ignored=0");
    s.text(1,hash);
    return s.step() ? (int) s.integer(0) : 0;
}
void SampleRepository::addRoot(const juce::String& path)
{
    if (path.trim().isEmpty()) return;
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle,"INSERT OR IGNORE INTO roots(path) VALUES(?)");
    s.text(1, nativeFolder(path)); s.step();
}
FolderRemoval SampleRepository::removeFolder(const juce::String& folder)
{
    FolderRemoval outcome;
    if (folder.trim().isEmpty()) return outcome;
    const auto canonical = nativeFolder(folder);
    if (canonical.isEmpty()) return outcome;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        juce::String registeredRoot;
        {
            detail::Statement roots(db.handle, "SELECT path FROM roots");
            while (roots.step())
                if (pathrelocation::trimTrailingSeparators(roots.text(0)) == canonical)
                { registeredRoot = roots.text(0); break; }
        }
        outcome.wasRoot = registeredRoot.isNotEmpty();
        const auto [lower, upper] = folderRange(canonical);
        {
            if (hasSearchFtsTableLocked(db.handle))
            {
                detail::Statement removeFts(db.handle,
                    "DELETE FROM samples_fts WHERE rowid IN (SELECT id FROM samples WHERE path>=? AND path<?)");
                removeFts.text(1, lower); removeFts.text(2, upper); removeFts.step();
            }
            detail::Statement remove(db.handle, "DELETE FROM samples WHERE path>=? AND path<?");
            remove.text(1, lower); remove.text(2, upper); remove.step();
            outcome.rowsRemoved = sqlite3_changes(db.handle);
        }
        {
            // Ignore entries inside the removed subtree, plus the folder itself, no longer apply.
            detail::Statement remove(db.handle,
                "DELETE FROM ignored_paths WHERE path=? OR (path>=? AND path<?)");
            remove.text(1, canonical); remove.text(2, lower); remove.text(3, upper); remove.step();
        }
        {
            // A nested root cannot survive its parent leaving the library.
            detail::Statement remove(db.handle,
                "DELETE FROM roots WHERE path=? OR path=? OR (path>=? AND path<?)");
            remove.text(1, canonical);
            remove.text(2, registeredRoot.isNotEmpty() ? registeredRoot : canonical);
            remove.text(3, lower); remove.text(4, upper); remove.step();
        }
        {
            // Removing a folder also forgets the disc state of its images; adding the folder
            // again must re-index their contents even when the image bytes did not change.
            detail::Statement remove(db.handle,
                "DELETE FROM disc_index WHERE image_path>=? AND image_path<?");
            remove.text(1, lower); remove.text(2, upper); remove.step();
        }
        {
            // A removed folder stays out of every later scan, including a parent root or another
            // root that contains it. Explicitly adding it again clears this entry.
            detail::Statement ignore(db.handle,
                "INSERT OR REPLACE INTO ignored_paths(path,is_folder,created_at) VALUES(?,1,?)");
            ignore.text(1, canonical); ignore.integer(2, juce::Time::currentTimeMillis()); ignore.step();
        }
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
    return outcome;
}
int SampleRepository::removeSamplesWithFormats(const juce::StringArray& formats)
{
    juce::StringArray cleaned;
    for (const auto& format : formats)
        if (format.trim().isNotEmpty()) cleaned.addIfNotAlreadyThere(format.trim().toUpperCase());
    if (cleaned.isEmpty()) return 0;
    std::lock_guard lock(db.mutex);
    juce::String placeholders;
    for (int i = 0; i < cleaned.size(); ++i) placeholders << (i == 0 ? "?" : ",?");
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        if (hasSearchFtsTableLocked(db.handle))
        {
            const auto ftsSql = "DELETE FROM samples_fts WHERE rowid IN"
                                " (SELECT id FROM samples WHERE format COLLATE NOCASE IN (" + placeholders + "))";
            detail::Statement removeFts(db.handle, ftsSql.toRawUTF8());
            for (int i = 0; i < cleaned.size(); ++i) removeFts.text(i + 1, cleaned[i]);
            removeFts.step();
        }
        const auto sql = "DELETE FROM samples WHERE format COLLATE NOCASE IN (" + placeholders + ")";
        detail::Statement remove(db.handle, sql.toRawUTF8());
        for (int i = 0; i < cleaned.size(); ++i) remove.text(i + 1, cleaned[i]);
        remove.step();
        const int removed = sqlite3_changes(db.handle);
        if (removed > 0) setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT;");
        return removed;
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
std::vector<juce::String> SampleRepository::discPathsLocked(const juce::String& imagePath) const
{
    std::vector<juce::String> out;
    detail::Statement s(db.handle, "SELECT path FROM samples WHERE container_path=? ORDER BY path");
    s.text(1, nativePath(imagePath));
    while (s.step()) out.push_back(s.text(0));
    return out;
}
std::optional<DiscIndexState> SampleRepository::discIndexState(const juce::String& imagePath) const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle,
        "SELECT image_size,image_modified,entry_count FROM disc_index WHERE image_path=?");
    s.text(1, nativePath(imagePath));
    if (! s.step()) return std::nullopt;
    return DiscIndexState{ s.integer(0), s.integer(1), s.integer(2) };
}
void SampleRepository::replaceDiscContents(const juce::String& imagePath, int64_t imageSize,
                                           int64_t imageModified, const std::vector<SampleRecord>& rows,
                                           bool removeMissing)
{
    if (imagePath.isEmpty()) return;
    const auto image = nativePath(imagePath);
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        const auto existing = discPathsLocked(image);
        std::set<juce::String> wanted;
        for (const auto& row : rows) wanted.insert(nativePath(row.filePath));
        detail::Statement remove(db.handle, "DELETE FROM samples WHERE path=?");
        if (removeMissing)
            for (const auto& path : existing)
                if (wanted.find(path) == wanted.end())
                {
                    deleteSearchFtsByPathLocked(db.handle, path);
                    remove.reset(); remove.text(1, path); remove.step();
                }
        const auto ignoredEntries = ignoredPathsLocked();
        for (const auto& row : rows) upsertLocked(row, &ignoredEntries);
        detail::Statement state(db.handle,
            "INSERT INTO disc_index(image_path,image_size,image_modified,entry_count,indexed_at)"
            " VALUES(?,?,?,?,?) ON CONFLICT(image_path) DO UPDATE SET"
            " image_size=excluded.image_size,image_modified=excluded.image_modified,"
            " entry_count=excluded.entry_count,indexed_at=excluded.indexed_at");
        state.text(1, image); state.integer(2, imageSize); state.integer(3, imageModified);
        state.integer(4, (int64_t) rows.size()); state.integer(5, juce::Time::currentTimeMillis());
        state.step();
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
void SampleRepository::deleteDiscContents(const juce::String& imagePath)
{
    if (imagePath.isEmpty()) return;
    const auto image = nativePath(imagePath);
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        deleteSearchFtsByContainerLocked(db.handle, image);
        detail::Statement remove(db.handle, "DELETE FROM samples WHERE container_path=?");
        remove.text(1, image); remove.step();
        detail::Statement state(db.handle, "DELETE FROM disc_index WHERE image_path=?");
        state.text(1, image); state.step();
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
void SampleRepository::invalidateDiscState(const juce::String& imagePath)
{
    if (imagePath.isEmpty()) return;
    std::lock_guard lock(db.mutex);
    detail::Statement remove(db.handle, "DELETE FROM disc_index WHERE image_path=?");
    remove.text(1, nativePath(imagePath)); remove.step();
}
int SampleRepository::pruneDiscContents()
{
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        // Contents of a disc image mirror the image row's missing flag. Unplugging or deleting an
        // image never drops tags/stars; an explicit Remove of the image or its folder does.
        if (hasSearchFtsTableLocked(db.handle))
        {
            detail::exec(db.handle,
                "DELETE FROM samples_fts WHERE rowid IN ("
                "SELECT id FROM samples WHERE container_path<>'' AND NOT EXISTS("
                "SELECT 1 FROM samples image WHERE image.path=samples.container_path))");
        }
        detail::exec(db.handle,
            "DELETE FROM samples WHERE container_path<>'' AND NOT EXISTS("
            "SELECT 1 FROM samples image WHERE image.path=samples.container_path)");
        const int removed = sqlite3_changes(db.handle);
        detail::exec(db.handle,
            "UPDATE samples SET missing=(SELECT image.missing FROM samples image"
            " WHERE image.path=samples.container_path) WHERE container_path<>'' AND EXISTS("
            "SELECT 1 FROM samples image WHERE image.path=samples.container_path)"
            " AND missing<>(SELECT image.missing FROM samples image WHERE image.path=samples.container_path)");
        detail::exec(db.handle,
            "DELETE FROM disc_index WHERE NOT EXISTS("
            "SELECT 1 FROM samples image WHERE image.path=disc_index.image_path)");
        detail::exec(db.handle, "COMMIT;");
        return removed;
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
juce::StringArray SampleRepository::roots() const
{
    std::lock_guard lock(db.mutex);
    detail::Statement s(db.handle,"SELECT path FROM roots ORDER BY path"); juce::StringArray out;
    while (s.step()) out.add(s.text(0));
    return out;
}
int SampleRepository::countUnderRoot(const juce::String& root) const
{
    std::lock_guard lock(db.mutex);
    const auto trimmed = pathrelocation::trimTrailingSeparators(root);
    const auto slash = escapeLike(pathrelocation::withSeparator(trimmed, '/')) + "%";
    const auto backslash = escapeLike(pathrelocation::withSeparator(trimmed, '\\')) + "%";
    detail::Statement s(db.handle,
        "SELECT COUNT(*) FROM samples WHERE path LIKE ? ESCAPE '\\' OR path LIKE ? ESCAPE '\\'");
    s.text(1, slash); s.text(2, backslash);
    return s.step() ? (int) s.integer(0) : 0;
}
RelocationResult SampleRepository::relocateRoots(const std::vector<RootRelocation>& relocations)
{
    std::lock_guard lock(db.mutex);
    for (const auto& relocation : relocations)
    {
        if (relocation.oldRoot.isEmpty()) throw std::runtime_error("Old folder is empty");
        if (relocation.newRoot.isEmpty() || ! juce::File(relocation.newRoot).isDirectory())
            throw std::runtime_error("New folder does not exist: " + relocation.newRoot.toStdString());
    }
    RelocationResult result;
    if (relocations.empty()) return result;

    detail::exec(db.handle, "BEGIN IMMEDIATE");
    try
    {
        struct Row { int64_t id = 0; juce::String name, path, containerPath; };
        detail::Statement rows(db.handle,
            "SELECT id,name,path,container_path FROM samples WHERE id>? ORDER BY id LIMIT 2000");
        detail::Statement update(db.handle,
            "UPDATE OR IGNORE samples SET path=?, search_key=?, container_path=? WHERE id=?");
        detail::Statement target(db.handle, "SELECT id FROM samples WHERE path=?");
        detail::Statement mergeTags(db.handle,
            "INSERT OR IGNORE INTO sample_tags(sample_id,tag_id) SELECT ?,tag_id FROM sample_tags WHERE sample_id=?");
        detail::Statement mergeStar(db.handle,
            "UPDATE samples SET starred = starred | COALESCE((SELECT starred FROM samples WHERE id=?),0) WHERE id=?");
        detail::Statement deleteOld(db.handle, "DELETE FROM samples WHERE id=?");
        int64_t lastId = 0;
        for (;;)
        {
            rows.reset(); rows.integer(1, lastId);
            std::vector<Row> batch;
            while (rows.step())
                batch.push_back({ rows.integer(0), rows.text(1), rows.text(2), rows.text(3) });
            if (batch.empty()) break;
            for (const auto& row : batch)
            {
                const RootRelocation* best = nullptr;
                for (const auto& relocation : relocations)
                    if (pathrelocation::isUnder(row.path, relocation.oldRoot)
                        && (best == nullptr || relocation.oldRoot.length() > best->oldRoot.length()))
                        best = &relocation;
                if (best == nullptr) continue;
                const auto newPath = pathrelocation::remap(row.path, best->oldRoot, best->newRoot);
                if (newPath == row.path) continue;
                const auto newContainer = ! row.containerPath.isEmpty()
                        && pathrelocation::isUnder(row.containerPath, best->oldRoot)
                    ? pathrelocation::remap(row.containerPath, best->oldRoot, best->newRoot)
                    : row.containerPath;
                const auto newKey = searchKey(row.name, newPath);
                update.reset(); update.text(1, newPath);
                update.text(2, newKey); update.text(3, newContainer);
                update.integer(4, row.id); update.step();
                if (sqlite3_changes(db.handle) == 0)
                {
                    // The target path already exists: keep that row and move the user's tags and
                    // star onto it, then remove the duplicate. Analysis already belongs to the row.
                    target.reset(); target.text(1, newPath);
                    if (! target.step()) throw std::runtime_error("Cannot relocate a catalog path");
                    const auto existingId = target.integer(0);
                    mergeTags.reset(); mergeTags.integer(1, existingId); mergeTags.integer(2, row.id); mergeTags.step();
                    mergeStar.reset(); mergeStar.integer(1, row.id); mergeStar.integer(2, existingId); mergeStar.step();
                    deleteSearchFtsByIdLocked(db.handle, row.id);
                    deleteOld.reset(); deleteOld.integer(1, row.id); deleteOld.step();
                    ++result.conflicts;
                }
                else
                {
                    upsertSearchFtsLocked(db.handle, row.id, newKey);
                    ++result.movedFiles;
                }
            }
            lastId = batch.back().id;
        }
        {
            // Image state keys are absolute paths too; move them with their root so an unchanged
            // image is not walked again after relocation.
            std::vector<std::pair<juce::String, juce::String>> states;
            {
                detail::Statement read(db.handle, "SELECT image_path FROM disc_index");
                while (read.step())
                {
                    const auto oldImage = read.text(0);
                    const RootRelocation* best = nullptr;
                    for (const auto& relocation : relocations)
                        if (pathrelocation::isUnder(oldImage, relocation.oldRoot)
                            && (best == nullptr || relocation.oldRoot.length() > best->oldRoot.length()))
                            best = &relocation;
                    if (best == nullptr) continue;
                    const auto newImage = pathrelocation::remap(oldImage, best->oldRoot, best->newRoot);
                    if (newImage != oldImage) states.emplace_back(newImage, oldImage);
                }
            }
            detail::Statement move(db.handle,
                "INSERT OR REPLACE INTO disc_index(image_path,image_size,image_modified,entry_count,indexed_at)"
                " SELECT ?,image_size,image_modified,entry_count,indexed_at FROM disc_index WHERE image_path=?");
            detail::Statement remove(db.handle, "DELETE FROM disc_index WHERE image_path=?");
            for (const auto& [newImage, oldImage] : states)
            {
                move.reset(); move.text(1, newImage); move.text(2, oldImage); move.step();
                remove.reset(); remove.text(1, oldImage); remove.step();
            }
        }
        // Ignore entries are absolute paths too. Move them with their root so a hidden folder
        // stays hidden after the catalog is relocated.
        std::vector<IgnoredPath> ignoredRows;
        {
            detail::Statement read(db.handle, "SELECT path,is_folder,created_at FROM ignored_paths");
            while (read.step())
                ignoredRows.push_back({ read.text(0), read.integer(1) != 0, read.integer(2) });
        }
        detail::Statement deleteIgnore(db.handle, "DELETE FROM ignored_paths WHERE path=?");
        detail::Statement insertIgnore(db.handle,
            "INSERT OR IGNORE INTO ignored_paths(path,is_folder,created_at) VALUES(?,?,?)");
        for (const auto& entry : ignoredRows)
        {
            const RootRelocation* best = nullptr;
            for (const auto& relocation : relocations)
                if (pathrelocation::isUnder(entry.path, relocation.oldRoot)
                    && (best == nullptr || relocation.oldRoot.length() > best->oldRoot.length()))
                    best = &relocation;
            if (best == nullptr) continue;
            const auto newPath = pathrelocation::remap(entry.path, best->oldRoot, best->newRoot);
            if (newPath == entry.path) continue;
            deleteIgnore.reset(); deleteIgnore.text(1, entry.path); deleteIgnore.step();
            insertIgnore.reset(); insertIgnore.text(1, newPath);
            insertIgnore.integer(2, entry.folder ? 1 : 0);
            insertIgnore.integer(3, entry.createdAt);
            insertIgnore.step();
        }
        detail::Statement deleteRoot(db.handle, "DELETE FROM roots WHERE path=?");
        detail::Statement insertRoot(db.handle, "INSERT OR IGNORE INTO roots(path) VALUES(?)");
        for (const auto& relocation : relocations)
        {
            deleteRoot.reset(); deleteRoot.text(1, relocation.oldRoot); deleteRoot.step();
            insertRoot.reset(); insertRoot.text(1, relocation.newRoot); insertRoot.step();
        }
        setMetaFlagLocked(db.handle, "scan_membership_changed", 1);
        detail::exec(db.handle, "COMMIT");
        return result;
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK"); } catch (...) {}
        throw;
    }
}
bool SampleRepository::isCatalog(const juce::File& file) { return CatalogSchemaMigrator::isCatalog(file); }
void SampleRepository::backupTo(const juce::File& destination) { migratorRepo.backupTo(destination); }

std::vector<Tag> SampleRepository::tags() const { return tagsRepo.tags(); }
std::vector<Tag> SampleRepository::tagsForSample(int64_t sampleId) const { return tagsRepo.tagsForSample(sampleId); }
std::map<int64_t, std::vector<Tag>> SampleRepository::tagsForSamples(const std::vector<int64_t>& sampleIds) const
{
    return tagsRepo.tagsForSamples(sampleIds);
}
std::vector<SampleRecord> SampleRepository::taggedSamples() const { return tagsRepo.taggedSamples(); }

std::map<int64_t, std::vector<float>> SampleRepository::feedbackV2() const { return mlRepoValue.feedbackV2(); }
void SampleRepository::storeSampleVector(const SampleVector& vector) { mlRepoValue.storeSampleVector(vector); }
void SampleRepository::storeSampleVectors(const std::vector<SampleVector>& vectors) { mlRepoValue.storeSampleVectors(vectors); }
std::vector<SampleRepository::SampleVector> SampleRepository::searchableSampleVectors(int featureVersion) const
{
    return mlRepoValue.searchableSampleVectors(featureVersion);
}
std::optional<SampleRepository::SampleVector> SampleRepository::sampleVector(int64_t sampleId) const
{
    return mlRepoValue.sampleVector(sampleId);
}
std::vector<int64_t> SampleRepository::sampleIdsMissingVector(int featureVersion, int limit, int64_t afterId) const
{
    return mlRepoValue.sampleIdsMissingVector(featureVersion, limit, afterId);
}
std::vector<int64_t> SampleRepository::sampleIdsToDescribe(int featureVersion,
                                                           const juce::String& folder,
                                                           const juce::String& structure) const
{
    return mlRepoValue.sampleIdsToDescribe(featureVersion, folder, structure);
}
int SampleRepository::countSearchableSamples() const { return mlRepoValue.countSearchableSamples(); }

int64_t SampleRepository::createTag(const juce::String& name, uint32_t colour) { return tagsRepo.createTag(name, colour); }
void SampleRepository::setTagColour(int64_t tagId, uint32_t colour) { tagsRepo.setTagColour(tagId, colour); }
bool SampleRepository::renameTag(int64_t tagId, const juce::String& name) { return tagsRepo.renameTag(tagId, name); }
void SampleRepository::deleteTag(int64_t tagId) { tagsRepo.deleteTag(tagId); }
void SampleRepository::setSampleTag(int64_t sampleId, int64_t tagId, bool assigned)
{
    tagsRepo.setSampleTag(sampleId, tagId, assigned);
}
void SampleRepository::setSampleTag(const std::vector<int64_t>& sampleIds, int64_t tagId, bool assigned)
{
    tagsRepo.setSampleTag(sampleIds, tagId, assigned);
}
void SampleRepository::recordTagEvidence(int64_t sampleId, int64_t tagId, bool confirmed)
{
    tagsRepo.recordTagEvidence(sampleId, tagId, confirmed);
}
void SampleRepository::recordTagEvidence(const std::vector<int64_t>& sampleIds, int64_t tagId, bool confirmed)
{
    tagsRepo.recordTagEvidence(sampleIds, tagId, confirmed);
}
void SampleRepository::suppressTag(int64_t sampleId, int64_t tagId)
{
    tagsRepo.suppressTag(sampleId, tagId);
}
void SampleRepository::suppressTagLabel(int64_t sampleId, const juce::String& label)
{
    tagsRepo.suppressTagLabel(sampleId, label);
}
juce::StringArray SampleRepository::confirmedTagNames(int64_t sampleId) const
{
    return tagsRepo.confirmedTagNames(sampleId);
}
std::vector<int64_t> SampleRepository::suppressedTagIds(int64_t sampleId) const
{
    return tagsRepo.suppressedTagIds(sampleId);
}
juce::StringArray SampleRepository::suppressedTagLabels(int64_t sampleId) const
{
    return tagsRepo.suppressedTagLabels(sampleId);
}
int SampleRepository::assignTag(const std::vector<int64_t>& sampleIds, int64_t tagId)
{
    return tagsRepo.assignTag(sampleIds, tagId);
}
SampleRepository::TagAssignmentOutcome SampleRepository::assignTagBatch(
    const std::vector<int64_t>& sampleIds, int64_t tagId, const std::function<bool()>& isCancelled,
    bool recordEvidence)
{
    return tagsRepo.assignTagBatch(sampleIds, tagId, isCancelled, recordEvidence);
}
SampleRepository::TagAssignmentOutcome SampleRepository::assignTagPairs(
    const std::vector<TagPair>& pairs, const std::function<bool()>& isCancelled)
{
    return tagsRepo.assignTagPairs(pairs, isCancelled);
}
SampleRepository::TagAssignmentOutcome SampleRepository::clearTagsBatch(
    const std::vector<int64_t>& sampleIds, const std::function<bool()>& isCancelled)
{
    return tagsRepo.clearTagsBatch(sampleIds, isCancelled);
}
int SampleRepository::countTaggedInFolder(const juce::String& folder) const
{
    return tagsRepo.countTaggedInFolder(folder);
}
int SampleRepository::countTaggedSamples(const std::vector<int64_t>& sampleIds) const
{
    return tagsRepo.countTaggedSamples(sampleIds);
}

SampleRepository::UcsWriteOutcome SampleRepository::setUcsCategory(
    const std::vector<int64_t>& sampleIds, const juce::String& catId, UcsSource source,
    const std::function<bool()>& isCancelled)
{
    return smartMetaRepo.setUcsCategory(sampleIds, catId, source, isCancelled);
}
SampleRepository::UcsWriteOutcome SampleRepository::setUcsCategoryPairs(
    const std::vector<UcsPair>& pairs, UcsSource source, const std::function<bool()>& isCancelled)
{
    return smartMetaRepo.setUcsCategoryPairs(pairs, source, isCancelled);
}
std::map<int64_t, juce::String> SampleRepository::ucsCategories(const std::vector<int64_t>& sampleIds) const
{
    return smartMetaRepo.ucsCategories(sampleIds);
}
std::map<int64_t, int> SampleRepository::ucsSources(const std::vector<int64_t>& sampleIds) const
{
    return smartMetaRepo.ucsSources(sampleIds);
}
juce::String SampleRepository::ucsCategory(int64_t sampleId) const { return smartMetaRepo.ucsCategory(sampleId); }
int SampleRepository::ucsSource(int64_t sampleId) const { return smartMetaRepo.ucsSource(sampleId); }
bool SampleRepository::hasUcsColumns() const { return smartMetaRepo.hasUcsColumns(); }

void SampleRepository::recordRecentTag(int64_t tagId) { tagsRepo.recordRecentTag(tagId); }
std::vector<Tag> SampleRepository::recentTags(int limit) const { return tagsRepo.recentTags(limit); }
void SampleRepository::recordTagUse(int64_t tagId, int64_t nowMs) { tagsRepo.recordTagUse(tagId, nowMs); }
std::vector<Tag> SampleRepository::rankedTags(int limit, int64_t nowMs) const
{
    return tagsRepo.rankedTags(limit, nowMs);
}
std::vector<PathEntry> SampleRepository::physicalPathsInFolder(const juce::String& folder, int limit) const
{
    std::vector<PathEntry> out;
    if (folder.isEmpty()) return out;
    std::lock_guard lock(db.mutex);
    auto [lower, upper] = folderRange(folder);
    detail::Statement s(db.handle,
        "SELECT id,path,missing,container_path FROM samples"
        " WHERE path>=? AND path<? AND container_path='' ORDER BY path,id LIMIT ?");
    s.text(1, lower); s.text(2, upper); s.integer(3, juce::jlimit(1, 200000, limit));
    while (s.step())
        out.push_back({ s.integer(0), s.text(1), s.integer(2) != 0, s.text(3) });
    return out;
}
std::vector<juce::File> SampleRepository::spectralFilesInFolder(
    const juce::String& folder, const std::function<bool()>& cancel) const
{
    std::vector<juce::File> files;
    if (folder.isEmpty()) return files;
    std::lock_guard lock(db.mutex);
    auto [lower, upper] = folderRange(folder);
    FilterSql parts;
    parts.where += " AND samples.path>=? AND samples.path<? AND COALESCE(samples.missing,0)=0 AND samples.container_path=''";
    parts.params.emplace_back(lower);
    parts.params.emplace_back(upper);
    appendIgnore(parts, ignoredPathsLocked());
    appendStereoVisibility(parts);
    detail::Statement rows(db.handle, ("SELECT samples.path FROM samples" + parts.where).toRawUTF8());
    bindFilter(rows, parts);
    while (!cancel() && rows.step()) files.emplace_back(rows.text(0));
    return files;
}

std::vector<int64_t> SampleRepository::idsInFolder(const juce::String& folder, bool includeDiscContents, bool availableOnly) const{
    std::vector<int64_t> out;
    if (folder.isEmpty()) return out;
    std::lock_guard lock(db.mutex);
    auto [lower, upper] = folderRange(folder);
    FilterSql parts;
    parts.where += " AND samples.path>=? AND samples.path<?";
    // Folder Smart jobs require a finished basic record. Tagging can still
    // address discoveries through the ordinary folder list.
    if (availableOnly) parts.where += " AND COALESCE(samples.missing,0)=0 AND COALESCE(samples.version,0)<>-2";
    if (! includeDiscContents) parts.where += " AND samples.container_path=''";
    parts.params.emplace_back(lower); parts.params.emplace_back(upper);
    appendIgnore(parts, ignoredPathsLocked());
    appendStereoVisibility(parts);
    detail::Statement s(db.handle,
        ("SELECT samples.id FROM samples" + parts.where + " ORDER BY samples.id").toRawUTF8());
    bindFilter(s, parts);
    while (s.step()) out.push_back(s.integer(0));
    return out;
}
int SampleRepository::countWithTagInFolder(const juce::String& folder, int64_t tagId) const
{
    return tagsRepo.countWithTagInFolder(folder, tagId);
}
void SampleRepository::updateDuplicateRepresentative(int64_t sampleId) { duplicatesRepo.updateDuplicateRepresentative(sampleId); }
void SampleRepository::updateDuplicateRepresentatives(const std::vector<int64_t>& sampleIds)
{
    duplicatesRepo.updateDuplicateRepresentatives(sampleIds);
}
void SampleRepository::setStarred(const std::vector<int64_t>& sampleIds, bool starred)
{
    if (sampleIds.empty()) return;
    std::lock_guard lock(db.mutex);
    detail::exec(db.handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement s(db.handle, "UPDATE samples SET starred=? WHERE id=?");
        for (auto id : sampleIds)
        {
            s.integer(1, starred ? 1 : 0); s.integer(2, id); s.step(); s.reset();
        }
        DuplicateRepository::updateDuplicateRepresentativesLocked(db.handle, sampleIds);
        detail::exec(db.handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(db.handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}
bool SampleRepository::refreshDuplicates(const std::function<bool()>& cancel)
{
    return duplicatesRepo.refreshDuplicates(cancel);
}
std::map<int64_t,int> SampleRepository::duplicateCounts(const std::vector<int64_t>& sampleIds) const
{
    return duplicatesRepo.duplicateCounts(sampleIds);
}
std::optional<SampleRepository::DuplicateInfo> SampleRepository::duplicateInfo(int64_t sampleId) const
{
    return duplicatesRepo.duplicateInfo(sampleId);
}
std::vector<SampleRecord> SampleRepository::duplicateMembers(int64_t sampleId) const
{
    return duplicatesRepo.duplicateMembers(sampleId);
}
std::vector<SampleRepository::DuplicateGroup> SampleRepository::duplicateGroups(int maxGroups) const
{
    return duplicatesRepo.duplicateGroups(maxGroups);
}
void SampleRepository::refreshDuplicateHashes(const juce::StringArray& hashes)
{
    duplicatesRepo.refreshDuplicateHashes(hashes);
}

void SampleRepository::replaceSmartCandidates(int64_t sampleId, const std::vector<SmartCandidate>& candidates)
{
    smartMetaRepo.replaceSmartCandidates(sampleId, candidates);
}
std::vector<SmartCandidate> SampleRepository::smartCandidates(int64_t sampleId) const
{
    return smartMetaRepo.smartCandidates(sampleId);
}
void SampleRepository::setSmartResult(int64_t sampleId, const SmartResult& r)
{
    smartMetaRepo.setSmartResult(sampleId, r);
}
std::optional<SmartResult> SampleRepository::smartResult(int64_t sampleId) const
{
    return smartMetaRepo.smartResult(sampleId);
}
int64_t SampleRepository::smartRevision(int64_t sampleId) const { return smartMetaRepo.smartRevision(sampleId); }
SmartPublicationOutcome SampleRepository::publishSmartAnalysis(const SmartPublication& publication)
{
    return smartMetaRepo.publishSmartAnalysis(publication);
}
void SampleRepository::markSmartStale(int64_t sampleId) { smartMetaRepo.markSmartStale(sampleId); }
void SampleRepository::markSmartError(int64_t sampleId, const juce::String& code, const juce::String& message)
{
    smartMetaRepo.markSmartError(sampleId, code, message);
}
std::optional<SmartFailure> SampleRepository::smartFailure(int64_t sampleId) const
{
    return smartMetaRepo.smartFailure(sampleId);
}
void SampleRepository::setSmartOverride(int64_t sampleId, SmartField field, const SmartOverride& value)
{
    smartMetaRepo.setSmartOverride(sampleId, field, value);
}
FolderGenreAssignment SampleRepository::setGenreInFolder(const juce::String& folder,
                                                        const juce::String& genre,
                                                        bool replaceManual)
{
    return smartMetaRepo.setGenreInFolder(folder, genre, replaceManual);
}
void SampleRepository::clearSmartOverride(int64_t sampleId, SmartField field)
{
    smartMetaRepo.clearSmartOverride(sampleId, field);
}
SmartOverrideMap SampleRepository::smartOverrides(int64_t sampleId) const
{
    return smartMetaRepo.smartOverrides(sampleId);
}
juce::StringArray SampleRepository::genreNames() const { return smartMetaRepo.genreNames(); }
std::vector<SmartExtraction> SampleRepository::smartExtractions(int64_t sampleId) const
{
    return smartMetaRepo.smartExtractions(sampleId);
}
std::map<int64_t, SmartDisplay> SampleRepository::smartDisplays(const std::vector<int64_t>& sampleIds) const
{
    return smartMetaRepo.smartDisplays(sampleIds);
}
void SampleRepository::setSmartInputs(int64_t sampleId, const std::vector<SmartInput>& inputs)
{
    smartMetaRepo.setSmartInputs(sampleId, inputs);
}
std::vector<SmartInput> SampleRepository::smartInputs(int64_t sampleId) const
{
    return smartMetaRepo.smartInputs(sampleId);
}
std::optional<SampleRecord> SampleRepository::findById(int64_t id) const
{
    std::lock_guard lock(db.mutex);
    const auto sql = juce::String("SELECT ") + columns + " FROM samples WHERE id=?";
    detail::Statement s(db.handle, sql.toRawUTF8());
    s.integer(1, id);
    return s.step() ? std::optional<SampleRecord>(read(s)) : std::nullopt;
}
std::vector<int64_t> SampleRepository::samplesNeedingSmartAnalysis(int64_t afterId, int limit,
                                                                   int extractorVersion,
                                                                   int resolverVersion,
                                                                   int dspVersion) const
{
    return smartMetaRepo.samplesNeedingSmartAnalysis(afterId, limit, extractorVersion, resolverVersion, dspVersion);
}
std::vector<int64_t> SampleRepository::samplesWithSmartResultAfterId(int64_t afterId, int limit) const
{
    return smartMetaRepo.samplesWithSmartResultAfterId(afterId, limit);
}

std::vector<juce::String> SampleRepository::customTypes() const { return smartMetaRepo.customTypes(); }
bool SampleRepository::addCustomType(const juce::String& name) { return smartMetaRepo.addCustomType(name); }
bool SampleRepository::hasSavedCollections() const { return collectionsRepo.hasSavedCollections(); }
std::vector<SavedCollection> SampleRepository::smartCollections() const { return collectionsRepo.smartCollections(); }
int64_t SampleRepository::createSavedCollection(const juce::String& name, const juce::String& filters)
{
    return collectionsRepo.createSavedCollection(name, filters);
}
bool SampleRepository::renameSavedCollection(int64_t id, const juce::String& name)
{
    return collectionsRepo.renameSavedCollection(id, name);
}
bool SampleRepository::deleteSavedCollection(int64_t id)
{
    return collectionsRepo.deleteSavedCollection(id);
}

void SampleRepository::recordFeedback(int64_t sampleId, const juce::String& targetType,
                                      const juce::StringArray& tags, const std::vector<float>& features,
                                      FeedbackOrigin origin)
{
    mlRepoValue.recordFeedback(sampleId, targetType, tags, features, origin);
}
void SampleRepository::setFeedbackV2(int64_t sampleId, const std::vector<float>& features)
{
    mlRepoValue.setFeedbackV2(sampleId, features);
}
std::optional<SampleRepository::FeedbackRecord> SampleRepository::feedbackForSample(int64_t sampleId) const
{
    return mlRepoValue.feedbackForSample(sampleId);
}
bool SampleRepository::refreshFeedbackAudio(int64_t sampleId, const juce::String& fileHash,
                                            const std::vector<float>& featuresV1,
                                            const std::vector<float>& featuresV2)
{
    return mlRepoValue.refreshFeedbackAudio(sampleId, fileHash, featuresV1, featuresV2);
}
bool SampleRepository::hasUserFeedback(int64_t sampleId) const { return mlRepoValue.hasUserFeedback(sampleId); }
void SampleRepository::touchFeedback(const std::vector<int64_t>& sampleIds) { mlRepoValue.touchFeedback(sampleIds); }
void SampleRepository::removeFeedback(int64_t sampleId) { mlRepoValue.removeFeedback(sampleId); }
std::vector<SampleRepository::FeedbackRecord> SampleRepository::allFeedback() const { return mlRepoValue.allFeedback(); }
std::optional<SampleRepository::FeedbackRecord> SampleRepository::feedbackFor(int64_t sampleId) const
{
    return mlRepoValue.feedbackFor(sampleId);
}
std::vector<SampleRepository::ContributionRecord> SampleRepository::contributionRecords(
    int64_t afterUpdatedAt, int limit) const
{
    return mlRepoValue.contributionRecords(afterUpdatedAt, limit);
}
int64_t SampleRepository::contributionWatermark() const { return mlRepoValue.contributionWatermark(); }
void SampleRepository::setContributionWatermark(int64_t value) { mlRepoValue.setContributionWatermark(value); }

juce::StringArray SampleRepository::builtinTagNames() const { return tagsRepo.builtinTagNames(); }
} // namespace sonicator
