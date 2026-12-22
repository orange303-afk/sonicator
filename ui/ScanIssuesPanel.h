#pragma once
#include "core/jobs/ScanIssues.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/Theme.h"
#include <array>

namespace sonicator
{
class ScanIssuesPanel final : public juce::Component, private juce::ListBoxModel
{
public:
    using Groups = std::array<std::vector<ScanIssues::Entry>, 3>;
    ScanIssuesPanel(Groups failures, const juce::StringArray& stalls, bool busy,
                    std::function<void(int)> action)
        : groups(std::move(failures)), warnings(stalls), onAction(std::move(action))
    {
        addAndMakeVisible(heading);
        heading.setFont(fonts::font(14, fonts::Weight::semiBold));
        heading.setColour(juce::Label::textColourId, theme::text);
        heading.setText(busy ? "Scan in progress. Reopen after it stops to retry failed files."
                             : "Retry only failed files in the selected stage.", juce::dontSendNotification);
        addAndMakeVisible(list);
        list.setModel(this);
        list.setRowHeight(70);
        list.setColour(juce::ListBox::backgroundColourId, theme::panel);
        list.updateContent();
        for (int i = 0; i < 3; ++i)
        {
            auto& button = retry[i];
            button.setButtonText("Retry " + stage(i).toLowerCase() + " (" + juce::String((int)groups[i].size()) + ")");
            addAndMakeVisible(button);
            button.setEnabled(!busy && !groups[i].empty());
            button.onClick = [this, i] { finish(i); };
        }
        addAndMakeVisible(clear);
        clear.setEnabled(!busy);
        clear.setTooltip("Dismiss these reports without changing files or catalog records");
        clear.onClick = [this] { finish(-1); };
        addAndMakeVisible(close);
        close.onClick = [this] { finish(-2); };
        setSize(820, 438);
    }
    ~ScanIssuesPanel() override { list.setModel(nullptr); }

    void paint(juce::Graphics& g) override { g.fillAll(theme::background); }

    void resized() override
    {
        auto area = getLocalBounds().reduced(16);
        auto top = area.removeFromTop(32);
        clear.setBounds(top.removeFromRight(100));
        heading.setBounds(top);
        area.removeFromTop(12);
        auto buttons = area.removeFromBottom(34);
        close.setBounds(buttons.removeFromRight(86));
        const int width = buttons.getWidth() / 3;
        for (auto& b : retry) b.setBounds(buttons.removeFromLeft(width).withTrimmedRight(8));
        area.removeFromBottom(14);
        list.setBounds(area);
    }

private:
    static juce::String stage(int i)
    {
        return i == 0 ? "Indexing" : i == 1 ? "Metadata" : "Spectra";
    }

    int getNumRows() override
    {
        return warnings.size() + (int)(groups[0].size() + groups[1].size() + groups[2].size());
    }

    struct Row { juce::String stage, path, reason; };
    Row row(int i) const
    {
        if (i < 0) return {};
        if (i < warnings.size()) return { "No progress", warnings[i], "Possible decoder stall. No progress for 60 seconds." };
        i -= warnings.size();
        for (int k = 0; k < 3; ++k)
        {
            if (i < (int)groups[k].size())
            {
                const auto& item = groups[k][(size_t)i];
                return {stage(k), item.path, item.reason};
            }
            i -= (int)groups[k].size();
        }
        return {};
    }

    juce::String getTooltipForRow(int i) override
    {
        const auto item = row(i);
        return item.path + "\n" + item.reason;
    }

    void paintListBoxItem(int i, juce::Graphics& g, int w, int h, bool selected) override
    {
        const auto item = row(i);
        if (item.path.isEmpty()) return;
        g.fillAll(selected ? theme::selection : i % 2 ? theme::rowAlternate : theme::panel);
        g.setFont(fonts::font(12, fonts::Weight::semiBold));
        g.setColour(theme::accent);
        g.drawText(item.stage, 12, 6, 96, 19, juce::Justification::centredLeft);
        g.setColour(theme::text);
        g.setFont(fonts::font(13, fonts::Weight::semiBold));
        g.drawText(juce::File(item.path).getFileName(), 114, 6, w-126, 19, juce::Justification::centredLeft);
        g.setFont(fonts::font(12));
        g.drawText(item.reason, 114, 25, w-126, 18, juce::Justification::centredLeft);
        g.setColour(theme::muted);
        g.drawText(item.path, 114, 43, w-126, 19, juce::Justification::centredLeft);
        g.setColour(theme::line);
        g.fillRect(0, h-1, w, 1);
    }

    void finish(int command)
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>()) window->exitModalState(0);
        if (command != -2) onAction(command);
    }

    Groups groups;
    juce::StringArray warnings;
    std::function<void(int)> onAction;
    juce::ListBox list;
    juce::Label heading;
    juce::TextButton clear { "Clear list" }, close { "Close" };
    std::array<juce::TextButton, 3> retry;
};
}
