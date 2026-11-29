#pragma once

namespace sonicator::motion
{
// A process-wide preference read wherever the interface would animate: Settings -> General ->
// Reduce motion. Like the theme it is a global so a component deep in the tree (the round tag
// menu inside a dialog, the tag map) can honour it without threading settings through.
// Reduced means appearance changes happen in place: no transition, no growth, no backdrop blur.
inline bool reduced = false;

inline void apply(bool on) noexcept { reduced = on; }

// A duration that collapses to zero when motion is reduced, for callers that already take one.
inline int duration(int milliseconds) noexcept { return reduced ? 0 : milliseconds; }
}
