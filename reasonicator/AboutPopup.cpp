#include "AboutPopup.h"
#include "core/Version.h"
#include "ui/settings/AboutText.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include "ui/shell/WrappedText.h"

namespace sonicator::rea
{
namespace
{
constexpr int padding = 16;
constexpr int topBar = 34; // room for the close cross, which does not scroll with the text
constexpr int linkHeight = 20;
constexpr int closeSize = 22;

// The whole About text at one width. It measures itself, so the popup can fit a narrow docker
// instead of drawing past the window edge.
class AboutBody final : public juce::Component
{
public:
    explicit AboutBody(int contentWidth)
    {
        width = juce::jmax(180, contentWidth - 2 * padding);

        title.setText(about::productName(), juce::dontSendNotification);
        title.setFont(fonts::font(19.0f, fonts::Weight::semiBold));
        title.setColour(juce::Label::textColourId, theme::text);
        addAndMakeVisible(title);

        subtitle.setText("Version " + juce::String(version()) + "  ·  by " + about::authorName(),
                         juce::dontSendNotification);
        subtitle.setFont(fonts::font(12.0f));
        subtitle.setColour(juce::Label::textColourId, theme::muted);
        addAndMakeVisible(subtitle);

        support.setText(about::supportText(), fonts::font(12.5f), theme::muted, 3);
        addAndMakeVisible(support);

        credits.setText(about::creditsText(), fonts::font(11.5f), theme::muted, 4);
        addAndMakeVisible(credits);

        // A hyperlink draws its button text; the URL alone would leave an empty row.
        const std::tuple<juce::HyperlinkButton*, const char*, const char*> entries[] = {
            { &gumroad, "Gumroad", "https://ilyaorange.gumroad.com" },
            { &bandcamp, "Ilya Orange", "https://ilyaorange.bandcamp.com" },
            { &naukograd, "Naukograd", "https://naukograd.bandcamp.com" },
            { &kofi, "Ko-fi", "https://ko-fi.com/ilyaorange" },
            { &boosty, "Boosty", "https://boosty.to/ilyaorange" },
        };
        for (const auto& [link, label, url] : entries)
        {
            link->setButtonText(label);
            link->setURL(juce::URL(url));
            link->setFont(fonts::font(12.5f), false);
            link->setJustificationType(juce::Justification::centredLeft);
            link->setTooltip(url);
            addAndMakeVisible(*link);
        }

        setSize(width + 2 * padding, layout());
    }

    void paint(juce::Graphics& g) override { g.fillAll(theme::panel); }

    void resized() override { layout(); }

private:
    // One source of truth for both the measured height and the bounds, so a growing text can never
    // overlap the block below it.
    int layout()
    {
        int y = topBar;
        title.setBounds(padding, y, width, 24);
        y += 24;
        subtitle.setBounds(padding, y, width, 16);
        y += 16 + 8;
        const int supportHeight = support.heightForWidth(width);
        support.setBounds(padding, y, width, supportHeight);
        y += supportHeight + 8;
        for (auto* link : { &gumroad, &bandcamp, &naukograd, &kofi, &boosty })
        {
            link->setBounds(padding, y, width, linkHeight);
            y += linkHeight;
        }
        y += 10;
        const int creditsHeight = credits.heightForWidth(width);
        credits.setBounds(padding, y, width, creditsHeight);
        y += creditsHeight;
        return y + padding;
    }

    int width = 240;
    juce::Label title, subtitle;
    studio::Paragraph support, credits;
    juce::HyperlinkButton gumroad, bandcamp, naukograd, kofi, boosty;
};

// The callout body: the measured text, scrollable when the docker is short, with the close cross
// pinned so it never scrolls out of reach.
class AboutContent final : public juce::Component
{
public:
    AboutContent(int width, int maximumHeight) : body(width)
    {
        const auto bodyHeight = body.getHeight();
        setSize(width, juce::jlimit(160, juce::jmax(160, maximumHeight), bodyHeight));
        viewport.setViewedComponent(&body, false);
        viewport.setScrollBarsShown(bodyHeight > getHeight(), false);
        viewport.setScrollBarThickness(10);
        addAndMakeVisible(viewport);
        viewport.setBounds(0, 0, width, getHeight());

        close.setButtonText(juce::String::charToString(0x00d7));
        close.setTooltip("Close");
        close.onClick = [this]
        {
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
        };
        addAndMakeVisible(close);
        close.setBounds(width - padding - closeSize + 6, 6, closeSize, closeSize);
    }

    void paint(juce::Graphics& g) override { g.fillAll(theme::panel); }

private:
    juce::Viewport viewport;
    AboutBody body;
    juce::TextButton close;
};
} // namespace

void showAboutPopup(juce::Component& anchor, int availableWidth, int availableHeight)
{
    // The callout lives inside the panel's window: a fixed width would draw past a narrow docker,
    // which is exactly where this browser spends its time.
    const int width = juce::jlimit(220, 392, availableWidth - 40);
    const int maximumHeight = juce::jmax(200, availableHeight - 60);
    juce::CallOutBox::launchAsynchronously(std::make_unique<AboutContent>(width, maximumHeight),
                                           anchor, anchor.getTopLevelComponent());
}
} // namespace sonicator::rea
