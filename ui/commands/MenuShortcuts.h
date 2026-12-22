#pragma once
#include "ShortcutBindings.h"

namespace sonicator
{
// Owned by the same window as the router. Resolve on each menu opening so a profile
// change (including an explicitly empty binding) takes effect without rebuilding the UI.
class MenuShortcuts
{
public:
    MenuShortcuts() = default;
    MenuShortcuts(const CommandRegistry& registry, const ShortcutProfile& shortcuts)
        : commands(&registry), profile(&shortcuts) {}

    juce::String text(const juce::String& id) const
    {
        if (!commands || !profile->readable) return {};
        const auto* command = commands->find(id);
        return command ? formatShortcuts(effectiveShortcuts(*command, *profile)) : juce::String();
    }

    juce::PopupMenu::Item item(int menuId, const juce::String& label, const juce::String& command,
                               bool enabled = true) const
    {
        juce::PopupMenu::Item result(label);
        result.itemID = menuId;
        result.isEnabled = enabled;
        result.shortcutKeyDescription = text(command);
        return result;
    }

    bool hasRegistry() const { return commands != nullptr; }

private:
    const CommandRegistry* commands = nullptr;
    const ShortcutProfile* profile = nullptr;
};
}
