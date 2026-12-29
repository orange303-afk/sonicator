#pragma once
#include <juce_core/juce_core.h>

namespace sonicator::ucs {
// Empty CatID explicitly removes embedded fields. A fresh backup path is mandatory.
juce::Result editEmbedded(const juce::File& source, const juce::String& stamp,
                          const juce::String& catId, const juce::File& backup);
}
