#include "CatalogSchemaMigrator.h"
#include "core/smart/SampleClass.h"
#include "CatalogCompatibility.h"
#include "CatalogDbInternal.h"
#include "SqliteHelpers.h"
#include <stdexcept>
#include <vector>

namespace sonicator {

int CatalogSchemaMigrator::schemaVersionOnDisk()
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement version(detail::DatabaseAccess::handle(db), "PRAGMA user_version");
    return version.step() ? (int) version.integer(0) : 0;
}

int64_t CatalogSchemaMigrator::dataVersion() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement version(detail::DatabaseAccess::handle(db), "PRAGMA data_version");
    return version.step() ? version.integer(0) : 0;
}

void CatalogSchemaMigrator::requireCompatibleSchema()
{
    const int current = schemaVersionOnDisk();
    if (current == detail::schemaVersion) return;
    if (current > detail::schemaVersion)
        throw std::runtime_error(catalogNewerThanBuildMessage().toStdString());
    throw std::runtime_error(catalogOlderThanBuildMessage().toStdString());
}

void CatalogSchemaMigrator::createTables()
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    int current = 0;
    {
        detail::Statement version(handle, "PRAGMA user_version");
        current = version.step() ? (int) version.integer(0) : 0;
    }
    if (current > detail::schemaVersion)
        throw std::runtime_error(catalogNewerThanBuildMessage().toStdString());
    int existingTables = 0;
    {
        detail::Statement tables(handle, "SELECT COUNT(*) FROM sqlite_master WHERE name IN ('samples','roots')");
        existingTables = tables.step() ? (int) tables.integer(0) : 0;
    }
    const bool upgrading = current < detail::schemaVersion && (current >= 1 || existingTables > 0);
    if (upgrading)
    {
        // WAL may still hold committed pages, so copy through SQLite rather than the file system.
        const auto target = db.file().getSiblingFile(db.file().getFileName() + ".backup-"
            + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S")
            + "-" + juce::String::toHexString(juce::Random::getSystemRandom().nextInt())).getNonexistentSibling();
        detail::backupDatabase(handle, target);
    }
    try
    {
        detail::exec(handle,
            "BEGIN IMMEDIATE;"
            "CREATE TABLE IF NOT EXISTS samples (id INTEGER PRIMARY KEY, path TEXT NOT NULL UNIQUE,"
            "name TEXT NOT NULL, hash TEXT NOT NULL, format TEXT NOT NULL, error TEXT NOT NULL,"
            "size INTEGER, modified INTEGER, analyzed INTEGER, duration REAL, rate REAL, bits INTEGER,"
            "channels INTEGER, version INTEGER, peak REAL, rms REAL, centroid REAL, rolloff REAL, flatness REAL, missing INTEGER,"
            "search_key TEXT NOT NULL DEFAULT '', starred INTEGER NOT NULL DEFAULT 0,"
            "compatibility INTEGER NOT NULL DEFAULT 0, ignored INTEGER NOT NULL DEFAULT 0,"
            "pair_key TEXT NOT NULL DEFAULT '', pair_side INTEGER NOT NULL DEFAULT 0,"
            "container_path TEXT NOT NULL DEFAULT '', disc_entry TEXT NOT NULL DEFAULT '',"
            "disc_parent TEXT NOT NULL DEFAULT '', disc_partner TEXT NOT NULL DEFAULT '',"
            "disc_path TEXT NOT NULL DEFAULT '', is_link INTEGER NOT NULL DEFAULT 0,"
            "created INTEGER NOT NULL DEFAULT 0);"
           #if JUCE_WINDOWS || JUCE_MAC
            "CREATE INDEX IF NOT EXISTS samples_path_nocase ON samples(path COLLATE NOCASE);"
           #endif
            "CREATE INDEX IF NOT EXISTS samples_hash ON samples(hash);"
            "CREATE INDEX IF NOT EXISTS samples_name_id ON samples(name COLLATE NOCASE, id);"
            "CREATE TABLE IF NOT EXISTS roots(path TEXT PRIMARY KEY);"
            "CREATE TABLE IF NOT EXISTS tags (id INTEGER PRIMARY KEY, name TEXT NOT NULL COLLATE NOCASE UNIQUE,"
            "colour INTEGER NOT NULL, builtin INTEGER NOT NULL DEFAULT 0);"
            "CREATE TABLE IF NOT EXISTS sample_tags (sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "tag_id INTEGER NOT NULL REFERENCES tags(id) ON DELETE CASCADE, PRIMARY KEY(sample_id, tag_id)) WITHOUT ROWID;"
            "CREATE INDEX IF NOT EXISTS sample_tags_tag ON sample_tags(tag_id, sample_id);"
            "CREATE TABLE IF NOT EXISTS recent_tags ("
            "tag_id INTEGER PRIMARY KEY REFERENCES tags(id) ON DELETE CASCADE,"
            "used_at INTEGER NOT NULL, seq INTEGER NOT NULL) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS tag_usage ("
            "tag_id INTEGER PRIMARY KEY REFERENCES tags(id) ON DELETE CASCADE,"
            "use_count INTEGER NOT NULL DEFAULT 0, last_used_at INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS duplicates (sample_id INTEGER PRIMARY KEY REFERENCES samples(id) ON DELETE CASCADE,"
            "representative_id INTEGER NOT NULL, group_hash TEXT NOT NULL, group_size INTEGER NOT NULL,"
            "is_representative INTEGER NOT NULL DEFAULT 0);"
            "CREATE INDEX IF NOT EXISTS duplicates_hash ON duplicates(group_hash);"
            "CREATE INDEX IF NOT EXISTS duplicates_rep ON duplicates(representative_id);"
            "CREATE TABLE IF NOT EXISTS smart_candidates ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "field TEXT NOT NULL, source TEXT NOT NULL, status TEXT NOT NULL,"
            "detail TEXT NOT NULL DEFAULT '', text_value TEXT NOT NULL DEFAULT '',"
            "numeric_value REAL NOT NULL DEFAULT 0, aux_value REAL NOT NULL DEFAULT 0,"
            "extractor_id TEXT NOT NULL DEFAULT '', extractor_version INTEGER NOT NULL DEFAULT 0,"
            "raw_value TEXT NOT NULL DEFAULT '', input_kind TEXT NOT NULL DEFAULT '',"
            "input_path TEXT NOT NULL DEFAULT '', fingerprint TEXT NOT NULL DEFAULT '',"
            "limitation TEXT NOT NULL DEFAULT '', variable_tempo INTEGER NOT NULL DEFAULT 0,"
            "extracted_at INTEGER NOT NULL DEFAULT 0,"
            "PRIMARY KEY(sample_id, field, source, detail)) WITHOUT ROWID;"
            "CREATE INDEX IF NOT EXISTS smart_candidates_field ON smart_candidates(field, numeric_value);"
            "CREATE TABLE IF NOT EXISTS smart_results ("
            "sample_id INTEGER PRIMARY KEY REFERENCES samples(id) ON DELETE CASCADE,"
            "type TEXT NOT NULL DEFAULT '', structure TEXT NOT NULL DEFAULT '',"
            "genre TEXT NOT NULL DEFAULT '',"
            "bpm REAL NOT NULL DEFAULT 0, has_bpm INTEGER NOT NULL DEFAULT 0,"
            "key_tonic INTEGER NOT NULL DEFAULT -1, key_mode TEXT NOT NULL DEFAULT '',"
            "root_note INTEGER NOT NULL DEFAULT -1,"
            "type_state TEXT NOT NULL DEFAULT 'unknown', structure_state TEXT NOT NULL DEFAULT 'unknown',"
            "genre_state TEXT NOT NULL DEFAULT 'unknown',"
            "bpm_state TEXT NOT NULL DEFAULT 'unknown', key_state TEXT NOT NULL DEFAULT 'unknown',"
            "root_state TEXT NOT NULL DEFAULT 'unknown',"
            "pitch_midi INTEGER NOT NULL DEFAULT -1, pitch_cents REAL NOT NULL DEFAULT 0,"
            "pitch_state TEXT NOT NULL DEFAULT 'unknown',"
            "type_source TEXT NOT NULL DEFAULT '', structure_source TEXT NOT NULL DEFAULT '',"
            "genre_source TEXT NOT NULL DEFAULT '',"
            "bpm_source TEXT NOT NULL DEFAULT '', key_source TEXT NOT NULL DEFAULT '',"
            "pitch_source TEXT NOT NULL DEFAULT '', root_source TEXT NOT NULL DEFAULT '',"
            "type_override TEXT NOT NULL DEFAULT 'none', structure_override TEXT NOT NULL DEFAULT 'none',"
            "genre_override TEXT NOT NULL DEFAULT 'none',"
            "bpm_override TEXT NOT NULL DEFAULT 'none', key_override TEXT NOT NULL DEFAULT 'none',"
            "pitch_override TEXT NOT NULL DEFAULT 'none', root_override TEXT NOT NULL DEFAULT 'none',"
            "explanation TEXT NOT NULL DEFAULT '',"
            "revision INTEGER NOT NULL DEFAULT 0, generation INTEGER NOT NULL DEFAULT 0,"
            "pipeline_state TEXT NOT NULL DEFAULT 'not_analyzed',"
            "extractor_version INTEGER NOT NULL DEFAULT 0, resolver_version INTEGER NOT NULL DEFAULT 0,"
            "dsp_version INTEGER NOT NULL DEFAULT 0, analyzed_at INTEGER NOT NULL DEFAULT 0,"
            "error_code TEXT NOT NULL DEFAULT '', error_detail TEXT NOT NULL DEFAULT '',"
            "updated_at INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS smart_overrides ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "field TEXT NOT NULL, cleared INTEGER NOT NULL DEFAULT 0,"
            "not_applicable INTEGER NOT NULL DEFAULT 0,"
            "text_value TEXT NOT NULL DEFAULT '', numeric_value REAL NOT NULL DEFAULT 0,"
            "aux_value REAL NOT NULL DEFAULT 0, aux_text TEXT NOT NULL DEFAULT '',"
            "updated_at INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(sample_id, field)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS smart_inputs ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "kind TEXT NOT NULL, path TEXT NOT NULL, size INTEGER NOT NULL DEFAULT 0,"
            "modified INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(sample_id, kind, path)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS smart_extractions ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "source TEXT NOT NULL, extractor_version INTEGER NOT NULL DEFAULT 0,"
            "status TEXT NOT NULL DEFAULT '', error TEXT NOT NULL DEFAULT '',"
            "updated_at INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(sample_id, source)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS smart_failures ("
            "sample_id INTEGER PRIMARY KEY REFERENCES samples(id) ON DELETE CASCADE,"
            "code TEXT NOT NULL DEFAULT '', message TEXT NOT NULL DEFAULT '',"
            "attempts INTEGER NOT NULL DEFAULT 0, updated_at INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS smart_meta ("
            "key TEXT PRIMARY KEY, value INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS ignored_paths ("
            "path TEXT PRIMARY KEY, is_folder INTEGER NOT NULL DEFAULT 0,"
            "created_at INTEGER NOT NULL DEFAULT 0);"
            "CREATE TABLE IF NOT EXISTS disc_index ("
            "image_path TEXT PRIMARY KEY, image_size INTEGER NOT NULL DEFAULT 0,"
            "image_modified INTEGER NOT NULL DEFAULT 0, entry_count INTEGER NOT NULL DEFAULT 0,"
            "indexed_at INTEGER NOT NULL DEFAULT 0);"
            "CREATE TABLE IF NOT EXISTS stereo_pairs ("
            "sample_id INTEGER PRIMARY KEY REFERENCES samples(id) ON DELETE CASCADE,"
            "representative_id INTEGER NOT NULL, partner_id INTEGER NOT NULL,"
            "is_representative INTEGER NOT NULL DEFAULT 0);"
            "CREATE INDEX IF NOT EXISTS stereo_pairs_rep ON stereo_pairs(representative_id);"
            "CREATE TABLE IF NOT EXISTS custom_types ("
            "name TEXT PRIMARY KEY NOT NULL COLLATE NOCASE, created_at INTEGER NOT NULL);"
            "CREATE TABLE IF NOT EXISTS custom_genres ("
            "name_key TEXT PRIMARY KEY NOT NULL, name TEXT NOT NULL, created_at INTEGER NOT NULL);"
            "CREATE TABLE IF NOT EXISTS ml_feedback_samples ("
            "sample_id INTEGER PRIMARY KEY REFERENCES samples(id) ON DELETE CASCADE, file_hash TEXT NOT NULL,"
            "target_type TEXT NOT NULL COLLATE NOCASE, tags TEXT NOT NULL DEFAULT '',"
            "features BLOB NOT NULL, updated_at INTEGER NOT NULL,"
            "contribution_id TEXT NOT NULL DEFAULT '', origin TEXT NOT NULL DEFAULT 'legacy',"
            "tag_history_schema INTEGER NOT NULL DEFAULT 0);"
            "CREATE TABLE IF NOT EXISTS ml_tag_evidence ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "tag_id INTEGER NOT NULL REFERENCES tags(id) ON DELETE CASCADE,"
            "source TEXT NOT NULL DEFAULT 'user', updated_at INTEGER NOT NULL DEFAULT 0,"
            "PRIMARY KEY(sample_id, tag_id)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS ml_tag_suppressions ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "tag_id INTEGER NOT NULL REFERENCES tags(id) ON DELETE CASCADE,"
            "created_at INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(sample_id, tag_id)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS ml_tag_label_suppressions ("
            "sample_id INTEGER NOT NULL REFERENCES samples(id) ON DELETE CASCADE,"
            "label TEXT NOT NULL COLLATE NOCASE,"
            "created_at INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(sample_id, label)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS contribution_state ("
            "key TEXT PRIMARY KEY, value INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID;");
        detail::exec(handle,
            "CREATE TABLE IF NOT EXISTS sample_vectors ("
            "sample_id INTEGER PRIMARY KEY REFERENCES samples(id) ON DELETE CASCADE,"
            "file_hash TEXT NOT NULL DEFAULT '',"
            "feature_version INTEGER NOT NULL DEFAULT 0,"
            "dimensions INTEGER NOT NULL DEFAULT 0,"
            "in_band_share REAL NOT NULL DEFAULT 0,"
            "vector BLOB NOT NULL,"
            "updated_at INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID;");
        detail::exec(handle,
            "CREATE TABLE IF NOT EXISTS smart_collections ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "name TEXT NOT NULL COLLATE NOCASE UNIQUE,"
            "filters TEXT NOT NULL DEFAULT '{}',"
            "created_at INTEGER NOT NULL DEFAULT 0,"
            "updated_at INTEGER NOT NULL DEFAULT 0);");
        bool hasSearchKey = false, hasStarred = false;
        {
            detail::Statement info(handle, "PRAGMA table_info(samples)");
            while (info.step()) if (info.text(1) == "search_key") hasSearchKey = true;
        }
        if (! hasSearchKey) detail::exec(handle, "ALTER TABLE samples ADD COLUMN search_key TEXT NOT NULL DEFAULT '';");
        {
            detail::Statement info(handle, "PRAGMA table_info(samples)");
            while (info.step()) if (info.text(1) == "starred") hasStarred = true;
        }
        if (! hasStarred) detail::exec(handle, "ALTER TABLE samples ADD COLUMN starred INTEGER NOT NULL DEFAULT 0;");
        detail::ensureColumn(handle, "samples", "compatibility", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "samples", "ignored", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "samples", "pair_key", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "pair_side", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "samples", "container_path", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "disc_entry", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "disc_parent", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "disc_partner", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "disc_path", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "is_link", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "samples", "ucs_category", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "samples", "ucs_checked", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "samples", "ucs_source", "INTEGER NOT NULL DEFAULT 0");
        detail::exec(handle,
            "CREATE INDEX IF NOT EXISTS samples_ucs ON samples((ucs_category=''),"
            " ucs_category COLLATE NOCASE, id);"
            "CREATE INDEX IF NOT EXISTS samples_ucs_value ON samples(ucs_category COLLATE NOCASE)"
            " WHERE ucs_category <> '';");
        detail::ensureColumn(handle, "samples", "created", "INTEGER NOT NULL DEFAULT 0");
        detail::exec(handle, "CREATE INDEX IF NOT EXISTS samples_container ON samples(container_path);");
        detail::exec(handle,
            "CREATE TABLE IF NOT EXISTS disc_index ("
            "image_path TEXT PRIMARY KEY, image_size INTEGER NOT NULL DEFAULT 0,"
            "image_modified INTEGER NOT NULL DEFAULT 0, entry_count INTEGER NOT NULL DEFAULT 0,"
            "indexed_at INTEGER NOT NULL DEFAULT 0);");
        detail::ensureColumn(handle, "smart_candidates", "aux_value", "REAL NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_candidates", "extractor_id", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_candidates", "extractor_version", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_candidates", "raw_value", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_candidates", "input_kind", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_candidates", "input_path", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_candidates", "fingerprint", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_candidates", "limitation", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_candidates", "variable_tempo", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_candidates", "extracted_at", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "pitch_midi", "INTEGER NOT NULL DEFAULT -1");
        detail::ensureColumn(handle, "smart_results", "pitch_cents", "REAL NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "pitch_state", "TEXT NOT NULL DEFAULT 'unknown'");
        detail::ensureColumn(handle, "smart_results", "type_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "structure_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "bpm_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "key_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "pitch_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "root_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "type_override", "TEXT NOT NULL DEFAULT 'none'");
        detail::ensureColumn(handle, "smart_results", "structure_override", "TEXT NOT NULL DEFAULT 'none'");
        detail::ensureColumn(handle, "smart_results", "bpm_override", "TEXT NOT NULL DEFAULT 'none'");
        detail::ensureColumn(handle, "smart_results", "key_override", "TEXT NOT NULL DEFAULT 'none'");
        detail::ensureColumn(handle, "smart_results", "pitch_override", "TEXT NOT NULL DEFAULT 'none'");
        detail::ensureColumn(handle, "smart_results", "root_override", "TEXT NOT NULL DEFAULT 'none'");
        detail::ensureColumn(handle, "smart_results", "revision", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "generation", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "pipeline_state", "TEXT NOT NULL DEFAULT 'not_analyzed'");
        detail::ensureColumn(handle, "smart_results", "extractor_version", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "dsp_version", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "analyzed_at", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_results", "error_code", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "error_detail", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_overrides", "not_applicable", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_overrides", "aux_value", "REAL NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "smart_overrides", "aux_text", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "ml_feedback_samples", "contribution_id", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "ml_feedback_samples", "origin", "TEXT NOT NULL DEFAULT 'legacy'");
        detail::ensureColumn(handle, "ml_feedback_samples", "tag_history_schema", "INTEGER NOT NULL DEFAULT 0");
        detail::ensureColumn(handle, "ml_feedback_samples", "feature_schema", "INTEGER NOT NULL DEFAULT 1");
        detail::ensureColumn(handle, "ml_feedback_samples", "features_v2", "BLOB");
        detail::ensureColumn(handle, "smart_results", "genre", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "genre_state", "TEXT NOT NULL DEFAULT 'unknown'");
        detail::ensureColumn(handle, "smart_results", "genre_source", "TEXT NOT NULL DEFAULT ''");
        detail::ensureColumn(handle, "smart_results", "genre_override", "TEXT NOT NULL DEFAULT 'none'");
        if (current < 19)
        {
            detail::Statement manual(handle,
                "SELECT DISTINCT text_value FROM smart_overrides WHERE field='genre'"
                " AND cleared=0 AND not_applicable=0 AND trim(text_value)<>'' ORDER BY updated_at,text_value");
            while (manual.step()) detail::rememberGenre(handle, manual.text(0));
        }
        detail::ensureColumn(handle, "samples", "eff_type", "TEXT");
        detail::ensureColumn(handle, "samples", "eff_bpm", "REAL");
        detail::ensureColumn(handle, "samples", "eff_key_tonic", "INTEGER");
        detail::ensureColumn(handle, "samples", "eff_key_mode", "TEXT");
        detail::ensureColumn(handle, "samples", "eff_genre", "TEXT");
        detail::ensureColumn(handle, "samples", "eff_structure", "TEXT");
        if (current < 18)
        {
            detail::exec(handle, ("UPDATE samples SET eff_type=" + detail::effectiveTypeSql()
                + ", eff_bpm=" + detail::effectiveBpmSql()
                + ", eff_key_tonic=" + detail::effectiveKeyTonicSql()
                + ", eff_key_mode=" + detail::effectiveKeyModeSql()
                + ", eff_genre=" + detail::effectiveGenreSql()
                + ", eff_structure=" + detail::effectiveStructureSql() + ";").toRawUTF8());
        }
        detail::exec(handle, "CREATE INDEX IF NOT EXISTS smart_results_pipeline"
                             " ON smart_results(pipeline_state, sample_id);");
        detail::exec(handle,
            "CREATE INDEX IF NOT EXISTS samples_eff_type ON samples((eff_type IS NULL),"
            " eff_type COLLATE NOCASE, id);"
            "CREATE INDEX IF NOT EXISTS samples_eff_bpm ON samples((eff_bpm IS NULL), eff_bpm, id);"
            "CREATE INDEX IF NOT EXISTS samples_eff_key ON samples((eff_key_tonic IS NULL),"
            " eff_key_tonic, eff_key_mode COLLATE NOCASE, id);"
            "CREATE INDEX IF NOT EXISTS samples_eff_genre ON samples((eff_genre IS NULL),"
            " eff_genre COLLATE NOCASE, id);"
            "CREATE INDEX IF NOT EXISTS samples_eff_structure ON samples(eff_structure, id);"
            "CREATE INDEX IF NOT EXISTS samples_format ON samples(format COLLATE NOCASE, id);"
            "CREATE INDEX IF NOT EXISTS samples_duration ON samples(duration, id);"
            "CREATE INDEX IF NOT EXISTS samples_rate ON samples(rate, id);"
            "CREATE INDEX IF NOT EXISTS samples_channels ON samples(channels, id);"
            "CREATE INDEX IF NOT EXISTS samples_size ON samples(size, id);"
            "CREATE INDEX IF NOT EXISTS samples_created ON samples((created<=0), created, id);"
            "CREATE INDEX IF NOT EXISTS samples_status ON samples(error COLLATE NOCASE, id);");
        detail::exec(handle, "CREATE INDEX IF NOT EXISTS samples_pair_key ON samples(pair_key) WHERE pair_key != '';");
        detail::exec(handle, "CREATE INDEX IF NOT EXISTS samples_ignored ON samples(ignored);");
        detail::exec(handle, "CREATE INDEX IF NOT EXISTS samples_starred ON samples(starred) WHERE starred = 1;");
        if (current >= 1 && current < 7)
            detail::exec(handle, "UPDATE smart_results SET pipeline_state='stale'"
                                 " WHERE pipeline_state='not_analyzed';");
        if (current >= 1 && current < 2) detail::exec(handle, "UPDATE samples SET version=1 WHERE version=2;");
        if (current < 3)
        {
            detail::Statement rows(handle, "SELECT id,name,path FROM samples WHERE id>? ORDER BY id LIMIT 2000");
            detail::Statement update(handle, "UPDATE samples SET search_key=? WHERE id=?");
            int64_t lastId = 0;
            for (;;)
            {
                rows.reset(); rows.integer(1, lastId);
                std::vector<std::pair<int64_t, juce::String>> batch;
                while (rows.step())
                    batch.emplace_back(rows.integer(0), detail::computeSearchKey(rows.text(1), rows.text(2)));
                if (batch.empty()) break;
                for (const auto& [id, key] : batch)
                {
                    update.reset(); update.text(1, key); update.integer(2, id); update.step();
                }
                lastId = batch.back().first;
            }
            detail::Statement tagCount(handle, "SELECT COUNT(*) FROM tags");
            if (tagCount.step() && tagCount.integer(0) == 0)
            {
                detail::Statement insert(handle, "INSERT OR IGNORE INTO tags(name,colour,builtin) VALUES(?,?,1)");
                for (const auto& tag : detail::standardTags)
                {
                    insert.reset(); insert.text(1, tag.name); insert.integer(2, (int64_t) tag.colour); insert.step();
                }
            }
        }
        if (current < 9)
        {
            detail::Statement insert(handle, "INSERT OR IGNORE INTO tags(name,colour,builtin) VALUES(?,?,1)");
            for (const auto& tag : detail::schema9Tags)
            {
                insert.reset(); insert.text(1, tag.name);
                insert.integer(2, (int64_t) tag.colour); insert.step();
            }
        }
        if (current < 23)
        {
            // Only seed the newly promoted label. Preserve personal colours and deleted older tags.
            for (const auto& tag : detail::standardTags)
                if (juce::String(tag.name) == "Synth")
                {
                    detail::Statement insert(handle, "INSERT OR IGNORE INTO tags(name,colour,builtin) VALUES(?,?,1)");
                    insert.text(1, tag.name);
                    insert.integer(2, (int64_t) tag.colour);
                    insert.step();
                }
        }
        if (current < 20)
        {
            detail::exec(handle,
                "INSERT OR IGNORE INTO tag_usage(tag_id,use_count,last_used_at)"
                " SELECT tag_id, MAX(1, seq), used_at FROM recent_tags;");
        }
        if (current < detail::schemaVersion || ! detail::hasMetaFlagLocked(handle, "contribution_ids_v1"))
        {
            detail::Statement missing(handle,
                "SELECT sample_id FROM ml_feedback_samples WHERE contribution_id='' LIMIT 500");
            detail::Statement assign(handle,
                "UPDATE ml_feedback_samples SET contribution_id=? WHERE sample_id=?");
            for (;;)
            {
                std::vector<int64_t> ids;
                missing.reset();
                while (missing.step()) ids.push_back(missing.integer(0));
                if (ids.empty()) break;
                for (const auto id : ids)
                {
                    assign.reset();
                    assign.text(1, juce::Uuid().toDashedString().toLowerCase());
                    assign.integer(2, id);
                    assign.step();
                }
            }
            detail::setMetaFlagLocked(handle, "contribution_ids_v1", 1);
        }
        if (current < 22)
        {
            detail::exec(handle,
                ("INSERT OR IGNORE INTO ml_tag_evidence(sample_id,tag_id,source,updated_at)"
                 " SELECT f.sample_id, st.tag_id, f.origin, f.updated_at"
                 " FROM ml_feedback_samples f JOIN sample_tags st ON st.sample_id=f.sample_id"
                 " WHERE f.origin IN ('user','approved') AND f.tag_history_schema >= "
                 + juce::String(detail::tagHistorySchemaVersion) + ";").toRawUTF8());
        }
        detail::clearInapplicableFieldValues(handle);
        // Reuse stored evidence once so category edits, filters and existing catalogs
        // all follow the same rules without re-reading audio or changing overrides.
        if (!detail::hasMetaFlagLocked(handle, "ucs_effect_fields_v1"))
        {
            std::vector<int64_t> effects;
            {
                detail::Statement rows(handle, "SELECT id,ucs_category FROM samples WHERE ucs_category<>''");
                while (rows.step())
                    if (isSoundDesignCategory(rows.text(1))) effects.push_back(rows.integer(0));
            }
            for (auto id : effects) detail::refreshCategoryEffectiveValues(handle, id);
            detail::setMetaFlagLocked(handle, "ucs_effect_fields_v1", 1);
        }
        detail::normaliseCatalogPaths(handle);
        detail::exec(handle,
            "CREATE VIRTUAL TABLE IF NOT EXISTS samples_fts USING fts5("
            "search_key, content='', contentless_delete=1, tokenize='trigram case_sensitive 1');");
        detail::Statement countRows(handle, "SELECT COUNT(*) FROM samples");
        const int64_t totalRows = countRows.step() ? countRows.integer(0) : 0;
        if (! detail::hasReadyEffStructureLocked(handle) && totalRows <= 5000)
        {
            if (totalRows > 0)
            {
                detail::exec(handle,
                    ("UPDATE samples SET eff_structure=" + detail::effectiveStructureSql() + ";").toRawUTF8());
            }
            detail::exec(handle,
                "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('eff_structure_v1',1);"
                "INSERT OR REPLACE INTO smart_meta(key,value)"
                " VALUES('eff_structure_last_id',COALESCE((SELECT MAX(id) FROM samples),0));");
        }
        if (! detail::hasReadySearchFtsLocked(handle) && totalRows <= 5000)
        {
            detail::exec(handle,
                "DELETE FROM samples_fts;"
                "INSERT INTO samples_fts(rowid,search_key) SELECT id,search_key FROM samples;"
                "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('search_fts_v1',1);"
                "INSERT OR REPLACE INTO smart_meta(key,value)"
                " VALUES('search_fts_last_id',COALESCE((SELECT MAX(id) FROM samples),0));");
        }
        detail::exec(handle, ("PRAGMA user_version=" + juce::String(detail::schemaVersion) + ";").toRawUTF8());
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

bool CatalogSchemaMigrator::isCatalog(const juce::File& file)
{
    if (! file.existsAsFile()) return false;
    sqlite3* handle = nullptr;
    if (sqlite3_open_v2(file.getFullPathName().toRawUTF8(), &handle, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
    {
        if (handle != nullptr) sqlite3_close(handle);
        return false;
    }
    bool catalog = false;
    sqlite3_stmt* statement = nullptr;
    constexpr auto sql = "SELECT (SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN ('samples','roots'))"
                         ", (SELECT user_version FROM pragma_user_version)";
    if (sqlite3_prepare_v2(handle, sql, -1, &statement, nullptr) == SQLITE_OK && sqlite3_step(statement) == SQLITE_ROW)
        catalog = sqlite3_column_int(statement, 0) == 2 && sqlite3_column_int(statement, 1) >= 1;
    if (statement != nullptr) sqlite3_finalize(statement);
    sqlite3_close(handle);
    return catalog;
}

void CatalogSchemaMigrator::backupTo(const juce::File& destination)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
   #if JUCE_MAC || JUCE_LINUX
    int moved = 0;
    if (sqlite3_file_control(detail::DatabaseAccess::handle(db), "main",
                             SQLITE_FCNTL_HAS_MOVED, &moved) != SQLITE_OK || moved)
        throw std::runtime_error("The catalog path no longer identifies the open database");
   #endif
    if (destination == db.file()) throw std::runtime_error("Backup destination must differ from the live database");
    if (destination.existsAsFile()) throw std::runtime_error("Backup destination already exists");
    if (! destination.getParentDirectory().createDirectory()) throw std::runtime_error("Cannot create backup directory");
    detail::backupDatabase(detail::DatabaseAccess::handle(db), destination);
}

} // namespace sonicator
