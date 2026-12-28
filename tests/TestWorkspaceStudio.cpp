#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdio>
#include "ui/MainComponent.h"
#if JUCE_WINDOWS
 #include <share.h>
#endif
#include "ui/ScanStatus.h"
#include "ui/analysis/AnalysisCard.h"
#include "ui/analysis/KeyBpmBlock.h"
#include "ui/library/FileListPanel.h"
#include "ui/library/SearchField.h"
#include "ui/library/SearchSyntaxCard.h"
#include "ui/preview/PreviewPanel.h"
#include "ui/split/SplitDialog.h"
#include "ui/extract/ExtractDialog.h"
#include "ui/tagging/AutoTagDialog.h"
#include "core/tagging/AutoTagService.h"
#include "core/database/SampleRepository.h"
#include "core/dsp/BasicAnalyzer.h"
#include "ui/shell/Theme.h"
#include "TestHelpers.h"

using namespace sonicator;

namespace
{
// Shared by every case in this file: the shell finds its buttons by text today, and the restyle
// keeps that text as the accessible name.
juce::Button* buttonWithText(juce::Component& parent, const juce::String& text)
{
    for (auto* child : parent.getChildren())
        if (auto* button = dynamic_cast<juce::Button*>(child))
            if (button->getButtonText() == text) return button;
    return nullptr;
}

juce::KeyPress permanentDeletionShortcut()
{
#if JUCE_MAC
    return { juce::KeyPress::backspaceKey, juce::ModifierKeys::shiftModifier, 0 };
#else
    return { juce::KeyPress::deleteKey, juce::ModifierKeys::shiftModifier, 0 };
#endif
}
}

TEST_CASE("The header keeps search and settings on the grid", "[ui][studio]")
{
    TestDirectory t;
    MainComponent app(t.dir.getChildFile("header.sqlite"), false);
    app.setSize(880, 580);
    app.resized();
    auto* search = dynamic_cast<SearchField*>(app.findChildWithID("search"));
    REQUIRE(search != nullptr);
    REQUIRE(search->getHeight() == 32);
    REQUIRE(search->leadingIcon() == ActionIcon::search);
    auto* settings = buttonWithText(app, "Settings");
    REQUIRE(settings != nullptr);
    REQUIRE(settings->getButtonText() == "Settings");
    REQUIRE(settings->getWidth() >= 80);
    REQUIRE(settings->getHeight() == studio::controlHeight);
    REQUIRE(settings->getRight() <= app.getWidth() - 8);
    REQUIRE(search->getRight() < settings->getX());
    REQUIRE(search->getWidth() >= 300);

    // The clear control sits in the field whether or not there is text, and it still clears.
    auto* clear = dynamic_cast<juce::TextButton*>(findDescendantWithID(*search, "clearSearch"));
    REQUIRE(clear != nullptr);
    REQUIRE(search->getText().isEmpty());
    REQUIRE(clear->isVisible());
    search->setText("kick", juce::sendNotificationSync);
    REQUIRE(clear->isVisible());
    clear->onClick();
    REQUIRE(search->getText().isEmpty());
}

TEST_CASE("Filter chips keep their state and the shorter hide-empty label", "[ui][studio]")
{
    TestDirectory t;
    MainComponent app(t.dir.getChildFile("chips.sqlite"), false);
    app.setSize(880, 580);
    app.resized();
    auto* hide = dynamic_cast<juce::ToggleButton*>(app.findChildWithID("hideEmpty"));
    REQUIRE(hide != nullptr);
    REQUIRE(hide->getButtonText() == "Hide empty");
    REQUIRE(hide->getTooltip().contains("unsupported"));
    REQUIRE(hide->getWidth() >= 100);
    auto* tags = buttonWithText(app, "Tags");
    REQUIRE(tags != nullptr);
    REQUIRE(tags->getWidth() >= 64);
    auto* next = buttonWithText(app, ">");
    REQUIRE(next != nullptr);
    REQUIRE(next->getWidth() == studio::iconButtonSize);
    // The row must still fit the 880 px window: the old fixed widths overflowed the library pane.
    auto* clear = buttonWithText(app, "Clear filters");
    REQUIRE(clear != nullptr);
    REQUIRE(clear->isVisible());
    REQUIRE(clear->getRight() <= app.getWidth() - 8);
}

TEST_CASE("A selected library row carries the accent stripe", "[ui][studio]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("rows.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    for (int i = 0; i < 4; ++i)
    {
        const auto name = "s" + juce::String(i) + ".wav";
        auto record = BasicAnalyzer().analyze(t.wave(name, 200.0 + 40.0 * i));
        record.fileName = name;
        repo.upsert(record);
    }
    FileListPanel panel;
    panel.setSamples(repo.page());
    panel.setSize(700, 400);
    panel.resized();
    juce::TableListBox* table = nullptr;
    for (auto* child : panel.getChildren())
        if (auto* found = dynamic_cast<juce::TableListBox*>(child)) table = found;
    REQUIRE(table != nullptr);
    REQUIRE(table->getRowHeight() == studio::tableRowHeight);
    table->selectRow(0, false);
    const auto image = panel.createComponentSnapshot(panel.getLocalBounds());
    const int y = table->getY() + table->getHeaderHeight() + table->getRowHeight() / 2;
    // The stripe is a filled 2 px rectangle on the row's left edge, so both its pixels are exact.
    REQUIRE(image.getPixelAt(table->getX(), y) == theme::accent);
    REQUIRE(image.getPixelAt(table->getX() + 1, y) == theme::accent);
    REQUIRE(image.getPixelAt(table->getX() + 20, y) != theme::accent);
}

TEST_CASE("The analysis card shows one tile per statistic", "[ui][studio]")
{
    AnalysisCard card;
    AnalysisContent content;
    content.title = "FINE_CRASH_01.wav";
    content.meta = "WAV · 2 ch · 48 kHz";
    content.stats = { { "2.184 s", "Length" }, { "48.0 kHz", "Rate" }, { "-0.3 dBFS", "Peak" } };
    content.notes = { "Shown copy is not the catalog representative." };
    card.setContent(content);
    card.setSize(270, 400);
    card.resized();
    REQUIRE(card.content().stats.size() == 3);
    REQUIRE(card.getNumChildComponents() == 6);   // title, meta, three tiles, one note
    REQUIRE(AnalysisCard::columnsFor(240) == 2);
    REQUIRE(AnalysisCard::columnsFor(200) == 1);
    // Two columns are shorter than one, which is the whole point of the grid.
    REQUIRE(card.preferredHeight(240) < card.preferredHeight(200));
}

TEST_CASE("A wrapped note grows to the lines it needs", "[ui][studio]")
{
    AnalysisCard card;
    AnalysisContent content;
    content.notes = { "Select a sample to inspect its measured audio features." };
    card.setContent(content);
    card.setSize(224, 300);
    card.resized();
    REQUIRE(card.getNumChildComponents() == 1);
    // One line would truncate this sentence at 224 px; it wraps to two.
    REQUIRE(card.getChildComponent(0)->getHeight()
            >= 2 * juce::roundToInt(studio::captionFont().getHeight()));
}

TEST_CASE("The analysis card keeps every note the old label printed", "[ui][studio]")
{
    AnalysisCard card;
    AnalysisContent content;
    content.title = "x.wav";
    content.notes = { "File is missing", "Inside image disc.iso" };
    card.setContent(content);
    card.setSize(270, 300);
    card.resized();
    REQUIRE(card.getNumChildComponents() == 3);   // title and both notes
}

TEST_CASE("Selecting a sample fills the analysis card and keeps its notes", "[ui][studio]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("analysis.sqlite");
    const auto good = t.wave("b_ok.wav", 440.0, 2);
    const auto broken = t.dir.getChildFile("a_broken.wav");
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto ok = BasicAnalyzer().analyze(good);
        ok.fileName = "b_ok.wav";
        repo.upsert(ok);
        auto bad = ok;
        bad.filePath = broken.getFullPathName();
        bad.fileName = "a_broken.wav";
        bad.missing = true;
        bad.error = "Not a supported format";
        repo.upsert(bad);
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("analysis-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    REQUIRE(library->getNumRows() == 2);
    auto* card = dynamic_cast<AnalysisCard*>(findDescendantWithID(app, "analysisDetails"));
    REQUIRE(card != nullptr);

    library->selectRows({ 0 });
    REQUIRE(card->content().title == "a_broken.wav");
    REQUIRE(card->content().notes.size() >= 2);
    juce::StringArray notes;
    for (const auto& note : card->content().notes) notes.add(note);
    REQUIRE(notes.contains("File is missing"));
    REQUIRE(notes.contains("Not a supported format"));

    library->selectRows({ 1 });
    REQUIRE(card->content().title == "b_ok.wav");
    REQUIRE(card->content().stats.size() >= 8);
    REQUIRE(card->content().tooltip.endsWith("b_ok.wav"));
}

TEST_CASE("Measure time to a browsable table during import", "[.][scan-ui-bench]")
{
    TestDirectory t;
    const auto source = t.wave("audio/probe.wav");
    const auto folder = source.getParentDirectory();
    for (int j = 1; j < 1024; ++j)
        REQUIRE(source.copyFileTo(folder.getChildFile("probe" + juce::String(j) + ".wav")));
    const auto catalog = t.dir.getChildFile("scan-ui.sqlite");
    AppSettings settings;
    settings.autoSmartAnalysis = false;
    MainComponent app(catalog, false, settings, t.dir.getChildFile("scan-ui-settings.json"));
    app.setSize(1200, 800);
    auto* list = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(list != nullptr);
    REQUIRE(list->getNumRows() == 0);
    const auto start = juce::Time::getMillisecondCounterHiRes();
    app.beginImport(folder);
    REQUIRE(pumpUntil([&] { return list->getNumRows() > 0; }, 10000));
    const auto first = juce::Time::getMillisecondCounterHiRes() - start;
    Database db(catalog);
    SampleRepository repo(db);
    const auto rows = repo.page(1024, 0);
    int pending = 0;
    for (const auto& row : rows)
        if (row.version == pendingAnalysisVersion) ++pending;
    std::printf("First table update %.1f ms, %d visible, %d pending in catalog\n",
                first, list->getNumRows(), pending);
    REQUIRE(pending > 0);
    app.searchLibrary("name:probe");
    REQUIRE(pumpUntil([&] { return list->getNumRows() == 1024; }, 10000));
}

TEST_CASE("The selected pending sample gains measurements without a row count change", "[ui][indexing][discovery]")
{
    TestDirectory t;
    const auto file = t.wave("audio/early.wav");
    const auto catalog = t.dir.getChildFile("discovery.sqlite");
    {
        Database db(catalog);
        SampleRepository repo(db);
        repo.createTables();
        SampleRecord row;
        row.fileName = file.getFileName();
        row.filePath = file.getFullPathName();
        row.format = "WAV";
        row.fileSize = file.getSize();
        row.dateModified = file.getLastModificationTime().toMilliseconds();
        REQUIRE(repo.publishDiscovered({row}) == 1);
    }
    AppSettings settings;
    settings.autoSmartAnalysis = false;
    MainComponent app(catalog, false, settings, t.dir.getChildFile("discovery-settings.json"));
    app.setSize(1200, 800);
    auto* list = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    auto* card = dynamic_cast<AnalysisCard*>(findDescendantWithID(app, "analysisDetails"));
    REQUIRE(list != nullptr);
    REQUIRE(card != nullptr);
    REQUIRE(list->getNumRows() == 1);
    list->selectRows({0});
    REQUIRE(card->content().meta.contains("pending"));
    CHECK(card->content().stats.empty());
    app.beginImport(file.getParentDirectory());
    REQUIRE(pumpUntil([&] { return card->content().stats.size() >= 8; }, 10000));
    CHECK(card->content().title == "early.wav");
    CHECK(list->getNumRows() == 1);
    CHECK(list->getSelectedRow() == 0);
}

TEST_CASE("Preview shows the format line and fits the 156 px panel", "[ui][studio]")
{
    TestDirectory t;
    AudioEngine engine(false);
    PreviewPanel panel(engine, t.dir);
    REQUIRE(panel.loadFile(t.wave("fmt.wav", 440.0, 2), false));
    panel.setSize(1100, 156);
    panel.resized();
    auto* format = dynamic_cast<juce::Label*>(panel.findChildWithID("previewFormat"));
    REQUIRE(format != nullptr);
    REQUIRE(format->getText().contains("WAV"));
    REQUIRE(format->getText().contains("44.1"));
    REQUIRE(format->getText().contains("Stereo"));
    auto* play = buttonWithText(panel, "Play");
    REQUIRE(play != nullptr);
    REQUIRE(play->getWidth() == studio::circleButtonSize);
    for (auto* child : panel.getChildren())
        if (child->isVisible())
            REQUIRE(child->getBottom() <= panel.getHeight());
}

TEST_CASE("The split dialog keeps its sliders and visible check boxes", "[ui][studio]")
{
    TestDirectory t;
    SplitDialog dialog({ t.wave("a.wav") }, AppSettings{}, [](SplitOptions) { return true; });
    dialog.setSize(520, 430);
    dialog.resized();
    juce::Label* title = nullptr;
    int sliders = 0, checks = 0;
    for (auto* child : dialog.getChildren())
    {
        if (auto* label = dynamic_cast<juce::Label*>(child))
            if (label->getText().startsWith("Split ")) title = label;
        if (auto* slider = dynamic_cast<juce::Slider*>(child))
        {
            ++sliders;
            REQUIRE(slider->getWidth() > 150);
            REQUIRE(slider->getTextBoxWidth() == 90);
        }
        if (auto* toggle = dynamic_cast<juce::ToggleButton*>(child))
        {
            ++checks;
            REQUIRE(toggle->getHeight() == 24);
        }
        REQUIRE(child->getBounds().getRight() <= dialog.getWidth());
        REQUIRE(child->getBottom() <= dialog.getHeight());
    }
    REQUIRE(sliders == 3);
    REQUIRE(checks == 3);
    REQUIRE(title != nullptr);
    REQUIRE(title->getX() == 20);
    REQUIRE(title->getY() == 20);
    // The folder field sits on the window background so its edge shows on the panel.
    bool sawField = false;
    for (auto* child : dialog.getChildren())
        if (auto* editor = dynamic_cast<juce::TextEditor*>(child))
        {
            sawField = true;
            REQUIRE(editor->findColour(juce::TextEditor::backgroundColourId) == theme::background);
        }
    REQUIRE(sawField);
}

TEST_CASE("Every dialog lays its content out from the shared surface", "[ui][studio]")
{
    TestDirectory t;
    ExtractDialog extract({ juce::File("/tmp/bank.sf2") }, AppSettings{},
                          [](ExtractOptions) { return true; });
    Database db(t.dir.getChildFile("auto.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    AutoTagService service(repo);
    AutoTagResult result;
    result.checked = 1;
    result.scope = "selected files";
    AutoTagDialog autoTag(std::move(result), service, [] {});
    struct Case { juce::Component* dialog; int width, height; };
    for (const auto& one : std::array<Case, 2> { Case { &extract, 560, 500 },
                                                 Case { &autoTag, 980, 620 } })
    {
        one.dialog->setSize(one.width, one.height);
        one.dialog->resized();
        for (auto* child : one.dialog->getChildren())
        {
            if (! child->isVisible()) continue;   // hidden controls keep their old bounds
            REQUIRE(child->getX() >= 20);
            REQUIRE(child->getY() >= 20);
            REQUIRE(child->getBounds().getRight() <= one.dialog->getWidth() - 20);
            REQUIRE(child->getBottom() <= one.dialog->getHeight() - 20);
        }
    }
}

TEST_CASE("The header keeps the search clear control in place", "[ui][studio]")
{
    TestDirectory t;
    MainComponent app(t.dir.getChildFile("clear.sqlite"), false);
    app.setSize(880, 580);
    app.resized();
    auto* search = dynamic_cast<SearchField*>(app.findChildWithID("search"));
    REQUIRE(search != nullptr);
    auto* clear = dynamic_cast<juce::Button*>(search->findChildWithID("clearSearch"));
    REQUIRE(clear != nullptr);
    // The owner wants the control always in place: a control that vanishes is one a user hunts.
    REQUIRE(clear->isVisible());
    // The history control is a second button in the same field, so it must not be mistaken for the
    // clear control, and it only appears once a search is recorded.
    REQUIRE(search->findChildWithID("searchHistory") != nullptr);
    const auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil(50); };
    search->setText("pad", true);
    pump();
    REQUIRE(clear->isVisible());
    clear->onClick();
    pump();
    REQUIRE(search->getText().isEmpty());
    REQUIRE(clear->isVisible());
}

TEST_CASE("A restored session shows its sample in the analysis card", "[ui][studio]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("restore.sqlite");
    const auto file = t.wave("restored.wav", 440.0, 1);
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto record = BasicAnalyzer().analyze(file);
        record.fileName = "restored.wav";
        repo.upsert(record);
        repo.addRoot(t.dir.getFullPathName());
    }
    AppSettings settings;
    settings.lastFolder = t.dir.getFullPathName();
    settings.lastSamplePath = file.getFullPathName();
    MainComponent app(dbPath, false, settings, t.dir.getChildFile("restore-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* card = dynamic_cast<AnalysisCard*>(findDescendantWithID(app, "analysisDetails"));
    REQUIRE(card != nullptr);
    REQUIRE(card->content().title == "restored.wav");
    REQUIRE(card->content().stats.size() >= 8);
}

TEST_CASE("Analysis notes are drawn in the muted colour", "[ui][studio]")
{
    theme::apply(ThemeMode::Dark);
    AnalysisCard card;
    AnalysisContent content;
    content.notes = { "File is missing" };
    card.setContent(content);
    card.setSize(240, 60);
    card.resized();
    const auto image = card.createComponentSnapshot(card.getLocalBounds());
    auto distance = [](juce::Colour a, juce::Colour b)
    {
        return std::abs((int) a.getRed() - (int) b.getRed())
             + std::abs((int) a.getGreen() - (int) b.getGreen())
             + std::abs((int) a.getBlue() - (int) b.getBlue());
    };
    // The card paints its own panel surface, so the stroke's core is the pixel furthest from it;
    // antialiased edges blend into the surface and would only dilute the measurement.
    int strongest = 0;
    juce::Colour ink = theme::panel;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto pixel = image.getPixelAt(x, y);
            if (pixel.getAlpha() < 100) continue;
            const auto fromPanel = distance(pixel, theme::panel);
            if (fromPanel > strongest) { strongest = fromPanel; ink = pixel; }
        }
    REQUIRE(strongest > 40);
    // The note's ink must be the muted token, not the default black of an unset colour. The strongest
    // pixel is still partly blended on Linux, where the stems are a single pixel wide and the font
    // leaves no fully covered pixel (49 from theme::muted there, 0-12 on macOS and Windows), so the
    // check compares the two distances instead of pinning one: an unset colour would sit at black.
    REQUIRE(distance(ink, theme::muted) * 3 < distance(ink, juce::Colours::black));
}

TEST_CASE("The analysis meta line wraps in a narrow panel", "[ui][studio]")
{
    AnalysisCard card;
    AnalysisContent content;
    content.title = "x.wav";
    content.meta = "WAV \xc2\xb7 2 ch \xc2\xb7 44.1 kHz \xc2\xb7 16 bit";
    card.setContent(content);
    // Manrope sets this line about 8% tighter than the system sans, so the 154 px minimum panel
    // holds it on one line; the wrap has to be checked at a genuinely narrow width.
    card.setSize(120, 200);
    card.resized();
    REQUIRE(card.getNumChildComponents() == 2);
    REQUIRE(card.getChildComponent(1)->getHeight()
            >= 2 * juce::roundToInt(studio::captionFont().getHeight()));
}

TEST_CASE("Switching theme repaints the analysis card and the preview format line", "[ui][studio]")
{
    theme::apply(ThemeMode::Dark);
    SonicatorLookAndFeel look;
    AnalysisCard card;
    card.setLookAndFeel(&look);
    AnalysisContent content;
    content.title = "x.wav";
    card.setContent(content);
    juce::Label* title = nullptr;
    for (auto* child : card.getChildren())
        if (auto* label = dynamic_cast<juce::Label*>(child)) title = label;
    REQUIRE(title != nullptr);
    REQUIRE(title->findColour(juce::Label::textColourId) == theme::text);

    theme::apply(ThemeMode::Light);
    card.sendLookAndFeelChange();
    REQUIRE(title->findColour(juce::Label::textColourId) == theme::text);
    REQUIRE(theme::text.getPerceivedBrightness() < 0.5f);

    TestDirectory t;
    AudioEngine engine(false);
    PreviewPanel panel(engine, t.dir);
    panel.setLookAndFeel(&look);
    REQUIRE(panel.loadFile(t.wave("theme.wav", 440.0, 2), false));
    auto* format = dynamic_cast<juce::Label*>(panel.findChildWithID("previewFormat"));
    REQUIRE(format != nullptr);
    panel.lookAndFeelChanged();
    REQUIRE(format->findColour(juce::Label::textColourId) == theme::muted);
    theme::apply(ThemeMode::System);
}

TEST_CASE("A batch selection sizes the analysis card to its content", "[ui][studio]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("batch.sqlite");
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        for (int i = 0; i < 3; ++i)
        {
            const auto name = "b" + juce::String(i) + ".wav";
            auto record = BasicAnalyzer().analyze(t.wave(name, 200.0 + 40.0 * i));
            record.fileName = name;
            repo.upsert(record);
        }
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("batch-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    REQUIRE(library->getNumRows() == 3);
    library->selectRows({ 0, 1, 2 });
    auto* card = dynamic_cast<AnalysisCard*>(findDescendantWithID(app, "analysisDetails"));
    REQUIRE(card != nullptr);
    REQUIRE(card->content().stats.empty());
    // The card owns the whole column, so the empty area below its last row is its surface.
    REQUIRE(card->getHeight() >= card->preferredHeight(card->getWidth()));
    auto* column = card->getParentComponent();
    while (column != nullptr && dynamic_cast<juce::Viewport*>(column) == nullptr)
        column = column->getParentComponent();
    REQUIRE(column != nullptr);
    REQUIRE(card->getHeight() == juce::jmax(column->getHeight(), card->preferredHeight(card->getWidth())));
}

TEST_CASE("Resting the pointer on the magnifier lists the search syntax", "[ui][studio][search]")
{
    TestDirectory t;
    MainComponent app(t.dir.getChildFile("syntax.sqlite"), false);
    app.setSize(980, 620);
    app.resized();
    auto* search = dynamic_cast<SearchField*>(app.findChildWithID("search"));
    auto* help = dynamic_cast<SearchSyntaxCard*>(app.findChildWithID("searchSyntaxHelp"));
    REQUIRE(search != nullptr);
    REQUIRE(help != nullptr);
    REQUIRE_FALSE(help->isVisible());
    // Only the leading icon is a resting place; the text area types.
    REQUIRE(SearchField::overMagnifier({ 4, 10 }));
    REQUIRE_FALSE(SearchField::overMagnifier({ 40, 10 }));
    REQUIRE(SearchSyntaxCard::rows().size() >= 10);
    REQUIRE(help->preferredHeight(560) > 120);

    auto move = [&](juce::Component& target, juce::Point<float> position)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), position,
                                juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &target, &target,
                                now, position, now, 0, false);
    };
    search->mouseMove(move(*search, { 5.0f, 16.0f }));
    // A 420 ms hover delay, pumped in short slices: one long dispatch call did not deliver the timer
    // on a headless macOS runner, while the 10 ms slices this helper uses everywhere else do.
    REQUIRE(pumpUntil([&] { return help->isVisible(); }, 4000));
    // The card hangs under the field it explains and never covers it.
    REQUIRE(help->getY() >= search->getBottom());
    REQUIRE(help->getX() == search->getX());

    // Typing takes it away: the card would sit over the rows the query is narrowing. The text-change
    // callback is a posted command message, so the card goes on the next message-loop turn.
    search->setText("kick", true);
    REQUIRE(pumpUntil([&] { return ! help->isVisible(); }, 2000));

    // And a second pause brings it back, so the hint is never a one-shot.
    search->mouseMove(move(*search, { 5.0f, 16.0f }));
    REQUIRE(pumpUntil([&] { return help->isVisible(); }, 4000));
    // Internal relayouts (such as async query chip updates) keep the field in place and must not
    // dismiss the open card; an actual window resize does.
    app.resized();
    REQUIRE(help->isVisible());
    app.setSize(900, 620);
    REQUIRE_FALSE(help->isVisible());
    search->mouseMove(move(*search, { 5.0f, 16.0f }));
    REQUIRE(pumpUntil([&] { return help->isVisible(); }, 4000));
    search->mouseExit(move(*search, { 5.0f, 16.0f }));
    REQUIRE_FALSE(help->isVisible());
}

TEST_CASE("The search field keeps its placeholder hint", "[ui][studio]")
{
    TestDirectory t;
    MainComponent app(t.dir.getChildFile("hint.sqlite"), false);
    auto* search = dynamic_cast<SearchField*>(app.findChildWithID("search"));
    REQUIRE(search != nullptr);
    REQUIRE(search->getTextToShowWhenEmpty().contains("Search:"));
}

TEST_CASE("An empty search field shows its placeholder", "[ui][studio]")
{
    theme::apply(ThemeMode::Dark);
    SonicatorLookAndFeel look;
    SearchField search;
    search.setLookAndFeel(&look);
    search.setTextToShowWhenEmpty("Search: type:pad, key:Am", theme::muted);
    search.setSize(320, 32);
    const auto image = search.createComponentSnapshot(search.getLocalBounds());
    auto distance = [](juce::Colour a, juce::Colour b)
    {
        return std::abs((int) a.getRed() - (int) b.getRed())
             + std::abs((int) a.getGreen() - (int) b.getGreen())
             + std::abs((int) a.getBlue() - (int) b.getBlue());
    };
    int hintPixels = 0;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 34; x < image.getWidth(); ++x)   // right of the magnifier
            if (image.getPixelAt(x, y).getAlpha() > 100
                && distance(image.getPixelAt(x, y), theme::muted) < 90)
                ++hintPixels;
    REQUIRE(hintPixels > 20);
    theme::apply(ThemeMode::System);
}

TEST_CASE("The analysis card keeps its path tooltip reachable", "[ui][studio]")
{
    AnalysisCard card;
    AnalysisContent content;
    content.title = "x.wav";
    content.meta = "WAV";
    content.stats = { { "1.0 s", "Length" } };
    content.notes = { "/long/path/to/the/sample.wav" };
    content.tooltip = "/long/path/to/the/sample.wav";
    juce::Component host;
    host.setSize(240, 220);
    host.addAndMakeVisible(card);
    card.setBounds(0, 0, 240, 200);
    card.setContent(content);
    card.resized();
    // Tiles and notes must not swallow the mouse: the card owns the tooltip with the full path.
    // One point inside the first tile, one on the gap, one inside the note.
    for (const auto point : { juce::Point<int>(40, 50), juce::Point<int>(120, 40), juce::Point<int>(40, 130) })
        REQUIRE(card.getComponentAt(point) == &card);
}

TEST_CASE("Clicking the star asks the owner to toggle the favorite", "[ui][studio]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("star.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    auto record = BasicAnalyzer().analyze(t.wave("star.wav", 440.0, 1));
    record.fileName = "star.wav";
    repo.upsert(record);
    const auto stored = repo.page().front();
    FileListPanel panel;
    panel.setSamples(repo.page());
    panel.setSize(700, 300);
    panel.resized();
    REQUIRE(panel.getNumRows() == 1);
    int calls = 0;
    int64_t clicked = 0;
    panel.onStarClicked = [&](const SampleRecord& r) { ++calls; clicked = r.id; };
    panel.notifyStarClick(0);
    REQUIRE(calls == 1);
    REQUIRE(clicked == stored.id);
    // The click path ignores rows that do not exist.
    panel.notifyStarClick(5);
    REQUIRE(calls == 1);
}

TEST_CASE("The analysis panel shows key and tempo in its free space", "[ui][studio]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("hero.sqlite");
    const auto audio = t.wave("hero.wav", 440.0, 2);
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto record = BasicAnalyzer().analyze(audio);
        record.fileName = "hero.wav";
        const auto id = repo.upsert(record);
        SmartResult smart;
        smart.bpm = 124.0; smart.hasBpm = true; smart.bpmState = SmartState::Resolved;
        smart.keyTonic = 9; smart.keyMode = "minor"; smart.keyState = SmartState::Resolved;
        smart.pipelineState = SmartPipelineState::Complete;
        smart.revision = 1;
        smart.extractorVersion = smartExtractorsVersion;
        smart.resolverVersion = smartResolverVersion;
        smart.dspVersion = smartDspVersion;
        repo.setSmartResult(id, smart);
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("hero-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    library->selectRows({ 0 });
    auto* block = dynamic_cast<KeyBpmBlock*>(findDescendantWithID(app, "analysisKeyBpm"));
    REQUIRE(block != nullptr);
    REQUIRE(block->isVisible());
    REQUIRE(block->key() == "A minor");
    REQUIRE(block->bpm() == "124");
    REQUIRE(block->getHeight() == KeyBpmBlock::preferredHeight());
}

TEST_CASE("The hero block offers tempo corrections only when there is a tempo", "[ui][studio][bpm]")
{
    KeyBpmBlock block;
    block.setSize(240, KeyBpmBlock::preferredHeight());
    int calls = 0;
    double factor = 0.0;
    block.onScaleBpm = [&](double value) { ++calls; factor = value; };
    auto* twice = dynamic_cast<juce::Button*>(block.findChildWithID("analysisBpmDouble"));
    auto* half = dynamic_cast<juce::Button*>(block.findChildWithID("analysisBpmHalve"));
    auto* tap = dynamic_cast<juce::Button*>(block.findChildWithID("analysisBpmTap"));
    REQUIRE(twice != nullptr);
    REQUIRE(half != nullptr);
    REQUIRE(tap != nullptr);
    REQUIRE(twice->getButtonText() == "x2");
    REQUIRE(half->getButtonText() == "/2");
    REQUIRE(tap->getButtonText() == "Tap BPM");

    // Without a tempo there is nothing to correct, so neither correction chip appears; tapping is
    // how such a file gains a tempo, so it stays.
    block.setValues("A minor", "--");
    REQUIRE(! twice->isVisible());
    REQUIRE(! half->isVisible());
    REQUIRE(tap->isVisible());

    // A key without a tempo keeps the corrections hidden too.
    block.setValues("A minor", "");
    REQUIRE(! twice->isVisible());
    REQUIRE(! half->isVisible());
    REQUIRE(tap->isVisible());

    // Nothing to show at all: the whole block and its chips are gone.
    block.setValues("", "");
    REQUIRE(! tap->isVisible());

    // A file with neither key nor tempo still has a hero: "--" and "n/a", and the tempo field
    // stays reachable while the correction chips wait for a number.
    block.setValues("--", "n/a");
    REQUIRE(block.isVisible());
    REQUIRE(! twice->isVisible());
    REQUIRE(! half->isVisible());
    REQUIRE(tap->isVisible());

    // A step that would leave the manual range is offered disabled, never silently clamped.
    block.setValues("A minor", "124", true, false);
    REQUIRE(twice->isVisible());
    REQUIRE(half->isVisible());
    REQUIRE(twice->isEnabled());
    REQUIRE(! half->isEnabled());
    twice->onClick();
    REQUIRE(calls == 1);
    REQUIRE(std::abs(factor - 2.0) < 1e-9);

    // The chips stay inside the tempo's column even at the narrowest Analysis panel.
    block.setSize(168, KeyBpmBlock::preferredHeight());
    block.resized();
    REQUIRE(twice->getX() >= block.getWidth() / 2);
    REQUIRE(half->getX() >= twice->getRight());
    REQUIRE(half->getRight() <= block.getWidth());
}

TEST_CASE("The hero block writes a doubled tempo straight into the catalog", "[ui][studio][bpm]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("bpm-chips.sqlite");
    const auto audio = t.wave("bpm-chips.wav", 440.0, 2);
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto record = BasicAnalyzer().analyze(audio);
        record.fileName = "bpm-chips.wav";
        const auto id = repo.upsert(record);
        SmartResult smart;
        smart.bpm = 124.0; smart.hasBpm = true; smart.bpmState = SmartState::Resolved;
        smart.keyTonic = 9; smart.keyMode = "minor"; smart.keyState = SmartState::Resolved;
        smart.pipelineState = SmartPipelineState::Complete;
        smart.revision = 1;
        smart.extractorVersion = smartExtractorsVersion;
        smart.resolverVersion = smartResolverVersion;
        smart.dspVersion = smartDspVersion;
        repo.setSmartResult(id, smart);
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("bpm-chips-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    library->selectRows({ 0 });
    auto* block = dynamic_cast<KeyBpmBlock*>(findDescendantWithID(app, "analysisKeyBpm"));
    REQUIRE(block != nullptr);
    auto* twice = dynamic_cast<juce::Button*>(findDescendantWithID(app, "analysisBpmDouble"));
    auto* half = dynamic_cast<juce::Button*>(findDescendantWithID(app, "analysisBpmHalve"));
    REQUIRE(twice != nullptr);
    REQUIRE(half != nullptr);
    REQUIRE(block->bpm() == "124");

    // No prompt, no second step: the press stores the manual BPM and the panel follows.
    twice->onClick();
    REQUIRE(block->bpm() == "248");
    REQUIRE(! twice->isEnabled());   // 496 BPM would leave the manual range
    REQUIRE(half->isEnabled());

    half->onClick();
    REQUIRE(block->bpm() == "124");
}

TEST_CASE("The hero block's tap button measures and stores the clicks", "[ui][studio][bpm]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("bpm-tap.sqlite");
    const auto audio = t.wave("bpm-tap.wav", 440.0, 2);
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto record = BasicAnalyzer().analyze(audio);
        record.fileName = "bpm-tap.wav";
        const auto id = repo.upsert(record);
        SmartResult smart;
        smart.bpm = 124.0; smart.hasBpm = true; smart.bpmState = SmartState::Resolved;
        smart.keyTonic = 9; smart.keyMode = "minor"; smart.keyState = SmartState::Resolved;
        smart.pipelineState = SmartPipelineState::Complete;
        smart.revision = 1;
        smart.extractorVersion = smartExtractorsVersion;
        smart.resolverVersion = smartResolverVersion;
        smart.dspVersion = smartDspVersion;
        repo.setSmartResult(id, smart);
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("bpm-tap-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    library->selectRows({ 0 });
    auto* block = dynamic_cast<KeyBpmBlock*>(findDescendantWithID(app, "analysisKeyBpm"));
    REQUIRE(block != nullptr);
    auto* tap = dynamic_cast<juce::Button*>(findDescendantWithID(app, "analysisBpmTap"));
    REQUIRE(tap != nullptr);
    REQUIRE(tap->isVisible());
    REQUIRE(block->bpm() == "124");
    const int tapX = tap->getX();

    // Three taps a third of a second apart measure about 180 BPM, and the number follows.
    for (int i = 0; i < 3; ++i)
    {
        tap->onClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(333);
    }
    REQUIRE(block->bpm() != "124");
    const auto tapped = block->bpm().getDoubleValue();
    REQUIRE(tapped >= 20.0);
    REQUIRE(tapped <= 300.0);
    // Every tap rewrites the tempo, so the button must not walk away from the pointer.
    REQUIRE(tap->getX() == tapX);
    REQUIRE(tap->getToggleState());   // the sequence is still running

    // Three seconds without a tap ends the sequence and releases the button's place.
    juce::MessageManager::getInstance()->runDispatchLoopUntil(3200);
    REQUIRE(! tap->getToggleState());
    REQUIRE(tap->getRight() <= block->getWidth());
}

TEST_CASE("A double-click on the tempo types an exact value", "[ui][studio][bpm]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("bpm-edit.sqlite");
    const auto audio = t.wave("bpm-edit.wav", 440.0, 2);
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto record = BasicAnalyzer().analyze(audio);
        record.fileName = "bpm-edit.wav";
        const auto id = repo.upsert(record);
        SmartResult smart;
        smart.bpm = 124.0; smart.hasBpm = true; smart.bpmState = SmartState::Resolved;
        smart.keyTonic = 9; smart.keyMode = "minor"; smart.keyState = SmartState::Resolved;
        smart.pipelineState = SmartPipelineState::Complete;
        smart.revision = 1;
        smart.extractorVersion = smartExtractorsVersion;
        smart.resolverVersion = smartResolverVersion;
        smart.dspVersion = smartDspVersion;
        repo.setSmartResult(id, smart);
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("bpm-edit-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    library->selectRows({ 0 });
    auto* block = dynamic_cast<KeyBpmBlock*>(findDescendantWithID(app, "analysisKeyBpm"));
    REQUIRE(block != nullptr);
    auto* editor = dynamic_cast<juce::TextEditor*>(findDescendantWithID(app, "analysisBpmEditor"));
    REQUIRE(editor != nullptr);
    REQUIRE(! editor->isVisible());

    // The double-click handler calls this; the field opens over the number with the current tempo.
    block->editBpm();
    REQUIRE(editor->isVisible());
    REQUIRE(editor->getText() == "124");

    editor->setText("95.5", false);
    editor->onReturnKey();
    REQUIRE(! editor->isVisible());
    REQUIRE(block->bpm() == "95.5");

    // A value outside 20-300 and a malformed number leave the stored tempo alone.
    block->editBpm();
    editor->setText("900", false);
    editor->onReturnKey();
    REQUIRE(block->bpm() == "95.5");
    block->editBpm();
    editor->setText("1.2.3", false);
    editor->onReturnKey();
    REQUIRE(block->bpm() == "95.5");

    // Escape abandons the edit.
    block->editBpm();
    editor->setText("140", false);
    editor->onEscapeKey();
    REQUIRE(! editor->isVisible());
    REQUIRE(block->bpm() == "95.5");

    // Clicking away cancels too: a click that moves the selection must never carry the typed
    // number over to another sample.
    block->editBpm();
    editor->setText("150", false);
    editor->onFocusLost();
    REQUIRE(! editor->isVisible());
    REQUIRE(block->bpm() == "95.5");
}

TEST_CASE("A file without a tempo still shows the tempo field", "[ui][studio][bpm]")
{
    TestDirectory t;
    const auto dbPath = t.dir.getChildFile("bpm-missing.sqlite");
    const auto audio = t.wave("bpm-missing.wav", 440.0, 2);
    {
        Database db(dbPath);
        SampleRepository repo(db);
        repo.createTables();
        auto record = BasicAnalyzer().analyze(audio);
        record.fileName = "bpm-missing.wav";
        repo.upsert(record);
        repo.addRoot(t.dir.getFullPathName());
    }
    MainComponent app(dbPath, false, {}, t.dir.getChildFile("bpm-missing-settings.json"));
    app.setSize(1200, 800);
    app.resized();
    auto* library = dynamic_cast<FileListPanel*>(app.findChildWithID("library"));
    REQUIRE(library != nullptr);
    library->selectRows({ 0 });
    auto* block = dynamic_cast<KeyBpmBlock*>(findDescendantWithID(app, "analysisKeyBpm"));
    REQUIRE(block != nullptr);
    REQUIRE(block->isVisible());
    // No tempo in the metadata: the hero names it rather than going blank.
    REQUIRE(block->bpm() == "n/a");
    auto* twice = dynamic_cast<juce::Button*>(block->findChildWithID("analysisBpmDouble"));
    auto* half = dynamic_cast<juce::Button*>(block->findChildWithID("analysisBpmHalve"));
    auto* tap = dynamic_cast<juce::Button*>(block->findChildWithID("analysisBpmTap"));
    REQUIRE(twice != nullptr);
    REQUIRE(half != nullptr);
    REQUIRE(tap != nullptr);
    REQUIRE(! twice->isVisible());
    REQUIRE(! half->isVisible());
    REQUIRE(tap->isVisible());

    // Typing a number stores the manual tempo and the corrections appear.
    auto* editor = dynamic_cast<juce::TextEditor*>(block->findChildWithID("analysisBpmEditor"));
    REQUIRE(editor != nullptr);
    block->editBpm();
    REQUIRE(editor->isVisible());
    REQUIRE(editor->getText().isEmpty());
    editor->setText("120", false);
    editor->onReturnKey();
    REQUIRE(block->bpm() == "120");
    REQUIRE(twice->isVisible());
    REQUIRE(half->isVisible());
    REQUIRE(twice->isEnabled());
    REQUIRE(half->isEnabled());
}

TEST_CASE("Full scan indexes and analyzes metadata while folder spectra stay opt-in",
          "[ui][folder][scan]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("lib");
    t.wave("lib/a.wav", 220.0);
    t.wave("lib/b.wav", 330.0);
    const auto cache = t.dir.getChildFile("spectra");
    setSpectrumCacheFolderForTest(cache);
    MainComponent app(t.dir.getChildFile("full-scan.sqlite"), false);
    app.setSize(1100, 700);
    app.resized();

    REQUIRE(app.startFullScan(folder.getFullPathName()));
    CHECK(app.fullScanRunning());
    CHECK_FALSE(app.startFolderSpectra(folder.getFullPathName()));
    auto* progressLabel = dynamic_cast<juce::Label*>(app.findChildWithID("importStatus"));
    REQUIRE(progressLabel);
    REQUIRE(pumpUntil([&app] { return ! app.fullScanRunning(); }, 180000));

    auto* library = dynamic_cast<FileListPanel*>(findDescendantWithID(app, "library"));
    REQUIRE(library != nullptr);
    CHECK(library->getNumRows() == 2);
    CHECK(cache.findChildFiles(juce::File::findFiles, true, "*.sps").isEmpty());

    Database verifyDb(t.dir.getChildFile("full-scan.sqlite"));
    SampleRepository verify(verifyDb);
    const auto a = verify.findByPath(folder.getChildFile("a.wav").getFullPathName());
    const auto b = verify.findByPath(folder.getChildFile("b.wav").getFullPathName());
    REQUIRE(a);
    REQUIRE(b);
    const auto revisionA = verify.smartRevision(a->id);
    const auto revisionB = verify.smartRevision(b->id);
    REQUIRE(revisionA > 0);
    REQUIRE(revisionB > 0);
    CHECK(progressLabel->getTooltip().contains("2 new"));
    REQUIRE(app.startFullScan(folder.getFullPathName()));
    REQUIRE(pumpUntil([&app] { return !app.fullScanRunning(); }, 180000));
    CHECK(verify.smartRevision(a->id) == revisionA);
    CHECK(verify.smartRevision(b->id) == revisionB);

    CHECK(progressLabel->getTooltip().contains("2 reused"));
    CHECK(progressLabel->getTooltip().contains("2 skipped"));
    t.wave("lib/b.wav", 550.0, 1, 55000);
    REQUIRE(app.startFullScan(folder.getFullPathName()));
    REQUIRE(pumpUntil([&app] { return !app.fullScanRunning(); }, 180000));
    CHECK(verify.smartRevision(a->id) == revisionA);
    CHECK(verify.smartRevision(b->id) == revisionB + 1);
    CHECK(progressLabel->getTooltip().contains("1 changed"));
    CHECK(progressLabel->getTooltip().contains("1 reused"));
    // The new metadata records the actual fingerprint of the changed source.
    const auto changed = verify.findByPath(folder.getChildFile("b.wav").getFullPathName());
    REQUIRE(changed);
    CHECK(changed->fileHash != b->fileHash);
    const auto input = verify.smartInputs(changed->id);
    REQUIRE(input.size() == 1);
    CHECK(input.front().size == changed->fileSize);
    REQUIRE(folder.getChildFile("a.wav").deleteFile());
    REQUIRE(app.startFullScan(folder.getFullPathName()));
    REQUIRE(pumpUntil([&] { return !app.fullScanRunning(); }, 30000));
    CHECK(verify.smartRevision(a->id) == revisionA);
    CHECK(verify.spectralFilesInFolder(folder.getFullPathName(), [] { return false; }).size() == 1);
    auto* label = dynamic_cast<juce::Label*>(findDescendantWithID(app, "importStatus"));
    REQUIRE(label);
    CHECK(label->getText().contains("Full scan: Completed"));
    REQUIRE(app.startFullScan(t.dir.getChildFile("unavailable").getFullPathName()));
    REQUIRE(pumpUntil([&] { return !app.fullScanRunning(); }, 30000));
    CHECK(label->getText().contains("Full scan: Failed"));

    REQUIRE(folder.getChildFile("bad.wav").replaceWithText("not audio"));
    REQUIRE(app.startFullScan(folder.getFullPathName()));
    REQUIRE(pumpUntil([&] { return !app.fullScanRunning(); }, 30000));
    CHECK(label->getText().contains("Completed with errors"));

    CHECK(cache.findChildFiles(juce::File::findFiles, true, "*.sps").isEmpty());
    for (int i = 0; i < 12; ++i) t.wave("lib/new" + juce::String(i) + ".wav");
    REQUIRE(app.startFullScan(folder.getFullPathName()));
    REQUIRE(pumpUntil([&] { return app.fullScanRunning() && buttonWithText(app, "Cancel")
                                    && buttonWithText(app, "Cancel")->isEnabled(); }, 30000));
    auto* cancel = buttonWithText(app, "Cancel");
    REQUIRE(cancel != nullptr);
    REQUIRE(cancel->isEnabled());
    cancel->onClick();
    REQUIRE(pumpUntil([&] { return !app.fullScanRunning(); }, 30000));
    CHECK(label->getText().contains("Full scan: Cancelled"));
    CHECK(cache.findChildFiles(juce::File::findFiles, true, "*.sps").isEmpty());
    REQUIRE(app.startFolderSpectra(folder.getFullPathName()));
    REQUIRE(pumpUntil([&] { return spectrumCacheIsFresh(folder.getChildFile("b.wav"), cache); }, 30000));
    setSpectrumCacheFolderForTest({});
}

TEST_CASE("Delete shortcuts in the file list restore files and catalog identity", "[ui][delete-undo]")
{
    TestDirectory t;
    const auto source = t.wave("sample.wav");
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    int64_t id = 0;
    {
        Database db(catalog);
        SampleRepository repo(db);
        repo.createTables();
        SampleRecord row;
        row.filePath = source.getFullPathName();
        row.fileName = source.getFileName();
        row.fileHash = "undo-test";
        row.format = "WAV";
        row.peakLevel = 0.5;
        id = repo.upsert(row);
        repo.addRoot(t.dir.getFullPathName());
    }

    const auto settingsFile = t.dir.getChildFile("settings.json");
    const SettingsStore settings(settingsFile);
    MainComponent app(catalog, false, settings.load(), settingsFile);
    app.setSize(1100, 700);
    app.addToDesktop(0);
    app.setVisible(true);
    app.toFront(true);
    auto* list = dynamic_cast<FileListPanel*>(findDescendantWithID(app, "library"));
    REQUIRE(list != nullptr);
    juce::TableListBox* table = nullptr;
    for (auto* child : list->getChildren())
        if (auto* candidate = dynamic_cast<juce::TableListBox*>(child)) table = candidate;
    REQUIRE(table != nullptr);
    table->grabKeyboardFocus();
    REQUIRE(pumpUntil([&] { return table->hasKeyboardFocus(true); }, 2000));
    std::vector<int> trashKeys { juce::KeyPress::backspaceKey };
#if !JUCE_MAC
    trashKeys.push_back(juce::KeyPress::deleteKey);
#endif
    for (auto key : trashKeys)
    {
        list->selectRows({0});
        REQUIRE(table->keyPressed(juce::KeyPress(key)));
        REQUIRE_FALSE(source.exists());
        REQUIRE(table->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
        REQUIRE(source.existsAsFile());
    }
    Database db(catalog);
    SampleRepository repo(db);
    const auto row = repo.findByPath(source.getFullPathName());
    REQUIRE(row.has_value());
    CHECK(row->id == id);
    CHECK_FALSE(repo.hasExactIgnore(source.getFullPathName()));

    const auto confirm = [&]()
    {
        table->grabKeyboardFocus();
        list->selectRows({0});
        REQUIRE(table->keyPressed(permanentDeletionShortcut()));
        auto* warning = dynamic_cast<juce::AlertWindow*>(juce::Component::getCurrentlyModalComponent());
        REQUIRE(warning != nullptr);
        REQUIRE(source.existsAsFile());
        return warning;
    };
    const auto optOut = [](juce::AlertWindow& warning)
    {
        auto* toggle = dynamic_cast<juce::ToggleButton*>(findDescendantWithID(warning, "skipPermanentDeletionWarning"));
        REQUIRE(toggle != nullptr);
        CHECK_FALSE(toggle->getToggleState());
        toggle->setToggleState(true, juce::dontSendNotification);
    };
    const auto click = [](juce::AlertWindow& warning, const juce::String& button)
    {
        juce::Component::SafePointer<juce::AlertWindow> safe(&warning);
        REQUIRE(warning.getButton(button) != nullptr);
        warning.triggerButtonClick(button);
        REQUIRE(pumpUntil([&] { return safe == nullptr; }));
    };
    auto* warning = confirm();
    optOut(*warning);
    click(*warning, "Cancel");
    CHECK(source.existsAsFile());
    CHECK(settings.load().confirmPermanentDeletion);

   #if JUCE_WINDOWS
    {
        auto* preview = dynamic_cast<PreviewPanel*>(findDescendantWithID(app, "preview"));
        REQUIRE(preview != nullptr);
        preview->clearSource();
        std::unique_ptr<FILE, decltype(&fclose)> handle(
            _wfsopen(source.getFullPathName().toWideCharPointer(), L"r+b", _SH_DENYNO), fclose);
        REQUIRE(handle);
        REQUIRE(source.getFileIdentifier() == 0);
        warning = confirm();
        handle.reset();
        click(*warning, "Delete completely");
        REQUIRE(source.existsAsFile());
    }
   #endif
    if (source.getFileIdentifier() != 0)
    {
        warning = confirm();
        optOut(*warning);
        auto* preview = dynamic_cast<PreviewPanel*>(findDescendantWithID(app, "preview"));
        REQUIRE(preview != nullptr);
        preview->clearSource();

        const auto originalId = source.getFileIdentifier();
        const auto modified = source.getLastModificationTime();
        const auto bytes = source.getSize();
        const auto replacement = t.wave("replacement.wav", 330.0);
        const auto original = t.dir.getChildFile("original.wav");
        REQUIRE(source.moveFileTo(original));
        REQUIRE(replacement.moveFileTo(source));
        REQUIRE(source.setLastModificationTime(modified));
        REQUIRE(source.getSize() == bytes);
        REQUIRE(source.getLastModificationTime() == modified);
        REQUIRE(source.getFileIdentifier() != originalId);

        click(*warning, "Delete completely");
        REQUIRE(source.existsAsFile());
        CHECK(settings.load().confirmPermanentDeletion);
        REQUIRE(source.deleteFile());
        REQUIRE(original.moveFileTo(source));
    }

    warning = confirm();
    optOut(*warning);
    click(*warning, "Delete completely");
    CHECK_FALSE(source.exists());
    CHECK_FALSE(repo.findByPath(source.getFullPathName()).has_value());
    CHECK_FALSE(settings.load().confirmPermanentDeletion);
    table->grabKeyboardFocus();
    CHECK_FALSE(table->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));

    const auto restoreFixture = [&]
    {
        t.wave("sample.wav");
        repo.upsert(*row);
        REQUIRE(app.refreshIfCatalogChanged());
        REQUIRE(list->getNumRows() == 1);
    };
    restoreFixture();
    table->grabKeyboardFocus();
    list->selectRows({0});
    REQUIRE(table->keyPressed(permanentDeletionShortcut()));
    CHECK_FALSE(source.exists());
    CHECK(juce::Component::getCurrentlyModalComponent() == nullptr);

    REQUIRE(app.commandRegistry().invoke("app.settings"));
    auto* settingsDialog = juce::Component::getCurrentlyModalComponent();
    REQUIRE(settingsDialog != nullptr);
    auto* setting = dynamic_cast<juce::ToggleButton*>(findDescendantWithID(*settingsDialog, "settingsPermanentDeletionWarning"));
    REQUIRE(setting != nullptr);
    CHECK_FALSE(setting->getToggleState());
    setting->setToggleState(true, juce::sendNotificationSync);
    CHECK(settings.load().confirmPermanentDeletion);
    juce::Component::SafePointer<juce::Component> openSettings(settingsDialog);
    settingsDialog->exitModalState(0);
    REQUIRE(pumpUntil([&] { return openSettings == nullptr; }));

    restoreFixture();
    const auto chooseMenuAction = [&](const juce::String& label, std::function<void()> whileOpen = {})
    {
        list->selectRows(whileOpen ? std::vector<int>{0, 1, 2} : std::vector<int>{0});
        const auto files = list->getSelectedSamples();
        REQUIRE(files.size() == (whileOpen ? 3 : 1));
        list->onContextMenu(files, files.front(), table->getScreenBounds().getCentre());
        auto* menu = juce::Component::getCurrentlyModalComponent();
        REQUIRE(menu != nullptr);
        auto* accessibility = menu->getAccessibilityHandler();
        REQUIRE(accessibility != nullptr);
        const auto items = accessibility->getChildren();
        const auto item = std::find_if(items.begin(), items.end(), [&](const auto* child)
        {
            return child->getTitle() == label;
        });
        REQUIRE(item != items.end());
        if (whileOpen) whileOpen();
        REQUIRE((*item)->getActions().invoke(juce::AccessibilityActionType::press));
    };
    chooseMenuAction("Delete completely");
    juce::AlertWindow* menuWarning = nullptr;
    REQUIRE(pumpUntil([&]
    {
        menuWarning = dynamic_cast<juce::AlertWindow*>(juce::Component::getCurrentlyModalComponent());
        return menuWarning != nullptr;
    }));
    click(*menuWarning, "Cancel");
    CHECK(source.existsAsFile());
    chooseMenuAction("Move to trash");
    REQUIRE(pumpUntil([&] { return !source.exists(); }));
    table->grabKeyboardFocus();
    REQUIRE(table->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
    CHECK(source.existsAsFile());
    for (const bool permanent : { false, true })
    {
        const auto missing = t.wave("x-missing.wav");
        const auto changed = t.wave("y-changed.wav");
        for (const auto& file : { missing, changed })
        {
            SampleRecord extra;
            extra.filePath = file.getFullPathName();
            extra.fileName = file.getFileName();
            extra.format = "WAV";
            extra.peakLevel = 0.5;
            extra.fileHash = extra.fileName;
            repo.upsert(extra);
        }
        REQUIRE(app.refreshIfCatalogChanged());
        REQUIRE(missing.deleteFile());
        const auto modified = changed.getLastModificationTime();
        const auto held = t.dir.getChildFile(permanent ? "held2.wav" : "held1.wav");
        chooseMenuAction(permanent ? "Delete completely" : "Move to trash", [&]
        {
            t.wave("x-missing.wav", 440.0);
            REQUIRE(changed.moveFileTo(held));
            t.wave("y-changed.wav", 330.0);
            REQUIRE(changed.setLastModificationTime(modified));
            REQUIRE(changed.getSize() == held.getSize());
        });
        if (permanent)
        {
            REQUIRE(pumpUntil([&]
            {
                menuWarning = dynamic_cast<juce::AlertWindow*>(juce::Component::getCurrentlyModalComponent());
                return menuWarning != nullptr;
            }));
            click(*menuWarning, "Delete completely");
        }
        REQUIRE(pumpUntil([&] { return !source.exists(); }));
        CHECK(missing.existsAsFile());
        CHECK(changed.existsAsFile());
        if (!permanent)
        {
            table->grabKeyboardFocus();
            REQUIRE(table->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
            REQUIRE(source.existsAsFile());
            repo.removeByPaths({missing.getFullPathName(), changed.getFullPathName()});
            REQUIRE(app.refreshIfCatalogChanged());
        }
    }
    app.setVisible(false);
}

TEST_CASE("Restart verifies staged identity before Undo and shutdown", "[ui][delete-undo]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    const auto source = t.wave("sample.wav");
    {
        Database db(catalog);
        SampleRepository repo(db);
        repo.createTables();
        SampleRecord row;
        row.filePath = source.getFullPathName();
        row.fileName = source.getFileName();
        row.format = "WAV";
        repo.upsert(row);
        repo.ignorePath(row.filePath, false);
    }
    const auto staged = files::makeStagedDeletionPath(source);
    REQUIRE(files::stageFileDeletion(source, staged).ok);
    const auto modified = staged.getLastModificationTime();
    auto* entry = new juce::DynamicObject();
    entry->setProperty("original", source.getFullPathName());
    entry->setProperty("staged", staged.getFullPathName());
    entry->setProperty("bytes", staged.getSize());
    entry->setProperty("mtime", modified.toMilliseconds());
    entry->setProperty("stamp", files::deletionStamp(staged));
    entry->setProperty("ignore", true);
    const auto journal = t.dir.getChildFile("catalog.sqlite.pending-deletions.json");
    const auto untouched = t.wave("untouched.wav");
    auto* planned = new juce::DynamicObject();
    planned->setProperty("original", untouched.getFullPathName());
    planned->setProperty("staged", files::makeStagedDeletionPath(untouched).getFullPathName());
    planned->setProperty("stamp", files::deletionStamp(untouched, false));
    planned->setProperty("ignore", true);
    {
        Database connection(catalog);
        SampleRepository(connection).ignorePath(untouched.getFullPathName(), false);
    }
    REQUIRE(journal.replaceWithText("[[" + juce::JSON::toString(juce::var(entry)) + ","
                                    + juce::JSON::toString(juce::var(planned)) + "]]"));
    bool replaced = false;
    SECTION("same-size and same-time replacement stays untouched")
    {
        replaced = true;
        REQUIRE(staged.moveFileTo(t.dir.getChildFile("held.wav")));
        REQUIRE(t.wave("replacement.wav", 330.0).moveFileTo(staged));
        REQUIRE(staged.setLastModificationTime(modified));
    }
    SECTION("unchanged file can be restored") {}
    {
        const auto settings = t.dir.getChildFile("settings.json");
        MainComponent app(catalog, false, SettingsStore(settings).load(), settings);
        app.setSize(1100, 700);
        app.addToDesktop(0);
        app.setVisible(true);
        app.toFront(true);
        auto* list = findDescendantWithID(app, "library");
        REQUIRE(list != nullptr);
        list->grabKeyboardFocus();
        REQUIRE(pumpUntil([&] { return list->hasKeyboardFocus(true); }, 2000));
        REQUIRE(app.commandRegistry().invoke("library.undoDeleteFromDisk"));
        CHECK(source.existsAsFile() == !replaced);
        app.setVisible(false);
    }
    CHECK(staged.existsAsFile() == replaced);
    Database connection(catalog);
    CHECK(SampleRepository(connection).hasExactIgnore(untouched.getFullPathName()));
}

TEST_CASE("Folder context menus confirm removal of whole directories", "[ui][folder-delete]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    const auto source = t.wave("samples/sub/sample.wav");
    const auto folder = t.dir.getChildFile("samples");
    const auto uncatalogued = folder.getChildFile("sub/notes.txt");
    REQUIRE(uncatalogued.replaceWithText("notes"));
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    repo.addRoot(folder.getFullPathName());
    repo.upsert(BasicAnalyzer().analyze(source));
    AppSettings settings;
    settings.favoriteFolders.add(folder.getFullPathName());
    settings.confirmPermanentDeletion = false;
    MainComponent app(catalog, false, settings, t.dir.getChildFile("settings.json"));
    app.setSize(1100, 700);
    app.addToDesktop(0);
    app.setVisible(true);

    const auto confirmAction = [&](const char* treeId, const juce::String& label)
    {
        auto* tree = dynamic_cast<FolderTree*>(findDescendantWithID(app, treeId));
        REQUIRE(tree != nullptr);
        tree->onContextMenu(folder.getFullPathName(), false, tree->getScreenBounds().getCentre());
        auto* menu = juce::Component::getCurrentlyModalComponent();
        REQUIRE(menu != nullptr);
        auto* accessibility = menu->getAccessibilityHandler();
        REQUIRE(accessibility != nullptr);
        const auto items = accessibility->getChildren();
        const auto item = std::find_if(items.begin(), items.end(), [&](const auto* child)
        {
            return child->getTitle() == label;
        });
        REQUIRE(item != items.end());
        REQUIRE((*item)->getActions().invoke(juce::AccessibilityActionType::press));
        juce::AlertWindow* confirmation = nullptr;
        REQUIRE(pumpUntil([&]
        {
            confirmation = dynamic_cast<juce::AlertWindow*>(juce::Component::getCurrentlyModalComponent());
            return confirmation != nullptr;
        }));
        return confirmation;
    };

    auto* confirmation = confirmAction("favoritesTree", "Move to trash");
    CHECK(confirmation->getName() == "Move to trash?");
    confirmation->triggerButtonClick("Cancel");
    REQUIRE(pumpUntil([] { return juce::Component::getCurrentlyModalComponent() == nullptr; }));
    CHECK(source.existsAsFile());
    CHECK(uncatalogued.existsAsFile());

    confirmation = confirmAction("folderTree", "Delete completely");
    REQUIRE(folder.isDirectory());
    confirmation->triggerButtonClick("Delete completely");
    REQUIRE(pumpUntil([&] { return !folder.exists() && repo.roots().isEmpty(); }));
    CHECK_FALSE(repo.findByPath(source.getFullPathName()).has_value());
    CHECK_FALSE(uncatalogued.exists());
}

TEST_CASE("Deleting from the file list keeps its scroll position", "[ui][delete-undo][delete-scroll]")
{
    for (const bool virtualList : { false, true })
    {
        DYNAMIC_SECTION((virtualList ? "All rows" : "Paged rows"))
        {
            TestDirectory t;
            const auto catalog = t.dir.getChildFile("catalog.sqlite");
            std::vector<juce::File> sources;
            {
                Database db(catalog);
                SampleRepository repo(db);
                repo.createTables();
                for (int i = 0; i < 80; ++i)
                {
                    const auto source = t.wave("sample-" + juce::String(100 + i) + ".wav", 220.0, 1, 200);
                    sources.push_back(source);
                    SampleRecord row;
                    row.filePath = source.getFullPathName();
                    row.fileName = source.getFileName();
                    row.format = "WAV";
                    row.peakLevel = 0.5;
                    repo.upsert(row);
                }
                repo.addRoot(t.dir.getFullPathName());
            }

            AppSettings settings;
            settings.confirmPermanentDeletion = false;
            MainComponent app(catalog, false, settings, t.dir.getChildFile("settings.json"));
            app.setSize(1100, 700);
            app.addToDesktop(0);
            app.setVisible(true);
            app.toFront(true);

            auto* pageSize = dynamic_cast<juce::ComboBox*>(findDescendantWithID(app, "pageSize"));
            REQUIRE(pageSize != nullptr);
            pageSize->setSelectedId(virtualList ? 1000000 : 100, juce::sendNotificationSync);
            auto* list = dynamic_cast<FileListPanel*>(findDescendantWithID(app, "library"));
            REQUIRE(list != nullptr);
            juce::TableListBox* table = nullptr;
            for (auto* child : list->getChildren())
                if (auto* candidate = dynamic_cast<juce::TableListBox*>(child)) table = candidate;
            REQUIRE(table != nullptr);
            table->grabKeyboardFocus();
            REQUIRE(pumpUntil([&] { return table->hasKeyboardFocus(true) && list->getNumRows() == 80; }, 2000));

            auto& viewport = *table->getViewport();
            const int rowHeight = table->getRowHeight();
            std::vector<int> batch;
            for (int i = 0; i < 64; ++i) batch.push_back(i);
            list->selectRows(batch);
            const auto start = juce::Time::getMillisecondCounterHiRes();
            REQUIRE(table->keyPressed(juce::KeyPress(juce::KeyPress::backspaceKey)));
            std::printf("64 deletes UI: %.2f ms\n", juce::Time::getMillisecondCounterHiRes() - start);
            REQUIRE(list->getNumRows() == 16);
            REQUIRE(table->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
            REQUIRE(list->getNumRows() == 80);
            const int middle = 30 * rowHeight + 5;
            list->selectRows({ 32 });
            viewport.setViewPosition(0, middle);
            REQUIRE(table->keyPressed(juce::KeyPress(juce::KeyPress::backspaceKey)));
            CHECK_FALSE(sources[32].exists());
            CHECK(list->getNumRows() == 79);
            CHECK(viewport.getViewPositionY() == middle);
            REQUIRE(table->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)));
            REQUIRE(sources[32].existsAsFile());
            REQUIRE(list->getNumRows() == 80);

            list->selectRows({ 29, 30, 33 });
            viewport.setViewPosition(0, middle);
            const auto permanent = permanentDeletionShortcut();
            REQUIRE(table->keyPressed(permanent));
            for (const auto i : { 29, 30, 33 }) CHECK_FALSE(sources[(size_t) i].exists());
            CHECK(list->getNumRows() == 77);
            // The first surviving visible row (originally 31) now occupies row 29.
            CHECK(viewport.getViewPositionY() == 29 * rowHeight + 5);

            list->selectRows({ 75, 76 });
            viewport.setViewPosition(0, 77 * rowHeight);
            const int oldBottom = viewport.getViewPositionY();
            REQUIRE(table->keyPressed(permanent));
            CHECK_FALSE(sources[78].exists());
            CHECK_FALSE(sources[79].exists());
            CHECK(list->getNumRows() == 75);
            CHECK(viewport.getViewPositionY() == oldBottom - 2 * rowHeight);
            app.setVisible(false);
        }
    }
}

TEST_CASE("Scan clocks exclude pauses and estimate only measurable work", "[scan-status]")
{
    ProgressClock clock;
    clock.start(100);
    clock.nextPhase(1100);
    clock.pause(true, 3100);
    clock.pause(true, 4100);
    CHECK(clock.elapsed(6000) == 3.0);
    clock.pause(false, 7100);
    CHECK(clock.phaseSeconds(8100) == 3.0);
    CHECK(clock.elapsed(8100) == 4.0);
    CHECK(scanstatus::duration(3672) == "1:01:12");
    CHECK(scanstatus::timing(12, 4, 20, 100, false).contains("5.0 files/s   ETA 00:16"));
    CHECK_FALSE(scanstatus::timing(12, 4, 20, 0, false).contains("ETA"));
    CHECK_FALSE(scanstatus::timing(12, 4, 20, 100, true).contains("ETA"));
    CHECK_FALSE(scanstatus::timing(12, 4, 100, 100, false).contains("ETA"));
    CHECK_FALSE(scanstatus::timing(12, 0, 0, 100, false).contains("files/s"));
}

TEST_CASE("Progress shows pending work and retains the complete narrow footer tooltip", "[scan-status]")
{
    IndexingProgress p;
    p.running = true;
    CHECK(scanstatus::fraction(p) < 0);
    p.stage = IndexingStage::Checking;
    p.checked = 500;
    p.total = 1000;
    CHECK(scanstatus::fraction(p) == 0.5);
    p.stage = IndexingStage::Analyzing;
    p.processed = 925;
    p.skipped = 900;
    p.newFiles = 80;
    p.changedFiles = 20;
    CHECK(scanstatus::fraction(p) == 0.25);
    SmartProgress s;
    s.stage = SmartStage::Verifying;
    s.verified = 600;
    s.verificationTotal = 800;
    CHECK(scanstatus::fraction(s) == 0.75);
    s.stage = SmartStage::Extracting;
    s.processed = 50;
    s.reused = 900;
    s.total = 1000;
    CHECK(scanstatus::fraction(s) == 0.95);
    juce::Label footer;
    footer.setSize(300, 24);
    scanstatus::show(footer, scanstatus::summary(p, s, false, true, "folder"));
    CHECK(footer.getText().contains("Cancelled"));
    CHECK(footer.getTooltip().contains("20 changed"));
    CHECK(footer.getTooltip().contains("900 reused"));
    scanstatus::Spectra spectra;
    spectra.total = 100;
    spectra.done = 50;
    spectra.failed = 2;
    spectra.skipped = 38;
    CHECK(scanstatus::fraction(spectra) == 0.5);
    CHECK(scanstatus::spectra(spectra).text().contains("10 built"));
}

TEST_CASE("The issues dialog retries only failed index paths without starting a library analysis",
          "[scan-issues][ui]")
{
    TestDirectory t;
    const auto good = t.wave("samples/first.wav");
    const auto bad = good.getSiblingFile("broken.wav");
    REQUIRE(bad.replaceWithText("invalid"));
    const auto file = t.dir.getChildFile("issues.sqlite");
    MainComponent app(file, false);
    app.setSize(1100, 720);
    app.resized();
    auto* button = dynamic_cast<juce::TextButton*>(app.findChildWithID("scanIssues"));
    REQUIRE(button);
    CHECK_FALSE(button->isVisible());
    REQUIRE(app.startFullScan(good.getParentDirectory().getFullPathName()));
    REQUIRE(pumpUntil([&] { return !app.fullScanRunning() && button->isVisible(); }, 30000));
    REQUIRE(button->getButtonText().startsWith("Issues"));
    Database connection(file, Database::AccessMode::readOnly);
    SampleRepository repo(connection);
    const auto original = repo.findByPath(good.getFullPathName());
    REQUIRE(original);
    const auto revision = repo.smartRevision(original->id);
    t.wave("samples/broken.wav");
    t.wave("samples/other.wav");
    button->onClick();
    REQUIRE(pumpUntil([] { return juce::Component::getCurrentlyModalComponent() != nullptr; }));
    auto* dialog = dynamic_cast<juce::DialogWindow*>(juce::Component::getCurrentlyModalComponent());
    REQUIRE(dialog);
    auto* retry = buttonWithText(*dialog->getContentComponent(), "Retry indexing (1)");
    REQUIRE(retry);
    REQUIRE(retry->isEnabled());
    retry->onClick();
    REQUIRE(pumpUntil([&] { return app.statusTextForTest().startsWith("Indexed")
                                && juce::Component::getCurrentlyModalComponent() == nullptr; }, 30000));
    REQUIRE(repo.findByPath(bad.getFullPathName())->error.isEmpty());
    CHECK(repo.count() == 2);
    CHECK(repo.smartRevision(original->id) == revision);
}
