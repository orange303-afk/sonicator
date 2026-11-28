#pragma once
#include <juce_core/juce_core.h>
#include <utility>
#include <vector>

namespace sonicator {

// The learned companion of the shipped type model (model.v1): a shared multi-label tag model
// trained offline on the contribution export, and the calibration tables and support rules the app
// uses for its own on-device examples. Both paths publish a calibrated precision, never a raw
// cosine next to a probability. A malformed or incompatible document is refused as a whole and the
// caller keeps its previous state: prediction then falls back to the shipped type model and the
// existing schema-1 prototype behaviour.
class LearningModel
{
public:
    struct Prediction
    {
        juce::String label;
        float score = 0.0f; // calibrated precision in 0..1
    };

    bool load(const juce::String& json, juce::String& error);
    void clear();

    bool loaded() const { return loaded_; }
    bool hasTagModel() const { return ! tagLabels_.isEmpty(); }
    bool hasLocalCalibration() const { return typeMap_.size() >= 2; }
    int tagLabelCount() const { return static_cast<int>(tagLabels_.size()); }
    juce::String generatedAt() const { return generatedAt_; }
    juce::String tier() const { return tier_; }
    juce::StringArray tagLabels() const { return tagLabels_; }

    // Shared tag evidence for one schema-2 vector, already mapped to a stated precision and sorted.
    // Empty when no tag model is loaded.
    std::vector<Prediction> predictTags(const std::vector<float>& features) const;

    // A local cosine is mapped to the precision it has carried in grouped validation. Returns a
    // negative value when no map is available, which disables local overrides instead of guessing.
    float localTypePrecision(float cosine) const;
    float localTagPrecision(float cosine) const;

    // Support a local label needs before it may change a shared answer.
    int minimumGroups() const { return minimumGroups_; }
    int minimumExamples() const { return minimumExamples_; }
    float strongGlobalScore() const { return strongGlobal_; }
    float overrideFloor() const { return overrideFloor_; }
    float strongOverrideFloor() const { return strongOverrideFloor_; }
    float tagAcceptThreshold() const { return tagAcceptThreshold_; }

    // The tag/local model owns its standardisation so it stays independent of whether a type model
    // is loaded. False when the document carries no usable scaler.
    bool standardise(const std::vector<float>& raw, std::vector<float>& out) const;

    static float applyMap(const std::vector<std::pair<float, float>>& map, float value);

private:
    bool loaded_ = false;
    juce::String generatedAt_, tier_;
    std::vector<int> indices_;
    std::vector<float> mu_, sd_;

    juce::StringArray tagLabels_;
    std::vector<float> tagWeights_; // labels x dimensions, row-major
    std::vector<float> tagBias_;
    float tagTemperature_ = 1.0f;
    std::vector<std::pair<float, float>> tagMap_;

    std::vector<std::pair<float, float>> typeMap_;
    std::vector<std::pair<float, float>> localTagMap_;
    int minimumGroups_ = 2;
    int minimumExamples_ = 3;
    float strongGlobal_ = 0.8f;
    float overrideFloor_ = 0.8f;
    float strongOverrideFloor_ = 0.9f;
    float tagAcceptThreshold_ = 0.6f;
};

} // namespace sonicator
