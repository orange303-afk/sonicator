#include "play/PlayProcessor.h"
#include "ui/shell/AppFonts.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    sonicator::fonts::install();
    return new sonicator::play::PlayProcessor();
}
