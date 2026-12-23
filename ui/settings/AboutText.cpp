#include "AboutText.h"

namespace sonicator::about
{
juce::String productName() { return "Sonicator"; }
juce::String authorName() { return "Ilya Orange"; }

juce::String supportText()
{
    return "Sonicator is free. You can help support further development.";
}

juce::String creditsText()
{
    return juce::String::fromUTF8(
        "JUCE 9.0.5  ·  SQLite 3.47.2  ·  libxmp 4.6.2  ·  libsamplerate 0.2.2  ·  WavPack 5.9.0  ·  LAME 3.100  ·  ONNX Runtime 1.20.1  ·  Catch2 (tests)\n"
        "\n"
        "Analysis: own DSP - YIN pitch, chroma key, spectral-flux rhythm, adaptive prototypes. "
        "REX2 decoder based on VelociLoops (Unlicense).\n"
        "\n"
        "No telemetry. Training data leaves only with your consent. No pretrained weights.\n"
        "\n"
        "Model trained on NSynth, Freesound One-Shot Percussive Sounds, FSD50K, ESC-50 and UrbanSound8K; "
        "see docs/DATA_CREDITS.md.\n"
        "\n"
        "Licensed under AGPL-3.0-or-later.");
}
} // namespace sonicator::about
