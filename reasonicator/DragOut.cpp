#include "DragOut.h"
#include "ReaperHost.h"

namespace sonicator::rea
{
bool dragOut(const juce::StringArray& paths, juce::Component* source)
{
    if (paths.isEmpty()) return false;
    // ExternalFileDrag materialises container samples (.ebl) into WAVs before the OS sees them and
    // returns false when nothing is draggable, which is also where the fallback belongs.
    if (ExternalFileDrag::start(paths, source)) return true;
    insertFiles(paths);
    return true;
}
} // namespace sonicator::rea
