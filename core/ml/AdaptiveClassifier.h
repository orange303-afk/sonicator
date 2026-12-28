#pragma once
#include "GlobalLinearModel.h"
#include "LearningModel.h"
#include "core/database/SampleRepository.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <vector>
#include <memory>

namespace sonicator {

class AcousticSpectrum;
class AdaptiveClassifier {
public:
    struct Prediction {
        juce::String label;
        float score = 0.0f;
        juce::String source; // user_adaptive, global_adaptive or global_model
    };

    AdaptiveClassifier();
    ~AdaptiveClassifier();

    void loadFromRepository(const SampleRepository& repo);
    // Loads the prototypes that ship with the build. Only type labels are used for now: feeding
    // global tags to AutoTag would tag other people's libraries from background guesses. Returns
    // false and keeps the previous global set when the document is not a prototypes.v1 file of
    // this feature schema or holds a malformed vector.
    bool loadGlobalPrototypes(const juce::String& json);
    // Loads the schema-2 softmax model (model.v1). Kept separately from the schema-1 prototypes:
    // a query is scored against the model of its own feature schema only.
    bool loadGlobalModel(const juce::String& json);
    void updatePrototype(int64_t sampleId, const juce::String& targetType,
                         const juce::StringArray& tags, const std::vector<float>& features);
    // Stores both vectors, so the same row can serve schema-1 and schema-2 queries.
    void updatePrototype(int64_t sampleId, const juce::String& targetType,
                         const juce::StringArray& tags, const std::vector<float>& features,
                         const std::vector<float>& featuresV2);
    // Field-level evidence. `typeConfirmed` is true only when the person set the Type; `confirmedTags`
    // are the tags with per-sample evidence. `groupKey` identifies the audio content (the file hash),
    // so copies cannot count as independent support. The older overloads treat everything as
    // confirmed for backwards compatibility with callers that already vetted their rows.
    void updatePrototype(int64_t sampleId, const juce::String& targetType,
                         const juce::StringArray& tags, const std::vector<float>& features,
                         const std::vector<float>& featuresV2, bool typeConfirmed,
                         const juce::StringArray& confirmedTags, const juce::String& groupKey);
    // Refreshes only the tag list of an existing prototype, so an accepted AutoTag tag is learned
    // locally without replacing the type the person set.
    void updatePrototypeTags(int64_t sampleId, const juce::StringArray& tags);
    void updatePrototypeEvidence(int64_t sampleId, const juce::StringArray& confirmedTags,
                                 const juce::String& groupKey);
    void removePrototype(int64_t sampleId);
    void clear();

    // Loads the learned tag model, local calibration and support rules. A malformed document is
    // refused and the previous one stays; prediction falls back to the shipped type model.
    bool loadLearningModel(const juce::String& json);
    bool hasLearningModel() const;
    bool hasSharedTagModel() const;
    juce::String learningTier() const;
    juce::String learningGeneratedAt() const;
    int sharedTagLabelCount() const;
    // The calibrated precision a tag suggestion needs before AutoTag offers it.
    float tagAcceptThreshold() const;

    // Local prototypes only: AutoTag keeps its current trigger.
    bool hasPrototypes() const;
    // Local or global type prototypes: smart analysis may use either.
    bool hasTypePrototypes() const;
    // Local or global tag prototypes: AutoTag may propose either.
    bool hasTagPrototypes() const;
    bool hasGlobalPrototypes() const;
    bool hasGlobalModel() const;
    bool hasV2TypePrototypes() const;
    bool hasV2TagPrototypes() const;
    int globalLabelCount() const;
    juce::String globalGeneratedAt() const;
    size_t prototypeCount() const;

    std::vector<Prediction> predictType(const std::vector<float>& features, int topK = 3) const;
    // Schema-2 query: local prototypes stored with featuresV2 and the global softmax model. A local
    // label can change the shared answer only when its calibrated precision clears the support and
    // confidence rules from the learning model.
    std::vector<Prediction> predictTypeV2(const std::vector<float>& features, int topK = 3) const;
    std::vector<Prediction> predictTags(const std::vector<float>& features, int topK = 5) const;
    // Schema-2 tag query: the shared tag model and the person's own confirmed tags, both on the
    // calibrated precision scale. Up to `topK` suggestions.
    std::vector<Prediction> predictTagsV2(const std::vector<float>& features, int topK = 3) const;

    static std::vector<float> extractFeatures(const juce::AudioBuffer<float>& buffer, double sampleRate,
                                              const AcousticSpectrum* spectrum = nullptr);

private:
    std::vector<Prediction> predictTypeWithSchema(const std::vector<float>& features, int schema,
                                                  int topK) const;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace sonicator
