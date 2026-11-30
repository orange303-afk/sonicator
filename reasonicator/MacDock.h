#pragma once
// AppKit touches kept in one Objective-C++ file: the rest of the extension is plain C++ and the
// REAPER SDK headers are C, so this is the smallest possible bridge.

namespace sonicator::rea
{
// The native window behind a peer view, retained so it cannot be freed while we hide it.
// Returns nullptr where AppKit is not available (the Windows build never calls it).
void* macWindowOf(void* viewHandle);
// Hides that window without touching the view it used to hold. macOS dockers take the view out of
// the window and leave an empty frame floating over the arrangement; hiding the frame is what makes
// the dock the only visible surface.
void macHideWindow(void* windowHandle);
} // namespace sonicator::rea
