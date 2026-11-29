#pragma once
#include <juce_core/juce_core.h>

namespace sonicator::about
{
// The words the About page shows. Both the application's Settings page and the ReaSonicator popup
// read them from here, so a credit or a claim can never drift between the two windows.
juce::String productName();
juce::String authorName();
juce::String supportText();
juce::String creditsText();
} // namespace sonicator::about
