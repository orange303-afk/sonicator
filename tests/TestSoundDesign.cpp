#include <catch2/catch_test_macros.hpp>
#include "core/database/SampleRepository.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/modules/ModuleRegistry.h"
#include "core/smart/SmartAnalysisService.h"
#include "core/ucs/UcsCatalog.h"
#include "core/ucs/UcsInference.h"
#include "core/ucs/UcsModel.h"
#include "ui/MainComponent.h"
#include "ui/library/FileListPanel.h"
#include "ui/settings/SettingsPanel.h"
#include "TestHelpers.h"
using namespace sonicator;
namespace {
int64_t addSample(SampleRepository& repo, const juce::String& name)
{
    SampleRecord r;
    r.filePath = "/sound/" + name; r.fileName = name; r.format = "WAV"; r.fileHash = name;
    return repo.upsert(r);
}
int count(const LibraryFilter& filter, SampleRepository& repo)
{
    return repo.query(filter, 100, 0).total;
}
}
TEST_CASE("The UCS table ships with the application", "[ucs][catalog]")
{
    const auto& catalog = ucs::Catalog::get();
    REQUIRE(catalog.entries().size() == 715);
    REQUIRE(catalog.categories().size() == 82);
    REQUIRE(catalog.contains("FEETHmn"));
    REQUIRE_FALSE(catalog.contains("FEETHMN")); // the published spelling is the identity
    REQUIRE(catalog.label("FOLYFeet") == "FOLEY / Feet");
    // An unknown CatID reads as itself instead of disappearing from a catalog written by a newer
    // vocabulary.
    REQUIRE(catalog.label("XYZFuture") == "XYZFuture");
    REQUIRE(catalog.label({}).isEmpty());
}
TEST_CASE("A category query resolves CatIDs, categories and subcategories", "[ucs][search]")
{
    const auto& catalog = ucs::Catalog::get();
    const auto footsteps = catalog.resolve("footsteps");
    REQUIRE(footsteps.size() >= 5);
    REQUIRE(footsteps.contains("FEETHmn"));
    // The whole category is what a browse means, and an exact CatID narrows to one entry.
    REQUIRE(catalog.resolve("FEETHmn").size() == 1);
    REQUIRE(catalog.resolve("weapons").size() > 3);
    REQUIRE(catalog.resolve("nothing-like-this").isEmpty());
    REQUIRE(catalog.resolve("  ").isEmpty());
}
TEST_CASE("Only a known CatID in the UCS position is read from a file name", "[ucs][filename]")
{
    REQUIRE(ucs::Catalog::catIdFromFileName("FEETHmn_Footsteps-Concrete_Orange_01.wav") == "FEETHmn");
    REQUIRE(ucs::Catalog::catIdFromFileName("FEETHmn.wav") == "FEETHmn");
    // A description that merely starts with the CatID, an ordinary name, and a name with a space
    // in the first field are not UCS names.
    REQUIRE(ucs::Catalog::catIdFromFileName("FEETHmn-Footsteps.wav").isEmpty());
    REQUIRE(ucs::Catalog::catIdFromFileName("kick_01.wav").isEmpty());
    REQUIRE(ucs::Catalog::catIdFromFileName("FEETHmn Footsteps_01.wav").isEmpty());
}
TEST_CASE("Categories persist and filter the whole catalog", "[ucs][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("ucs.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto a = addSample(repo, "a.wav");
    const auto b = addSample(repo, "b.wav");
    const auto c = addSample(repo, "c.wav");
    REQUIRE(repo.setUcsCategory({ a, b }, "FEETHmn", SampleRepository::UcsSource::manual).changed == 2);
    REQUIRE(repo.ucsCategory(a) == "FEETHmn");
    REQUIRE(repo.ucsSource(b) == 1);

    LibraryFilter byCategory;
    byCategory.categories = { "FEETHmn" };
    REQUIRE(count(byCategory, repo) == 2);
    REQUIRE(count([] { LibraryFilter f; f.text = "category:FEETHmn"; return f; }(), repo) == 2);
    // A category name and a subcategory name both resolve to their entries.
    REQUIRE(count([] { LibraryFilter f; f.text = "category:footsteps"; return f; }(), repo) == 2);
    REQUIRE(count([] { LibraryFilter f; f.text = "category:vehicles"; return f; }(), repo) == 0);
    // An unknown category matches nothing rather than everything.
    REQUIRE(count([] { LibraryFilter f; f.text = "category:nope"; return f; }(), repo) == 0);

    LibraryFilter sorted;
    sorted.sort = LibrarySort::Category; sorted.ascending = true;
    const auto page = repo.query(sorted, 100, 0);
    REQUIRE(page.total == 3);
    REQUIRE(page.samples.back().id == c); // an empty category sorts last

    // A rescan re-upserts the row; the category the person assigned stays.
    SampleRecord again;
    again.filePath = "/sound/a.wav"; again.fileName = "a.wav"; again.format = "WAV"; again.fileHash = "a2";
    repo.upsert(again);
    REQUIRE(repo.ucsCategory(a) == "FEETHmn");
}
TEST_CASE("A catalog without the Sound Design columns says so", "[ucs][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("no-ucs.sqlite"));
    SampleRepository repo(db);
    REQUIRE_FALSE(repo.hasUcsColumns());
    repo.createTables();
    REQUIRE(repo.hasUcsColumns());
}
TEST_CASE("A file-name import never overwrites a person's category", "[ucs][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("ucs-import.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto manual = addSample(repo, "manual.wav");
    const auto empty = addSample(repo, "empty.wav");
    const auto imported = addSample(repo, "imported.wav");
    REQUIRE(repo.setUcsCategory({ manual }, "FOLYFeet", SampleRepository::UcsSource::manual).changed == 1);
    REQUIRE(repo.setUcsCategory({ imported }, "FOLYProp", SampleRepository::UcsSource::fileName).changed == 1);

    const auto outcome = repo.setUcsCategory({ manual, empty, imported }, "FEETHmn",
                                             SampleRepository::UcsSource::fileName);
    REQUIRE(outcome.changed == 2);   // the empty row and the earlier import
    REQUIRE(outcome.skipped == 1);   // the person's own assignment
    REQUIRE(repo.ucsCategory(manual) == "FOLYFeet");
    REQUIRE(repo.ucsCategory(empty) == "FEETHmn");
    REQUIRE(repo.ucsCategory(imported) == "FEETHmn");

    // A deliberate clear is also a decision: a later import must leave it alone.
    REQUIRE(repo.setUcsCategory({ empty }, {}, SampleRepository::UcsSource::manualClear).changed == 1);
    REQUIRE(repo.ucsCategory(empty).isEmpty());
    REQUIRE(repo.setUcsCategory({ empty }, "FEETHmn", SampleRepository::UcsSource::fileName).changed == 0);
    REQUIRE(repo.ucsCategory(empty).isEmpty());
}
TEST_CASE("A pair import applies the same precedence per row", "[ucs][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("ucs-pairs.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto manual = addSample(repo, "manual.wav");
    const auto cleared = addSample(repo, "cleared.wav");
    const auto plain = addSample(repo, "plain.wav");
    repo.setUcsCategory({ manual }, "FOLYFeet", SampleRepository::UcsSource::manual);
    repo.setUcsCategory({ cleared }, {}, SampleRepository::UcsSource::manualClear);
    const auto outcome = repo.setUcsCategoryPairs(
        { { manual, "FEETHmn" }, { cleared, "FEETHmn" }, { plain, "WEAPGun" } },
        SampleRepository::UcsSource::fileName);
    REQUIRE(outcome.changed == 1);
    REQUIRE(outcome.skipped == 2);
    REQUIRE(repo.ucsCategory(manual) == "FOLYFeet");
    REQUIRE(repo.ucsCategory(cleared).isEmpty());
    REQUIRE(repo.ucsCategory(plain) == "WEAPGun");
    REQUIRE(repo.ucsSource(plain) == (int) SampleRepository::UcsSource::fileName);
}
TEST_CASE("The CATEGORY column follows the Sound Design module", "[ucs][ui]")
{
    TestDirectory t;
    AppSettings off;
    {
        MainComponent app(t.dir.getChildFile("off.sqlite"), false, off,
                          t.dir.getChildFile("off-settings.json"));
        app.setSize(1500, 900);
        auto* library = dynamic_cast<FileListPanel*>(findDescendantWithID(app, "library"));
        REQUIRE(library != nullptr);
        auto* table = dynamic_cast<juce::TableListBox*>(library->getChildComponent(0));
        REQUIRE(table != nullptr);
        REQUIRE(table->getHeader().getColumnName(16) == "CATEGORY");
        REQUIRE_FALSE(table->getHeader().isColumnVisible(16));
    }
    AppSettings on;
    on.soundDesignEnabled = true;
    {
        MainComponent app(t.dir.getChildFile("on.sqlite"), false, on,
                          t.dir.getChildFile("on-settings.json"));
        app.setSize(1500, 900);
        auto* library = dynamic_cast<FileListPanel*>(findDescendantWithID(app, "library"));
        REQUIRE(library != nullptr);
        auto* table = dynamic_cast<juce::TableListBox*>(library->getChildComponent(0));
        REQUIRE(table != nullptr);
        REQUIRE(table->getHeader().isColumnVisible(16));
    }
}
TEST_CASE("Settings lists the Sound Design module", "[ucs][settings][ui]")
{
    TestDirectory t;
    SettingsPanel panel(AppSettings{}, t.dir.getChildFile("catalog.sqlite"), false);
    auto* toggle = dynamic_cast<juce::ToggleButton*>(
        findDescendantWithID(panel, "settingsModule-sonicator.sound-design"));
    REQUIRE(toggle != nullptr);
    // Off by default: most libraries never need a sound-design vocabulary.
    REQUIRE_FALSE(toggle->getToggleState());
}
TEST_CASE("The Sound Design module is off until it is switched on", "[modules]"){
    AppSettings settings;
    REQUIRE_FALSE(modules::isEnabled(settings, modules::soundDesignId));
    modules::setEnabled(settings, modules::soundDesignId, true);
    REQUIRE(modules::isEnabled(settings, modules::soundDesignId));
    REQUIRE(modules::findModule(modules::soundDesignId) != nullptr);
    REQUIRE_FALSE(modules::isEnabled(settings, "unknown.module"));
}

TEST_CASE("A UCS name outranks the words around it", "[ucs][inference]")
{
    const auto code = ucs::inferCategory("D:/lib/FEETHmn_Footsteps-Concrete_01.wav");
    REQUIRE(code.catId == "FEETHmn");
    REQUIRE(code.strong);
    REQUIRE(code.confidence == 1.0);
}
TEST_CASE("A folder names the category and the name picks the subcategory", "[ucs][inference]")
{
    // The folder says FOOTSTEPS; the name only has to say what kind.
    REQUIRE(ucs::inferCategory("D:/lib/Footsteps/Concrete/walk_03.wav").catId == "FEETHmn");
    REQUIRE(ucs::inferCategory("D:/lib/Footsteps/Horse gallop 02.wav").catId == "FEETHors");
    // A category folder with no subcategory clue is an honest category-level answer, never an
    // arbitrary first row of the table.
    REQUIRE(ucs::inferCategory("D:/lib/Metal/Metal - Deep Hit.wav").catId == "METLMisc");
    REQUIRE(ucs::inferCategory("D:/lib/Drones/dark_drone_01.wav").catId == "DSGNDron");
    REQUIRE(ucs::inferCategory("D:/lib/99/Braam - Show Title.wav").catId == "DSGNBram");
    REQUIRE(ucs::inferCategory("D:/lib/Impacts/Impact - Deep Down.wav").catId == "DSGNImpt");
    REQUIRE(ucs::inferCategory("D:/lib/Sci-Fi/laser_blast.wav").catId == "SCIMisc");
}
TEST_CASE("An ambiguous name stays unclassified instead of guessing", "[ucs][inference]")
{
    // Two unrelated categories, each with one word, are not evidence for either.
    REQUIRE(ucs::inferCategory("D:/lib/door_SpaceShip_small_20.wav").catId.isEmpty());
    REQUIRE(ucs::inferCategory("D:/lib").catId.isEmpty());
    REQUIRE(ucs::inferCategory("").catId.isEmpty());
}
TEST_CASE("A non-musical category dismisses an automatic Type", "[ucs][inference]")
{
    ucs::Suggestion category; category.catId = "METLMisc"; category.strong = false;
    REQUIRE(categoryDismissesType(category, "user_adaptive"));
    ucs::Suggestion strong; strong.catId = "DSGNImpt"; strong.strong = true;
    REQUIRE(categoryDismissesType(strong, "user_adaptive"));
    REQUIRE(categoryDismissesType(strong, "filename"));
    // Container metadata and a person's override are not guesses and stay.
    REQUIRE_FALSE(categoryDismissesType(strong, "wav_smpl"));
    REQUIRE_FALSE(categoryDismissesType(strong, "override"));
    // A musical category keeps its musical type.
    ucs::Suggestion musical; musical.catId = "MUSCLoop"; musical.strong = true;
    REQUIRE_FALSE(categoryDismissesType(musical, "user_adaptive"));
}
TEST_CASE("An inferred category never replaces a person or a UCS file name", "[ucs][database][inference]")
{
    TestDirectory t; Database db(t.dir.getChildFile("precedence.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto a = addSample(repo, "a.wav");
    const auto b = addSample(repo, "b.wav");
    const auto c = addSample(repo, "c.wav");
    repo.setUcsCategory({ b }, "FEETHmn", SampleRepository::UcsSource::manual);
    repo.setUcsCategory({ c }, "DOORCreak", SampleRepository::UcsSource::fileName);
    const auto outcome = repo.setUcsCategoryPairs(
        { { a, "DSGNImpt" }, { b, "DSGNImpt" }, { c, "DSGNImpt" } },
        SampleRepository::UcsSource::inferred);
    REQUIRE(outcome.changed == 1);
    REQUIRE(repo.ucsCategory(a) == "DSGNImpt");
    REQUIRE(repo.ucsSource(a) == (int) SampleRepository::UcsSource::inferred);
    REQUIRE(repo.ucsCategory(b) == "FEETHmn");
    REQUIRE(repo.ucsCategory(c) == "DOORCreak");
    // A later inference may sharpen an earlier one.
    repo.setUcsCategoryPairs({ { a, "DSGNRise" } }, SampleRepository::UcsSource::inferred);
    REQUIRE(repo.ucsCategory(a) == "DSGNRise");
}
TEST_CASE("Smart metadata writes the inferred category only while the module is on",
          "[ucs][smart][inference]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("Sound").getChildFile("Footsteps").getChildFile("Concrete");
    folder.createDirectory();
    const auto file = folder.getChildFile("walk_03.wav");
    t.wave(file.getRelativePathFrom(t.dir), 220.0);
    Database db(t.dir.getChildFile("ucs-smart.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto id = repo.upsert(BasicAnalyzer().analyzeAndHash(file));

    SmartAnalysisService service(repo);
    REQUIRE(service.refreshSample(id));
    REQUIRE(repo.ucsCategory(id).isEmpty());   // off by default
    service.setCategoryInference(true);
    REQUIRE(service.refreshSample(id));
    REQUIRE(repo.ucsCategory(id) == "FEETHmn");
    REQUIRE(repo.ucsSource(id) == (int) SampleRepository::UcsSource::inferred);
    // A sound-design file is an effect, not an instrument: the Type reads FX and says where from.
    const auto result = repo.smartResult(id);
    REQUIRE(result.has_value());
    if (result.has_value())
    {
        REQUIRE(result->type == "FX");
        REQUIRE(result->typeSource == "ucs");
    }
}
TEST_CASE("The sound fills a name the words cannot place", "[ucs][model][inference]")
{
    // A deliberately simple head: one label, +1 on every feature, so a vector of ones is certain.
    auto list = [](const juce::String& value)
    {
        juce::StringArray items;
        for (int i = 0; i < 84; ++i) items.add(value);
        return items.joinIntoString(",");
    };
    const auto json = "{\"schema\":\"ucs_model.v1\",\"featureSchema\":2,\"dimensions\":84,"
                      "\"mu\":[" + list("0") + "],\"sd\":[" + list("1") + "],"
                      "\"labels\":[\"FEETHmn\"],\"W\":[[" + list("1") + "]],"
                      "\"b\":[0],\"threshold\":0.5}";
    auto& model = ucs::AudioModel::get();
    REQUIRE(model.load(json));
    const auto path = juce::File(SONICATOR_RESOURCE_DIR).getParentDirectory()
                          .getChildFile("ucs").getChildFile("ucs_model.json");
    REQUIRE(path.existsAsFile());
    const auto textOnly = ucs::inferCategory("D:/lib/mystery_01.wav");
    REQUIRE(textOnly.catId.isEmpty());
    const auto withSound = ucs::inferCategory("D:/lib/mystery_01.wav", std::vector<float>(84, 1.0f));
    REQUIRE(withSound.catId == "FEETHmn");
    REQUIRE(withSound.strong);
    // Strong text still wins: the path is the owner's own taxonomy, the sound only supports it.
    REQUIRE(ucs::inferCategory("D:/lib/Impacts/Impact - Deep Down.wav",
                               std::vector<float>(84, 1.0f)).catId == "DSGNImpt");
    // Restore the shipped artifact for the tests that follow.
    juce::String ignored;
    REQUIRE(model.load(path.loadFileAsString(), &ignored));
}
TEST_CASE("The shipped UCS model is a valid head over the table", "[ucs][model]")
{
    const auto path = juce::File(SONICATOR_RESOURCE_DIR).getParentDirectory()
                          .getChildFile("ucs").getChildFile("ucs_model.json");
    REQUIRE(path.existsAsFile());
    ucs::AudioModel model;
    juce::String error;
    REQUIRE(model.load(path.loadFileAsString(), &error));
    REQUIRE(error.isEmpty());
    REQUIRE(model.dimensions() == 84);
    REQUIRE(model.labelCount() >= 8);
    for (const auto& label : model.labelList())
        REQUIRE(ucs::Catalog::get().contains(label));
    // A vector of the right shape always yields a valid CatID or nothing; the value itself depends
    // on the artifact, not on the loader.
    if (const auto prediction = model.predict(std::vector<float>(84, 0.0f)))
        REQUIRE(ucs::Catalog::get().contains(prediction->catId));
    // A foreign or truncated document is refused as a whole.
    juce::String refusal;
    REQUIRE_FALSE(model.load("{\"schema\":\"other\"}", &refusal));
    REQUIRE_FALSE(refusal.isEmpty());
}