#pragma once
#include "TrackerFormats.h"

namespace sonicator {

// Returns true when `data` begins with a RIFF....DSMF (DSIK module) header.
bool isDsmHeader(const uint8_t* data, size_t size);

// Bounded native reader for DSIK RIFF DSMF (`.dsm`) modules. Parses `SONG`, `INST`, and `PATT`
// chunks so embedded samples can be previewed and extracted even though libxmp has no DSM loader.
bool parseDsm(const std::vector<uint8_t>& bytes, TrackerDocumentData& out, juce::String& error);

} // namespace sonicator
