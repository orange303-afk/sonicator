#pragma once
#include "core/dsp/Spectrogram.h"

namespace sonicator
{
// Share the disk and preview policy. Keep the independent 8192-frame analysis
// budget so high sample rates do not introduce gaps between FFT windows.
inline SpectrogramParams overviewParams(double seconds)
{
    SpectrogramParams params;
    params.columns = seconds <= 1.0 ? 1024 : seconds <= 5.0 ? 2048 : seconds <= 30.0 ? 4096 : 8192;
    params.rows = 256;
    return params;
}
} // namespace sonicator
