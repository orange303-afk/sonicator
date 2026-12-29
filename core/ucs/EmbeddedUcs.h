#pragma once
#include <juce_core/juce_core.h>
#include <optional>

namespace sonicator::ucs {
// Empty string for no tag, nullopt for unreadable metadata.
std::optional<juce::String> readEmbedded(const juce::File&);
// Reject ambiguous WAV edits when an ID3 chunk carries a second category.
bool waveId3AllowsEdit(juce::FileInputStream&, int64_t bytes);
}
