#pragma once
#include <juce_core/juce_core.h>
namespace sonicator::ucs {
// A category the inference is willing to write on its own, with the evidence it used. The value is
// a CatID from the embedded table; `strong` means the evidence is good enough to also overrule an
// automatic musical Type (a Lead or Pad on a door slam, for instance).
struct Suggestion
{
    juce::String catId;
    double confidence = 0.0;   // 0..1, for display and tests
    bool strong = false;       // may suppress an automatic musical Type
    juce::String reason;       // "folder FOLEY, name 'walk'" — shown in the import preview
};
// Reads a file name and its folder path against the UCS vocabulary. A UCS CatID at the start of
// the name wins outright; a folder that names a category settles the category and the name picks
// the subcategory; otherwise both are read from words, with a margin required so an ambiguous
// name stays unclassified instead of guessing. Pure; no catalog, no network.
Suggestion inferCategory(const juce::String& filePath);
// The same decision with the measured sound as a second opinion. Text still wins when it is strong
// (a folder that names a category, a UCS name); the model fills a neutral name and can settle a
// category-level answer. `features` are the 84 schema-2 values; an empty or foreign vector leaves
// the text answer untouched.
Suggestion inferCategory(const juce::String& filePath, const std::vector<float>& features);
} // namespace sonicator::ucs
