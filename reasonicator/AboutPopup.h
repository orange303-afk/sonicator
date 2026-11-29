#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator::rea
{
// The application's About information in a callout anchored to the "?" button: the same product,
// version, support note, links and credits as Settings -> About. It closes on its own cross or on a
// click anywhere outside it, and it fits the width of the docked panel it is opened from.
void showAboutPopup(juce::Component& anchor, int availableWidth, int availableHeight);
} // namespace sonicator::rea
