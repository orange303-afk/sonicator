#include "MacDock.h"

#if defined(__APPLE__)
#import <AppKit/AppKit.h>

namespace sonicator::rea
{
void* macWindowOf(void* viewHandle)
{
    if (viewHandle == nullptr) return nullptr;
    NSWindow* window = [(NSView*) viewHandle window];
    return window != nil ? (void*) [window retain] : nullptr;
}

void macHideWindow(void* windowHandle)
{
    if (windowHandle == nullptr) return;
    NSWindow* window = (NSWindow*) windowHandle;
    // orderOut leaves the object alive for JUCE; our retain only guaranteed it until this call.
    [window orderOut: nil];
    [window release];
}
} // namespace sonicator::rea
#else
namespace sonicator::rea
{
void* macWindowOf(void*) { return nullptr; }
void macHideWindow(void*) {}
}
#endif
