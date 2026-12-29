#include "SampleClass.h"
#include "core/ucs/UcsCatalog.h"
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
    return value.equalsIgnoreCase("FOLEY") || (value.startsWith("FOLY") && ucs::Catalog::get().contains(value));
}
} // namespace
bool isSoundDesignCategory(const juce::String& catId)
{
    const auto entry = ucs::Catalog::get().find(catId);
    return entry && entry->category != "MUSICAL";
}

SampleClass classifySample(const juce::String& structure, const juce::String& type,
                           const juce::String& ucsCategory)
{
    if (type.trim().equalsIgnoreCase("foley") || isFoleyCategory(ucsCategory))
        return SampleClass::foley;
    if (isSoundDesignCategory(ucsCategory)) return SampleClass::soundDesign;
    const auto shape = lowered(structure);
    if (shape == "one-shot" || shape == "oneshot" || shape == "one shot")
        return SampleClass::oneShot;
    if (shape == "loop" || shape == "phrase") return SampleClass::loop;
    return SampleClass::other;
}
bool automaticBpmApplies(SampleClass kind)
{
    return kind != SampleClass::oneShot && automaticKeyApplies(kind);
}
bool automaticKeyApplies(SampleClass kind)
{
    return kind != SampleClass::foley && kind != SampleClass::soundDesign;
}
juce::String sampleClassKey(SampleClass kind)
{
    switch (kind)
    {
        case SampleClass::loop: return "loop";
        case SampleClass::oneShot: return "one-shot";
        case SampleClass::foley: return "foley";
        case SampleClass::soundDesign: return "sound design";
        case SampleClass::other: break;
    }
    return "other";
}
} // namespace sonicator
