#pragma once
#include "TrackerFormats.h"

namespace sonicator {

// Extracts module metadata and normalized PCM sample slots through libxmp (used for Digitrakker
// `.mdl`, Composer 669 `.669`, and any future module format decoded by libxmp).
bool parseXmpModule(const std::vector<uint8_t>& bytes, TrackerFormat expectedFormat,
                    TrackerDocumentData& out, juce::String& error);

} // namespace sonicator
