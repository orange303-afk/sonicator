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
    // Not orderOut: JUCE treats an ordered-out window as hidden and hides its view with it, which
    // blanks the panel inside the docker. Moving it is just as bad — the docker hides the view when
    // the window it adopted leaves its place — so the frame is only made transparent and
    // click-through, and stays where the docker expects its window to be.
    [window setAlphaValue: 0.0];
    [window setIgnoresMouseEvents: YES];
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
                  "window=%p visible=%d alpha=%.2f frame=%.0fx%.0f title='%s' | viewWindow=%p "
                  "viewSuperview='%s' viewHidden=%d",
                  (void*) window,
                  window != nil ? (int) [window isVisible] : -1,
                  window != nil ? (double) [window alphaValue] : -1.0,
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
bool macIsDescendantView(void* ancestorView, void* candidateView)
{
    if (ancestorView == nullptr || candidateView == nullptr) return false;
    return [(NSView*) candidateView isDescendantOf:(NSView*) ancestorView] == YES;
}
} // namespace sonicator::rea
#else
namespace sonicator::rea
{
void* macWindowOf(void*) { return nullptr; }
bool macHideWindow(void*) { return false; }
void macReleaseWindow(void*) {}
void* macDescribe(void*, void*, char*, int) { return nullptr; }
bool macIsDescendantView(void*, void*) { return false; }
}
#endif
