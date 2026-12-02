#include <catch2/catch_test_macros.hpp>
#include "core/database/SampleRepository.h"
#include "core/database/SearchSyntax.h"
#include "ui/library/SearchSyntaxCard.h"
#include "TestHelpers.h"
using namespace sonicator;
namespace {
int64_t addSample(SampleRepository& repo, const juce::String& name, const juce::String& format)
{
    SampleRecord r;
    r.filePath = "/lib/" + name; r.fileName = name; r.format = format; r.fileHash = name;
    return repo.upsert(r);
}
int count(SampleRepository& repo, const juce::String& text)
{
    LibraryFilter filter; filter.text = text;
    return repo.query(filter, 100, 0).total;
}
}
TEST_CASE("Search terms understand masks, formats, types and notes", "[search][syntax]")
{
    auto terms = parseSearchTerms("*.rx2 ext:wav type:pad pad key:Am Amin note:C4 C4 plain");
    REQUIRE(terms.size() == 9);
    REQUIRE(terms[0].kind == SearchKind::Glob);
    REQUIRE(terms[1].kind == SearchKind::Format);
    REQUIRE(terms[1].text == "wav");
    REQUIRE(terms[2].kind == SearchKind::TypeOnly);
    REQUIRE(terms[3].kind == SearchKind::TypeOrText);
    REQUIRE(terms[4].kind == SearchKind::KeyOnly);
    REQUIRE(terms[4].tonic == 9);
    REQUIRE(terms[4].mode == "minor");
    REQUIRE(terms[5].kind == SearchKind::KeyOrText);
    REQUIRE(terms[6].kind == SearchKind::NoteOnly);
    REQUIRE(terms[6].midi == 60);
    REQUIRE(terms[7].kind == SearchKind::KeyOrText);
    REQUIRE(terms[8].kind == SearchKind::Text);
    REQUIRE(globToLike("kick_*.rx2") == "kick\\_%.rx2");
}
TEST_CASE("Masks and formats filter the whole catalog", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search.sqlite"));
    SampleRepository repo(db); repo.createTables();
    addSample(repo, "a.rx2", "RX2");
    addSample(repo, "b.wav", "WAV");
    addSample(repo, "kick_01.wav", "WAV");
    addSample(repo, "kickX01.wav", "WAV");
    REQUIRE(count(repo, "*.rx2") == 1);
    REQUIRE(count(repo, "kick_*") == 1);
    REQUIRE(count(repo, "kick?01*") == 2); // masks apply to the complete file name
    REQUIRE(count(repo, "kick?01") == 0);
    REQUIRE(count(repo, "ext:wav") == 3);
    REQUIRE(count(repo, "format:rx2") == 1);
    REQUIRE(count(repo, "*.rex") == 0);
}
TEST_CASE("Type shorthand uses smart results and falls back to names", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-type.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto mystery = addSample(repo, "mystery.wav", "WAV");
    addSample(repo, "Pad C4.wav", "WAV");
    addSample(repo, "kick.wav", "WAV");
    SmartResult result; result.type = "pad"; result.typeState = SmartState::Resolved;
    repo.setSmartResult(mystery, result);
    REQUIRE(count(repo, "type:pad") == 1);
    REQUIRE(count(repo, "pad") == 2); // smart result plus the file name
}
TEST_CASE("Key and note shorthand read smart results", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-key.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto chord = addSample(repo, "chord.wav", "WAV");
    const auto bass = addSample(repo, "bass.wav", "WAV");
    const auto pad = addSample(repo, "mystery.pad", "WAV");
    const auto silent = addSample(repo, "silent.wav", "WAV");
    SmartResult chordResult; chordResult.keyTonic = 0; chordResult.keyMode = "minor";
    chordResult.keyState = SmartState::Resolved; repo.setSmartResult(chord, chordResult);
    SmartResult bassResult; bassResult.keyTonic = 9; bassResult.keyMode = "minor";
    bassResult.keyState = SmartState::Resolved; repo.setSmartResult(bass, bassResult);
    SmartResult padResult; padResult.rootNote = 60; padResult.rootState = SmartState::Resolved;
    repo.setSmartResult(pad, padResult);
    SmartResult silentResult; silentResult.rootNote = 60; silentResult.rootState = SmartState::Default;
    repo.setSmartResult(silent, silentResult);
    REQUIRE(count(repo, "key:Am") == 1);
    REQUIRE(count(repo, "key:Cmin") == 1);
    REQUIRE(count(repo, "Amin") == 1);       // smart key, not the file name
    REQUIRE(count(repo, "note:C4") == 1);    // default sampler roots are excluded
}
TEST_CASE("Literal percent and underscore never become SQL wildcards", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-literal.sqlite"));
    SampleRepository repo(db); repo.createTables();
    addSample(repo, "100%_kick.wav", "WAV");
    addSample(repo, "other.wav", "WAV");
    REQUIRE(count(repo, "100%") == 1);
    REQUIRE(count(repo, "kick_01") == 0);
    REQUIRE(count(repo, "foo:bar") == 0);
}
TEST_CASE("Manual overrides are the effective type and key in search", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-override.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto sample = addSample(repo, "mystery.wav", "WAV");
    SmartOverride type; type.textValue = "pad";
    repo.setSmartOverride(sample, SmartField::Type, type);
    SmartOverride key; key.textValue = "D minor";
    repo.setSmartOverride(sample, SmartField::Key, key);
    REQUIRE(count(repo, "type:pad") == 1);
    REQUIRE(count(repo, "key:Dm") == 1);
    REQUIRE(count(repo, "type:kick") == 0);
    SmartOverride unknownType; unknownType.cleared = true;
    repo.setSmartOverride(sample, SmartField::Type, unknownType);
    REQUIRE(count(repo, "type:pad") == 0);
}

TEST_CASE("Search terms parse quotes and negations correctly", "[search][syntax][advanced]")
{
    auto terms = parseSearchTerms("\"rimshot\" -909 -ext:wav \"deep house\" -\"snare drum\" -type:pad");
    REQUIRE(terms.size() == 6);

    REQUIRE(terms[0].kind == SearchKind::ExactWord);
    REQUIRE(terms[0].text == "rimshot");
    REQUIRE_FALSE(terms[0].negated);

    REQUIRE(terms[1].kind == SearchKind::Text);
    REQUIRE(terms[1].text == "909");
    REQUIRE(terms[1].negated);

    REQUIRE(terms[2].kind == SearchKind::Format);
    REQUIRE(terms[2].text == "wav");
    REQUIRE(terms[2].negated);

    REQUIRE(terms[3].kind == SearchKind::ExactPhrase);
    REQUIRE(terms[3].text == "deep house");
    REQUIRE_FALSE(terms[3].negated);

    REQUIRE(terms[4].kind == SearchKind::ExactPhrase);
    REQUIRE(terms[4].text == "snare drum");
    REQUIRE(terms[4].negated);

    REQUIRE(terms[5].kind == SearchKind::TypeOnly);
    REQUIRE(terms[5].text == "pad");
    REQUIRE(terms[5].negated);
}

TEST_CASE("Exact word in quotes and negations filter database queries", "[search][database][advanced]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-advanced.sqlite"));
    SampleRepository repo(db); repo.createTables();

    addSample(repo, "rimshot.wav", "WAV");
    addSample(repo, "snare_rimshot_01.wav", "WAV");
    addSample(repo, "rimshots.wav", "WAV");
    addSample(repo, "SD_01.wav", "WAV");
    addSample(repo, "909_kick.wav", "WAV");
    addSample(repo, "808_kick.wav", "WAV");

    // "rimshot" in quotes matches only the whole word rimshot, not rimshots or SD_01:
    REQUIRE(count(repo, "\"rimshot\"") == 2);

    // Bare rimshot substring matches rimshot, snare_rimshot_01, rimshots, but NOT unrelated SD_01:
    REQUIRE(count(repo, "rimshot") == 3);

    // Negation excludes matches:
    REQUIRE(count(repo, "-909") == 5);
    REQUIRE(count(repo, "kick -909") == 1);
    REQUIRE(count(repo, "kick -808") == 1);

    // Negated format:
    REQUIRE(count(repo, "-ext:wav") == 0);
}

TEST_CASE("Search terms read tags, names, stars, ranges and alternation", "[search][syntax][advanced]")
{
    auto terms = parseSearchTerms(
        "tag:909,rim -tag:loop name:kick star:yes bpm:120-130 bpm:>128 dur:<2 dur:500ms "
        "size:>10mb rate:44.1khz ch:1 kick|snare -snare|clap");
    REQUIRE(terms.size() == 13);

    REQUIRE(terms[0].kind == SearchKind::TagOnly);
    REQUIRE(terms[0].values.size() == 2);
    REQUIRE(terms[0].values[0] == "909");
    REQUIRE(terms[0].values[1] == "rim");
    REQUIRE_FALSE(terms[0].negated);

    REQUIRE(terms[1].kind == SearchKind::TagOnly);
    REQUIRE(terms[1].negated);
    REQUIRE(terms[1].text == "loop");

    REQUIRE(terms[2].kind == SearchKind::NameOnly);
    REQUIRE(terms[2].text == "kick");

    REQUIRE(terms[3].kind == SearchKind::Starred);
    REQUIRE(terms[3].text == "1");

    REQUIRE(terms[4].kind == SearchKind::Compare);
    REQUIRE(terms[4].numberField == "bpm");
    REQUIRE(terms[4].hasMinimum);
    REQUIRE(terms[4].hasMaximum);
    REQUIRE(terms[4].minimum == 120.0);
    REQUIRE(terms[4].maximum == 130.0);

    // An open comparison leaves one end unset.
    REQUIRE(terms[5].kind == SearchKind::Compare);
    REQUIRE(terms[5].hasMinimum);
    REQUIRE_FALSE(terms[5].hasMaximum);
    REQUIRE(terms[5].minimum == 128.0);

    REQUIRE(terms[6].numberField == "duration");
    REQUIRE_FALSE(terms[6].hasMinimum);
    REQUIRE(terms[6].maximum == 2.0);

    // A unit suffix is read the way it is quoted: 500 ms is half a second.
    REQUIRE(terms[7].numberField == "duration");
    REQUIRE(terms[7].minimum == 0.5);
    REQUIRE(terms[7].maximum == 0.5);

    // A bare size is megabytes, so it agrees with the ">10mb" spelling of the same query.
    REQUIRE(terms[8].numberField == "size");
    REQUIRE(terms[8].minimum == 10.0 * 1024.0 * 1024.0);

    REQUIRE(terms[9].numberField == "rate");
    REQUIRE(terms[9].minimum == 44100.0);

    REQUIRE(terms[10].numberField == "channels");
    REQUIRE(terms[10].minimum == 1.0);
    REQUIRE(terms[10].maximum == 1.0);

    REQUIRE(terms[11].kind == SearchKind::AnyOf);
    REQUIRE(terms[11].values.size() == 2);
    REQUIRE(terms[11].values[0] == "kick");
    REQUIRE(terms[11].values[1] == "snare");
    REQUIRE_FALSE(terms[11].negated);

    REQUIRE(terms[12].kind == SearchKind::AnyOf);
    REQUIRE(terms[12].negated);

    // A numeric prefix with an unreadable value is a plain word, so it matches nothing rather than
    // everything; a single word with a bar is not an alternation.
    const auto broken = parseSearchTerms("bpm:fast kick|");
    REQUIRE(broken.size() == 2);
    REQUIRE(broken[0].kind == SearchKind::Text);
    REQUIRE(broken[0].text == "bpm:fast");
    REQUIRE(broken[1].kind == SearchKind::Text);
    REQUIRE(broken[1].text == "kick|");
}

TEST_CASE("Tag, name, star and numeric terms filter the catalog", "[search][database][advanced]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-terms.sqlite"));
    SampleRepository repo(db); repo.createTables();
    auto add = [&repo](const juce::String& name, const juce::String& path,
                       int64_t size, double duration)
    {
        SampleRecord r;
        r.filePath = path; r.fileName = name; r.format = "WAV"; r.fileHash = path;
        r.fileSize = size; r.duration = duration; r.sampleRate = 44100.0; r.numChannels = 2;
        return repo.upsert(r);
    };
    const auto nine = add("BD_909_kick.wav", "/lib/BD_909_kick.wav",
                          2 * 1024 * 1024, 0.4);
    const auto eight = add("BD_808_kick.wav", "/lib/BD_808_kick.wav",
                           12 * 1024 * 1024, 1.6);
    const auto snare = add("snare_909.wav", "/lib/kickfolder/snare_909.wav", 200 * 1024, 0.2);
    const auto kickTag = repo.createTag("Kick", 0xffe05a5a);
    const auto nineTag = repo.createTag("909", 0xff4f8fd0);
    const auto loopTag = repo.createTag("Loop", 0xff8fd06a);
    repo.assignTag({ nine, eight }, kickTag);
    repo.assignTag({ nine }, nineTag);
    repo.assignTag({ snare }, loopTag);
    // Tag names are folded in C++, not by SQLite's ASCII-only lower(), so a Cyrillic tag is found
    // by a lowercase query. juce::String(const char*) reads bytes as ASCII, so the literal goes
    // through fromUTF8 or every byte becomes a character of its own.
    const auto cyrillic = repo.createTag(
        juce::String::fromUTF8("\xD0\x91\xD0\xB8\xD1\x82\xD1\x8B"), 0xff7a6aea);
    repo.assignTag({ snare }, cyrillic);
    repo.setStarred({ nine }, true);
    SmartOverride tempo; tempo.numericValue = 124.0;
    repo.setSmartOverride(nine, SmartField::Bpm, tempo);

    REQUIRE(count(repo, "tag:kick") == 2);
    REQUIRE(count(repo, "-tag:kick") == 1);
    REQUIRE(count(repo, "tag:909") == 1);
    REQUIRE(count(repo, "tag:909,loop") == 2);
    const auto cyrQuery = "tag:" + juce::String::fromUTF8("\xD0\xB1\xD0\xB8\xD1\x82");
    REQUIRE(count(repo, cyrQuery) == 1);
    REQUIRE(count(repo, "-" + cyrQuery) == 2);

    // name: reads the file name only; the bare word also reads the folder path.
    REQUIRE(count(repo, "kickfolder") == 1);
    REQUIRE(count(repo, "name:kickfolder") == 0);
    REQUIRE(count(repo, "name:snare") == 1);

    REQUIRE(count(repo, "star:yes") == 1);
    REQUIRE(count(repo, "star:no") == 2);

    // The effective BPM carries the manual value, the same column the BPM sort reads.
    REQUIRE(count(repo, "bpm:124") == 1);
    REQUIRE(count(repo, "bpm:120-130") == 1);
    REQUIRE(count(repo, "bpm:>128") == 0);
    REQUIRE(count(repo, "bpm:<90") == 0);

    REQUIRE(count(repo, "dur:<1") == 2);
    REQUIRE(count(repo, "dur:1.5-2") == 1);
    REQUIRE(count(repo, "size:>5mb") == 1);
    REQUIRE(count(repo, "size:<1mb") == 1);
    REQUIRE(count(repo, "rate:44.1khz") == 3);
    REQUIRE(count(repo, "ch:2") == 3);

    REQUIRE(count(repo, "909|808") == 3);
    REQUIRE(count(repo, "kick|snare") == 3);
    // The bar is not an alternation inside a prefixed field: it stays a plain word.
    REQUIRE(count(repo, "tag:kick|loop") == 0);
}

TEST_CASE("The syntax card lists only forms the parser reads", "[search][syntax][ui]")
{
    // The card is the reference a person rests the pointer on, so every printed row has to be a real
    // query. A row that stopped being one would be a hint promising a syntax the field does not have.
    REQUIRE(SearchSyntaxCard::rows().size() >= 12);
    for (const auto& row : SearchSyntaxCard::rows())
    {
        const auto terms = parseSearchTerms(row.token);
        INFO("card row: " << row.token << " - " << row.meaning);
        REQUIRE(terms.size() == 1);
        if (terms[0].negated)
        {
            // "-909" is an ordinary word with a minus in front: exclusion, not a field.
            CHECK(terms[0].kind == SearchKind::Text);
            continue;
        }
        CHECK(terms[0].kind != SearchKind::Text);
    }
}
