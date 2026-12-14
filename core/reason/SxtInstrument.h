#pragma once
#include "core/sampler/FileInstrument.h"

namespace sonicator {

// Loads a Reason NN-XT `.sxt` patch into `FileInstrument`, resolving referenced external samples
// read-only (and reporting `.rfl` ReFill dependencies honestly).
bool loadSxtInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error);

} // namespace sonicator
