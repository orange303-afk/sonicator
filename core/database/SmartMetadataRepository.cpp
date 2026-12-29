#include "SmartMetadataRepository.h"
#include "CatalogDbInternal.h"
#include "SqliteHelpers.h"
#include "core/smart/GenreContextExtractor.h"
#include "core/smart/KeyNames.h"
#include "core/smart/SampleClass.h"
#include "core/smart/SmartResolver.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace sonicator {

SmartMetadataRepository::SmartMetadataRepository(Database& d)
    : db(d), writes(std::make_unique<detail::StatementCache>()) {}

SmartMetadataRepository::~SmartMetadataRepository() = default;

void SmartMetadataRepository::replaceSmartCandidates(int64_t sampleId,
                                                     const std::vector<SmartCandidate>& candidates)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::writeSmartCandidates(handle, sampleId, candidates);
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::vector<SmartCandidate> SmartMetadataRepository::smartCandidates(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    return detail::readSmartCandidates(detail::DatabaseAccess::handle(db), sampleId);
}

void SmartMetadataRepository::setSmartResult(int64_t sampleId, const SmartResult& r)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::writeSmartResult(detail::DatabaseAccess::handle(db), sampleId, r);
}

std::optional<SmartResult> SmartMetadataRepository::smartResult(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    return detail::readSmartResult(detail::DatabaseAccess::handle(db), sampleId);
}

int64_t SmartMetadataRepository::smartRevision(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT revision FROM smart_results WHERE sample_id=?");
    s.integer(1, sampleId);
    return s.step() ? s.integer(0) : 0;
}

SmartPublicationOutcome SmartMetadataRepository::publishSmartAnalysis(const SmartPublication& publication)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    auto* cache = writes.get();
    SmartPublicationOutcome outcome;
    if (publication.catalogPath.isNotEmpty()
        && publication.catalogPath != db.file().getFullPathName())
    {
        outcome.reason = "catalog-changed";
        return outcome;
    }
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        bool hasRow = false;
        int64_t currentRevision = 0;
        {
            detail::Statement current(handle, cache, "SELECT revision FROM smart_results WHERE sample_id=?");
            current.integer(1, publication.sampleId);
            hasRow = current.step();
            currentRevision = hasRow ? current.integer(0) : 0;
        }
        if ((hasRow && currentRevision != publication.expectedRevision)
            || (! hasRow && publication.expectedRevision != 0))
        {
            detail::exec(handle, "ROLLBACK;");
            outcome.reason = "revision-changed";
            outcome.revision = currentRevision;
            return outcome;
        }
        const auto& candidates = publication.candidates;
        const auto overrides = detail::readSmartOverrides(handle, publication.sampleId, cache);
        juce::String category = publication.ucsCategory;
        if (publication.publishInference && category.isNotEmpty())
        {
            // Commit the category and its reuse marker together. Manual assignments,
            // explicit clears and UCS file names always take precedence.
            detail::Statement update(handle, cache,
                "UPDATE samples SET ucs_category=?, ucs_source=4 WHERE id=? AND ucs_source IN (0,4)");
            update.text(1, category);
            update.integer(2, publication.sampleId);
            update.step();
            category.clear();
        }
        // The basic indexer can replace the source without bumping the Smart
        // revision. Never evict a current vector with one from an earlier file.
        bool vectorMatches = false;
        if (category.isEmpty() || publication.sampleVector)
        {
            detail::Statement s(handle, cache, "SELECT ucs_category,hash FROM samples WHERE id=?");
            s.integer(1, publication.sampleId);
            if (s.step())
            {
                if (category.isEmpty()) category = s.text(0);
                if (const auto& v = publication.sampleVector; v)
                    vectorMatches = v->sampleId == publication.sampleId && v->fileHash.isNotEmpty()
                                    && !v->values.empty() && v->fileHash == s.text(1);
            }
        }
        auto result = resolveSmart(candidates, overrides, category);
        result.revision = publication.expectedRevision + 1;
        result.generation = publication.generation > 0 ? publication.generation
                                                       : detail::nextSmartGeneration(handle, cache);
        result.pipelineState = SmartPipelineState::Complete;
        result.extractorVersion = publication.extractorVersion;
        result.resolverVersion = publication.resolverVersion;
        result.dspVersion = publication.dspVersion;
        result.analyzedAt = juce::Time::currentTimeMillis();
        result.errorCode.clear();
        result.errorDetail.clear();
        detail::writeSmartCandidates(handle, publication.sampleId, candidates, cache);
        detail::writeSmartInputs(handle, publication.sampleId, publication.inputs, cache);
        detail::writeSmartExtractions(handle, publication.sampleId, publication.extractions, cache);
        detail::writeSmartResult(handle, publication.sampleId, result, cache);
        detail::clearSmartFailure(handle, publication.sampleId, cache);
        // Keep the search cache in the same commit, but a rejected optional
        // vector must not discard a valid metadata generation.
        if (vectorMatches)
        {
            detail::exec(handle, "SAVEPOINT smart_vector");
            try
            {
                detail::writeSampleVector(handle, *publication.sampleVector, cache);
            }
            catch (const std::exception&)
            {
                // A database-wide failure may already have rolled back the
                // transaction. In that case the publication must fail too.
                if (sqlite3_get_autocommit(handle)) throw;
                detail::exec(handle, "ROLLBACK TO smart_vector");
            }
            detail::exec(handle, "RELEASE smart_vector");
        }
        detail::exec(handle, "COMMIT;");
        outcome.published = true;
        outcome.revision = result.revision;
        outcome.result = result;
        return outcome;
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void SmartMetadataRepository::markSmartStale(int64_t sampleId)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "INSERT INTO smart_results(sample_id,pipeline_state,updated_at) VALUES(?,'stale',?)"
        " ON CONFLICT(sample_id) DO UPDATE SET pipeline_state='stale',"
        " error_code='',error_detail='',updated_at=excluded.updated_at");
    s.integer(1, sampleId);
    s.integer(2, juce::Time::currentTimeMillis());
    s.step();
}

void SmartMetadataRepository::markSmartError(int64_t sampleId, const juce::String& code,
                                            const juce::String& message)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        {
            detail::Statement s(handle,
                "INSERT INTO smart_results(sample_id,pipeline_state,error_code,error_detail,updated_at)"
                " VALUES(?,'error',?,?,?)"
                " ON CONFLICT(sample_id) DO UPDATE SET pipeline_state='error',"
                " error_code=excluded.error_code,error_detail=excluded.error_detail,"
                " updated_at=excluded.updated_at");
            s.integer(1, sampleId); s.text(2, code); s.text(3, message);
            s.integer(4, juce::Time::currentTimeMillis()); s.step();
        }
        detail::writeSmartFailure(handle, sampleId, code, message);
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::optional<SmartFailure> SmartMetadataRepository::smartFailure(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT code,message,attempts,updated_at FROM smart_failures WHERE sample_id=?");
    s.integer(1, sampleId);
    if (! s.step()) return std::nullopt;
    return SmartFailure{ s.text(0), s.text(1), (int) s.integer(2), s.integer(3) };
}

void SmartMetadataRepository::setSmartOverride(int64_t sampleId, SmartField field, const SmartOverride& value)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        SmartOverride stored = value;
        if (field == SmartField::Genre && ! value.cleared && ! value.notApplicable)
        {
            stored.textValue = value.textValue.trim();
            detail::rememberGenre(handle, stored.textValue);
        }
        if (field == SmartField::Key && ! value.cleared)
        {
            if (auto key = parseKeyValue(value.textValue))
            {
                stored.numericValue = key->tonic;
                stored.auxText = key->mode;
            }
        }
        {
            detail::Statement s(handle,
                "INSERT OR REPLACE INTO smart_overrides"
                "(sample_id,field,cleared,not_applicable,text_value,numeric_value,aux_value,aux_text,updated_at)"
                " VALUES(?,?,?,?,?,?,?,?,?)");
            s.integer(1, sampleId); s.text(2, smartFieldKey(field));
            s.integer(3, stored.cleared ? 1 : 0);
            s.integer(4, stored.notApplicable ? 1 : 0);
            s.text(5, stored.textValue); s.real(6, stored.numericValue);
            s.real(7, stored.auxValue); s.text(8, stored.auxText);
            s.integer(9, juce::Time::currentTimeMillis());
            s.step();
        }
        bool found = false;
        auto result = detail::resolvedFromStored(handle, sampleId, &found);
        result.revision += 1;
        result.analyzedAt = juce::Time::currentTimeMillis();
        detail::writeSmartResult(handle, sampleId, result);
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

FolderGenreAssignment SmartMetadataRepository::setGenreInFolder(const juce::String& folder,
                                                                const juce::String& genre,
                                                                bool replaceManual)
{
    FolderGenreAssignment outcome;
    const auto name = genre.trim();
    if (folder.trim().isEmpty() || name.isEmpty()) return outcome;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        std::vector<int64_t> changed;
        {
            auto [lower, upper] = detail::folderRange(folder);
            detail::FilterSql parts;
            parts.where += " AND samples.path>=? AND samples.path<?";
            parts.params.emplace_back(lower); parts.params.emplace_back(upper);
            detail::appendIgnore(parts, detail::ignoredPathsLocked(handle));
            detail::Statement scope(handle,
                ("SELECT samples.id,o.sample_id,o.cleared,o.not_applicable,o.text_value FROM samples"
                 " LEFT JOIN smart_overrides o ON o.sample_id=samples.id AND o.field='genre'"
                 + parts.where + " ORDER BY samples.id").toRawUTF8());
            detail::bindFilter(scope, parts);
            while (scope.step())
            {
                ++outcome.total;
                const bool manual = scope.integer(1) != 0;
                const bool same = manual && scope.integer(2) == 0 && scope.integer(3) == 0
                    && scope.text(4) == name;
                if (same) continue;
                if (manual) ++outcome.conflicts;
                changed.push_back(scope.integer(0));
            }
        }
        if (outcome.conflicts == 0 || replaceManual)
        {
            if (outcome.total > 0) detail::rememberGenre(handle, name);
            detail::Statement insert(handle,
                "INSERT OR REPLACE INTO smart_overrides"
                "(sample_id,field,cleared,not_applicable,text_value,numeric_value,aux_value,aux_text,updated_at)"
                " VALUES(?,'genre',0,0,?,0,0,'',?)");
            const auto now = juce::Time::currentTimeMillis();
            for (const auto id : changed)
            {
                insert.integer(1, id); insert.text(2, name); insert.integer(3, now);
                insert.step(); insert.reset();
                bool found = false;
                auto result = detail::resolvedFromStored(handle, id, &found);
                ++result.revision;
                result.analyzedAt = now;
                detail::writeSmartResult(handle, id, result);
                ++outcome.assigned;
            }
        }
        detail::exec(handle, "COMMIT;");
        return outcome;
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

void SmartMetadataRepository::clearSmartOverride(int64_t sampleId, SmartField field)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        {
            detail::Statement s(handle, "DELETE FROM smart_overrides WHERE sample_id=? AND field=?");
            s.integer(1, sampleId); s.text(2, smartFieldKey(field)); s.step();
        }
        bool found = false;
        auto result = detail::resolvedFromStored(handle, sampleId, &found);
        result.revision += 1;
        result.analyzedAt = juce::Time::currentTimeMillis();
        if (found || ! detail::readSmartCandidates(handle, sampleId).empty())
            detail::writeSmartResult(handle, sampleId, result);
        else
            detail::refreshEffectiveValues(handle, sampleId);
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

SmartOverrideMap SmartMetadataRepository::smartOverrides(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    return detail::readSmartOverrides(detail::DatabaseAccess::handle(db), sampleId);
}

juce::StringArray SmartMetadataRepository::genreNames() const
{
    auto names = GenreContextExtractor::canonicalGenres();
    std::set<juce::String> seen;
    for (const auto& name : names) seen.insert(detail::foldForSearch(name));
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement stored(detail::DatabaseAccess::handle(db),
        "SELECT name,name_key FROM custom_genres ORDER BY name_key");
    while (stored.step())
        if (seen.insert(stored.text(1)).second) names.add(stored.text(0));
    return names;
}

std::vector<SmartExtraction> SmartMetadataRepository::smartExtractions(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    return detail::readSmartExtractions(detail::DatabaseAccess::handle(db), sampleId);
}

std::map<int64_t, SmartDisplay> SmartMetadataRepository::smartDisplays(
    const std::vector<int64_t>& sampleIds) const
{
    std::map<int64_t, SmartDisplay> out;
    if (sampleIds.empty()) return out;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    std::map<int64_t, juce::String> categories;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < sampleIds.size(); start += chunkSize)
    {
        const size_t end = std::min(sampleIds.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i)
        {
            if (i != start) placeholders += ",";
            placeholders += "?";
        }
        {
            detail::Statement cats(handle,
                ("SELECT id,ucs_category FROM samples WHERE id IN (" + placeholders + ")").toRawUTF8());
            for (size_t i = start; i < end; ++i) cats.integer((int) (i - start + 1), sampleIds[i]);
            while (cats.step())
            {
                const auto category = cats.text(1);
                if (category.isNotEmpty()) categories[cats.integer(0)] = category;
            }
        }
        detail::Statement results(handle,
            ("SELECT sample_id,type,type_state,structure,structure_state,bpm,has_bpm,bpm_state,"
             "key_tonic,key_mode,key_state,pitch_midi,pitch_cents,pitch_state,"
             "pipeline_state,genre,genre_state FROM smart_results WHERE sample_id IN (" + placeholders + ")").toRawUTF8());
        for (size_t i = start; i < end; ++i) results.integer((int) (i - start + 1), sampleIds[i]);
        while (results.step())
        {
            SmartDisplay d;
            const auto id = results.integer(0);
            d.type = results.text(1);
            d.typeState = smartStateFromKey(results.text(2)).value_or(SmartState::Unknown);
            d.structure = results.text(3);
            d.structureState = smartStateFromKey(results.text(4)).value_or(SmartState::Unknown);
            d.bpm = results.real(5);
            d.hasBpm = results.integer(6) != 0;
            d.bpmState = smartStateFromKey(results.text(7)).value_or(SmartState::Unknown);
            const int tonic = (int) results.integer(8);
            const auto mode = results.text(9);
            d.keyState = smartStateFromKey(results.text(10)).value_or(SmartState::Unknown);
            d.key = keyDisplayName(tonic, mode);
            d.pitchMidi = (int) results.integer(11);
            d.pitchCents = results.real(12);
            d.pitchState = smartStateFromKey(results.text(13)).value_or(SmartState::Unknown);
            d.hasPitch = d.pitchMidi >= 0 && d.pitchState != SmartState::Unknown
                         && d.pitchState != SmartState::NotApplicable;
            d.genre = results.text(15);
            d.genreState = smartStateFromKey(results.text(16)).value_or(SmartState::Unknown);
            d.pipelineState = smartPipelineStateFromKey(results.text(14))
                                  .value_or(SmartPipelineState::NotAnalyzed);
            if (d.pipelineState == SmartPipelineState::NotAnalyzed
                && (d.type.isNotEmpty() || d.hasBpm || d.key.isNotEmpty() || d.hasPitch
                    || d.genre.isNotEmpty()))
                d.pipelineState = SmartPipelineState::Stale;
            out[id] = d;
        }
        detail::Statement overrides(handle,
            ("SELECT sample_id,field,cleared,not_applicable,text_value,numeric_value,aux_value"
             " FROM smart_overrides WHERE sample_id IN (" + placeholders + ")"
             " AND field IN ('type','structure','bpm','key','pitch','root_note','genre')").toRawUTF8());
        for (size_t i = start; i < end; ++i) overrides.integer((int) (i - start + 1), sampleIds[i]);
        while (overrides.step())
        {
            const auto id = overrides.integer(0);
            auto& d = out[id];
            const auto field = overrides.text(1);
            const bool cleared = overrides.integer(2) != 0;
            const bool notApplicable = overrides.integer(3) != 0;
            const auto state = notApplicable ? OverrideState::NotApplicable
                            : cleared ? OverrideState::Unknown : OverrideState::Value;
            if (field == "type")
            {
                d.typeOverride = state;
                if (state == OverrideState::Value) d.type = overrides.text(4);
                else d.type.clear();
            }
            else if (field == "structure")
            {
                d.structureOverride = state;
                if (state == OverrideState::Value) d.structure = overrides.text(4);
                else d.structure.clear();
            }
            else if (field == "bpm")
            {
                d.bpmOverride = state;
                const auto value = overrides.real(5);
                const bool valid = state == OverrideState::Value && std::isfinite(value)
                                   && value >= 20.0 && value <= 400.0;
                d.hasBpm = valid;
                d.bpm = valid ? value : 0.0;
            }
            else if (field == "key")
            {
                d.keyOverride = state;
                if (state == OverrideState::Value)
                {
                    if (auto key = parseKeyValue(overrides.text(4)))
                        d.key = keyDisplayName(key->tonic, key->mode);
                    else
                        d.key = overrides.text(4);
                }
                else d.key.clear();
            }
            else if (field == "genre")
            {
                d.genreOverride = state;
                if (state == OverrideState::Value) d.genre = overrides.text(4);
                else d.genre.clear();
            }
            else if (field == "pitch")
            {
                d.pitchOverride = state;
                const auto value = overrides.real(5);
                const bool valid = state == OverrideState::Value && std::isfinite(value)
                                   && value >= 0.0 && value <= 127.0;
                d.hasPitch = valid;
                d.pitchMidi = valid ? (int) std::lround(value) : -1;
                d.pitchCents = valid
                    ? (value - std::round(value)) * 100.0 + overrides.real(6) : 0.0;
            }
        }
    }
    for (auto id : sampleIds) if (out.find(id) == out.end()) out[id] = {};
    for (auto& [id, d] : out)
    {
        const auto found = categories.find(id);
        const auto category = found != categories.end() ? found->second : juce::String();
        if (isSoundDesignCategory(category))
        {
            if (d.typeOverride == OverrideState::None)
            {
                d.type = "FX";
                d.typeState = SmartState::Resolved;
            }
            if (d.genreOverride == OverrideState::None)
            {
                d.genre.clear();
                d.genreState = SmartState::NotApplicable;
            }
        }
        const auto kind = classifySample(d.structure, d.type, category);
        if (d.bpmOverride == OverrideState::None && ! automaticBpmApplies(kind))
        {
            d.bpm = 0.0;
            d.hasBpm = false;
            d.bpmState = SmartState::NotApplicable;
        }
        if (d.keyOverride == OverrideState::None && ! automaticKeyApplies(kind))
        {
            d.key.clear();
            d.keyState = SmartState::NotApplicable;
        }
    }
    return out;
}

void SmartMetadataRepository::setSmartInputs(int64_t sampleId, const std::vector<SmartInput>& inputs)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::writeSmartInputs(handle, sampleId, inputs);
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::vector<SmartInput> SmartMetadataRepository::smartInputs(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    return detail::readSmartInputs(detail::DatabaseAccess::handle(db), sampleId);
}

std::map<int64_t, SmartMetadataRepository::InputCheck> SmartMetadataRepository::inputChecks(
    std::span<const int64_t> ids, bool soundDesign) const
{
    std::map<int64_t, InputCheck> checks;
    if (ids.empty()) return checks;
    if (ids.size() > 256) throw std::invalid_argument("Smart input check batch too large");
    juce::String parameters = "?";
    for (size_t j = 1; j < ids.size(); ++j) parameters += ",?";
    const auto sql = juce::String(
        "SELECT s.id,s.path,i.kind,i.path,i.size,i.modified,"
        " r.pipeline_state='complete' AND r.revision>0 AND r.extractor_version=?"
        " AND r.resolver_version=? AND r.dsp_version=? AND e.extractor_version=1 AND e.status=?"
        " FROM samples s JOIN smart_results r ON r.sample_id=s.id"
        " LEFT JOIN smart_extractions e ON e.sample_id=s.id AND e.source='sound-design'"
        " LEFT JOIN smart_inputs i ON i.sample_id=s.id"
        " WHERE s.id IN (") + parameters +
        ") AND COALESCE(s.missing,0)=0 ORDER BY s.id,i.kind,i.path";
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement query(detail::DatabaseAccess::handle(db), sql.toRawUTF8());
    query.integer(1, smartExtractorsVersion);
    query.integer(2, smartResolverVersion);
    query.integer(3, smartDspVersion);
    query.text(4, soundDesign ? "ok" : "absent");
    for (size_t j = 0; j < ids.size(); ++j) query.integer((int)j + 5, ids[j]);
    while (query.step())
    {
        auto& check = checks[query.integer(0)];
        check.path = query.text(1);
        check.canResume = query.integer(6) != 0;
        if (const auto kind = query.text(2); kind.isNotEmpty())
            check.inputs.push_back({kind, query.text(3), query.integer(4), query.integer(5)});
    }
    return checks;
}

std::vector<int64_t> SmartMetadataRepository::samplesNeedingSmartAnalysis(
    int64_t afterId, int limit, int extractorVersion, int resolverVersion, int dspVersion) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    const auto ignored = detail::ignoredPathsLocked(handle);
    const auto visibility = ignored.empty() ? juce::String() : juce::String(" AND s.ignored=0");
    const auto sql = juce::String(
        "SELECT s.id FROM samples s LEFT JOIN smart_results r ON r.sample_id=s.id"
        " WHERE s.id>? AND COALESCE(s.version,0)<>-2 AND COALESCE(s.missing,0)=0 AND s.container_path='' AND (r.sample_id IS NULL"
        " OR r.pipeline_state IN ('stale','error','not_analyzed')"
        " OR r.extractor_version<>? OR r.resolver_version<>? OR r.dsp_version<>?"
        " OR r.revision<=0)") + visibility + " ORDER BY s.id LIMIT ?";
    detail::Statement s(handle, sql.toRawUTF8());
    s.integer(1, afterId);
    s.integer(2, extractorVersion); s.integer(3, resolverVersion); s.integer(4, dspVersion);
    s.integer(5, limit);
    std::vector<int64_t> out;
    while (s.step()) out.push_back(s.integer(0));
    return out;
}

std::vector<int64_t> SmartMetadataRepository::samplesWithSmartResultAfterId(int64_t afterId, int limit) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    const auto ignored = detail::ignoredPathsLocked(handle);
    const auto visibility = ignored.empty() ? juce::String() : juce::String(" AND s.ignored=0");
    const auto sql = juce::String(
        "SELECT r.sample_id FROM smart_results r JOIN samples s ON s.id=r.sample_id"
        " WHERE r.sample_id>? AND COALESCE(s.missing,0)=0 AND COALESCE(s.version,0)<>-2"
        " AND s.container_path='' AND r.pipeline_state='complete'") + visibility
        + " ORDER BY r.sample_id LIMIT ?";
    detail::Statement s(handle, sql.toRawUTF8());
    s.integer(1, afterId);
    s.integer(2, limit);
    std::vector<int64_t> out;
    while (s.step()) out.push_back(s.integer(0));
    return out;
}

std::vector<juce::String> SmartMetadataRepository::customTypes() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT name FROM custom_types ORDER BY name COLLATE NOCASE");
    std::vector<juce::String> out;
    while (s.step()) out.push_back(s.text(0));
    return out;
}

bool SmartMetadataRepository::addCustomType(const juce::String& name)
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty()) return false;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    try
    {
        detail::Statement s(detail::DatabaseAccess::handle(db),
            "INSERT INTO custom_types (name, created_at) VALUES (?, ?)");
        s.text(1, trimmed);
        s.integer(2, juce::Time::currentTimeMillis());
        s.step();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

SmartMetadataRepository::UcsWriteOutcome SmartMetadataRepository::setUcsCategory(
    const std::vector<int64_t>& sampleIds, const juce::String& catId, UcsSource source,
    const std::function<bool()>& isCancelled)
{
    UcsWriteOutcome outcome;
    if (sampleIds.empty()) return outcome;
    if (source != UcsSource::manual && source != UcsSource::fileName
        && source != UcsSource::manualClear && source != UcsSource::inferred)
        return outcome;
    const bool importOnly = source == UcsSource::fileName;
    const bool automaticOnly = source == UcsSource::inferred;
    const auto value = source == UcsSource::manualClear ? juce::String() : catId.trim();
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement update(handle, importOnly
            ? "UPDATE samples SET ucs_category=?, ucs_source=? WHERE id=? AND ucs_source IN (0,2,4)"
            : automaticOnly
            ? "UPDATE samples SET ucs_category=?, ucs_source=? WHERE id=? AND ucs_source IN (0,4)"
            : "UPDATE samples SET ucs_category=?, ucs_source=? WHERE id=?");
        for (auto id : sampleIds)
        {
            if (isCancelled && isCancelled())
            {
                detail::exec(handle, "ROLLBACK;");
                outcome.cancelled = true;
                return outcome;
            }
            update.reset();
            update.text(1, value);
            update.integer(2, (int64_t) source);
            update.integer(3, id);
            update.step();
            if (sqlite3_changes(handle) > 0)
            {
                ++outcome.changed;
                detail::refreshCategoryEffectiveValues(handle, id);
            }
            else ++outcome.skipped;
        }
        detail::exec(handle, "COMMIT;");
        return outcome;
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

SmartMetadataRepository::UcsWriteOutcome SmartMetadataRepository::setUcsCategoryPairs(
    const std::vector<UcsPair>& pairs, UcsSource source, const std::function<bool()>& isCancelled)
{
    UcsWriteOutcome outcome;
    if (pairs.empty()) return outcome;
    if (source != UcsSource::manual && source != UcsSource::fileName
        && source != UcsSource::inferred)
        return outcome;
    const bool importOnly = source == UcsSource::fileName;
    const bool automaticOnly = source == UcsSource::inferred;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement update(handle, importOnly
            ? "UPDATE samples SET ucs_category=?, ucs_source=? WHERE id=? AND ucs_source IN (0,2,4)"
            : automaticOnly
            ? "UPDATE samples SET ucs_category=?, ucs_source=? WHERE id=? AND ucs_source IN (0,4)"
            : "UPDATE samples SET ucs_category=?, ucs_source=? WHERE id=?");
        for (const auto& pair : pairs)
        {
            if (isCancelled && isCancelled())
            {
                detail::exec(handle, "ROLLBACK;");
                outcome.cancelled = true;
                return outcome;
            }
            const auto value = pair.catId.trim();
            if (value.isEmpty()) { ++outcome.skipped; continue; }
            update.reset();
            update.text(1, value);
            update.integer(2, (int64_t) source);
            update.integer(3, pair.sampleId);
            update.step();
            if (sqlite3_changes(handle) > 0) ++outcome.changed;
            else ++outcome.skipped;
            detail::refreshCategoryEffectiveValues(handle, pair.sampleId);
        }
        detail::exec(handle, "COMMIT;");
        return outcome;
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::map<int64_t, juce::String> SmartMetadataRepository::ucsCategories(
    const std::vector<int64_t>& sampleIds) const
{
    std::map<int64_t, juce::String> out;
    if (sampleIds.empty()) return out;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    auto ids = sampleIds;
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        detail::Statement s(handle,
            ("SELECT id,ucs_category FROM samples WHERE id IN (" + placeholders + ")").toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        while (s.step())
        {
            const auto value = s.text(1);
            if (value.isNotEmpty()) out[s.integer(0)] = value;
        }
    }
    return out;
}

std::map<int64_t, int> SmartMetadataRepository::ucsSources(const std::vector<int64_t>& sampleIds) const
{
    std::map<int64_t, int> out;
    if (sampleIds.empty()) return out;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    auto ids = sampleIds;
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        detail::Statement s(handle,
            ("SELECT id,ucs_source FROM samples WHERE id IN (" + placeholders + ")").toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        while (s.step()) out[s.integer(0)] = (int) s.integer(1);
    }
    return out;
}

juce::String SmartMetadataRepository::ucsCategory(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT ucs_category FROM samples WHERE id=?");
    s.integer(1, sampleId);
    return s.step() ? s.text(0) : juce::String();
}

int SmartMetadataRepository::ucsSource(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT ucs_source FROM samples WHERE id=?");
    s.integer(1, sampleId);
    return s.step() ? (int) s.integer(0) : 0;
}

bool SmartMetadataRepository::hasUcsColumns() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement info(detail::DatabaseAccess::handle(db), "PRAGMA table_info(samples)");
    while (info.step()) if (info.text(1) == "ucs_category") return true;
    return false;
}

} // namespace sonicator
