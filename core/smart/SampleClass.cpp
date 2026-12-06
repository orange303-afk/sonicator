#include "SampleClass.h"
namespace sonicator {
namespace {
juce::String lowered(juce::String text)
{
    return text.trim().toLowerCase().replace("_", "-");
}
bool isFoleyCategory(const juce::String& category)
{
    // The UCS table stores a CatID such as "FOLYFeet" and a category name such as "FOLEY".
    const auto value = category.trim();
    return value.startsWithIgnoreCase("FOLY") || value.equalsIgnoreCase("FOLEY");
}
} // namespace
SampleClass classifySample(const juce::String& structure, const juce::String& type,
                           const juce::String& ucsCategory)
{
    if (type.trim().equalsIgnoreCase("foley") || isFoleyCategory(ucsCategory))
        return SampleClass::foley;
    const auto shape = lowered(structure);
    if (shape == "one-shot" || shape == "oneshot" || shape == "one shot")
        return SampleClass::oneShot;
    if (shape == "loop" || shape == "phrase") return SampleClass::loop;
    return SampleClass::other;
}
bool automaticBpmApplies(SampleClass kind)
{
    return kind != SampleClass::oneShot && kind != SampleClass::foley;
}
bool automaticKeyApplies(SampleClass kind)
{
    return kind != SampleClass::foley;
}
juce::String sampleClassKey(SampleClass kind)
{
    switch (kind)
    {
        case SampleClass::loop: return "loop";
        case SampleClass::oneShot: return "one-shot";
        case SampleClass::foley: return "foley";
        case SampleClass::other: break;
    }
    return "other";
}
} // namespace sonicator
