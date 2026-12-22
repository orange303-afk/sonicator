#include <catch2/catch_test_macros.hpp>
#include "ui/MainComponent.h"
#include "ui/preview/EditCommands.h"
#include "ui/preview/PreviewPanel.h"
#include "ui/settings/SettingsPanel.h"
#include "ui/shell/Motion.h"
#include "ui/settings/HotkeysPanel.h"
#include "ui/commands/ShortcutBindings.h"
#include "TestHelpers.h"

using namespace sonicator;

namespace
{
SettingsPanel* openEmbeddedSettings(MainComponent& app)
{
    juce::TextButton* button = nullptr;
    for (int i = 0; i < app.getNumChildComponents() && button == nullptr; ++i)
        if (auto* candidate = dynamic_cast<juce::TextButton*>(app.getChildComponent(i)))
            if (candidate->getButtonText() == "Settings") button = candidate;
    if (button == nullptr) return nullptr;
    button->onClick();
    auto* overlay = app.findChildWithID("settingsOverlay");
    if (overlay == nullptr) return nullptr;
    return dynamic_cast<SettingsPanel*>(findDescendantWithID(*overlay, "settingsPanel"));
}
}

TEST_CASE("Menu hints use the owning window's bindings and the destination view", "[settings][hotkeys][menus]")
{
    TestDirectory t;
    AppSettings settings;
   #if JUCE_WINDOWS
    auto& bindings = settings.shortcuts.windows.overrides;
   #else
    auto& bindings = settings.shortcuts.mac.overrides;
   #endif
    bindings["waveform.save"] = { ShortcutKey { 'j', true, false, false, false } };
    bindings["waveform.crop"] = {};
    bindings["preview.toggleSpectrum"] = { ShortcutKey { 'b', false, false, false, false } };
    bindings["library.batchProcess"] = { ShortcutKey { 'k', true, false, false, false } };
    bindings["folders.batchProcess"] = { ShortcutKey { 'p', true, false, false, false } };
    MainComponent first(t.dir.getChildFile("first.sqlite"), false, settings);
    auto* panel = dynamic_cast<PreviewPanel*>(first.findChildWithID("preview"));
    REQUIRE(panel);
    auto shortcut = [](PreviewPanel& preview, int id) -> juce::String
    {
        auto menu = preview.createWaveformMenu();
        juce::PopupMenu::MenuItemIterator rows(menu);
        while (rows.next())
            if (rows.getItem().itemID == id) return rows.getItem().shortcutKeyDescription;
        FAIL("Missing preview item " << id);
        return {};
    };
    const int save = findEditCommand(EditAction::save)->id;
    const auto original = editCommandShortcutText(EditAction::save);
    REQUIRE(original.isNotEmpty());
    {
        MainComponent second(t.dir.getChildFile("second.sqlite"), false);
        auto* other = dynamic_cast<PreviewPanel*>(second.findChildWithID("preview"));
        REQUIRE(other);
        CHECK(shortcut(*other, save) == original);
        CHECK(shortcut(*panel, save).containsIgnoreCase("j"));
        CHECK(shortcut(*panel, findEditCommand(EditAction::crop)->id).isEmpty());
        CHECK(shortcut(*other, 9002).containsIgnoreCase("v"));
    }
    CHECK(shortcut(*panel, save).containsIgnoreCase("j"));
    CHECK(shortcut(*panel, 9001).isEmpty());
    CHECK(shortcut(*panel, 9002).containsIgnoreCase("b"));
    panel->setSpectrumView(true, false);
    CHECK(shortcut(*panel, 9001).containsIgnoreCase("b"));
    CHECK(shortcut(*panel, 9002).isEmpty());
    CHECK(panel->menuShortcuts.text("library.batchProcess").containsIgnoreCase("k"));
    CHECK(panel->menuShortcuts.text("folders.batchProcess").containsIgnoreCase("p"));
}

TEST_CASE("Menu items reflect live overrides and preserve command state", "[settings][hotkeys][menus]")
{
    TestDirectory t;
    MainComponent app(t.dir.getChildFile("library.sqlite"), false);
    ShortcutProfile profile;
    MenuShortcuts hints(app.commandRegistry(), profile);
    for (auto id : {"library.roundTagMenu", "folders.roundTagMenu", "library.addLastTag",
                    "library.deleteFromDisk", "library.deletePermanently", "library.normalizeSelected"})
    {
        INFO(id);
        const auto* command = app.commandRegistry().find(id);
        REQUIRE(command);
        REQUIRE(hints.text(id).isNotEmpty());
        CHECK(hints.text(id) == formatShortcuts(command->defaults));
        profile.overrides[id] = {};
        CHECK(hints.text(id).isEmpty());
    }
    CHECK(hints.text("library.batchProcess").isEmpty());
    const std::vector<juce::KeyPress> keys { juce::KeyPress('k'), juce::KeyPress('p') };
    profile.overrides["library.batchProcess"] = storedKeysFromKeyPresses(keys);
    auto item = hints.item(9025, "Batch Processing...", "library.batchProcess", false);
    CHECK(item.itemID == 9025);
    CHECK_FALSE(item.isEnabled);
    CHECK(item.shortcutKeyDescription == formatShortcuts(keys));
    CHECK(hints.text("folders.batchProcess").isEmpty());
    profile.readable = false;
    CHECK(hints.text("library.batchProcess").isEmpty());
    CHECK(hints.text("not.registered").isEmpty());
}

TEST_CASE("Escape clears the selection and stops the transport", "[settings][regression]")
{
    TestDirectory t;
    AudioEngine engine(false);
    PreviewPanel preview(engine, t.dir.getChildFile("cache"));
    auto file = preview.loadFile(t.wave("escape.wav", 440, 2, 44100 * 2));
    REQUIRE(file);
    REQUIRE(engine.isPlaying());
    preview.selectRange(0.2, 0.4);
    REQUIRE(preview.selectedRange().valid());
    preview.stopAndClearSelection();
    REQUIRE_FALSE(engine.isPlaying());
    REQUIRE_FALSE(preview.selectedRange().valid());
}

TEST_CASE("The selected Settings section is remembered", "[settings][regression]")
{
    TestDirectory t;
    const auto settingsFile = t.dir.getChildFile("settings.json");
    const auto dbPath = t.dir.getChildFile("catalog.sqlite");
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
    }
    AudioEngine engine(false);
    MainComponent app(dbPath, false, {}, settingsFile, &engine, true);
    app.setSize(1400, 900);
    auto* panel = openEmbeddedSettings(app);
    REQUIRE(panel != nullptr);
    panel->selectSection(SettingsSection::hotkeys);
    AppSettings stored = SettingsStore(settingsFile).load();
    REQUIRE(stored.lastSettingsSection == "hotkeys");
    panel->selectSection(SettingsSection::about);
    REQUIRE(SettingsStore(settingsFile).load().lastSettingsSection == "about");
}

TEST_CASE("Leaving Hotkeys cancels a running capture", "[settings][regression]")
{
    CommandRegistry registry;
    CommandSpec spec;
    spec.id = "waveform.normalize";
    spec.name = "Normalize";
    spec.category = "Waveform edit";
    spec.scope = CommandScope::waveform;
    spec.defaults = { juce::KeyPress('n') };
    registry.add(spec, {}, [] {});
    SettingsPanel panel(AppSettings{}, juce::File("/tmp/catalog.sqlite"), false);
    panel.setCommandRegistry(&registry);
    panel.selectSection(SettingsSection::hotkeys);
    auto* hotkeys = dynamic_cast<HotkeysPanel*>(findDescendantWithID(panel, "hotkeysPanel"));
    REQUIRE(hotkeys != nullptr);
    hotkeys->selectCommandRow(0);
    hotkeys->beginCapture();
    REQUIRE(hotkeys->isCapturing());
    panel.selectSection(SettingsSection::general);
    panel.selectSection(SettingsSection::hotkeys);
    REQUIRE_FALSE(hotkeys->isCapturing());
}

TEST_CASE("A restored Audio page builds the embedded selector", "[settings][regression]")
{
    AppSettings settings;
    settings.lastSettingsSection = "audioMidi";
    SettingsPanel panel(settings, juce::File("/tmp/catalog.sqlite"), false);
    REQUIRE(panel.selectedSection() == SettingsSection::audioMidi);
    int built = 0;
    panel.setAudioSettingsFactory([&built]
    {
        ++built;
        auto component = std::make_unique<juce::Component>();
        component->setComponentID("settingsAudioPage");
        return component;
    });
    REQUIRE(built == 1);
    REQUIRE(findDescendantWithID(panel, "settingsAudioPage") != nullptr);
}

TEST_CASE("Reset layout stores the Favorites height too", "[settings][regression]")
{
    TestDirectory t;
    AppSettings settings;
    settings.favoritesPanelHeight = 333;
    settings.standaloneLayout.favoritesHeight = 333;
    const auto settingsFile = t.dir.getChildFile("settings.json");
    SettingsStore(settingsFile).save(settings);
    MainComponent app(t.dir.getChildFile("catalog.sqlite"), false, settings, settingsFile);
    app.setSize(1500, 900);
    app.resetLayout();
    const auto stored = SettingsStore(settingsFile).load();
    REQUIRE(stored.favoritesPanelHeight == defaultPanelLayout(1500).favoritesHeight);
    REQUIRE(stored.standaloneLayout.favoritesHeight == defaultPanelLayout(1500).favoritesHeight);
}

TEST_CASE("A conflicting stored binding is reported, not run twice", "[settings][regression]")
{
    CommandRegistry registry;
    CommandSpec waveform;
    waveform.id = "waveform.normalize";
    waveform.name = "Normalize";
    waveform.category = "Waveform edit";
    waveform.scope = CommandScope::waveform;
    waveform.defaults = { juce::KeyPress('n') };
    registry.add(waveform, {}, [] {});
    CommandSpec app;
    app.id = "app.quick";
    app.name = "Quick";
    app.category = "Application";
    app.scope = CommandScope::app;
    registry.add(app, {}, [] {});
    ShortcutProfile profile;
    profile.overrides["app.quick"] = { ShortcutKey { 'n', false, false, false, false } };
    juce::StringArray diagnostics;
    const auto safeProfile = sanitizedProfile(registry, profile, &diagnostics);
    REQUIRE_FALSE(diagnostics.isEmpty());
    CommandRouter router(registry, [&safeProfile] { return safeProfile; });
    CommandFocus focus;
    focus.panel = CommandScope::waveform;
    REQUIRE(router.resolve(juce::KeyPress('n'), focus) == "waveform.normalize");
    REQUIRE(router.resolve(juce::KeyPress('n'), CommandFocus { CommandScope::library }) != "app.quick");
}

TEST_CASE("Reduce motion is a stored General toggle that applies at once", "[settings][regression]")
{
    AppSettings settings;
    settings.reduceMotion = true;
    SettingsPanel panel(settings, juce::File("/tmp/catalog.sqlite"), false);
    panel.setSize(820, 640);
    panel.selectSection(SettingsSection::general);
    auto* toggle = dynamic_cast<juce::ToggleButton*>(findDescendantWithID(panel, "settingsReduceMotion"));
    REQUIRE(toggle != nullptr);
    REQUIRE(toggle->getToggleState());
    AppSettings received;
    panel.onSettingsChanged = [&received](AppSettings next) { received = next; };
    toggle->setToggleState(false, juce::sendNotificationSync);
    REQUIRE_FALSE(received.reduceMotion);
    REQUIRE_FALSE(motion::reduced);
    toggle->setToggleState(true, juce::sendNotificationSync);
    REQUIRE(received.reduceMotion);
    REQUIRE(motion::reduced);
    motion::apply(false);
}
