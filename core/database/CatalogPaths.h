#pragma once
#include <juce_core/juce_core.h>

namespace sonicator
{
// Where the application keeps its catalog when the settings do not name another file. It lives in
// the core rather than in the application window so a second window on the same catalog (the DAW
// plug-in, the REAPER extension) can resolve the path without linking the whole main window, which
// drags in the neural classifier and, with it, the ONNX runtime.
juce::File defaultCatalogFile();
} // namespace sonicator
