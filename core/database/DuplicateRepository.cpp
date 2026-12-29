#include "DuplicateRepository.h"
#include "CatalogDbInternal.h"
#include "SqliteHelpers.h"
#include "core/audio/StereoPair.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace sonicator {
namespace {

struct DuplicateCandidate
{
    int64_t id = 0;
    bool starred = false;
    bool missing = false;
    bool failed = false;
    int pathLength = 0;
};

void writeDuplicateGroupLocked(detail::Statement& select, detail::Statement& insert,
                               const juce::String& hash, detail::Statement* delIfSingle = nullptr)
{
    select.reset();
    select.text(1, hash);
    std::vector<DuplicateCandidate> members;
    while (select.step())
    {
        members.push_back({ select.integer(0), select.integer(2) != 0, select.integer(3) != 0,
                            ! select.text(4).isEmpty(), select.text(1).length() });
    }
    if (members.size() < 2)
    {
        if (delIfSingle != nullptr)
        {
            delIfSingle->reset();
            delIfSingle->text(1, hash);
            delIfSingle->step();
        }
        return;
    }
    const auto better = [](const DuplicateCandidate& a, const DuplicateCandidate& b)
    {
        if (a.starred != b.starred) return a.starred;
        if (a.missing != b.missing) return ! a.missing;
        if (a.failed != b.failed) return ! a.failed;
        if (a.pathLength != b.pathLength) return a.pathLength < b.pathLength;
        return a.id < b.id;
    };
    const auto representative = std::min_element(members.begin(), members.end(), better);
    const auto groupSize = (int) members.size();
    for (const auto& member : members)
    {
        insert.reset();
        insert.integer(1, member.id);
        insert.integer(2, representative->id);
        insert.text(3, hash);
        insert.integer(4, groupSize);
        insert.integer(5, member.id == representative->id ? 1 : 0);
        insert.step();
    }
}

} // namespace

void DuplicateRepository::updateDuplicateRepresentativesLocked(sqlite3* handle,
                                                               const std::vector<int64_t>& sampleIds)
{
    if (sampleIds.empty()) return;
    std::set<juce::String> affectedHashes;
    detail::Statement hashStmt(handle, "SELECT group_hash FROM duplicates WHERE sample_id=?");
    for (auto id : sampleIds)
    {
        hashStmt.integer(1, id);
        if (hashStmt.step())
        {
            auto h = hashStmt.text(0);
            if (h.isNotEmpty()) affectedHashes.insert(h);
        }
        hashStmt.reset();
    }
    if (affectedHashes.empty()) return;

    detail::Statement select(handle,
        "SELECT id,path,starred,missing,error FROM samples INDEXED BY samples_hash WHERE hash=? AND ignored=0"
        " AND id NOT IN (SELECT sample_id FROM stereo_pairs WHERE is_representative=0)");
    detail::Statement insert(handle,
        "INSERT OR REPLACE INTO duplicates(sample_id,representative_id,group_hash,group_size,is_representative)"
        " VALUES(?,?,?,?,?)");
    detail::Statement del(handle, "DELETE FROM duplicates WHERE group_hash=?");

    for (const auto& hash : affectedHashes)
        writeDuplicateGroupLocked(select, insert, hash, &del);
}

void DuplicateRepository::updateDuplicateRepresentative(int64_t sampleId)
{
    updateDuplicateRepresentatives({ sampleId });
}

void DuplicateRepository::updateDuplicateRepresentatives(const std::vector<int64_t>& sampleIds)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        updateDuplicateRepresentativesLocked(handle, sampleIds);
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

bool DuplicateRepository::refreshDuplicates(const std::function<bool()>& cancel)
{
    const auto cancelled = [&cancel] { return cancel && cancel(); };
    if (cancelled()) return false;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    const auto rollback = [handle] { detail::exec(handle, "ROLLBACK;"); };
    try
    {
        {
            bool pairKeysReady = false;
            {
                detail::Statement marker(handle,
                    "SELECT value FROM smart_meta WHERE key='pair_keys_v2'");
                pairKeysReady = marker.step() && marker.integer(0) != 0;
            }
            if (! pairKeysReady)
            {
                detail::Statement select(handle,
                    "SELECT id,name,path,channels,rate FROM samples"
                    " WHERE pair_key='' AND channels=1 AND rate>0 AND ("
                    " lower(name) LIKE '%-l.%' OR lower(name) LIKE '%-r.%'"
                    " OR lower(name) LIKE '%_l.%' OR lower(name) LIKE '%_r.%'"
                    " OR lower(name) LIKE '%.l.%' OR lower(name) LIKE '%.r.%'"
                    " OR lower(name) LIKE '% l.%' OR lower(name) LIKE '% r.%'"
                    " OR lower(name) LIKE '%l.%' OR lower(name) LIKE '%r.%'"
                    " OR lower(name) LIKE '%left.%' OR lower(name) LIKE '%right.%')");
                detail::Statement update(handle,
                    "UPDATE samples SET pair_key=?,pair_side=? WHERE id=?");
                while (select.step())
                {
                    SampleRecord probe;
                    probe.fileName = select.text(1);
                    probe.filePath = select.text(2);
                    probe.numChannels = (int) select.integer(3);
                    probe.sampleRate = select.real(4);
                    const auto [key, side] = detail::makePairKey(probe);
                    if (key.isEmpty()) continue;
                    update.reset(); update.text(1, key); update.integer(2, side);
                    update.integer(3, select.integer(0)); update.step();
                }
                detail::exec(handle,
                    "INSERT OR REPLACE INTO smart_meta(key,value) VALUES('pair_keys_v2',1);");
            }
        }
        detail::exec(handle, "DELETE FROM stereo_pairs;");
        constexpr auto stereoPairSql =
            "INSERT OR IGNORE INTO stereo_pairs(sample_id,representative_id,partner_id,is_representative) "
            "SELECT l.id,l.id,r.id,1 FROM samples l INDEXED BY samples_pair_key"
            " JOIN samples r INDEXED BY samples_pair_key ON r.pair_key=l.pair_key "
            "WHERE l.pair_key<>'' AND r.pair_key<>'' AND l.pair_side=-1 AND r.pair_side=1"
            " AND l.channels=1 AND r.channels=1 AND l.rate=r.rate AND l.duration>0"
            " AND abs(l.duration-r.duration)<0.001 AND l.ignored=0 AND r.ignored=0"
            " AND l.missing=0 AND r.missing=0 "
            "UNION ALL "
            "SELECT r.id,l.id,r.id,0 FROM samples l INDEXED BY samples_pair_key"
            " JOIN samples r INDEXED BY samples_pair_key ON r.pair_key=l.pair_key "
            "WHERE l.pair_key<>'' AND r.pair_key<>'' AND l.pair_side=-1 AND r.pair_side=1"
            " AND l.channels=1 AND r.channels=1 AND l.rate=r.rate AND l.duration>0"
            " AND abs(l.duration-r.duration)<0.001 AND l.ignored=0 AND r.ignored=0"
            " AND l.missing=0 AND r.missing=0;";
        detail::exec(handle, stereoPairSql);
        // Pair remaining consecutive numbered mono stems such as "80 3312 04L.wav" / "80 3312 05R.wav".
        {
            struct SeqCandidate
            {
                int64_t id = 0;
                int side = 0;
                int seqNumber = -1;
                double duration = 0.0;
                bool paired = false;
            };
            std::map<juce::String, std::vector<SeqCandidate>> seqGroups;
            detail::Statement unpaired(handle,
                "SELECT s.id,s.name,s.path,s.rate,s.duration,s.pair_side FROM samples s"
                " WHERE s.pair_key<>'' AND s.pair_side IN (-1,1)"
                " AND s.channels=1 AND s.rate>0 AND s.duration>0"
                " AND s.ignored=0 AND s.missing=0"
                " AND NOT EXISTS (SELECT 1 FROM stereo_pairs sp WHERE sp.sample_id=s.id)");
            while (unpaired.step())
            {
                const auto name = unpaired.text(1);
                const auto path = unpaired.text(2);
                const auto rate = unpaired.real(3);
                const auto duration = unpaired.real(4);
                const auto side = (int) unpaired.integer(5);
                const auto parsed = parseStereoName(name);
                if (parsed.seqNumber < 0 || parsed.side != side) continue;
                const auto folder = detail::nativePath(detail::parentPath(path));
                const auto ext = name.fromLastOccurrenceOf(".", true, false).toLowerCase();
                const auto groupKey = folder + "\n" + ext + "\n" + parsed.seqPrefix.toLowerCase()
                                      + "\n" + juce::String(juce::roundToInt(rate));
                seqGroups[groupKey].push_back({ unpaired.integer(0), side, parsed.seqNumber, duration, false });
            }
            detail::Statement insertPair(handle,
                "INSERT OR IGNORE INTO stereo_pairs(sample_id,representative_id,partner_id,is_representative)"
                " VALUES(?,?,?,?)");
            for (auto& [key, group] : seqGroups)
            {
                if (group.size() < 2) continue;
                std::sort(group.begin(), group.end(), [](const SeqCandidate& a, const SeqCandidate& b) {
                    if (a.seqNumber != b.seqNumber) return a.seqNumber < b.seqNumber;
                    return a.id < b.id;
                });
                for (size_t i = 0; i < group.size(); ++i)
                {
                    if (group[i].paired || group[i].side != -1) continue;
                    for (size_t j = i + 1; j < group.size(); ++j)
                    {
                        if (group[j].seqNumber > group[i].seqNumber + 1) break;
                        if (group[j].paired || group[j].side != 1) continue;
                        if (group[j].seqNumber != group[i].seqNumber + 1) continue;
                        if (std::abs(group[i].duration - group[j].duration) >= 0.001) continue;
                        group[i].paired = true;
                        group[j].paired = true;
                        insertPair.reset();
                        insertPair.integer(1, group[i].id);
                        insertPair.integer(2, group[i].id);
                        insertPair.integer(3, group[j].id);
                        insertPair.integer(4, 1);
                        insertPair.step();
                        insertPair.reset();
                        insertPair.integer(1, group[j].id);
                        insertPair.integer(2, group[i].id);
                        insertPair.integer(3, group[j].id);
                        insertPair.integer(4, 0);
                        insertPair.step();
                        break;
                    }
                }
            }
        }
        detail::exec(handle, "DELETE FROM duplicates;");
        detail::Statement groups(handle,
            "SELECT hash FROM samples WHERE hash<>'' AND size>0 AND ignored=0"
            " AND NOT EXISTS (SELECT 1 FROM stereo_pairs sp"
            "                 WHERE sp.sample_id=samples.id AND sp.is_representative=0)"
            " GROUP BY hash HAVING COUNT(*)>1");
        std::vector<juce::String> hashes;
        while (groups.step()) hashes.push_back(groups.text(0));
        detail::Statement select(handle,
            "SELECT id,path,starred,missing,error FROM samples INDEXED BY samples_hash"
            " WHERE hash=? AND ignored=0"
            " AND NOT EXISTS (SELECT 1 FROM stereo_pairs sp"
            "                 WHERE sp.sample_id=samples.id AND sp.is_representative=0)");
        detail::Statement insert(handle,
            "INSERT OR REPLACE INTO duplicates(sample_id,representative_id,group_hash,group_size,is_representative)"
            " VALUES(?,?,?,?,?)");
        for (const auto& hash : hashes)
        {
            if (cancelled()) { rollback(); return false; }
            writeDuplicateGroupLocked(select, insert, hash);
        }
        detail::exec(handle, "DELETE FROM smart_meta WHERE key='scan_membership_changed'");
        detail::exec(handle, "COMMIT;");
        return true;
    }
    catch (...)
    {
        try { rollback(); } catch (...) {}
        throw;
    }
}

std::map<int64_t, int> DuplicateRepository::duplicateCounts(const std::vector<int64_t>& sampleIds) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    std::map<int64_t, int> out;
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < sampleIds.size(); start += chunkSize)
    {
        const size_t end = std::min(sampleIds.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        auto sql = "SELECT sample_id,group_size FROM duplicates WHERE sample_id IN (" + placeholders + ")";
        detail::Statement s(handle, sql.toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, sampleIds[i]);
        while (s.step()) out[s.integer(0)] = (int) s.integer(1);
    }
    return out;
}

std::optional<DuplicateRepository::DuplicateInfo> DuplicateRepository::duplicateInfo(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT d.group_size,d.representative_id,s.path FROM duplicates d"
        " JOIN samples s ON s.id=d.representative_id WHERE d.sample_id=?");
    s.integer(1, sampleId);
    if (! s.step()) return std::nullopt;
    return DuplicateInfo { (int) s.integer(0), s.integer(1), s.text(2) };
}

std::vector<SampleRecord> DuplicateRepository::duplicateMembers(int64_t sampleId) const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::Statement group(handle, "SELECT group_hash FROM duplicates WHERE sample_id=?");
    group.integer(1, sampleId);
    if (! group.step()) return {};
    const auto hash = group.text(0);
    auto sql = "SELECT " + juce::String(detail::sampleColumns) + " FROM samples WHERE hash=?"
        " ORDER BY missing ASC,starred DESC,length(path) ASC,id ASC";
    detail::Statement s(handle, sql.toRawUTF8());
    s.text(1, hash);
    std::vector<SampleRecord> out;
    while (s.step()) out.push_back(detail::readSampleRecord(s));
    return out;
}

std::vector<DuplicateRepository::DuplicateGroup> DuplicateRepository::duplicateGroups(int maxGroups) const
{
    std::vector<DuplicateGroup> out;
    if (maxGroups <= 0) return out;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT d.group_hash,s.id,s.path,s.size,s.missing FROM duplicates d"
        " JOIN samples s ON s.id=d.sample_id"
        " ORDER BY d.group_size DESC,d.group_hash,d.is_representative DESC,length(s.path),s.id");
    juce::String current;
    while (s.step())
    {
        const auto hash = s.text(0);
        if (hash != current)
        {
            if ((int) out.size() >= maxGroups) break;
            out.push_back({ hash, s.integer(3), {} });
            current = hash;
        }
        out.back().members.push_back({ s.integer(1), s.text(2), s.integer(3), s.integer(4) != 0 });
    }
    return out;
}

void DuplicateRepository::refreshDuplicateHashes(const juce::StringArray& hashes)
{
    if (hashes.isEmpty()) return;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        detail::Statement select(handle,
            "SELECT id,path,starred,missing,error FROM samples INDEXED BY samples_hash"
            " WHERE hash=? AND ignored=0"
            " AND NOT EXISTS (SELECT 1 FROM stereo_pairs sp"
            "                 WHERE sp.sample_id=samples.id AND sp.is_representative=0)");
        detail::Statement insert(handle,
            "INSERT OR REPLACE INTO duplicates(sample_id,representative_id,group_hash,group_size,is_representative)"
            " VALUES(?,?,?,?,?)");
        detail::Statement del(handle, "DELETE FROM duplicates WHERE group_hash=?");
        for (const auto& hash : hashes)
        {
            del.reset(); del.text(1, hash); del.step();
            writeDuplicateGroupLocked(select, insert, hash);
        }
        detail::exec(handle, "COMMIT;");
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        throw;
    }
}

std::map<int64_t, juce::String> DuplicateRepository::stereoPairPartners(const std::vector<int64_t>& ids) const
{
    std::map<int64_t, juce::String> out;
    if (ids.empty()) return out;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    constexpr size_t chunkSize = 400;
    for (size_t start = 0; start < ids.size(); start += chunkSize)
    {
        const size_t end = std::min(ids.size(), start + chunkSize);
        juce::String placeholders;
        for (size_t i = start; i < end; ++i) placeholders += (i == start ? "?" : ",?");
        detail::Statement s(handle,
            ("SELECT sp.representative_id,s.path FROM stereo_pairs sp"
             " JOIN samples s ON s.id=sp.partner_id"
             " WHERE sp.is_representative=1 AND sp.representative_id IN (" + placeholders + ")").toRawUTF8());
        int index = 1;
        for (size_t i = start; i < end; ++i) s.integer(index++, ids[i]);
        while (s.step()) out[s.integer(0)] = s.text(1);
    }
    return out;
}

} // namespace sonicator
