#pragma once
#include <juce_core/juce_core.h>
#include <mutex>
#include <optional>
#include <vector>
namespace sonicator::ucs {
// The acoustic half of category inference: a one-vs-rest linear head over the 84 schema-2 features,
// trained on FSD50K and shipped as resources/ucs/ucs_model.json. Every label is a CatID from the
// embedded UCS table, and only classes that cleared the precision gate on the eval split are in the
// artifact, so a label here is one the model was measured on.
struct Prediction
{
    juce::String catId;
    float probability = 0.0f;
};
class AudioModel
{
public:
    static AudioModel& get();
    // A malformed or foreign document is refused as a whole; the application keeps the text half
    // of the inference instead of half-trusting a model.
    bool load(const juce::String& json, juce::String* error = nullptr);
    bool loaded() const { std::lock_guard lock(mutex); return !labels.empty(); }
    int dimensions() const { std::lock_guard lock(mutex); return dims; }
    int labelCount() const { std::lock_guard lock(mutex); return (int)labels.size(); }
    float threshold() const { std::lock_guard lock(mutex); return accept; }
    juce::StringArray labelList() const;
    // Best class above the threshold, or nothing.
    std::optional<Prediction> predict(const std::vector<float>& features) const;
private:
    mutable std::mutex mutex;
    std::vector<float> mu, sd;
    std::vector<juce::String> labels;
    std::vector<std::vector<float>> weights;
    std::vector<float> bias;
    int dims = 0;
    float accept = 0.5f;
};
} // namespace sonicator::ucs
