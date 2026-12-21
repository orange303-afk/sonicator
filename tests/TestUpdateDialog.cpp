#include <catch2/catch_test_macros.hpp>
#include "ui/shell/Theme.h"
#include "ui/updates/UpdateDialog.h"

using namespace sonicator;
using namespace sonicator::ui::updates;

namespace
{
sonicator::updates::Release releaseWithNotes(juce::String notes)
{
    updates::Release release;
    release.tag = "v0.3.3";
    release.url = "https://example.test/tag";
    release.notes = std::move(notes);
    release.published = true;
    release.newer = true;
    return release;
}
} // namespace

TEST_CASE("The update dialog shows the notes of the new version", "[updates][ui]")
{
    const auto release = releaseWithNotes("## What changed\n\n"
                                          "- The Cloud map follows the tag and type filter.\n"
                                          "- The type model answers on its own.");
    UpdateDialogContent content(release);
    content.setSize(560, 560);

    auto* notes = dynamic_cast<juce::TextEditor*>(content.findChildWithID("updateDialogNotes"));
    REQUIRE(notes != nullptr);
    CHECK(notes->getText() == juce::String::fromUTF8("•  The Cloud map follows the tag and type filter.\n•  The type model answers on its own."));
    CHECK(notes->isMultiLine());
    CHECK(notes->isReadOnly());

    auto* kofi = dynamic_cast<juce::HyperlinkButton*>(content.findChildWithID("updateDialogKofi"));
    auto* boosty = dynamic_cast<juce::HyperlinkButton*>(content.findChildWithID("updateDialogBoosty"));
    REQUIRE(kofi != nullptr);
    REQUIRE(boosty != nullptr);
    CHECK(kofi->getURL() == juce::URL("https://ko-fi.com/ilyaorange"));
    CHECK(boosty->getURL() == juce::URL("https://boosty.to/ilyaorange"));
    CHECK(kofi->findColour(juce::HyperlinkButton::textColourId) == theme::accent);
    CHECK(boosty->findColour(juce::HyperlinkButton::textColourId) == theme::accent);

    CHECK(content.findChildWithID("updateDialogDownload") != nullptr);
    CHECK(content.findChildWithID("updateDialogReleaseNotes") != nullptr);
    CHECK(content.findChildWithID("updateDialogGumroad") != nullptr);
    CHECK(content.findChildWithID("updateDialogLater") != nullptr);
}

TEST_CASE("Missing release notes still leave a downloadable update", "[updates][ui]")
{
    for (const auto* notes : { "", "   \n\t " })
    {
        UpdateDialogContent content(releaseWithNotes(notes));
        content.setSize(560, 560);
        auto* editor = dynamic_cast<juce::TextEditor*>(content.findChildWithID("updateDialogNotes"));
        REQUIRE(editor != nullptr);
        CHECK(editor->getText() == "Release notes are unavailable.");
        CHECK(content.findChildWithID("updateDialogDownload") != nullptr);
    }
}

namespace
{
// Finds the update window a launch check opens: it is the top-level DialogWindow that carries the
// dialog's own component id.
juce::DialogWindow* findUpdateWindow()
{
    for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
        if (auto* window = dynamic_cast<juce::DialogWindow*>(juce::Desktop::getInstance().getComponent(i)))
            if (window->findChildWithID("updateDialog") != nullptr)
                return window;
    return nullptr;
}

// The standalone app's window is an EmbeddedDialogHost that refuses to embed: it hands the dialog
// back and the dialog has to open its own window with its content intact.
class RefusingHost final : public juce::Component, public dialogs::EmbeddedDialogHost
{
public:
    std::unique_ptr<juce::Component> showEmbeddedDialog(std::unique_ptr<juce::Component> dialog) override
    {
        ++refusals;
        return dialog;
    }
    int refusals = 0;
};

class AcceptingHost final : public juce::Component, public dialogs::EmbeddedDialogHost
{
public:
    std::unique_ptr<juce::Component> showEmbeddedDialog(std::unique_ptr<juce::Component> dialog) override
    {
        taken = std::move(dialog);
        return nullptr;
    }
    std::unique_ptr<juce::Component> taken;
};
} // namespace

TEST_CASE("A refused embedded update dialog still opens with its content", "[updates][ui]")
{
    SonicatorLookAndFeel look;
    RefusingHost host;
    host.setLookAndFeel(&look);
    host.setSize(1280, 800);
    juce::Component owner;
    owner.setSize(1280, 800);
    host.addAndMakeVisible(owner);

    const auto release = releaseWithNotes("- The Cloud map follows the tag and type filter.\n");
    showUpdateDialog(owner, release);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);

    CHECK(host.refusals == 1);
    auto* window = findUpdateWindow();
    REQUIRE(window != nullptr);

    // 0.6.0 handed the dialog to the refusing host, which deleted it, and then gave the window a
    // null content component: a full-size window with an empty body.
    CHECK(window->getWidth() == 560);
    CHECK(window->getHeight() == 460);

    auto* content = window->getContentComponent();
    REQUIRE(content != nullptr);
    CHECK(content->getWidth() > 500);
    CHECK(content->getHeight() > 400);

    auto* notes = content->findChildWithID("updateDialogNotes");
    auto* download = content->findChildWithID("updateDialogDownload");
    REQUIRE(notes != nullptr);
    REQUIRE(download != nullptr);
    CHECK(dynamic_cast<juce::TextEditor*>(notes)->getText() == juce::String::charToString(0x2022) + "  " + release.notes.trimEnd().substring(2));
    CHECK(notes->getWidth() > 400);
    CHECK(notes->getHeight() > 200);
    CHECK(download->getBounds().getY() < content->getHeight());

    juce::Image shot = content->createComponentSnapshot(content->getLocalBounds());
    CHECK(shot.getWidth() > 500);

    window->exitModalState(0);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
}

TEST_CASE("An accepted embedded update dialog takes over and opens no window", "[updates][ui]")
{
    AcceptingHost host;
    host.setSize(1280, 800);
    juce::Component owner;
    host.addAndMakeVisible(owner);

    const auto release = releaseWithNotes("- Something changed.\n");
    showUpdateDialog(owner, release);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);

    REQUIRE(host.taken != nullptr);
    CHECK(findUpdateWindow() == nullptr);
    auto* notes = host.taken->findChildWithID("updateDialogNotes");
    REQUIRE(notes != nullptr);
    CHECK(dynamic_cast<juce::TextEditor*>(notes)->getText() == juce::String::charToString(0x2022) + "  " + release.notes.trimEnd().substring(2));
    CHECK(host.taken->getWidth() > 0);
}

TEST_CASE("Long notes keep the buttons and the support links on screen", "[updates][ui]")
{
    juce::String longNotes;
    for (int i = 0; i < 200; ++i)
        longNotes += "- A long line of release notes that would push anything below it out of a "
                     "fixed dialog when the field did not scroll.\n";
    UpdateDialogContent content(releaseWithNotes(longNotes));
    content.setSize(560, 560);

    auto* notes = content.findChildWithID("updateDialogNotes");
    auto* kofi = content.findChildWithID("updateDialogKofi");
    auto* download = content.findChildWithID("updateDialogDownload");
    auto* later = content.findChildWithID("updateDialogLater");
    REQUIRE(notes != nullptr);
    REQUIRE(kofi != nullptr);
    REQUIRE(download != nullptr);
    REQUIRE(later != nullptr);

    const auto bounds = content.getLocalBounds();
    for (auto* component : { notes, kofi, download, later })
    {
        CHECK(bounds.contains(component->getBounds()));
    }
    // The notes field takes the room between the header and the support row, and the actions stay
    // below both.
    CHECK(notes->getHeight() > 200);
    CHECK(kofi->getBounds().getBottom() < download->getBounds().getY());
    CHECK(later->getBounds().getRight() <= bounds.getRight());

    // Painting must not need a window: the dialog is drawn offscreen in tests and in the plug-in.
    juce::Image image(juce::Image::ARGB, 560, 560, true);
    juce::Graphics g(image);
    content.paint(g);
    CHECK(image.getWidth() == 560);
}

TEST_CASE("Update highlights exclude packaging and implementation details", "[updates][ui]")
{
    const auto previous = theme::isDark;
    theme::apply(ThemeMode::Dark);
    SonicatorLookAndFeel look;
    auto release = releaseWithNotes(
        "# SONICATOR 0.8.0\n\nPlay samples and instruments over MIDI. AutoTag learns from your choices.\n"
        "## Download\n| System | File |\nInstaller details\n## What changed since 0.7.0\n"
        "- **SONICATOR Play.** internal details\n- **Match BPM / Match Scale for REX2.** internal details\n"
        "- **AutoTag learns from approvals and rejections.** internal details\n"
        "- **ReaSonicator for REAPER.** internal details\n## Verified\nCI run");
    release.tag = "v0.8.1";
    UpdateDialogContent content(release);

    content.setLookAndFeel(&look);
    content.setSize(560, 460);
    auto* notes = dynamic_cast<juce::TextEditor*>(content.findChildWithID("updateDialogNotes"));
    REQUIRE(notes);
    CHECK(notes->getText().contains("SONICATOR Play"));
    for (auto unwanted : { "**", "##", "|", "Installer", "internal", "CI run" })
        CHECK_FALSE(notes->getText().contains(unwanted));
    if (auto path = juce::SystemStats::getEnvironmentVariable("SONICATOR_UPDATE_SHOT", {}); path.isNotEmpty())
    {
        auto sample = release;
        if (auto file = juce::SystemStats::getEnvironmentVariable("SONICATOR_UPDATE_INPUT", {}); file.isNotEmpty())
            sample.notes = juce::File(file).loadFileAsString();
        UpdateDialogContent shot(sample);
        shot.setLookAndFeel(&look);
        shot.setSize(560, 460);
        juce::FileOutputStream stream{juce::File(path)};
        stream.setPosition(0);
        stream.truncate();
        CHECK(juce::PNGImageFormat().writeImageToStream(shot.createComponentSnapshot(shot.getLocalBounds()), stream));
    }
    theme::apply(previous ? ThemeMode::Dark : ThemeMode::Light);
}
