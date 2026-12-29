#include "CatalogDbInternal.h"
#include "CatalogVerification.h"
#include "core/audio/StereoPair.h"
#include "core/smart/GenreContextExtractor.h"
#include "core/smart/KeyNames.h"
#include "core/smart/SampleClass.h"
#include "core/smart/SmartResolver.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>

namespace sonicator {

void verifyCatalogCopy(Database& source, Database& copy)
{
    auto* original = detail::DatabaseAccess::handle(source);
    auto* destination = detail::DatabaseAccess::handle(copy);
    if (sqlite3_txn_state(original, "main") != SQLITE_TXN_WRITE
        || sqlite3_txn_state(destination, "main") != SQLITE_TXN_WRITE)
        throw std::runtime_error("Catalog verification requires both writer reservations.");

    // Read through the pager so committed WAL pages participate. Compare in page order
    // with bounded memory even when the catalog contains large analysis vectors.
    constexpr auto sql = "SELECT pgno, data FROM sqlite_dbpage('main') ORDER BY pgno";
    detail::Statement before(original, sql), after(destination, sql);
    int64_t page = 0;
    while (before.step())
    {
        ++page;
        if (!after.step() || before.integer(0) != page || after.integer(0) != page
            || before.bytes(1) < 512 || before.bytes(1) != after.bytes(1))
            throw std::runtime_error("Catalog copy has missing or incomplete pages.");
        const auto* a = static_cast<const unsigned char*>(before.blob(1));
        const auto* b = static_cast<const unsigned char*>(after.blob(1));
        const auto size = (size_t) before.bytes(1);
        // SQLite backup updates the change counter, schema cookie, version-valid-for
        // counter and writer version. All other header bytes and all payloads must match.
        const bool same = a && b && (page == 1
            ? std::memcmp(a, b, 24) == 0 && std::memcmp(a + 28, b + 28, 12) == 0
                && std::memcmp(a + 44, b + 44, 48) == 0 && std::memcmp(a + 100, b + 100, size - 100) == 0
            : std::memcmp(a, b, size) == 0);
        if (!same)
            throw std::runtime_error("Catalog copy differs on page " + std::to_string(page));
    }
    if (page == 0 || after.step())
        throw std::runtime_error("Catalog copy has an unexpected page count.");

    detail::Statement check(destination, "PRAGMA main.integrity_check");
    if (!check.step() || check.text(0) != "ok" || check.step())
        throw std::runtime_error("Catalog copy failed SQLite integrity_check.");
}

} // namespace sonicator

namespace sonicator::detail {

SampleRecord readSampleRecord(const Statement& s)
{
    SampleRecord r;
    r.id = s.integer(0); r.filePath = s.text(1); r.fileName = s.text(2);
    r.fileHash = s.text(3); r.format = s.text(4); r.error = s.text(5);
    r.fileSize = s.integer(6); r.dateModified = s.integer(7); r.dateAnalyzed = s.integer(8);
    r.duration = s.real(9); r.sampleRate = s.real(10); r.bitsPerSample = (int) s.integer(11);
    r.numChannels = (int) s.integer(12); r.version = (int) s.integer(13);
    r.peakLevel = s.real(14); r.rmsLevel = s.real(15); r.spectralCentroid = s.real(16);
    r.spectralRolloff = s.real(17); r.spectralFlatness = s.real(18); r.missing = s.integer(19) != 0;
    r.starred = s.integer(20) != 0;
    r.compatibility = assetCompatibilityFromInt((int) s.integer(21));
    r.containerPath = s.text(22); r.discEntry = s.text(23); r.discParent = s.text(24);
    r.discPartner = s.text(25); r.discPath = s.text(26);
    r.isLink = s.integer(27) != 0;
    r.dateCreated = s.integer(28);
    return r;
}

Tag readTagRow(const Statement& s, int offset, int countColumn)
{
    Tag tag;
    tag.id = s.integer(offset);
    tag.name = s.text(offset + 1);
    tag.colour = (uint32_t) s.integer(offset + 2);
    tag.builtin = s.integer(offset + 3) != 0;
    if (countColumn >= 0) tag.sampleCount = (int) s.integer(countColumn);
    return tag;
}

juce::String nativePath(const juce::String& path)
{
#if JUCE_WINDOWS
    juce::String out;
    out.preallocateBytes(path.getNumBytesAsUTF8());
    for (auto c : path) out += juce::String::charToString(c == '/' ? '\\' : c);
    return out;
#else
    return path;
#endif
}

juce::String nativeFolder(const juce::String& path)
{
    auto out = nativePath(path);
    while (out.length() > 1 && (out.endsWithChar('/') || out.endsWithChar('\\')))
        out = out.dropLastCharacters(1);
    return out;
}

std::pair<juce::String, juce::String> folderRange(const juce::String& folder)
{
    const auto separator = juce::File::getSeparatorChar();
    auto prefix = nativeFolder(folder);
    prefix += juce::String::charToString(separator);
    return { prefix, prefix.dropLastCharacters(1) + juce::String::charToString(separator + 1) };
}

juce::String parentPath(const juce::String& path)
{
    const int slash = juce::jmax(path.lastIndexOfChar('/'), path.lastIndexOfChar('\\'));
    return slash > 0 ? path.substring(0, slash) : path;
}

std::pair<juce::String, int> makePairKey(const SampleRecord& record)
{
    if (record.containerPath.isNotEmpty()) return { {}, 0 };
    if (record.numChannels != 1 || record.sampleRate <= 0) return { {}, 0 };
    const auto name = parseStereoName(record.fileName);
    if (name.side == 0 || name.base.isEmpty()) return { {}, 0 };
    const auto folder = nativePath(parentPath(record.filePath));
    return { folder + "\n" + name.base.toLowerCase(), name.side };
}

juce::String escapeLike(const juce::String& value)
{
    juce::String out;
    for (auto c : value)
    {
        if (c == '\\' || c == '%' || c == '_') out += juce::String::charToString('\\');
        out += juce::String::charToString(c);
    }
    return out;
}

juce::juce_wchar foldCase(juce::juce_wchar c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0x00C0 && c <= 0x00DE && c != 0x00D7) return c + 32;
    if (c == 0x0178) return 0x00FF;
    if (c >= 0x0391 && c <= 0x03A9 && c != 0x03A2) return c + 32;
    switch (c)
    {
        case 0x0386: return 0x03AC; case 0x0388: return 0x03AD; case 0x0389: return 0x03AE;
        case 0x038A: return 0x03AF; case 0x038C: return 0x03CC; case 0x038E: return 0x03CD;
        case 0x038F: return 0x03CE; default: break;
    }
    if (c >= 0x0410 && c <= 0x042F) return c + 32;
    if (c >= 0x0400 && c <= 0x040F) return c + 80;
    if (c >= 0x0460 && c <= 0x0481 && (c & 1) == 0) return c + 1;
    if (c >= 0x048A && c <= 0x04BF && (c & 1) == 0) return c + 1;
    if (c >= 0x04C1 && c <= 0x04CE && (c & 1) == 1) return c + 1;
    if (c >= 0x04D0 && c <= 0x052F && (c & 1) == 0) return c + 1;
    if (c >= 0x03DA && c <= 0x03EF && (c & 1) == 0) return c + 1;
    if (c >= 0x0100 && c <= 0x0177)
    {
        if (c == 0x0130 || c == 0x0131) return 'i';
        if (c == 0x0138 || c == 0x0149) return c;
        const bool upper = (c <= 0x0137) ? ((c & 1) == 0) : ((c <= 0x0148) ? ((c & 1) == 1) : ((c & 1) == 0));
        return upper ? c + 1 : c;
    }
    return c;
}

juce::String foldForSearch(const juce::String& text)
{
    juce::String out;
    out.preallocateBytes(text.getNumBytesAsUTF8());
    for (auto c : text) out += juce::String::charToString(foldCase(c));
    return out;
}

juce::String computeSearchKey(const juce::String& name, const juce::String& path)
{
    return foldForSearch(name) + "\n" + foldForSearch(path);
}

std::vector<IgnoredPath> ignoredPathsLocked(sqlite3* handle)
{
    Statement s(handle, "SELECT path,is_folder,created_at FROM ignored_paths ORDER BY path");
    std::vector<IgnoredPath> out;
    while (s.step())
        out.push_back({ s.text(0), s.integer(1) != 0, s.integer(2) });
    return out;
}

void appendIgnore(FilterSql& target, const std::vector<IgnoredPath>& ignored)
{
    if (! ignored.empty()) target.where += " AND samples.ignored=0";
}

void appendStereoVisibility(FilterSql& target)
{
    target.where += " AND NOT EXISTS(SELECT 1 FROM stereo_pairs sp"
                    " WHERE sp.sample_id=samples.id AND sp.is_representative=0)";
}

int bindFilter(Statement& statement, const FilterSql& sql)
{
    int index = 1;
    for (const auto& param : sql.params)
    {
        if (const auto* text = std::get_if<juce::String>(&param)) statement.text(index, *text);
        else if (const auto* number = std::get_if<int64_t>(&param)) statement.integer(index, *number);
        else statement.real(index, std::get<double>(param));
        ++index;
    }
    return index;
}

juce::String effectiveTypeSql()
{
    return "(CASE WHEN EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
           " AND so.field='type') THEN (SELECT CASE WHEN so.cleared=0 THEN NULLIF(so.text_value,'') END"
           " FROM smart_overrides so WHERE so.sample_id=samples.id AND so.field='type')"
           " ELSE (SELECT NULLIF(sr.type,'') FROM smart_results sr WHERE sr.sample_id=samples.id)"
           " END)";
}

juce::String effectiveBpmSql()
{
    return "(CASE WHEN EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
           " AND so.field='bpm') THEN (SELECT CASE WHEN so.cleared=0"
           " AND so.numeric_value>=20 AND so.numeric_value<=400 THEN so.numeric_value END"
           " FROM smart_overrides so WHERE so.sample_id=samples.id AND so.field='bpm')"
           " ELSE (SELECT CASE WHEN sr.has_bpm=1 THEN sr.bpm END FROM smart_results sr"
           " WHERE sr.sample_id=samples.id) END)";
}

juce::String effectiveKeyTonicSql()
{
    return "(CASE WHEN EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
           " AND so.field='key') THEN (SELECT CASE WHEN so.cleared=0 AND so.numeric_value>=0"
           " THEN so.numeric_value END FROM smart_overrides so"
           " WHERE so.sample_id=samples.id AND so.field='key')"
           " ELSE (SELECT CASE WHEN sr.key_tonic>=0 THEN sr.key_tonic END FROM smart_results sr"
           " WHERE sr.sample_id=samples.id) END)";
}

juce::String effectiveKeyModeSql()
{
    return "(CASE WHEN EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
           " AND so.field='key') THEN (SELECT NULLIF(so.aux_text,'') FROM smart_overrides so"
           " WHERE so.sample_id=samples.id AND so.field='key')"
           " ELSE (SELECT NULLIF(sr.key_mode,'') FROM smart_results sr"
           " WHERE sr.sample_id=samples.id) END)";
}

juce::String effectiveGenreSql()
{
    return "(CASE WHEN EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
           " AND so.field='genre') THEN (SELECT NULLIF(so.text_value,'') FROM smart_overrides so"
           " WHERE so.sample_id=samples.id AND so.field='genre' AND so.cleared=0)"
           " ELSE (SELECT NULLIF(sr.genre,'') FROM smart_results sr"
           " WHERE sr.sample_id=samples.id) END)";
}

juce::String effectiveStructureSql()
{
    return "(CASE WHEN EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
           " AND so.field='structure') THEN (SELECT lower(NULLIF(so.text_value,''))"
           " FROM smart_overrides so WHERE so.sample_id=samples.id AND so.field='structure'"
           " AND so.cleared=0 AND so.not_applicable=0)"
           " ELSE (SELECT lower(NULLIF(sr.structure,'')) FROM smart_results sr"
           " WHERE sr.sample_id=samples.id) END)";
}

void rememberGenre(sqlite3* db, const juce::String& text)
{
    const auto name = text.trim();
    if (name.isEmpty()) return;
    Statement insert(db,
        "INSERT INTO custom_genres(name_key,name,created_at) VALUES(?,?,?)"
        " ON CONFLICT(name_key) DO NOTHING");
    insert.text(1, foldForSearch(name));
    insert.text(2, name);
    insert.integer(3, juce::Time::currentTimeMillis());
    insert.step();
}

SmartOverrideMap readSmartOverrides(sqlite3* h, int64_t sampleId, StatementCache* cache)
{
    Statement s(h, cache, "SELECT field,cleared,not_applicable,text_value,numeric_value,aux_value"
                   " FROM smart_overrides WHERE sample_id=?");
    s.integer(1, sampleId);
    SmartOverrideMap out;
    while (s.step())
    {
        auto field = smartFieldFromKey(s.text(0));
        if (! field) continue;
        SmartOverride value;
        value.cleared = s.integer(1) != 0;
        value.notApplicable = s.integer(2) != 0;
        value.textValue = s.text(3);
        value.numericValue = s.real(4);
        value.auxValue = s.real(5);
        out[*field] = value;
    }
    return out;
}

std::vector<SmartCandidate> readSmartCandidates(sqlite3* h, int64_t sampleId)
{
    Statement s(h,
        "SELECT field,source,status,detail,text_value,numeric_value,aux_value,"
        "extractor_id,extractor_version,raw_value,input_kind,input_path,fingerprint,limitation,"
        "variable_tempo,extracted_at"
        " FROM smart_candidates WHERE sample_id=? ORDER BY field,source,detail");
    s.integer(1, sampleId);
    std::vector<SmartCandidate> out;
    while (s.step())
    {
        SmartCandidate c;
        c.field = smartFieldFromKey(s.text(0)).value_or(SmartField::Type);
        c.source = s.text(1);
        c.status = candidateStatusFromKey(s.text(2)).value_or(CandidateStatus::Invalid);
        c.detail = s.text(3);
        c.textValue = s.text(4);
        c.numericValue = s.real(5);
        c.auxValue = s.real(6);
        c.extractorId = s.text(7);
        c.extractorVersion = (int) s.integer(8);
        c.rawValue = s.text(9);
        c.inputKind = s.text(10);
        c.inputPath = s.text(11);
        c.fingerprint = s.text(12);
        c.limitation = s.text(13);
        c.variableTempo = s.integer(14) != 0;
        c.extractedAt = s.integer(15);
        out.push_back(c);
    }
    return out;
}

std::vector<SmartInput> readSmartInputs(sqlite3* h, int64_t sampleId)
{
    Statement s(h, "SELECT kind,path,size,modified FROM smart_inputs"
                   " WHERE sample_id=? ORDER BY kind,path");
    s.integer(1, sampleId);
    std::vector<SmartInput> out;
    while (s.step()) out.push_back({ s.text(0), s.text(1), s.integer(2), s.integer(3) });
    return out;
}

std::vector<SmartExtraction> readSmartExtractions(sqlite3* h, int64_t sampleId)
{
    Statement s(h, "SELECT source,extractor_version,status,error,updated_at"
                   " FROM smart_extractions WHERE sample_id=? ORDER BY source");
    s.integer(1, sampleId);
    std::vector<SmartExtraction> out;
    while (s.step()) out.push_back({ s.text(0), (int) s.integer(1), s.text(2), s.text(3), s.integer(4) });
    return out;
}

std::optional<SmartResult> readSmartResult(sqlite3* h, int64_t sampleId)
{
    Statement s(h,
        "SELECT type,structure,bpm,has_bpm,key_tonic,key_mode,root_note,"
        "type_state,structure_state,bpm_state,key_state,root_state,"
        "pitch_midi,pitch_cents,pitch_state,"
        "type_source,structure_source,bpm_source,key_source,pitch_source,root_source,"
        "type_override,structure_override,bpm_override,key_override,pitch_override,root_override,"
        "explanation,revision,generation,pipeline_state,extractor_version,resolver_version,dsp_version,"
        "analyzed_at,error_code,error_detail,updated_at"
        " FROM smart_results WHERE sample_id=?");
    s.integer(1, sampleId);
    if (! s.step()) return std::nullopt;
    SmartResult r;
    r.type = s.text(0); r.structure = s.text(1);
    r.bpm = s.real(2); r.hasBpm = s.integer(3) != 0;
    r.keyTonic = (int) s.integer(4); r.keyMode = s.text(5); r.rootNote = (int) s.integer(6);
    r.typeState = smartStateFromKey(s.text(7)).value_or(SmartState::Unknown);
    r.structureState = smartStateFromKey(s.text(8)).value_or(SmartState::Unknown);
    r.bpmState = smartStateFromKey(s.text(9)).value_or(SmartState::Unknown);
    r.keyState = smartStateFromKey(s.text(10)).value_or(SmartState::Unknown);
    r.rootState = smartStateFromKey(s.text(11)).value_or(SmartState::Unknown);
    r.pitchMidi = (int) s.integer(12); r.pitchCents = s.real(13);
    r.pitchState = smartStateFromKey(s.text(14)).value_or(SmartState::Unknown);
    r.typeSource = s.text(15); r.structureSource = s.text(16); r.bpmSource = s.text(17);
    r.keySource = s.text(18); r.pitchSource = s.text(19); r.rootSource = s.text(20);
    r.typeOverride = overrideStateFromKey(s.text(21)).value_or(OverrideState::None);
    r.structureOverride = overrideStateFromKey(s.text(22)).value_or(OverrideState::None);
    r.bpmOverride = overrideStateFromKey(s.text(23)).value_or(OverrideState::None);
    r.keyOverride = overrideStateFromKey(s.text(24)).value_or(OverrideState::None);
    r.pitchOverride = overrideStateFromKey(s.text(25)).value_or(OverrideState::None);
    r.rootOverride = overrideStateFromKey(s.text(26)).value_or(OverrideState::None);
    r.explanation = s.text(27);
    r.revision = s.integer(28); r.generation = s.integer(29);
    r.pipelineState = smartPipelineStateFromKey(s.text(30)).value_or(SmartPipelineState::NotAnalyzed);
    r.extractorVersion = (int) s.integer(31); r.resolverVersion = (int) s.integer(32);
    r.dspVersion = (int) s.integer(33);
    r.analyzedAt = s.integer(34); r.errorCode = s.text(35); r.errorDetail = s.text(36);
    r.hasPitch = r.pitchMidi >= 0 && r.pitchState != SmartState::Unknown
                 && r.pitchState != SmartState::NotApplicable;
    return r;
}

void writeSmartCandidates(sqlite3* h, int64_t sampleId, const std::vector<SmartCandidate>& candidates, StatementCache* cache)
{
    {
        Statement remove(h, cache, "DELETE FROM smart_candidates WHERE sample_id=?");
        remove.integer(1, sampleId); remove.step();
    }
    Statement insert(h, cache,
        "INSERT OR REPLACE INTO smart_candidates"
        "(sample_id,field,source,status,detail,text_value,numeric_value,aux_value,"
        "extractor_id,extractor_version,raw_value,input_kind,input_path,fingerprint,limitation,"
        "variable_tempo,extracted_at)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    for (const auto& c : candidates)
    {
        insert.reset();
        insert.integer(1, sampleId);
        insert.text(2, smartFieldKey(c.field));
        insert.text(3, c.source);
        insert.text(4, candidateStatusKey(c.status));
        insert.text(5, c.detail);
        insert.text(6, c.textValue);
        insert.real(7, c.numericValue);
        insert.real(8, c.auxValue);
        insert.text(9, c.extractorId);
        insert.integer(10, c.extractorVersion);
        insert.text(11, c.rawValue);
        insert.text(12, c.inputKind);
        insert.text(13, c.inputPath);
        insert.text(14, c.fingerprint);
        insert.text(15, c.limitation);
        insert.integer(16, c.variableTempo ? 1 : 0);
        insert.integer(17, c.extractedAt);
        insert.step();
    }
}

void writeSmartInputs(sqlite3* h, int64_t sampleId, const std::vector<SmartInput>& inputs, StatementCache* cache)
{
    {
        Statement remove(h, cache, "DELETE FROM smart_inputs WHERE sample_id=?");
        remove.integer(1, sampleId); remove.step();
    }
    Statement insert(h, cache,
        "INSERT OR REPLACE INTO smart_inputs(sample_id,kind,path,size,modified) VALUES(?,?,?,?,?)");
    for (const auto& input : inputs)
    {
        insert.reset(); insert.integer(1, sampleId); insert.text(2, input.kind);
        insert.text(3, input.path); insert.integer(4, input.size); insert.integer(5, input.modified);
        insert.step();
    }
}

void writeSmartExtractions(sqlite3* h, int64_t sampleId, const std::vector<SmartExtraction>& extractions, StatementCache* cache)
{
    {
        Statement remove(h, cache, "DELETE FROM smart_extractions WHERE sample_id=?");
        remove.integer(1, sampleId); remove.step();
    }
    Statement insert(h, cache,
        "INSERT OR REPLACE INTO smart_extractions"
        "(sample_id,source,extractor_version,status,error,updated_at) VALUES(?,?,?,?,?,?)");
    for (const auto& e : extractions)
    {
        insert.reset(); insert.integer(1, sampleId); insert.text(2, e.source);
        insert.integer(3, e.extractorVersion); insert.text(4, e.status);
        insert.text(5, e.error); insert.integer(6, e.updatedAt);
        insert.step();
    }
}

void refreshEffectiveValues(sqlite3* h, int64_t sampleId, StatementCache* cache)
{
    static const auto sql = "UPDATE samples SET eff_type=" + effectiveTypeSql()
        + ", eff_bpm=" + effectiveBpmSql()
        + ", eff_key_tonic=" + effectiveKeyTonicSql()
        + ", eff_key_mode=" + effectiveKeyModeSql()
        + ", eff_genre=" + effectiveGenreSql()
        + ", eff_structure=" + effectiveStructureSql() + " WHERE id=?";
    Statement s(h, cache, sql.toRawUTF8());
    s.integer(1, sampleId);
    s.step();
}

void writeSmartResult(sqlite3* h, int64_t sampleId, const SmartResult& r, StatementCache* cache)
{
    Statement s(h, cache,
        "INSERT OR REPLACE INTO smart_results"
        "(sample_id,type,structure,genre,bpm,has_bpm,key_tonic,key_mode,root_note,"
        "type_state,structure_state,genre_state,bpm_state,key_state,root_state,"
        "pitch_midi,pitch_cents,pitch_state,"
        "type_source,structure_source,genre_source,bpm_source,key_source,pitch_source,root_source,"
        "type_override,structure_override,genre_override,bpm_override,key_override,pitch_override,root_override,"
        "explanation,revision,generation,pipeline_state,extractor_version,resolver_version,dsp_version,"
        "analyzed_at,error_code,error_detail,updated_at)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    s.integer(1, sampleId);
    s.text(2, r.type); s.text(3, r.structure); s.text(4, r.genre);
    s.real(5, r.bpm); s.integer(6, r.hasBpm ? 1 : 0);
    s.integer(7, r.keyTonic); s.text(8, r.keyMode); s.integer(9, r.rootNote);
    s.text(10, smartStateKey(r.typeState)); s.text(11, smartStateKey(r.structureState));
    s.text(12, smartStateKey(r.genreState));
    s.text(13, smartStateKey(r.bpmState)); s.text(14, smartStateKey(r.keyState));
    s.text(15, smartStateKey(r.rootState));
    s.integer(16, r.pitchMidi); s.real(17, r.pitchCents); s.text(18, smartStateKey(r.pitchState));
    s.text(19, r.typeSource); s.text(20, r.structureSource); s.text(21, r.genreSource);
    s.text(22, r.bpmSource);
    s.text(23, r.keySource); s.text(24, r.pitchSource); s.text(25, r.rootSource);
    s.text(26, overrideStateKey(r.typeOverride)); s.text(27, overrideStateKey(r.structureOverride));
    s.text(28, overrideStateKey(r.genreOverride));
    s.text(29, overrideStateKey(r.bpmOverride)); s.text(30, overrideStateKey(r.keyOverride));
    s.text(31, overrideStateKey(r.pitchOverride)); s.text(32, overrideStateKey(r.rootOverride));
    s.text(33, r.explanation);
    s.integer(34, r.revision); s.integer(35, r.generation);
    s.text(36, smartPipelineStateKey(r.pipelineState));
    s.integer(37, r.extractorVersion); s.integer(38, r.resolverVersion); s.integer(39, r.dspVersion);
    s.integer(40, r.analyzedAt); s.text(41, r.errorCode); s.text(42, r.errorDetail);
    s.integer(43, juce::Time::currentTimeMillis());
    s.step();
    refreshEffectiveValues(h, sampleId, cache);
}

int64_t nextSmartGeneration(sqlite3* h, StatementCache* cache)
{
    exec(h, "INSERT OR IGNORE INTO smart_meta(key,value) VALUES('generation',0);");
    exec(h, "UPDATE smart_meta SET value=value+1 WHERE key='generation';");
    Statement s(h, cache, "SELECT value FROM smart_meta WHERE key='generation'");
    return s.step() ? s.integer(0) : 0;
}

void clearSmartFailure(sqlite3* h, int64_t sampleId, StatementCache* cache)
{
    Statement s(h, cache, "DELETE FROM smart_failures WHERE sample_id=?");
    s.integer(1, sampleId); s.step();
}

void writeSmartFailure(sqlite3* h, int64_t sampleId, const juce::String& code, const juce::String& message)
{
    Statement s(h,
        "INSERT INTO smart_failures(sample_id,code,message,attempts,updated_at) VALUES(?,?,?,1,?)"
        " ON CONFLICT(sample_id) DO UPDATE SET code=excluded.code,message=excluded.message,"
        "attempts=smart_failures.attempts+1,updated_at=excluded.updated_at");
    s.integer(1, sampleId); s.text(2, code); s.text(3, message);
    s.integer(4, juce::Time::currentTimeMillis()); s.step();
}

SmartResult resolvedFromStored(sqlite3* h, int64_t sampleId, bool* found)
{
    auto candidates = readSmartCandidates(h, sampleId);
    auto overrides = readSmartOverrides(h, sampleId);
    juce::String category;
    {
        Statement s(h, "SELECT ucs_category FROM samples WHERE id=?");
        s.integer(1, sampleId);
        if (s.step()) category = s.text(0);
    }
    auto result = resolveSmart(candidates, overrides, category);
    if (auto existing = readSmartResult(h, sampleId))
    {
        *found = true;
        result.revision = existing->revision;
        result.generation = existing->generation;
        result.pipelineState = existing->pipelineState;
        result.extractorVersion = existing->extractorVersion;
        result.resolverVersion = existing->resolverVersion;
        result.dspVersion = existing->dspVersion;
        result.analyzedAt = existing->analyzedAt;
        result.errorCode = existing->errorCode;
        result.errorDetail = existing->errorDetail;
    }
    else
    {
        *found = false;
        result.pipelineState = SmartPipelineState::NotAnalyzed;
        result.extractorVersion = smartExtractorsVersion;
        result.resolverVersion = smartResolverVersion;
        result.dspVersion = smartDspVersion;
    }
    return result;
}

void refreshCategoryEffectiveValues(sqlite3* h, int64_t sampleId)
{
    bool found = false;
    auto result = resolvedFromStored(h, sampleId, &found);
    if (!found)
    {
        // Category-only rows must also be searchable before the first Smart pass.
        Statement type(h, "UPDATE samples SET eff_type=NULLIF(?, '') WHERE id=?");
        type.text(1, result.type);
        type.integer(2, sampleId);
        type.step();
        return;
    }
    result.revision += 1;
    result.analyzedAt = juce::Time::currentTimeMillis();
    writeSmartResult(h, sampleId, result);
}

void refreshFeedbackTagEvidence(sqlite3* handle, int64_t sampleId)
{
    juce::StringArray names;
    {
        Statement s(handle,
            "SELECT t.name FROM ml_tag_evidence e JOIN tags t ON t.id=e.tag_id"
            " WHERE e.sample_id=? ORDER BY t.name");
        s.integer(1, sampleId);
        while (s.step()) names.add(s.text(0));
    }
    Statement s(handle,
        "UPDATE ml_feedback_samples SET tags=?, tag_history_schema=?, updated_at=? WHERE sample_id=?");
    s.text(1, names.joinIntoString(","));
    s.integer(2, tagHistorySchemaVersion);
    s.integer(3, juce::Time::currentTimeMillis());
    s.integer(4, sampleId);
    s.step();
}

void clearInapplicableFieldValues(sqlite3* h)
{
    {
        Statement marker(h, "SELECT value FROM smart_meta WHERE key='field_applicability_v1'");
        if (marker.step() && marker.integer(0) != 0) return;
    }
    std::set<int64_t> bpmIds, keyIds;
    auto collect = [h](const char* sql, std::set<int64_t>& target)
    {
        Statement s(h, sql);
        while (s.step()) target.insert(s.integer(0));
    };
    collect("SELECT sr.sample_id FROM smart_results sr WHERE sr.has_bpm=1"
            " AND lower(sr.structure) IN ('one-shot','oneshot')"
            " AND NOT EXISTS(SELECT 1 FROM smart_overrides so"
            "   WHERE so.sample_id=sr.sample_id AND so.field='structure')", bpmIds);
    collect("SELECT sample_id FROM smart_overrides WHERE field='structure' AND cleared=0"
            " AND not_applicable=0 AND lower(text_value) IN ('one-shot','oneshot')", bpmIds);
    collect("SELECT sr.sample_id FROM smart_results sr WHERE sr.has_bpm=1"
            " AND lower(sr.type)='foley'"
            " AND NOT EXISTS(SELECT 1 FROM smart_overrides so"
            "   WHERE so.sample_id=sr.sample_id AND so.field='type')", bpmIds);
    collect("SELECT sample_id FROM smart_overrides WHERE field='type' AND cleared=0"
            " AND not_applicable=0 AND lower(text_value)='foley'", bpmIds);
    collect("SELECT id FROM samples WHERE upper(coalesce(ucs_category,'')) LIKE 'FOLY%'"
            " AND eff_bpm IS NOT NULL", bpmIds);
    collect("SELECT sr.sample_id FROM smart_results sr"
            " WHERE (sr.key_tonic>=0 OR sr.key_mode<>'') AND lower(sr.type)='foley'"
            " AND NOT EXISTS(SELECT 1 FROM smart_overrides so"
            "   WHERE so.sample_id=sr.sample_id AND so.field='type')", keyIds);
    collect("SELECT sample_id FROM smart_overrides WHERE field='type' AND cleared=0"
            " AND not_applicable=0 AND lower(text_value)='foley'", keyIds);
    collect("SELECT id FROM samples WHERE upper(coalesce(ucs_category,'')) LIKE 'FOLY%'"
            " AND (eff_key_tonic IS NOT NULL OR coalesce(eff_key_mode,'')<>'')", keyIds);
    if (! bpmIds.empty())
    {
        Statement update(h,
            "UPDATE samples SET eff_bpm=NULL WHERE id=?"
            " AND NOT EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
            "   AND so.field='bpm' AND so.cleared=0 AND so.not_applicable=0)");
        for (const auto id : bpmIds)
        {
            update.reset(); update.integer(1, id); update.step();
        }
    }
    if (! keyIds.empty())
    {
        Statement update(h,
            "UPDATE samples SET eff_key_tonic=NULL, eff_key_mode=NULL WHERE id=?"
            " AND NOT EXISTS(SELECT 1 FROM smart_overrides so WHERE so.sample_id=samples.id"
            "   AND so.field='key' AND so.cleared=0 AND so.not_applicable=0)");
        for (const auto id : keyIds)
        {
            update.reset(); update.integer(1, id); update.step();
        }
    }
    exec(h, "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('field_applicability_v1',1);");
}

#if JUCE_WINDOWS
void normaliseCatalogPaths(sqlite3* handle)
{
    if (hasMetaFlagLocked(handle, "paths_normalised_win_v1"))
    {
        Statement fastCheck(handle, "SELECT 1 FROM roots WHERE instr(path,'/')>0 LIMIT 1");
        if (! fastCheck.step())
            return;
    }
    struct Column { const char* table; const char* column; };
    const Column columns[] {
        { "samples", "path" }, { "samples", "container_path" },
        { "roots", "path" }, { "ignored_paths", "path" },
        { "disc_index", "image_path" }, { "smart_inputs", "path" }
    };
    for (const auto& column : columns)
    {
        const auto sql = "UPDATE OR IGNORE " + juce::String(column.table)
                       + " SET " + column.column + "=replace(" + column.column + ",'/','\\')"
                         " WHERE instr(" + column.column + ",'/')>0";
        exec(handle, sql.toRawUTF8());
    }
    setMetaFlagLocked(handle, "paths_normalised_win_v1", 1);
}
#else
void normaliseCatalogPaths(sqlite3*) {}
#endif

void ensureColumn(sqlite3* handle, const char* table, const char* column, const char* definition)
{
    bool found = false;
    {
        Statement info(handle, ("PRAGMA table_info(" + juce::String(table) + ")").toRawUTF8());
        while (info.step()) if (info.text(1) == column) { found = true; break; }
    }
    if (! found)
        exec(handle, ("ALTER TABLE " + juce::String(table) + " ADD COLUMN "
                      + juce::String(column) + " " + juce::String(definition) + ";").toRawUTF8());
}

void backupDatabase(sqlite3* source, const juce::File& destination)
{
    sqlite3* out = nullptr;
    if (sqlite3_open_v2(destination.getFullPathName().toRawUTF8(), &out,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK)
    {
        const juce::String error = out != nullptr ? juce::String(sqlite3_errmsg(out))
                                                  : juce::String("cannot open destination");
        if (out != nullptr) sqlite3_close(out);
        throw std::runtime_error("Cannot create database backup: " + error.toStdString());
    }
    sqlite3_busy_timeout(out, 5000);
    auto* backup = sqlite3_backup_init(out, "main", source, "main");
    if (backup == nullptr)
    {
        const juce::String error(sqlite3_errmsg(out));
        sqlite3_close(out);
        destination.deleteFile();
        throw std::runtime_error("Cannot start database backup: " + error.toStdString());
    }
    int rc = SQLITE_OK;
    for (;;)
    {
        rc = sqlite3_backup_step(backup, 256);
        if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) { sqlite3_sleep(50); continue; }
        if (rc == SQLITE_OK) continue;
        break;
    }
    const bool complete = rc == SQLITE_DONE && sqlite3_backup_remaining(backup) == 0;
    const int finishResult = sqlite3_backup_finish(backup);
    const juce::String error(sqlite3_errmsg(out));
    sqlite3_close(out);
    if (!complete || finishResult != SQLITE_OK)
    {
        destination.deleteFile();
        throw std::runtime_error("Database backup failed: " + error.toStdString());
    }
}

bool hasMetaFlagLocked(sqlite3* handle, const char* key)
{
    Statement s(handle, "SELECT value FROM smart_meta WHERE key=?");
    s.text(1, key);
    return s.step() && s.integer(0) != 0;
}

void setMetaFlagLocked(sqlite3* handle, const char* key, int64_t value)
{
    Statement s(handle, "INSERT OR REPLACE INTO smart_meta(key,value) VALUES(?,?)");
    s.text(1, key);
    s.integer(2, value);
    s.step();
}

bool hasReadyEffStructureLocked(sqlite3* handle)
{
    return hasMetaFlagLocked(handle, "eff_structure_v1");
}

bool hasSearchFtsTableLocked(sqlite3* handle)
{
    Statement s(handle, "SELECT 1 FROM sqlite_master WHERE type='table' AND name='samples_fts'");
    return s.step();
}

bool hasReadySearchFtsLocked(sqlite3* handle)
{
    if (! hasSearchFtsTableLocked(handle)) return false;
    return hasMetaFlagLocked(handle, "search_fts_v1");
}

void upsertSearchFtsLocked(sqlite3* handle, int64_t id, const juce::String& key)
{
    if (! hasSearchFtsTableLocked(handle)) return;
    Statement del(handle, "DELETE FROM samples_fts WHERE rowid=?");
    del.integer(1, id); del.step();
    Statement ins(handle, "INSERT INTO samples_fts(rowid,search_key) VALUES(?,?)");
    ins.integer(1, id); ins.text(2, key); ins.step();
}

void deleteSearchFtsByIdLocked(sqlite3* handle, int64_t id)
{
    if (! hasSearchFtsTableLocked(handle)) return;
    Statement del(handle, "DELETE FROM samples_fts WHERE rowid=?");
    del.integer(1, id); del.step();
}

void deleteSearchFtsByPathLocked(sqlite3* handle, const juce::String& path)
{
    if (! hasSearchFtsTableLocked(handle)) return;
    Statement del(handle, "DELETE FROM samples_fts WHERE rowid IN (SELECT id FROM samples WHERE path=?)");
    del.text(1, path); del.step();
}

void deleteSearchFtsByContainerLocked(sqlite3* handle, const juce::String& containerPath)
{
    if (! hasSearchFtsTableLocked(handle)) return;
    Statement del(handle, "DELETE FROM samples_fts WHERE rowid IN (SELECT id FROM samples WHERE container_path=?)");
    del.text(1, containerPath); del.step();
}

} // namespace sonicator::detail
