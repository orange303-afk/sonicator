#include "SonicatorFormats.h"
#include "FormatRegistry.h"

namespace sonicator {
void registerSonicatorFormats(juce::AudioFormatManager& manager)
{
    FormatRegistry::instance().registerAudioFormats(manager);
}
} // namespace sonicator
