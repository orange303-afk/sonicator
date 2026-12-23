#include "play/PlayEditor.h"
#include "play/ui/PlayEqPopover.h"
#include "play/ui/PlayLfoPopover.h"
#include "play/ui/PlayModPopover.h"
#include "BinaryData.h"
#include "core/settings/AppSettings.h"
#include "core/smart/KeyNames.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include <cmath>

namespace sonicator::play {
namespace {

constexpr int kHeaderH = 56;
constexpr int kStatusH = 26;
constexpr int kPad = 12;
constexpr int kSplitterW = 8;

class PresetPopoverContent final : public juce::Component
{
public:
    PresetPopoverContent(PlayProcessor& proc, std::function<void()> closeFn)
        : processor(proc), onClose(std::move(closeFn))
    {
        nameEditor.setTextToShowWhenEmpty("New preset name...", theme::muted);
        nameEditor.setFont(fonts::font(12.0f));
        nameEditor.setJustification(juce::Justification::centredLeft);
        nameEditor.setIndents(10, 0);
        nameEditor.onReturnKey = [this] { saveCurrent(); };
        addAndMakeVisible(nameEditor);

        saveBtn.setButtonText("Save");
        saveBtn.getProperties().set(studio::properties::chip, 2);
        saveBtn.onClick = [this] { saveCurrent(); };
        addAndMakeVisible(saveBtn);

        initBtn.setButtonText("Init");
        initBtn.getProperties().set(studio::properties::chip, 2);
        initBtn.onClick = [this]
        {
            processor.resetToInit();
            if (onClose != nullptr) onClose();
        };
        addAndMakeVisible(initBtn);

        reload();
    }

    void reload()
    {
        entries = processor.presetStore().list();
        repaint();
    }

    void saveCurrent()
    {
        const auto name = nameEditor.getText().trim();
        if (name.isEmpty()) return;
        juce::String err;
        if (processor.savePreset(name, err))
        {
            nameEditor.clear();
            reload();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("SONICATOR PLAY PRESETS", 14, 10, getWidth() - 80, 22, juce::Justification::centredLeft);

        const auto listTop = 78;
        g.setColour(theme::line);
        g.drawHorizontalLine(listTop - 1, 10.0f, (float) getWidth() - 10.0f);

        if (entries.empty())
        {
            g.setFont(fonts::font(12.0f));
            g.setColour(theme::muted);
            g.drawText("No saved presets yet", 14, listTop + 12, getWidth() - 28, getHeight() - listTop - 24,
                       juce::Justification::centred);
            return;
        }

        const auto currentName = processor.extraState().presetName;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const int y = listTop + 6 + (int) i * 32;
            if (y + 30 > getHeight()) break;
            const auto row = juce::Rectangle<int>(8, y, getWidth() - 16, 28).toFloat();
            const bool isHov = ((int) i == hovered);
            const bool isCur = entries[i].name == currentName;
            if (isHov) { g.setColour(theme::hover); g.fillRoundedRectangle(row, 6.0f); }
            else if (isCur) { g.setColour(theme::selection.withAlpha(0.7f)); g.fillRoundedRectangle(row, 6.0f); }

            g.setFont(fonts::font(12.0f, isCur ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(isCur ? theme::text : theme::text.withAlpha(0.88f));
            g.drawText(entries[i].name, row.withTrimmedLeft(10.0f).withTrimmedRight(100.0f),
                       juce::Justification::centredLeft, true);

            g.setFont(fonts::font(10.0f, fonts::Weight::medium));
            g.setColour(theme::muted);
            g.drawText(entries[i].modeLabel, row.withTrimmedLeft(row.getWidth() - 96.0f).withTrimmedRight(30.0f),
                       juce::Justification::centredRight, false);

            // Delete cross
            g.setColour(isHov ? theme::danger : theme::muted.withAlpha(0.45f));
            g.drawText(juce::String::charToString(0x00d7),
                       row.withTrimmedLeft(row.getWidth() - 26.0f).withTrimmedRight(4.0f),
                       juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        initBtn.setBounds(getWidth() - 62, 10, 48, 24);
        nameEditor.setBounds(14, 42, getWidth() - 88, 28);
        saveBtn.setBounds(getWidth() - 68, 42, 54, 28);
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const int idx = (e.y >= 84) ? (e.y - 84) / 32 : -1;
        const int next = (idx >= 0 && idx < (int) entries.size()) ? idx : -1;
        if (next != hovered) { hovered = next; repaint(); }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.y < 84) return;
        const int idx = (e.y - 84) / 32;
        if (idx < 0 || idx >= (int) entries.size()) return;
        if (e.x >= getWidth() - 34)
        {
            processor.presetStore().remove(entries[(size_t) idx].file);
            reload();
            return;
        }
        juce::String err;
        processor.loadPreset(entries[(size_t) idx].file, err);
        if (onClose != nullptr) onClose();
    }

private:
    PlayProcessor& processor;
    std::function<void()> onClose;
    std::vector<PlayPresetEntry> entries;
    juce::TextEditor nameEditor;
    juce::TextButton saveBtn, initBtn;
    int hovered = -1;
};

class SettingsPopoverContent final : public juce::Component
{
public:
    SettingsPopoverContent(PlayProcessor& proc, std::function<void()> onAppearanceChanged)
        : processor(proc), onRefresh(std::move(onAppearanceChanged))
    {
        const auto s = SettingsStore(processor.settingsFile()).load();
        for (int i = 0; i < 3; ++i)
        {
            themeBtns[(size_t) i].setClickingTogglesState(false);
            themeBtns[(size_t) i].getProperties().set(studio::properties::chip, 2);
            themeBtns[(size_t) i].setToggleState(
                (i == 0 && s.theme == ThemeMode::Dark)
                || (i == 1 && s.theme == ThemeMode::Light)
                || (i == 2 && s.theme == ThemeMode::System),
                juce::dontSendNotification);
            themeBtns[(size_t) i].onClick = [this, i]
            {
                const auto mode = i == 0 ? ThemeMode::Dark : (i == 1 ? ThemeMode::Light : ThemeMode::System);
                SettingsStore(processor.settingsFile()).update([mode](AppSettings& st) { st.theme = mode; });
                for (int j = 0; j < 3; ++j)
                    themeBtns[(size_t) j].setToggleState(j == i, juce::dontSendNotification);
                if (onRefresh != nullptr) onRefresh();
            };
            addAndMakeVisible(themeBtns[(size_t) i]);
        }

        const int scales[] = { 100, 125, 150 };
        for (int i = 0; i < 3; ++i)
        {
            scaleBtns[(size_t) i].setButtonText(juce::String(scales[i]) + "%");
            scaleBtns[(size_t) i].getProperties().set(studio::properties::chip, 2);
            scaleBtns[(size_t) i].setToggleState(s.scalePercent == scales[i], juce::dontSendNotification);
            scaleBtns[(size_t) i].onClick = [this, sc = scales[i], i]
            {
                SettingsStore(processor.settingsFile()).update([sc](AppSettings& st) { st.scalePercent = sc; });
                for (int j = 0; j < 3; ++j)
                    scaleBtns[(size_t) j].setToggleState(j == i, juce::dontSendNotification);
                if (onRefresh != nullptr) onRefresh();
            };
            addAndMakeVisible(scaleBtns[(size_t) i]);
        }

        polyBtn.setVisible(false);
        juce::ignoreUnused(polyBtn);

        const int quickBends[] = { 2, 12, 24 };
        auto setBend = [this](int st)
        {
            const int clamped = juce::jlimit(1, 24, st);
            if (auto* p = processor.parameters().getParameter(params::pitchBendRange))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) clamped));
            syncBendButtons();
            repaint();
        };
        bendMinusBtn.setButtonText(juce::String::fromUTF8("\xe2\x88\x92"));
        bendMinusBtn.getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(bendMinusBtn, true);
        bendMinusBtn.setWantsKeyboardFocus(false);
        bendMinusBtn.onClick = [this, setBend]
        {
            const int cur = currentBendRange();
            setBend(cur - 1);
        };
        addAndMakeVisible(bendMinusBtn);

        bendPlusBtn.setButtonText("+");
        bendPlusBtn.getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(bendPlusBtn, true);
        bendPlusBtn.setWantsKeyboardFocus(false);
        bendPlusBtn.onClick = [this, setBend]
        {
            const int cur = currentBendRange();
            setBend(cur + 1);
        };
        addAndMakeVisible(bendPlusBtn);

        for (int i = 0; i < 3; ++i)
        {
            bendQuickBtns[(size_t) i].setButtonText(juce::String(quickBends[i]));
            bendQuickBtns[(size_t) i].getProperties().set(studio::properties::chip, 2);
            studio::setCompactChip(bendQuickBtns[(size_t) i], true);
            bendQuickBtns[(size_t) i].setWantsKeyboardFocus(false);
            bendQuickBtns[(size_t) i].onClick = [setBend, st = quickBends[i]] { setBend(st); };
            addAndMakeVisible(bendQuickBtns[(size_t) i]);
        }
        syncBendButtons();

        softClipToggle.setClickingTogglesState(true);
        softClipToggle.setWantsKeyboardFocus(false);
        softClipToggle.setMouseClickGrabsKeyboardFocus(false);
        if (auto* p = processor.parameters().getRawParameterValue(params::softClip))
            softClipToggle.setToggleState(p->load() >= 0.5f, juce::dontSendNotification);
        softClipToggle.onClick = [this]
        {
            if (auto* p = processor.parameters().getParameter(params::softClip))
                p->setValueNotifyingHost(softClipToggle.getToggleState() ? 1.0f : 0.0f);
            repaint();
        };
        addAndMakeVisible(softClipToggle);
    }

    class SoftClipCheckbox final : public juce::Button
    {
    public:
        SoftClipCheckbox() : juce::Button("Soft clip")
        {
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
        }

        void paintButton(juce::Graphics& g, bool highlighted, bool) override
        {
            const auto bounds = getLocalBounds().toFloat();
            const bool on = getToggleState();
            if (highlighted)
            {
                g.setColour(theme::hover.withAlpha(0.65f));
                g.fillRoundedRectangle(bounds, 6.0f);
            }
            const auto box = juce::Rectangle<float>(bounds.getX() + 4.0f, bounds.getCentreY() - 7.0f, 14.0f, 14.0f);
            g.setColour(on ? theme::accent : theme::table);
            g.fillRoundedRectangle(box, 3.5f);
            g.setColour(on ? theme::accent : theme::line.brighter(theme::isDark ? 0.25f : -0.10f));
            g.drawRoundedRectangle(box.reduced(0.5f), 3.5f, 1.0f);
            if (on)
            {
                juce::Path tick;
                tick.startNewSubPath(box.getX() + 3.2f, box.getCentreY() + 0.2f);
                tick.lineTo(box.getX() + 6.0f, box.getBottom() - 3.6f);
                tick.lineTo(box.getRight() - 3.0f, box.getY() + 3.8f);
                g.setColour(theme::isDark ? juce::Colour(0xff111318) : juce::Colours::white);
                g.strokePath(tick, juce::PathStrokeType(1.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            g.setFont(fonts::font(12.0f, on ? fonts::Weight::semiBold : fonts::Weight::medium));
            g.setColour(on ? theme::text : theme::text.withAlpha(0.84f));
            g.drawText("Soft clip",
                       juce::Rectangle<float>(box.getRight() + 8.0f, bounds.getY(), 76.0f, bounds.getHeight()),
                       juce::Justification::centredLeft, false);
        }
    };

    int currentBendRange() const
    {
        if (auto* p = processor.parameters().getRawParameterValue(params::pitchBendRange))
            return juce::jlimit(1, 24, juce::roundToInt(p->load()));
        return 2;
    }

    void syncBendButtons()
    {
        const int cur = currentBendRange();
        const int quickBends[] = { 2, 12, 24 };
        for (int i = 0; i < 3; ++i)
            bendQuickBtns[(size_t) i].setToggleState(cur == quickBends[i], juce::dontSendNotification);
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("SETTINGS", 16, 10, 140, 22, juce::Justification::centredLeft);

        g.setFont(fonts::font(12.0f, fonts::Weight::medium));
        g.setColour(theme::text);
        g.drawText("Theme", 16, 44, 86, 26, juce::Justification::centredLeft);
        g.drawText("Scale", 16, 78, 86, 26, juce::Justification::centredLeft);
        g.drawText("Bend", 16, 112, 86, 26, juce::Justification::centredLeft);
        g.drawText("Output", 16, 148, 86, 26, juce::Justification::centredLeft);

        const auto bendValRect = juce::Rectangle<float>(138.0f, 112.0f, 46.0f, 26.0f);
        g.setColour(theme::table);
        g.fillRoundedRectangle(bendValRect, 6.0f);
        g.setColour(theme::line);
        g.drawRoundedRectangle(bendValRect.reduced(0.5f), 6.0f, 1.0f);
        g.setFont(fonts::font(11.5f, fonts::Weight::semiBold));
        g.setColour(theme::text);
        g.drawText(juce::String::fromUTF8("\xc2\xb1") + juce::String(currentBendRange()) + " st",
                   bendValRect, juce::Justification::centred, false);

        g.setFont(fonts::font(10.0f));
        g.setColour(theme::muted);
        g.drawText("Unobtrusive limiter preventing output clipping", 110, 174, getWidth() - 124, 16, juce::Justification::centredLeft);

        g.setColour(theme::line);
        g.drawHorizontalLine(198, 14.0f, (float) getWidth() - 14.0f);

        g.setFont(fonts::font(10.5f));
        g.setColour(theme::muted);
        g.drawFittedText("Catalog: " + processor.databaseFile().getFullPathName(),
                         16, getHeight() - 38, getWidth() - 32, 28, juce::Justification::centredLeft, 2);
    }

    void resized() override
    {
        int x = 108;
        for (int i = 0; i < 3; ++i)
        {
            themeBtns[(size_t) i].setBounds(x, 44, 68, 26);
            scaleBtns[(size_t) i].setBounds(x, 78, 68, 26);
            x += 74;
        }
        bendMinusBtn.setBounds(108, 112, 26, 26);
        bendPlusBtn.setBounds(188, 112, 26, 26);
        bendQuickBtns[0].setBounds(224, 112, 34, 26);
        bendQuickBtns[1].setBounds(262, 112, 36, 26);
        bendQuickBtns[2].setBounds(302, 112, 36, 26);
        softClipToggle.setBounds(104, 148, 118, 26);
    }

private:
    PlayProcessor& processor;
    std::function<void()> onRefresh;
    std::array<juce::TextButton, 3> themeBtns { juce::TextButton("Dark"), juce::TextButton("Light"), juce::TextButton("System") };
    std::array<juce::TextButton, 3> scaleBtns;
    juce::TextButton polyBtn;
    juce::TextButton bendMinusBtn, bendPlusBtn;
    std::array<juce::TextButton, 3> bendQuickBtns;
    SoftClipCheckbox softClipToggle;
};

class HelpPopoverContent final : public juce::Component
{
public:
    HelpPopoverContent()
    {
        struct LinkSpec { const char* label; const char* url; };
        const LinkSpec specs[] = {
            { "ilyaorange.gumroad.com", "https://ilyaorange.gumroad.com" },
            { "ilyaorange.bandcamp.com", "https://ilyaorange.bandcamp.com" },
            { "naukograd.bandcamp.com", "https://naukograd.bandcamp.com" },
            { "github.com/orange303-afk/sonicator", "https://github.com/orange303-afk/sonicator" },
            { "ko-fi.com/ilyaorange", "https://ko-fi.com/ilyaorange" },
            { "boosty.to/ilyaorange", "https://boosty.to/ilyaorange" }
        };
        for (size_t i = 0; i < links.size(); ++i)
        {
            links[i] = std::make_unique<juce::HyperlinkButton>(specs[i].label, juce::URL(specs[i].url));
            links[i]->setFont(fonts::font(11.0f, fonts::Weight::medium), false, juce::Justification::centredLeft);
            links[i]->setColour(juce::HyperlinkButton::textColourId, theme::accent);
            addAndMakeVisible(*links[i]);
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(15.0f, fonts::Weight::semiBold));
        g.setColour(theme::text);
        g.drawText("Sonicator Play by Ilya Orange", 18, 14, getWidth() - 36, 24, juce::Justification::centredLeft);

        g.setFont(fonts::font(11.0f, fonts::Weight::medium));
        g.setColour(theme::accent);
        g.drawText(juce::String::fromUTF8("v" SONICATOR_VERSION "  \xc2\xb7  Expressive Sampler Instrument"), 18, 38, getWidth() - 36, 18,
                   juce::Justification::centredLeft);

        g.setColour(theme::line);
        g.drawHorizontalLine(62, 16.0f, (float) getWidth() - 16.0f);

        const std::pair<const char*, const char*> rows[] = {
            { "Sample stepping", "Up / Down arrows always switch samples" },
            { "Loop & crossfade", "Drag inside loop to move | Snap chip | XF line" },
            { "Slice editing", "Dbl-click wave adds slice | Dbl-click line removes" },
            { "Export to DAW", "Right-drag region or slices, then drag highlight to DAW" },
            { "Zoom & pan", "Mouse wheel zooms at cursor | Middle-drag pans" },
            { "ADSR & Voicing", "Drag A/D/S/R on wave | Poly/Mono, Legato, Glide" },
            { "Mod Matrix & LFO", "Mod / LFO chips | 8 slots, LFO1/2 & S&H sync" },
            { "Fine knob control", "Hold Shift while dragging | Double-click to reset" }
        };
        int y = 70;
        for (const auto& [k, v] : rows)
        {
            g.setFont(fonts::font(11.0f, fonts::Weight::semiBold));
            g.setColour(theme::text);
            g.drawText(k, 18, y, 134, 19, juce::Justification::centredLeft);
            g.setFont(fonts::font(11.0f));
            g.setColour(theme::muted);
            g.drawText(v, 156, y, getWidth() - 174, 19, juce::Justification::centredLeft);
            y += 20;
        }

        const int sepY = 236;
        g.setColour(theme::line);
        g.drawHorizontalLine(sepY, 16.0f, (float) getWidth() - 16.0f);

        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("LINKS", 18, sepY + 10, 220, 16, juce::Justification::centredLeft);
        g.drawText("SUPPORT & SOURCE", getWidth() / 2 + 8, sepY + 10, 220, 16, juce::Justification::centredLeft);
    }

    void resized() override
    {
        const int topY = 264;
        const int leftX = 18;
        const int rightX = getWidth() / 2 + 8;
        const int colW = getWidth() / 2 - 26;
        const int rowH = 24;
        for (int i = 0; i < 3; ++i)
        {
            links[(size_t) i]->setBounds(leftX, topY + i * rowH, colW, rowH);
            links[(size_t) (i + 3)]->setBounds(rightX, topY + i * rowH, colW, rowH);
        }
    }

private:
    std::array<std::unique_ptr<juce::HyperlinkButton>, 6> links;
};

} // namespace

PlayEditor::PlayEditor(PlayProcessor& owner)
    : juce::AudioProcessorEditor(owner),
      processor(owner),
      browser(owner.databaseFile(), owner.settingsFile())
{
    logoDark = juce::ImageCache::getFromMemory(BinaryData::playlogodark_png, BinaryData::playlogodark_pngSize);
    logoLight = juce::ImageCache::getFromMemory(BinaryData::playlogolight_png, BinaryData::playlogolight_pngSize);
    setLookAndFeel(&lnf);
    setWantsKeyboardFocus(true);
    // Strictly omit JUCE's default bottom-right diagonal 3-stripe resize grip.
    setResizable(true, false);

    auto setupChipBtn = [this](juce::TextButton& b, const juce::String& text, bool compact = false)
    {
        if (text.isNotEmpty()) b.setButtonText(text);
        b.getProperties().set(studio::properties::chip, 2);
        if (compact) studio::setCompactChip(b, true);
        b.setWantsKeyboardFocus(false);
        b.setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(b);
    };

    setupChipBtn(presetPrevBtn, juce::String::charToString(0x2039), true);
    setupChipBtn(presetNameBtn, "Init", false);
    setupChipBtn(presetNextBtn, juce::String::charToString(0x203a), true);
    setupChipBtn(settingsBtn, "Settings", false);
    setupChipBtn(helpBtn, "?", true);

    presetPrevBtn.setTooltip("Previous preset");
    presetNameBtn.setTooltip("Open preset browser (save, load or reset to Init)");
    presetNextBtn.setTooltip("Next preset");
    settingsBtn.setTooltip("Open theme, scale and output soft-clip settings");
    helpBtn.setTooltip("About Sonicator Play, shortcuts and links");

    presetNameBtn.onClick = [this] { openPresetsPopover(); };
    presetPrevBtn.onClick = [this]
    {
        const auto list = processor.presetStore().list();
        if (list.empty()) return;
        const auto cur = processor.extraState().presetName;
        int idx = 0;
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].name == cur) { idx = (int) i; break; }
        idx = (idx - 1 + (int) list.size()) % (int) list.size();
        juce::String err;
        processor.loadPreset(list[(size_t) idx].file, err);
    };
    presetNextBtn.onClick = [this]
    {
        const auto list = processor.presetStore().list();
        if (list.empty()) return;
        const auto cur = processor.extraState().presetName;
        int idx = -1;
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].name == cur) { idx = (int) i; break; }
        idx = (idx + 1) % (int) list.size();
        juce::String err;
        processor.loadPreset(list[(size_t) idx].file, err);
    };
    settingsBtn.onClick = [this] { openSettingsPopover(); };
    helpBtn.onClick = [this] { openHelpPopover(); };

    browser.onSampleSelected = [this](const juce::File& file)
    {
        processor.requestLoadFile(file, 0, 0, false, false, browser.filterOptions().mergeStereoPairs);
    };
    browser.onFilterChanged = [this]
    {
        processor.updateBrowserContext(browser.currentFolder(), browser.currentSearch(),
                                       browser.isStarredOnly(), browser.activeTagIds(),
                                       browser.activeType(), browser.activeCategories(),
                                       browser.activeCategoryLabel());
    };
    browser.onFilterOptionsChanged = [this](const PlayBrowserPanel::FilterOptions& opts)
    {
        processor.updateBrowserFilterFlags(opts.hideEmpty, opts.hideDuplicates,
                                           opts.mergeStereoPairs, opts.showLoops, opts.showOneShots);
    };
    browser.onFileLimitChanged = [this](int limit)
    {
        processor.updateBrowserFileLimit(limit);
    };
    browser.onLayoutChanged = [this](float libFrac, float favFrac, bool libCol, bool favCol)
    {
        processor.updateBrowserSplitters(libFrac, favFrac, libCol, favCol);
    };
    browser.onShowSearchSyntaxHelp = [this] { showSearchSyntaxHelp(); };
    browser.onHideSearchSyntaxHelp = [this] { hideSearchSyntaxHelp(); };
    browser.onShowPopover = [this](std::unique_ptr<juce::Component> content,
                                   juce::Rectangle<int> screenAnchor, int w, int h)
    {
        hideSearchSyntaxHelp();
        const auto local = getLocalArea(nullptr, screenAnchor);
        popover.show(std::move(content), local, w, h, false);
    };
    browser.onDismissPopover = [this] { dismissPopover(); };
    addAndMakeVisible(browser);

    waveform.bindParams(&processor.parameters());
    waveform.onPrevSample = [this] { browser.stepSample(-1); };
    waveform.onNextSample = [this] { browser.stepSample(1); };
    waveform.onRootChipClicked = [this](juce::Rectangle<int> a) { showRootNotePicker(a); };
    waveform.onAutoResliceClicked = [this]
    {
        const float sens = processor.parameters().getRawParameterValue(params::sliceSensitivity)->load();
        processor.redetectSlices(sens);
    };
    browser.onSetStarred = [this](int64_t id, bool starred, std::function<void(juce::String)> done)
    {
        processor.setCatalogStar(id, starred, std::move(done));
    };
    waveform.onMsegChanged = [this](const EnvelopeCurve& curve, bool publish)
    {
        if (processor.stateGeneration() != lastStateGen) { waveform.cancelMsegDrag(); return; }
        auto m = processor.extraState().mseg;
        m.curve = curve;
        processor.setMseg(m, publish, lastStateGen);
    };
    waveform.onSingleEnvelopeChanged = [this](const EnvelopeCurve& env) { processor.setSingleEnvelope(env); };
    waveform.onSliceEnvelopeChanged = [this](int idx, const EnvelopeCurve& env) { processor.setSliceEnvelope(idx, env); };
    waveform.onSliceSelected = [this](int idx)
    {
        processor.selectSlice(idx);
        const int startNote = (int) std::lround(processor.parameters().getRawParameterValue(params::sliceStartNote)->load());
        processor.engine().queueUiNoteOn(startNote + idx, 0.9f);
    };
    waveform.onSlicesEdited = [this](const std::vector<int64_t>& starts)
    {
        processor.setCustomSliceStarts(starts);
    };
    waveform.onFileDropped = [this](const juce::File& file) { processor.requestLoadFile(file); };
    waveform.onAuditionNote = [this](bool down)
    {
        const auto a = processor.currentAsset();
        const int ovr = (int) std::lround(processor.parameters().getRawParameterValue(params::rootNoteOverride)->load());
        const int note = a != nullptr ? a->effectiveRootMidi(ovr) : 60;
        if (down) processor.engine().queueUiNoteOn(note, 0.92f);
        else processor.engine().queueUiNoteOff(note);
    };
    waveform.setRefToneEnabled(processor.engine().isRefToneEnabled());
    waveform.onRefToneToggled = [this](bool on)
    {
        processor.engine().setRefToneEnabled(on);
    };
    addAndMakeVisible(waveform);

    segmentedMode.setItems({ "Oneshot", "Loop", "Slice" });
    segmentedMode.setTooltip("Playback mode: Oneshot (chromatic), Loop (FL equal-power crossfade), Slice (transient kit)");
    segmentedMode.onSelect = [this](int idx)
    {
        auto* p = processor.parameters().getParameter(params::mode);
        if (p != nullptr)
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) idx));
        configureKnobsForMode((PlayMode) idx);
    };
    addAndMakeVisible(segmentedMode);

    voicingMode.setItems({ "Poly", "Mono" });
    voicingMode.setTooltip("Voice mode: Poly (up to 64 voices) or Mono (single voice with optional glide & legato)");
    voicingMode.onSelect = [this](int idx)
    {
        if (auto* p = processor.parameters().getParameter(params::polyMode))
            p->setValueNotifyingHost(idx == 1 ? 1.0f : 0.0f);
    };
    addAndMakeVisible(voicingMode);

    legatoBtn.setClickingTogglesState(true);
    legatoBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(legatoBtn, true);
    legatoBtn.setWantsKeyboardFocus(false);
    legatoBtn.setMouseClickGrabsKeyboardFocus(false);
    legatoBtn.setTooltip("Legato: overlapping notes in Mono glide pitch without retriggering sample or ADSR");
    legatoBtn.onClick = [this]
    {
        const bool on = legatoBtn.getToggleState();
        if (auto* p = processor.parameters().getParameter(params::legato))
            p->setValueNotifyingHost(on ? 1.0f : 0.0f);
        // Turning Legato on switches voicing to Mono so the user immediately hears legato behaviour.
        if (on)
        {
            if (auto* mp = processor.parameters().getParameter(params::polyMode))
                mp->setValueNotifyingHost(1.0f);
            voicingMode.setSelectedIndex(1, false);
        }
    };
    addAndMakeVisible(legatoBtn);

    for (auto& k : knobs) addAndMakeVisible(k);

    for (auto* b : { &sliceToggleA, &sliceToggleB, &sliceContBtn, &loopDirBtn, &loopSnapBtn, &filterBtn, &eqBtn, &modBtn, &lfoBtn, &msegBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(*b, true);
        b->setWantsKeyboardFocus(false);
        b->setMouseClickGrabsKeyboardFocus(false);
        addChildComponent(*b);
    }
    showSliceEnvBtn.setClickingTogglesState(true);
    showSliceEnvBtn.getProperties().set(studio::properties::chip, 2);
    showSliceEnvBtn.setWantsKeyboardFocus(false);
    showSliceEnvBtn.setMouseClickGrabsKeyboardFocus(false);
    showSliceEnvBtn.setToggleState(false, juce::dontSendNotification);
    showSliceEnvBtn.setTooltip("Toggle per-slice editable volume envelope overlay on the waveform");
    showSliceEnvBtn.onClick = [this]
    {
        waveform.setShowSliceEnvelope(showSliceEnvBtn.getToggleState());
    };
    addChildComponent(showSliceEnvBtn);

    filterBtn.setVisible(true);
    eqBtn.setVisible(true);
    modBtn.setVisible(true);
    lfoBtn.setVisible(true);
    sliceToggleA.setTooltip("Gate / Choke toggle for note-off or mutually exclusive slice playback");
    sliceToggleB.setTooltip("Slice Gate: stop slice cleanly on MIDI note-off");
    sliceContBtn.setTooltip("Continuous Play: plays from the triggered slice through the rest of the sample");
    loopDirBtn.setTooltip("Select loop playback mode (Forward crossfade, Ping-Pong, Sustain)");
    loopSnapBtn.setTooltip("Snap loop boundaries to nearest zero crossing (hold Shift while dragging to bypass)");
    filterBtn.setTooltip("Select master TPT resonant filter mode");
    eqBtn.setTooltip("Open 3-band master EQ with high-resolution FFT analyzer");
    modBtn.setTooltip("Open 8-slot Modulation Matrix (Velocity, MW, AT, Random, LFO1/2, S&H)");
    lfoBtn.setTooltip("Open dual LFO and Sample & Hold modulator settings");

    sliceToggleA.setClickingTogglesState(true);
    sliceToggleB.setClickingTogglesState(true);
    sliceContBtn.setClickingTogglesState(true);
    loopSnapBtn.setClickingTogglesState(true);
    sliceToggleA.onClick = [this]
    {
        const bool on = sliceToggleA.getToggleState();
        if (auto* p = processor.parameters().getParameter(shownMode == PlayMode::Slice ? params::sliceChoke : params::oneshotGate))
            p->setValueNotifyingHost(on ? 1.0f : 0.0f);
        // Enabling Choke in Slice mode switches voicing to Mono.
        if (shownMode == PlayMode::Slice && on)
        {
            if (auto* mp = processor.parameters().getParameter(params::polyMode))
                mp->setValueNotifyingHost(1.0f);
            voicingMode.setSelectedIndex(1, false);
        }
    };
    sliceToggleB.onClick = [this]
    {
        if (auto* p = processor.parameters().getParameter(params::sliceGate))
            p->setValueNotifyingHost(sliceToggleB.getToggleState() ? 1.0f : 0.0f);
    };
    sliceContBtn.onClick = [this]
    {
        if (auto* p = processor.parameters().getParameter(params::sliceContinuous))
            p->setValueNotifyingHost(sliceContBtn.getToggleState() ? 1.0f : 0.0f);
    };
    loopSnapBtn.onClick = [this]
    {
        if (auto* p = processor.parameters().getParameter(params::loopSnapZero))
            p->setValueNotifyingHost(loopSnapBtn.getToggleState() ? 1.0f : 0.0f);
    };
    loopDirBtn.onClick = [this] { showLoopDirPicker(loopDirBtn.getScreenBounds()); };
    filterBtn.onClick = [this] { showFilterPicker(filterBtn.getScreenBounds()); };
    eqBtn.onClick = [this] { openEqPopover(); };
    msegBtn.setTooltip("Edit the Oneshot modulation curve, destination and depth");
    msegBtn.onClick = [this]
    {
        const auto m = processor.extraState().mseg;
        juce::PopupMenu menu;
        menu.addItem(1, "Edit curve", true, waveform.editingMseg());
        menu.addItem(2, "Enable modulation", true, m.enabled);
        menu.addSeparator();
        const std::pair<ModTarget, const char*> targets[] = {
            {ModTarget::Pitch, "Pitch"}, {ModTarget::Gain, "Gain"}, {ModTarget::Pan, "Pan"},
            {ModTarget::Cutoff, "Cutoff"}, {ModTarget::Resonance, "Resonance"},
            {ModTarget::Lfo1Depth, "LFO 1 depth"}, {ModTarget::Lfo1Speed, "LFO 1 rate"},
            {ModTarget::Lfo2Depth, "LFO 2 depth"}, {ModTarget::Lfo2Speed, "LFO 2 rate"}
        };
        for (auto [target, name] : targets) menu.addItem(10 + (int)target, name, true, m.target == target);
        juce::PopupMenu depths;
        for (int i = -10; i <= 10; ++i)
            depths.addItem(100 + i, juce::String(i * 10) + "%", true, std::abs(m.depth - i / 10.0f) < 0.001f);
        menu.addSubMenu("Depth", depths);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&msegBtn),
            [safe = juce::Component::SafePointer<PlayEditor>(this), generation = processor.stateGeneration()](int id)
            {
                if (!safe || id == 0 || safe->processor.stateGeneration() != generation) return;
                if (id == 1) { safe->waveform.setMsegEditor(!safe->waveform.editingMseg()); return; }
                auto current = safe->processor.extraState().mseg;
                if (id == 2) current.enabled = !current.enabled;
                else if (id >= 90) current.depth = (id - 100) / 10.0f;
                else current.target = (ModTarget)(id - 10);
                safe->processor.setMseg(current, true, generation);
                safe->msegBtn.setToggleState(current.enabled, juce::dontSendNotification);
            });
    };
    modBtn.onClick = [this] { openModPopover(); };
    lfoBtn.onClick = [this] { openLfoPopover(); };

    contextPanel.onSelectProgram = [this](int idx) { processor.selectProgram(idx); };
    contextPanel.onSelectInstrumentSample = [this](int idx) { processor.selectInstrumentSample(idx); };
    contextPanel.onSelectTrackerSlot = [this](int idx) { processor.selectTrackerSlot(idx); };
    contextPanel.onTagClicked = [this](int64_t tagId) { browser.filterByTag(tagId); };
    addAndMakeVisible(contextPanel);

    addChildComponent(popover);
    searchSyntaxCard = std::make_unique<SearchSyntaxCard>();
    addChildComponent(*searchSyntaxCard);

    applyThemeAndScale();
    const auto extra = processor.extraState();
    sidebarWidth = extra.sidebarWidth;
    browser.setSplitterFractions(extra.browserLibFrac, extra.browserFavFrac);
    browser.setSectionCollapsed(extra.browserLibCollapsed, extra.browserFavCollapsed);
    browser.setFilterOptions({ extra.browserHideEmpty, extra.browserHideDuplicates,
                               extra.browserMergeStereoPairs, extra.browserShowLoops,
                               extra.browserShowOneShots });
    browser.setFileLimit(extra.browserFileLimit);
    browser.setFilters(extra.browserFolder, extra.browserSearch, extra.browserStarredOnly,
                       extra.browserTags, extra.browserType, extra.browserCategories,
                       extra.browserCategoryLabel);

    configureKnobsForMode(PlayMode::Oneshot);
    lastStateGen = processor.stateGeneration();
    syncFromProcessor();

    setSize(juce::roundToInt(extra.windowWidth * editorScale),
            juce::roundToInt(extra.windowHeight * editorScale));
    addMouseListener(&hoverListener, true);
    addKeyListener(&arrowKeyListener);
    browser.searchEditor().addKeyListener(&arrowKeyListener);
    initialising = false;
    startTimerHz(30);
}

PlayEditor::~PlayEditor()
{
    stopTimer();
    browser.searchEditor().removeKeyListener(&arrowKeyListener);
    removeKeyListener(&arrowKeyListener);
    removeMouseListener(&hoverListener);
    popover.dismiss();
    setLookAndFeel(nullptr);
}

void PlayEditor::applyThemeAndScale()
{
    const auto s = SettingsStore(processor.settingsFile()).load();
    theme::apply(s.theme);
    lnf.refreshColours();
    editorScale = (float) AppSettings::clampScale(s.scalePercent) * 0.01f;
    setResizeLimits(juce::roundToInt(PlayExtraState::minimumWidth * editorScale),
                    juce::roundToInt(PlayExtraState::minimumHeight * editorScale),
                    juce::roundToInt(PlayExtraState::maximumWidth * editorScale),
                    juce::roundToInt(PlayExtraState::maximumHeight * editorScale));
    repaint();
}

void PlayEditor::configureKnobsForMode(PlayMode mode)
{
    shownMode = mode;
    msegBtn.setVisible(mode == PlayMode::Oneshot);
    auto& apvts = processor.parameters();
    auto dbFmt = [](float v) { return v <= -47.9f ? "-inf" : ((v > 0.05f ? "+" : "") + juce::String(v, 1) + " dB"); };
    auto pctFmt = [](float v) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto semiFmt = [](float v) { return (v > 0.0f ? "+" : "") + juce::String(juce::roundToInt(v)) + " st"; };
    auto hzFmt = [](float v) { return v >= 1000.0f ? juce::String(v / 1000.0f, 1) + "k" : juce::String(juce::roundToInt(v)) + "Hz"; };
    auto panFmt = [](float v) { return std::abs(v) < 0.02f ? "C" : (v < 0.0f ? "L" + juce::String(juce::roundToInt(-v * 100.0f)) : "R" + juce::String(juce::roundToInt(v * 100.0f))); };
    auto biPctFmt = [](float v) { return (v > 0.01f ? "+" : "") + juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto msFmt = [](float v) { return juce::String(juce::roundToInt(v)) + " ms"; };
    auto adsrTimeFmt = [](float v)
    {
        if (v >= 1.0f) return juce::String(v, 2) + " s";
        if (v >= 0.1f) return juce::String(juce::roundToInt(v * 1000.0f)) + "ms";
        return juce::String(v * 1000.0f, 1) + "ms";
    };

    // Knobs 0..6 = Row 1 (mode/tone parameters), Knobs 7..10 = Row 2 ADSR, Knobs 11..14 = Row 2 Glide/Wide/Pan/Level.
    knobs[11].bindParameter(apvts, params::glideMs, "Glide", false, msFmt);
    knobs[11].setTooltip("Portamento glide time between notes in Mono / Legato mode");
    knobs[12].bindParameter(apvts, params::stereoWidth, "Wide", false, pctFmt);
    knobs[12].setTooltip("Stereo widener — widens stereo samples and creates mono-compatible stereo from mono");
    knobs[13].bindParameter(apvts, params::pan, "Pan", true, panFmt);
    knobs[13].setTooltip("Stereo pan offset (Shift-drag for fine control, double-click to center)");
    knobs[14].bindParameter(apvts, params::volumeDb, "Level", false, dbFmt);
    knobs[14].setTooltip("Master output gain in dB");
    knobs[11].setVisible(true);
    knobs[12].setVisible(true);
    knobs[13].setVisible(true);
    knobs[14].setVisible(true);

    if (mode == PlayMode::Instrument)
    {
        segmentedMode.setReadOnlyBadge("Instrument");
        // Row 1 (4 knobs)
        knobs[0].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
        knobs[0].setTooltip("Instrument transpose in semitones");
        knobs[1].bindParameter(apvts, params::instCutoff, "Cutoff", true, biPctFmt);
        knobs[1].setTooltip("Non-destructive filter cutoff offset relative to instrument zones");
        knobs[2].bindParameter(apvts, params::instResonance, "Reso", true, biPctFmt);
        knobs[2].setTooltip("Non-destructive filter resonance offset relative to instrument zones");
        knobs[3].bindParameter(apvts, params::velSens, "Vel Sens", false, pctFmt);
        knobs[3].setTooltip("Velocity-to-amplitude sensitivity");
        for (int i = 0; i < 4; ++i) knobs[(size_t) i].setVisible(true);
        for (int i = 4; i < 7; ++i) { knobs[(size_t) i].clearBinding(); knobs[(size_t) i].setVisible(false); }

        // Row 2 ADSR (synced bidirectionally with waveform curve)
        knobs[7].bindParameter(apvts, params::instAttack, "Attack", true, biPctFmt);
        knobs[7].setTooltip("Instrument amp envelope Attack offset (synced with curve on waveform)");
        knobs[8].bindParameter(apvts, params::instDecay, "Decay", true, biPctFmt);
        knobs[8].setTooltip("Instrument amp envelope Decay offset (synced with curve on waveform)");
        knobs[9].bindParameter(apvts, params::instSustain, "Sustain", true, biPctFmt);
        knobs[9].setTooltip("Instrument amp envelope Sustain offset (synced with curve on waveform)");
        knobs[10].bindParameter(apvts, params::instRelease, "Release", true, biPctFmt);
        knobs[10].setTooltip("Instrument amp envelope Release offset (synced with curve on waveform)");
        for (int i = 7; i < 11; ++i) knobs[(size_t) i].setVisible(true);

        sliceToggleA.setVisible(false);
        sliceToggleB.setVisible(false);
        sliceContBtn.setVisible(false);
        showSliceEnvBtn.setVisible(false);
        loopDirBtn.setVisible(false);
        loopSnapBtn.setVisible(false);
    }
    else
    {
        segmentedMode.clearReadOnlyBadge();
        segmentedMode.setSelectedIndex((int) mode, false);

        for (int i = 0; i < 7; ++i) knobs[(size_t) i].setVisible(true);

        if (mode == PlayMode::Oneshot)
        {
            knobs[0].bindParameter(apvts, params::startPos, "Start", false, pctFmt);
            knobs[0].setTooltip("Playback start point (auto-skips leading silence on fresh load)");
            knobs[1].bindParameter(apvts, params::startRand, "Rand", false, pctFmt);
            knobs[1].setTooltip("Random start point offset range per triggered note");
            knobs[2].bindParameter(apvts, params::oneshotFadeIn, "Fade In", false, pctFmt);
            knobs[2].setTooltip("Smooth raised-sine fade-in from sample start (% of active range)");
            knobs[3].bindParameter(apvts, params::oneshotFadeOut, "Fade Out", false, pctFmt);
            knobs[3].setTooltip("Smooth raised-sine fade-out into sample end (% of active range)");
            knobs[4].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
            knobs[4].setTooltip("Coarse pitch transpose in semitones");
            knobs[5].bindParameter(apvts, params::filterCutoff, "Cutoff", false, hzFmt);
            knobs[5].setTooltip("Master filter cutoff frequency");
            knobs[6].bindParameter(apvts, params::filterResonance, "Reso", false, pctFmt);
            knobs[6].setTooltip("Master filter resonance");

            knobs[7].bindParameter(apvts, params::ampAttack, "Attack", false, adsrTimeFmt);
            knobs[7].setTooltip("Key-gated Attack ramp time (synced with curve on waveform)");
            knobs[8].bindParameter(apvts, params::ampDecay, "Decay", false, adsrTimeFmt);
            knobs[8].setTooltip("Key-gated Decay time to Sustain level (synced with curve on waveform)");
            knobs[9].bindParameter(apvts, params::ampSustain, "Sustain", false, pctFmt);
            knobs[9].setTooltip("Key-hold Sustain level (synced with curve on waveform)");
            knobs[10].bindParameter(apvts, params::ampRelease, "Release", false, adsrTimeFmt);
            knobs[10].setTooltip("Post key-off Release tail time (synced with curve on waveform)");
            for (int i = 7; i < 11; ++i) knobs[(size_t) i].setVisible(true);

            sliceToggleA.setButtonText("Gate");
            sliceToggleA.setTooltip("Gate: ON stops on note-off via ADSR Release; OFF plays to sample end");
            sliceToggleA.setToggleState(apvts.getRawParameterValue(params::oneshotGate)->load() >= 0.5f, juce::dontSendNotification);
            sliceToggleA.setVisible(true);
            sliceToggleB.setVisible(false);
            sliceContBtn.setVisible(false);
            showSliceEnvBtn.setVisible(false);
            loopDirBtn.setVisible(false);
            loopSnapBtn.setVisible(false);
        }
        else if (mode == PlayMode::Loop)
        {
            knobs[0].bindParameter(apvts, params::loopStart, "Loop In", false, pctFmt);
            knobs[0].setTooltip("Loop start boundary");
            knobs[1].bindParameter(apvts, params::loopEnd, "Loop Out", false, pctFmt);
            knobs[1].setTooltip("Loop end boundary");
            knobs[2].bindParameter(apvts, params::loopCrossfade, "Xfade", false, pctFmt);
            knobs[2].setTooltip("FL-style equal-power crossfade length as % of loop");
            knobs[3].bindParameter(apvts, params::startRand, "Rand", false, pctFmt);
            knobs[3].setTooltip("Random start position offset per triggered note");
            knobs[4].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
            knobs[4].setTooltip("Coarse pitch transpose in semitones");
            knobs[5].bindParameter(apvts, params::filterCutoff, "Cutoff", false, hzFmt);
            knobs[5].setTooltip("Master filter cutoff frequency");
            knobs[6].bindParameter(apvts, params::filterResonance, "Reso", false, pctFmt);
            knobs[6].setTooltip("Master filter resonance");

            knobs[7].bindParameter(apvts, params::ampAttack, "Attack", false, adsrTimeFmt);
            knobs[7].setTooltip("Key-gated Attack ramp time (synced with curve on waveform)");
            knobs[8].bindParameter(apvts, params::ampDecay, "Decay", false, adsrTimeFmt);
            knobs[8].setTooltip("Key-gated Decay time to Sustain level (synced with curve on waveform)");
            knobs[9].bindParameter(apvts, params::ampSustain, "Sustain", false, pctFmt);
            knobs[9].setTooltip("Key-hold Sustain level (synced with curve on waveform)");
            knobs[10].bindParameter(apvts, params::ampRelease, "Release", false, adsrTimeFmt);
            knobs[10].setTooltip("Post key-off Release tail time (synced with curve on waveform)");
            for (int i = 7; i < 11; ++i) knobs[(size_t) i].setVisible(true);

            sliceToggleA.setVisible(false);
            sliceToggleB.setVisible(false);
            sliceContBtn.setVisible(false);
            showSliceEnvBtn.setVisible(false);
            loopDirBtn.setVisible(true);
            loopSnapBtn.setToggleState(apvts.getRawParameterValue(params::loopSnapZero)->load() >= 0.5f, juce::dontSendNotification);
            loopSnapBtn.setVisible(true);
        }
        else // Slice
        {
            knobs[0].bindParameter(apvts, params::sliceSensitivity, "Sens", false,
                                   [](float v) { return juce::String(juce::roundToInt(v)) + "%"; });
            knobs[0].setTooltip("Transient slice sensitivity (updates slices live as you turn)");
            knobs[1].bindParameter(apvts, params::sliceStartNote, "Start Key", false,
                                   [](float v) { return midiNoteName(juce::roundToInt(v)); });
            knobs[1].setTooltip("First MIDI note assigned to Slice 1");
            knobs[2].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
            knobs[2].setTooltip("Coarse pitch transpose in semitones");
            knobs[3].bindParameter(apvts, params::filterCutoff, "Cutoff", false, hzFmt);
            knobs[3].setTooltip("Master filter cutoff frequency");
            knobs[4].bindParameter(apvts, params::filterResonance, "Reso", false, pctFmt);
            knobs[4].setTooltip("Master filter resonance");
            knobs[5].bindParameter(apvts, params::velSens, "Vel Sens", false, pctFmt);
            knobs[5].setTooltip("Velocity-to-amplitude sensitivity");
            knobs[6].clearBinding();
            knobs[6].setVisible(false);

            for (int i = 7; i < 11; ++i) { knobs[(size_t) i].clearBinding(); knobs[(size_t) i].setVisible(false); }
            knobs[11].clearBinding();
            knobs[11].setVisible(false);

            sliceToggleA.setButtonText("Choke");
            sliceToggleA.setTooltip("Choke: triggering a new slice cuts off any ringing slice");
            sliceToggleA.setToggleState(apvts.getRawParameterValue(params::sliceChoke)->load() >= 0.5f, juce::dontSendNotification);
            sliceToggleB.setButtonText("Gate");
            sliceToggleB.setTooltip("Slice Gate: stop slice cleanly on MIDI note-off");
            sliceToggleB.setToggleState(apvts.getRawParameterValue(params::sliceGate)->load() >= 0.5f, juce::dontSendNotification);
            sliceToggleA.setVisible(true);
            sliceToggleB.setVisible(true);
            sliceContBtn.setToggleState(apvts.getRawParameterValue(params::sliceContinuous)->load() >= 0.5f, juce::dontSendNotification);
            sliceContBtn.setVisible(true);
            showSliceEnvBtn.setToggleState(waveform.isShowingSliceEnvelope(), juce::dontSendNotification);
            showSliceEnvBtn.setVisible(true);
            loopDirBtn.setVisible(false);
            loopSnapBtn.setVisible(false);
        }
    }

    waveform.setMode(mode);
    updateStatusChips();
    resized();
}

void PlayEditor::updateStatusChips()
{
    auto& apvts = processor.parameters();
    const auto asset = processor.currentAsset();
    const int ovr = (int) std::lround(apvts.getRawParameterValue(params::rootNoteOverride)->load());
    const int root = asset != nullptr ? asset->effectiveRootMidi(ovr) : (ovr >= 0 ? ovr : 60);
    const juce::String rootLabel = midiNoteName(root) + (ovr >= 0 ? "" : juce::String::fromUTF8(" \xc2\xb7 Auto"));
    waveform.setRootChipText(rootLabel);

    static const char* fNames[] = { "Filter", "LP12", "LP24", "HP12", "BP12" };
    const int fm = juce::jlimit(0, 4, (int) std::lround(apvts.getRawParameterValue(params::filterMode)->load()));
    const bool eqOn = apvts.getRawParameterValue(params::eqEnabled)->load() >= 0.5f;
    static const char* lNames[] = { "Forward", "Ping-Pong", "Sustain" };
    const int ld = juce::jlimit(0, 2, (int) std::lround(apvts.getRawParameterValue(params::loopDirection)->load()));

    bool anyModActive = false;
    bool anyLfoShActive = false;
    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto ms = (ModSource) juce::jlimit(0, 7, (int) std::lround(apvts.getRawParameterValue(params::modSlotSrc[(size_t) i])->load()));
        const auto md = (ModTarget) juce::jlimit(0, modTargetCount - 1, (int) std::lround(apvts.getRawParameterValue(params::modSlotDst[(size_t) i])->load()));
        const float ma = apvts.getRawParameterValue(params::modSlotAmt[(size_t) i])->load();
        if (ms != ModSource::Off && md != ModTarget::Off && std::abs(ma) > 0.005f
            && isModTargetAvailableInMode(md, shownMode))
        {
            anyModActive = true;
            if (ms == ModSource::Lfo1 || ms == ModSource::Lfo2 || ms == ModSource::SampleAndHold)
                anyLfoShActive = true;
        }
    }

    filterBtn.setButtonText(fNames[fm]);
    filterBtn.setToggleState(fm > 0, juce::dontSendNotification);
    eqBtn.setToggleState(eqOn, juce::dontSendNotification);
    modBtn.setToggleState(anyModActive, juce::dontSendNotification);
    lfoBtn.setToggleState(anyLfoShActive, juce::dontSendNotification);
    loopDirBtn.setButtonText(lNames[ld]);
    loopSnapBtn.setToggleState(apvts.getRawParameterValue(params::loopSnapZero)->load() >= 0.5f, juce::dontSendNotification);
    sliceContBtn.setToggleState(apvts.getRawParameterValue(params::sliceContinuous)->load() >= 0.5f, juce::dontSendNotification);
    showSliceEnvBtn.setToggleState(waveform.isShowingSliceEnvelope(), juce::dontSendNotification);

    const bool mono = apvts.getRawParameterValue(params::polyMode)->load() >= 0.5f;
    voicingMode.setSelectedIndex(mono ? 1 : 0, false);
    const bool leg = apvts.getRawParameterValue(params::legato)->load() >= 0.5f;
    legatoBtn.setToggleState(leg, juce::dontSendNotification);
}

void PlayEditor::syncFromProcessor()
{
    const auto asset = processor.currentAsset();
    const auto extra = processor.extraState();
    presetNameBtn.setButtonText(extra.presetName.isNotEmpty() ? extra.presetName : "Init");
    waveform.setAsset(asset);
    waveform.setRefToneEnabled(processor.engine().isRefToneEnabled());
    msegBtn.setToggleState(extra.mseg.enabled, juce::dontSendNotification);
    waveform.setMsegCurve(extra.mseg.curve);
    waveform.setSingleEnvelope(extra.singleEnvelope);
    waveform.setSlices(processor.sliceRegions(), extra.selectedSlice);
    contextPanel.setAsset(asset);
    if (asset != nullptr) browser.setSelectedFilePath(asset->file.getFullPathName());

    const auto m = (PlayMode) juce::jlimit(0, 3, (int) std::lround(processor.parameters().getRawParameterValue(params::mode)->load()));
    if (m != shownMode) configureKnobsForMode(m);
    else updateStatusChips();
}

void PlayEditor::timerCallback()
{
    // Drain retired asset/slice shared_ptrs cleanly off the audio thread.
    processor.engine().drainRetired();

    const int sg = processor.stateGeneration();
    const int ag = processor.assetGeneration();
    if (sg != lastStateGen || ag != lastAssetGen)
    {
        waveform.cancelMsegDrag();
        lastStateGen = sg;
        lastAssetGen = ag;
        syncFromProcessor();
    }
    else
    {
        const auto m = (PlayMode) juce::jlimit(0, 3, (int) std::lround(processor.parameters().getRawParameterValue(params::mode)->load()));
        if (m != shownMode) configureKnobsForMode(m);
        updateStatusChips();
    }

    lastTel = processor.engine().readTelemetry();
    const float decay = 0.80f;
    meterL = juce::jmax(lastTel.peakL, meterL * decay);
    meterR = juce::jmax(lastTel.peakR, meterR * decay);
    activeVoices = lastTel.activeVoices;
    lastMidiNote = lastTel.lastNote;

    waveform.pollParameterChanges();
    waveform.setTelemetry(lastTel);
    contextPanel.setTelemetry(lastTel);
    repaint(meterRect.toNearestInt().expanded(2));
    repaint(0, getHeight() - kStatusH, getWidth(), kStatusH);
}

void PlayEditor::setHoverHint(const juce::String& hint)
{
    if (hoverHint != hint)
    {
        hoverHint = hint;
        repaint(0, getHeight() - kStatusH, getWidth(), kStatusH);
    }
}

void PlayEditor::ensureArrowKeyFocusAfterClick(const juce::MouseEvent& ev)
{
    if (popover.isShowingContent()) return;
    if (dynamic_cast<juce::TextEditor*>(ev.eventComponent) != nullptr) return;
    if (! hasKeyboardFocus(false))
        grabKeyboardFocus();
}

bool PlayEditor::GlobalArrowKeyListener::keyPressed(const juce::KeyPress& key, juce::Component*)
{
    if (editor.popover.isShowingContent()) return false;
    if (key == juce::KeyPress::downKey) { editor.browser.stepSample(1); return true; }
    if (key == juce::KeyPress::upKey) { editor.browser.stepSample(-1); return true; }
    return false;
}

void PlayEditor::updateHoverHintFromEvent(const juce::MouseEvent& ev)
{
    if (ev.eventComponent == nullptr) { setHoverHint({}); return; }
    if (ev.eventComponent == &waveform)
    {
        setHoverHint(waveform.currentHoverHint());
        return;
    }
    for (juce::Component* c = ev.eventComponent; c != nullptr && c != this; c = c->getParentComponent())
    {
        if (auto* ttc = dynamic_cast<juce::TooltipClient*>(c))
        {
            const auto tip = ttc->getTooltip();
            if (tip.isNotEmpty())
            {
                setHoverHint(tip);
                return;
            }
        }
    }
    setHoverHint({});
}

void PlayEditor::showSearchSyntaxHelp()
{
    if (searchSyntaxCard == nullptr || popover.isShowingContent()) return;
    const int cardW = juce::jlimit(320, 480, getWidth() - 32);
    const int cardH = searchSyntaxCard->preferredHeight(cardW);
    const int x = juce::jlimit(12, juce::jmax(12, getWidth() - cardW - 12), browser.getX());
    const int y = juce::jlimit(12, juce::jmax(12, getHeight() - cardH - 12), browser.getY() + 34);
    searchSyntaxCard->setBounds(x, y, cardW, cardH);
    searchSyntaxCard->setVisible(true);
    searchSyntaxCard->toFront(false);
    popover.toFront(false);
    browser.setSearchSyntaxHelpVisible(true);
}

void PlayEditor::hideSearchSyntaxHelp()
{
    if (searchSyntaxCard != nullptr && searchSyntaxCard->isVisible())
        searchSyntaxCard->setVisible(false);
    browser.setSearchSyntaxHelpVisible(false);
}

void PlayEditor::openPresetsPopover()
{
    hideSearchSyntaxHelp();
    auto content = std::make_unique<PresetPopoverContent>(processor, [this] { dismissPopover(); });
    popover.show(std::move(content), presetNameBtn.getBoundsInParent(), 360, 300, false);
}

void PlayEditor::openEqPopover()
{
    hideSearchSyntaxHelp();
    auto content = std::make_unique<PlayEqPopover>(processor.parameters(), processor.engine());
    popover.show(std::move(content), eqBtn.getBoundsInParent(), 520, 308, false);
}

void PlayEditor::openModPopover()
{
    hideSearchSyntaxHelp();
    auto content = std::make_unique<PlayModPopover>(
        processor.parameters(),
        processor.engine(),
        [this] { openLfoPopover(0); });
    popover.show(std::move(content), modBtn.getBoundsInParent(),
                 PlayModPopover::preferredWidth, PlayModPopover::preferredHeight, false);
}

void PlayEditor::openLfoPopover(int initialTab)
{
    hideSearchSyntaxHelp();
    auto content = std::make_unique<PlayLfoPopover>(
        processor.parameters(),
        processor.engine(),
        [this] { openModPopover(); },
        initialTab);
    popover.show(std::move(content), lfoBtn.getBoundsInParent(),
                 PlayLfoPopover::preferredWidth, PlayLfoPopover::preferredHeight, false);
}

void PlayEditor::openSettingsPopover()
{
    hideSearchSyntaxHelp();
    auto content = std::make_unique<SettingsPopoverContent>(processor, [this]
    {
        applyThemeAndScale();
        setSize(juce::roundToInt(processor.extraState().windowWidth * editorScale),
                juce::roundToInt(processor.extraState().windowHeight * editorScale));
    });
    popover.show(std::move(content), settingsBtn.getBoundsInParent(), 360, 252, false);
}

void PlayEditor::openHelpPopover()
{
    hideSearchSyntaxHelp();
    popover.show(std::make_unique<HelpPopoverContent>(), {}, 500, 360, true);
}

void PlayEditor::dismissPopover()
{
    popover.dismiss();
}

void PlayEditor::showFilterPicker(juce::Rectangle<int> anchor)
{
    const auto local = getLocalArea(nullptr, anchor);
    const int cur = (int) std::lround(processor.parameters().getRawParameterValue(params::filterMode)->load());
    auto picker = std::make_unique<PlayPickerList>(
        "Filter Mode",
        juce::StringArray { "Off", "Low-Pass 12 dB", "Low-Pass 24 dB", "High-Pass 12 dB", "Band-Pass 12 dB" },
        cur,
        [this](int idx)
        {
            if (auto* p = processor.parameters().getParameter(params::filterMode))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) idx));
            updateStatusChips();
            dismissPopover();
        });
    popover.show(std::move(picker), local, 200, 184, false);
}

void PlayEditor::showLoopDirPicker(juce::Rectangle<int> anchor)
{
    const auto local = getLocalArea(nullptr, anchor);
    const int cur = (int) std::lround(processor.parameters().getRawParameterValue(params::loopDirection)->load());
    auto picker = std::make_unique<PlayPickerList>(
        "Loop Direction",
        juce::StringArray { "Forward (Crossfade)", "Ping-Pong", "Sustain Loop" },
        cur,
        [this](int idx)
        {
            if (auto* p = processor.parameters().getParameter(params::loopDirection))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) idx));
            updateStatusChips();
            dismissPopover();
        });
    popover.show(std::move(picker), local, 200, 128, false);
}

void PlayEditor::showRootNotePicker(juce::Rectangle<int> anchor)
{
    const auto local = getLocalArea(nullptr, anchor);
    juce::StringArray labels;
    labels.add("Auto (Catalog / Chunk)");
    for (int m = 24; m <= 96; ++m) labels.add(midiNoteName(m) + " (" + juce::String(m) + ")");
    const int ovr = (int) std::lround(processor.parameters().getRawParameterValue(params::rootNoteOverride)->load());
    const int cur = ovr >= 24 && ovr <= 96 ? (ovr - 24 + 1) : 0;
    auto picker = std::make_unique<PlayPickerList>(
        "Root Note", labels, cur,
        [this](int idx)
        {
            const int val = idx == 0 ? -1 : (24 + idx - 1);
            if (auto* p = processor.parameters().getParameter(params::rootNoteOverride))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) val));
            updateStatusChips();
            dismissPopover();
        });
    popover.show(std::move(picker), local, 210, 280, false);
}

void PlayEditor::paintHeaderBrand(juce::Graphics& g, juce::Rectangle<float> area)
{
    const auto& logo = theme::isDark ? logoDark : logoLight;
    if (logo.isValid())
    {
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImageWithin(logo,
                          juce::roundToInt(area.getX() + 2.0f),
                          juce::roundToInt(area.getY() + 8.0f),
                          juce::roundToInt(area.getWidth() - 4.0f),
                          juce::roundToInt(area.getHeight() - 16.0f),
                          juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yMid);
        return;
    }
    g.setFont(fonts::font(16.0f, fonts::Weight::bold).withExtraKerningFactor(0.11f));
    g.setColour(theme::text);
    g.drawText("SONICATOR PLAY", area, juce::Justification::centredLeft, false);
}

void PlayEditor::paintPeakMeter(juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour(theme::table);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);

    const float barH = (r.getHeight() - 8.0f) * 0.5f;
    const float innerW = r.getWidth() - 8.0f;
    auto drawCh = [&](float y, float lvl)
    {
        const float norm = juce::jlimit(0.0f, 1.0f, std::sqrt(lvl));
        g.setColour(theme::raised);
        g.fillRoundedRectangle(r.getX() + 4.0f, y, innerW, barH, 1.5f);
        if (norm > 0.01f)
        {
            g.setColour(lvl > 0.96f ? theme::danger : theme::accent);
            g.fillRoundedRectangle(r.getX() + 4.0f, y, innerW * norm, barH, 1.5f);
        }
    };
    drawCh(r.getY() + 3.0f, meterL);
    drawCh(r.getY() + 5.0f + barH, meterR);
}

void PlayEditor::paintStatusBar(juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour(theme::panel);
    g.fillRect(r);
    g.setColour(theme::line);
    g.drawHorizontalLine(juce::roundToInt(r.getY()), 0.0f, r.getRight());

    const bool showingHint = hoverHint.isNotEmpty();
    const auto dotCol = showingHint ? theme::accent
                      : (processor.isLoading() ? theme::accent
                         : (activeVoices > 0 ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff3fb950)));
    g.setColour(dotCol);
    g.fillEllipse(r.getX() + 14.0f, r.getCentreY() - 3.5f, 7.0f, 7.0f);

    const float textAvailW = juce::jmax(100.0f, r.getWidth() - 248.0f);
    juce::String leftText;
    if (showingHint)
    {
        leftText = hoverHint;
    }
    else
    {
        const auto asset = processor.currentAsset();
        if (asset != nullptr && asset->file.getFullPathName().isNotEmpty())
            leftText = asset->file.getFullPathName();
        else
            leftText = processor.lastStatusMessage();
    }

    g.setFont(fonts::font(11.0f, showingHint ? fonts::Weight::medium : fonts::Weight::regular));
    g.setColour(showingHint ? theme::text.withAlpha(0.92f) : theme::muted);
    // Smart middle-elision for long file paths so drive + parent + filename remain visible.
    if (! showingHint && juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), leftText) > textAvailW && leftText.length() > 28)
    {
        const int keepHead = 18;
        int keepTail = leftText.length() - keepHead - 4;
        while (keepTail > 16)
        {
            const juce::String candidate = leftText.substring(0, keepHead)
                + juce::String::fromUTF8("\xe2\x80\xa6")
                + leftText.substring(leftText.length() - keepTail);
            if (juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), candidate) <= textAvailW)
            {
                leftText = candidate;
                break;
            }
            keepTail -= 3;
        }
    }
    g.drawText(leftText,
               juce::Rectangle<float>(r.getX() + 28.0f, r.getY(), textAvailW, r.getHeight()),
               juce::Justification::centredLeft, true);

    const bool mono = processor.parameters().getRawParameterValue(params::polyMode)->load() >= 0.5f;
    juce::String rightText = mono ? ("Mono  " + juce::String::fromUTF8("\xc2\xb7") + "  Voices: " + juce::String(activeVoices) + "/1")
                                  : ("Voices: " + juce::String(activeVoices) + "/64");
    if (lastMidiNote >= 0) rightText << juce::String::fromUTF8("  \xc2\xb7  ") << midiNoteName(lastMidiNote);
    g.setFont(fonts::font(10.5f, fonts::Weight::medium));
    g.setColour(theme::muted);
    g.drawText(rightText,
               juce::Rectangle<float>(r.getRight() - 210.0f, r.getY(), 198.0f, r.getHeight()),
               juce::Justification::centredRight, false);
}

void PlayEditor::paint(juce::Graphics& g)
{
    g.fillAll(theme::background);

    // Header surface
    g.setColour(theme::panel);
    g.fillRect(0, 0, getWidth(), kHeaderH);
    g.setColour(theme::line);
    g.drawHorizontalLine(kHeaderH - 1, 0.0f, (float) getWidth());

    paintHeaderBrand(g, juce::Rectangle<float>((float) kPad, 0.0f, 224.0f, (float) kHeaderH));
    paintPeakMeter(g, meterRect);

    // Subtle divider between ADSR group and Glide/Pan/Level in Row 2 (omitted in Slice mode)
    if (shownMode != PlayMode::Slice && ! row2SeparatorArea.isEmpty())
    {
        g.setColour(theme::line.brighter(theme::isDark ? 0.18f : -0.05f));
        g.drawVerticalLine(row2SeparatorArea.getCentreX(),
                           (float) row2SeparatorArea.getY() + 12.0f,
                           (float) row2SeparatorArea.getBottom() - 12.0f);
    }

    // Splitter line hint
    if (! splitterRect.isEmpty())
    {
        g.setColour(draggingSplitter ? theme::accent : theme::line.withAlpha(0.75f));
        g.fillRoundedRectangle((float) splitterRect.getCentreX() - 1.0f,
                               (float) splitterRect.getCentreY() - 24.0f, 2.0f, 48.0f, 1.0f);
    }

    paintStatusBar(g, juce::Rectangle<float>(0.0f, (float) (getHeight() - kStatusH),
                                             (float) getWidth(), (float) kStatusH));
}

void PlayEditor::resized()
{
    const int w = getWidth();
    const int h = getHeight();

    // Header layout
    const int presetBarW = juce::jlimit(220, 360, w / 3);
    const int presetX = (w - presetBarW) / 2;
    const int hy = (kHeaderH - 28) / 2;
    presetPrevBtn.setBounds(presetX, hy, 28, 28);
    presetNameBtn.setBounds(presetX + 32, hy, presetBarW - 64, 28);
    presetNextBtn.setBounds(presetX + presetBarW - 28, hy, 28, 28);

    helpBtn.setBounds(w - kPad - 30, hy, 30, 28);
    settingsBtn.setBounds(helpBtn.getX() - 80, hy, 74, 28);
    meterRect = juce::Rectangle<float>((float) (settingsBtn.getX() - 78), (float) (kHeaderH - 18) * 0.5f, 66.0f, 18.0f);

    // Main body
    auto body = juce::Rectangle<int>(0, kHeaderH, w, h - kHeaderH - kStatusH).reduced(kPad);
    sidebarWidth = juce::jlimit(210, juce::jmin(360, body.getWidth() / 3), sidebarWidth);
    browser.setBounds(body.removeFromLeft(sidebarWidth));
    splitterRect = body.removeFromLeft(kSplitterW);

    // Right column: waveform hero + 2-row Studio bottom control deck
    const int deckH = 194;
    auto deck = body.removeFromBottom(deckH);
    body.removeFromBottom(10);
    waveform.setBounds(body);

    const int contextW = juce::jlimit(196, 284, deck.getWidth() / 3);
    auto rightCol = deck.removeFromRight(contextW);
    deck.removeFromRight(12);

    // Right top strip: Poly/Mono voicing bar + Legato chip aligned with mode bar
    auto voicingRow = rightCol.removeFromTop(32);
    const bool compactRight = voicingRow.getWidth() < 230;
    const int legW = compactRight ? 54 : 62;
    const int voiceW = juce::jmin(compactRight ? 96 : 112, voicingRow.getWidth() - legW - 6);
    const int vy = voicingRow.getY() + (voicingRow.getHeight() - 26) / 2;
    voicingMode.setBounds(voicingRow.getX(), vy, voiceW, 26);
    legatoBtn.setBounds(voicingMode.getRight() + 6, vy, legW, 26);
    rightCol.removeFromTop(6);
    contextPanel.setBounds(rightCol);

    auto topRow = deck.removeFromTop(32);
    // Compute exact chip row width so segmentedMode + all chips always fit even at 940px min width.
    const bool compact = topRow.getWidth() < 510;
    const int chipGap = compact ? 3 : 5;
    int chipsW = 0;
    auto addChipW = [&](juce::TextButton& b, int cw) { if (b.isVisible()) chipsW += cw + chipGap; };
    const int wLoopDir = compact ? 60 : 72;
    const int wLoopSnap = compact ? 36 : 44;
    const int wToggleA = shownMode == PlayMode::Slice ? (compact ? 42 : 50) : (compact ? 38 : 44);
    const int wToggleB = compact ? 35 : 42;
    const int wSliceCont = compact ? 35 : 42;
    const int wFilter = compact ? 40 : 48;
    const int wEq = compact ? 28 : 34;
    const int wMod = compact ? 34 : 40;
    const int wLfo = compact ? 32 : 38;
    addChipW(loopDirBtn, wLoopDir);
    addChipW(loopSnapBtn, wLoopSnap);
    addChipW(sliceToggleA, wToggleA);
    addChipW(sliceToggleB, wToggleB);
    addChipW(sliceContBtn, wSliceCont);
    addChipW(filterBtn, wFilter);
    addChipW(eqBtn, wEq);
    addChipW(modBtn, wMod);
    addChipW(lfoBtn, wLfo);
    addChipW(msegBtn, compact ? 41 : 48);

    const int modeW = juce::jlimit(142, 210, topRow.getWidth() - chipsW - 6);
    segmentedMode.setBounds(topRow.removeFromLeft(modeW).withSizeKeepingCentre(modeW, 26));
    topRow.removeFromLeft(compact ? 5 : 7);

    auto placeChip = [&](juce::TextButton& btn, int width)
    {
        if (! btn.isVisible()) return;
        const int cy = topRow.getY() + (topRow.getHeight() - 26) / 2;
        btn.setBounds(topRow.getX(), cy, width, 26);
        topRow.removeFromLeft(width + chipGap);
    };
    if (loopDirBtn.isVisible()) placeChip(loopDirBtn, wLoopDir);
    if (loopSnapBtn.isVisible()) placeChip(loopSnapBtn, wLoopSnap);
    if (sliceToggleA.isVisible()) placeChip(sliceToggleA, wToggleA);
    if (sliceToggleB.isVisible()) placeChip(sliceToggleB, wToggleB);
    if (sliceContBtn.isVisible()) placeChip(sliceContBtn, wSliceCont);
    placeChip(filterBtn, wFilter);
    placeChip(eqBtn, wEq);
    placeChip(modBtn, wMod);
    placeChip(lfoBtn, wLfo);
    placeChip(msegBtn, compact ? 41 : 48);

    deck.removeFromTop(6);
    auto row1 = deck.removeFromTop(74);
    deck.removeFromTop(6);
    auto row2 = deck;

    // Row 1: lay out visible knobs (4 Instrument, 6 Slice, 7 Oneshot & Loop)
    const int row1Count = (shownMode == PlayMode::Instrument) ? 4
                        : ((shownMode == PlayMode::Oneshot || shownMode == PlayMode::Loop) ? 7 : 6);
    const int kw1 = row1.getWidth() / row1Count;
    for (int i = 0; i < row1Count; ++i)
        knobs[(size_t) i].setBounds(row1.getX() + i * kw1, row1.getY(), kw1, row1.getHeight());

    // Row 2: 4 ADSR knobs | divider | 4 output knobs (Glide, Wide, Pan, Level)
    const int sepW = 8;
    const int kw2 = (row2.getWidth() - sepW) / 8;
    const int adsrW = kw2 * 4;
    sliceEnvHintArea = juce::Rectangle<int>(row2.getX(), row2.getY(), adsrW, row2.getHeight());
    if (showSliceEnvBtn.isVisible())
    {
        const int bw = juce::jmin(184, adsrW - 24);
        showSliceEnvBtn.setBounds(sliceEnvHintArea.withSizeKeepingCentre(bw, 30));
    }
    for (int i = 0; i < 4; ++i)
        knobs[(size_t) (7 + i)].setBounds(row2.getX() + i * kw2, row2.getY(), kw2, row2.getHeight());

    row2SeparatorArea = juce::Rectangle<int>(row2.getX() + adsrW, row2.getY(), sepW, row2.getHeight());
    const int outX = row2.getX() + adsrW + sepW;
    const int outW = (row2.getRight() - outX) / 4;
    for (int i = 0; i < 4; ++i)
        knobs[(size_t) (11 + i)].setBounds(outX + i * outW, row2.getY(), outW, row2.getHeight());

    if (shownMode == PlayMode::Instrument || shownMode == PlayMode::Slice)
    {
        const int first = shownMode == PlayMode::Instrument ? 1 : 3;
        const int leftWidth = knobs[12].getX() - row1.getX();
        for (int i = 0; i < first; ++i)
            knobs[(size_t)i].setBounds(row1.getX() + i * leftWidth / first, row1.getY(),
                                        leftWidth / first, row1.getHeight());
        for (int i = 0; i < 3; ++i)
            knobs[(size_t)(first+i)].setBounds(knobs[(size_t)(12+i)].getBounds().withY(row1.getY()).withHeight(row1.getHeight()));
    }
    popover.setBounds(getLocalBounds());
    hideSearchSyntaxHelp();

    if (! initialising)
        processor.updateWindowSize(juce::roundToInt(w / editorScale), juce::roundToInt(h / editorScale));
}

void PlayEditor::mouseDown(const juce::MouseEvent& e)
{
    if (! hasKeyboardFocus(true)) grabKeyboardFocus();
    if (splitterRect.contains(e.getPosition()))
    {
        draggingSplitter = true;
        splitterStartWidth = sidebarWidth;
        splitterStartX = e.x;
        repaint();
        return;
    }
    juce::AudioProcessorEditor::mouseDown(e);
}

void PlayEditor::mouseDrag(const juce::MouseEvent& e)
{
    if (! draggingSplitter) return;
    sidebarWidth = juce::jlimit(210, 380, splitterStartWidth + (e.x - splitterStartX));
    processor.updateSidebarWidth(sidebarWidth);
    resized();
    repaint();
}

void PlayEditor::mouseUp(const juce::MouseEvent&)
{
    if (draggingSplitter)
    {
        draggingSplitter = false;
        repaint();
    }
}

void PlayEditor::mouseMove(const juce::MouseEvent& e)
{
    setMouseCursor(splitterRect.contains(e.getPosition())
                       ? juce::MouseCursor::LeftRightResizeCursor
                       : juce::MouseCursor::NormalCursor);
}

bool PlayEditor::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && popover.isShowingContent())
    {
        dismissPopover();
        return true;
    }
    if (key == juce::KeyPress::downKey) { browser.stepSample(1); return true; }
    if (key == juce::KeyPress::upKey) { browser.stepSample(-1); return true; }
    return false;
}

} // namespace sonicator::play
