#include "CatalogPaths.h"

namespace sonicator
{
juce::File defaultCatalogFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Sonicator/sonicator.sqlite");
}
} // namespace sonicator
