#pragma once
#include "SmartTypes.h"
#include <vector>
namespace sonicator {
// Lower is stronger. The resolver keeps every source in the explanation, so priority only
// decides which value is shown when several agree or disagree.
int smartSourcePriority(const juce::String& source);
// Independent evidence group of a source. A file name and the metadata of the same exporter
// are not two confirmations: agreement is counted per group, not per row.
juce::String smartSourceGroup(const juce::String& source);
// Pure and deterministic: the same stored candidates, overrides and category always produce the
// same result, without file or database access. The category is the sample's UCS CatID (or the
// category name); it marks a FOLEY effect whose resolved Type is still FX. An empty category is
// the normal case for a catalog without the Sound Design module.
SmartResult resolveSmart(const std::vector<SmartCandidate>& candidates, const SmartOverrideMap& overrides = SmartOverrideMap(), const juce::String& ucsCategory = juce::String());
} // namespace sonicator
