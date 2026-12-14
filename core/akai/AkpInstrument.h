#pragma once
#include "core/sampler/FileInstrument.h"

namespace sonicator {

// Loads an Akai S5000/S6000 `.akp` program into `FileInstrument`, resolving referenced WAV/AIFF/SND
// samples read-only and importing root key and loop metadata from WAV `smpl` chunks.
bool loadAkpInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error);

} // namespace sonicator
