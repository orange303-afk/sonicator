#include "MacDock.h"

#if defined(__APPLE__)
#import <AppKit/AppKit.h>
#include <cstdio>

namespace sonicator::rea
{
void* macWindowOf(void* viewHandle)
{
    if (viewHandle == nullptr) return nullptr;
    NSWindow* window = [(NSView*) viewHandle window];
    return window != nil ? (void*) [window retain] : nullptr;
}

bool macHideWindow(void* windowHandle)
{
    if (windowHandle == nullptr) return false;
    NSWindow* window = (NSWindow*) windowHandle;
    [window orderOut: nil];
    return [window isVisible] == YES;
}

void macReleaseWindow(void* windowHandle)
{
    if (windowHandle == nullptr) return;
    [(NSWindow*) windowHandle release];
}

void* macDescribe(void* windowHandle, void* viewHandle, char* buffer, int size)
{
    if (buffer == nullptr || size <= 0) return nullptr;
    NSWindow* window = (NSWindow*) windowHandle;
    NSView* view = (NSView*) viewHandle;
    NSWindow* viewWindow = view != nil ? [view window] : nil;
    std::snprintf(buffer, (size_t) size,
                  "window=%p visible=%d key=%d frame=%.0fx%.0f title='%s' | viewWindow=%p "
                  "viewSuperview='%s' viewHidden=%d",
                  (void*) window,
                  window != nil ? (int) [window isVisible] : -1,
                  window != nil ? (int) [window isKeyWindow] : -1,
                  window != nil ? [window frame].size.width : 0.0,
                  window != nil ? [window frame].size.height : 0.0,
                  window != nil && [window title] != nil
                      ? [[window title] UTF8String] : "",
                  (void*) viewWindow,
                  view != nil && [view superview] != nil
                      ? [NSStringFromClass([[view superview] class]) UTF8String] : "none",
                  view != nil ? (int) [view isHidden] : -1);
    return buffer;
}
} // namespace sonicator::rea
#else
namespace sonicator::rea
{
void* macWindowOf(void*) { return nullptr; }
bool macHideWindow(void*) { return false; }
void macReleaseWindow(void*) {}
void* macDescribe(void*, void*, char*, int) { return nullptr; }
}
#endif
