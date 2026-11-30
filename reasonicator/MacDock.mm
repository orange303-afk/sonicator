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
    [(NSWindow*) windowHandle orderOut: nil];
}

void macReleaseWindow(void* windowHandle)
{
    if (windowHandle == nullptr) return;
    [(NSWindow*) windowHandle release];
}
} // namespace sonicator::rea
#else
namespace sonicator::rea
{
void* macWindowOf(void*) { return nullptr; }
void macHideWindow(void*) {}
void macReleaseWindow(void*) {}
}
#endif
