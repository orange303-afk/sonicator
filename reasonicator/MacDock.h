#pragma once
// AppKit touches kept in one Objective-C++ file: the rest of the extension is plain C++ and the
// REAPER SDK headers are C, so this is the smallest possible bridge.

namespace sonicator::rea
{
// The native window behind a peer view, retained so it cannot be freed while we hide it.
// Returns nullptr where AppKit is not available (the Windows build never calls it).
void* macWindowOf(void* viewHandle);
// Takes that window off screen without touching the view it used to hold. Returns whether AppKit
// still reports it visible afterwards, which is the fact a report needs.
bool macHideWindow(void* windowHandle);
// Drops the reference taken by macWindowOf.
void macReleaseWindow(void* windowHandle);
// One line describing the window and, when given, the view sitting in it: class, title, visibility,
// the window it now belongs to and the class of its superview.
void* macDescribe(void* windowHandle, void* viewHandle, char* buffer, int size);
// True when candidateView is a descendant of ancestorView inside AppKit's view hierarchy.
bool macIsDescendantView(void* ancestorView, void* candidateView);
} // namespace sonicator::rea
