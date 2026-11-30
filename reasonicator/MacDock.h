#pragma once
// AppKit touches kept in one Objective-C++ file: the rest of the extension is plain C++ and the
// REAPER SDK headers are C, so this is the smallest possible bridge.

namespace sonicator::rea
{
// The native window behind a peer view, retained so it cannot be freed while we hide it.
// Returns nullptr where AppKit is not available (the Windows build never calls it).
void* macWindowOf(void* viewHandle);
// Takes that window off screen without touching the view it used to hold.
void macHideWindow(void* windowHandle);
// Drops the reference taken by macWindowOf.
void macReleaseWindow(void* windowHandle);
} // namespace sonicator::rea
