#pragma once
#include "core/export/ExternalFileDrag.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator::rea
{
// Starts the OS file drag for the selected rows. The primary path is the same one the application
// uses for its library rows; when REAPER refuses it, the files are still importable through
// REAPER's own command, in the order the user selected them.
// Returns true when the gesture did something: started a drag, or imported after a refusal.
bool dragOut(const juce::StringArray& paths, juce::Component* source);
} // namespace sonicator::rea
