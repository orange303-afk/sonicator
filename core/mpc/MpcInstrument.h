#pragma once
#include "core/sampler/FileInstrument.h"
#include <juce_core/juce_core.h>

namespace sonicator {

// Reads an XML Akai MPC .xpm program (Drum or Keygroup), resolves external samples relative to
// the program file, and maps layers into the shared FileInstrument model.
bool loadMpcXpmInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error);

// Reads a classic binary Akai MPC .pgm program (MPC500/1000/2500, MPC2000/2000XL, MPC3000),
// resolves external WAV/SND/AIFF/FLAC samples, and maps zones into FileInstrument.
bool loadMpcPgmInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error);

} // namespace sonicator
