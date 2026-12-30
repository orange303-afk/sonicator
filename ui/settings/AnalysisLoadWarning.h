#pragma once
#include "ui/shell/Theme.h"

namespace sonicator::analysisLoadUi
{
inline constexpr auto warning =
    "Unlimited uses all available logical processors and can cause sustained high CPU load. "
    "Overclocked or undervolted CPUs may become unstable. Use at your own risk. "
    "Choose Balanced or Eco for a lighter load.";

inline void updateColours(juce::ComboBox& box)
{
    const int unlimited = (int) AppSettings::Load::Unlimited;
    juce::PopupMenu::MenuItemIterator items(*box.getRootMenu());
    while (items.next())
        if (items.getItem().itemID == unlimited)
            items.getItem().setColour(theme::danger);
    box.setColour(juce::ComboBox::textColourId,
                  box.getSelectedId() == unlimited ? theme::danger : theme::text);
}

// Both controls are standalone only. Require an explicit action to accept:
// neither Return nor Escape should start a full-CPU scan by accident.
inline void confirmUnlimited(juce::Component& owner, std::function<void()> accept)
{
    auto* alert = new juce::AlertWindow("Enable Unlimited analysis?", warning,
                                       juce::MessageBoxIconType::WarningIcon);
    alert->setLookAndFeel(&owner.getLookAndFeel());
    alert->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::returnKey),
                     juce::KeyPress(juce::KeyPress::escapeKey));
    alert->addButton("Use Unlimited", 1);
    alert->centreAroundComponent(&owner, alert->getWidth(), alert->getHeight());
    alert->enterModalState(true, juce::ModalCallbackFunction::create(
        [accept = std::move(accept)](int result) { if (result == 1) accept(); }), true);
}
}
