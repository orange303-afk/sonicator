#pragma once
#include "core/database/SampleRecord.h"
#include "core/smart/SmartTypes.h"
#include "core/scanner/FileScanner.h"
#if SONICATOR_ENABLE_ONNX
#include "core/ml/OnnxAudioClassifier.h"
#endif
#include "core/ml/AdaptiveClassifier.h"
#include <juce_core/juce_core.h>
#include <vector>

namespace sonicator {

class AcousticClassifierService {
public:
    static std::vector<SmartCandidate> analyzeAudioAndContext(
        const juce::File& file,
        const SampleRecord& record,
        CancelCheck cancel = {}
    );

    static std::vector<SmartCandidate> analyzeAudioAndContext(
        const juce::File& file,
        const SampleRecord& record,
        const std::vector<SmartCandidate>& existingCandidates,
        CancelCheck cancel = {}
    );

    // Overload when audio buffer is already decoded
    static std::vector<SmartCandidate> analyzeBuffer(
        const juce::AudioBuffer<float>& buffer,
        double sampleRate,
        const juce::File& file,
        const std::vector<SmartCandidate>& existingCandidates = {},
        const std::vector<float>& precomputedV2 = {},
        const AcousticSpectrum* spectrum = nullptr
    );

    // The 84 schema-2 feature values for a decoded buffer, shared by the type classifier and the
    // Sound Design acoustic head so one decode is described once.
    static std::vector<float> featureVector(const juce::AudioBuffer<float>& buffer, double sampleRate);

#if SONICATOR_ENABLE_ONNX
    static OnnxAudioClassifier& getSharedClassifier();
#endif
    static AdaptiveClassifier& getSharedAdaptiveClassifier();
};

} // namespace sonicator
