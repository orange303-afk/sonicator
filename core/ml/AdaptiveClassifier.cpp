#include "AdaptiveClassifier.h"
#include "core/contribute/ContributionPayload.h"
#include "core/dsp/AcousticFeatures.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>

namespace sonicator {

namespace {

float computeCosineSimilarity(const std::vector<float>& a, const std::vector<float>& b)
{
    if (a.empty() || b.empty()) return 0.0f;
    const size_t n = std::min(a.size(), b.size());
    float dot = 0.0f, normA = 0.0f, normB = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        dot += a[i] * b[i];
        normA += a[i] * a[i];
        normB += b[i] * b[i];
    }
    if (normA <= 0.0f || normB <= 0.0f) return 0.0f;
    const float sim = dot / (std::sqrt(normA) * std::sqrt(normB));
    return std::max(0.0f, std::min(1.0f, sim));
}

bool isPlausibleAdaptiveTag(const juce::String& tag, const std::vector<float>& features)
{
    if (features.size() < 13) return true;
    const float normAttack = features[0];
    const float normDuration = features[12]; // duration / 30.0
    const auto lower = tag.toLowerCase();

    // A Pad must have sustained duration (> 0.75s) and slow attack
    if (lower == "pad" || lower == "pads" || lower == "atmos" || lower == "atmosphere" || lower == "drone" || lower == "ambient")
    {
        if (normDuration < 0.025f) return false;
        if (normAttack < 0.05f && normDuration < 0.05f) return false;
    }
    // A Loop must have sustained duration (> 1.2s)
    if (lower == "loop" || lower == "loops")
    {
        if (normDuration < 0.04f) return false;
    }
    return true;
}

// Global evidence is worth slightly less than a person's own confirmation.
constexpr float globalPenalty = 0.95f;
// A local label wins when the global best is not clearly better than it. Schema-1 queries only:
// a schema-2 query uses the shipped model alone when it is loaded (see predictTypeWithSchema).
constexpr float localPriorityMargin = 0.02f;

} // namespace

struct Prototype {
    int64_t sampleId = 0;
    juce::String targetType;
    bool typeConfirmed = false;
    juce::StringArray tags;
    juce::StringArray confirmedTags;
    std::vector<float> features;
    int schema = 1;
    std::vector<float> featuresV2;
    juce::String groupKey;

    // Copies of the same audio (the catalog often holds one sample under several names) must not
    // count as independent support. The content hash is authoritative; a row without one falls back
    // to its quantised schema-2 vector.
    juce::String audioGroup() const
    {
        if (groupKey.isNotEmpty()) return groupKey;
        if (featuresV2.empty()) return "sample:" + juce::String(sampleId);
        juce::String key = "vec:";
        for (const auto value : featuresV2)
            key += juce::String(juce::roundToInt(juce::jlimit(0.0f, 1.0f, value) * 1000.0f)) + ",";
        return key;
    }
};

struct AdaptiveClassifier::Impl {
    mutable std::mutex mutex;
    std::vector<Prototype> prototypes;
    std::vector<Prototype> globalPrototypes;
    std::vector<Prototype> globalTagPrototypes;
    juce::String globalGeneratedAt;
    int globalLabelCount = 0;
    GlobalLinearModel globalModel;
    LearningModel learning;
};

AdaptiveClassifier::AdaptiveClassifier()
    : impl(std::make_unique<Impl>())
{
}

AdaptiveClassifier::~AdaptiveClassifier() = default;

void AdaptiveClassifier::loadFromRepository(const SampleRepository& repo)
{
    auto all = repo.allFeedback();
    std::lock_guard lock(impl->mutex);
    impl->prototypes.clear();
    impl->prototypes.reserve(all.size());
    for (auto& r : all)
    {
        Prototype p;
        p.sampleId = r.sampleId;
        p.targetType = r.targetType;
        p.typeConfirmed = r.typeConfirmed;
        p.tags = r.tags;
        // Evidence is authoritative. A row that predates the evidence table falls back to its tag
        // list only when its provenance and tag history prove it was a confirmation.
        p.confirmedTags = r.confirmedTags;
        if (p.confirmedTags.isEmpty() && r.tagsConfirmed) p.confirmedTags = r.tags;
        p.features = std::move(r.features);
        p.schema = r.featureSchema >= 2 ? 2 : 1;
        p.featuresV2 = std::move(r.featuresV2);
        p.groupKey = r.fileHash;
        impl->prototypes.push_back(std::move(p));
    }
}

bool AdaptiveClassifier::loadGlobalPrototypes(const juce::String& json)
{
    const auto parsed = juce::JSON::parse(json);
    auto* document = parsed.getDynamicObject();
    if (document == nullptr) return false;
    if (document->getProperty("schema").toString() != "prototypes.v1") return false;
    if ((int) document->getProperty("featureSchema") != contribute::featureSchemaVersion) return false;

    std::vector<Prototype> loadedTypes;
    std::vector<Prototype> loadedTags;
    int64_t syntheticId = -1;
    int labelCount = 0;
    const auto labelsValue = document->getProperty("labels");
    auto* labels = labelsValue.getArray();
    if (labels == nullptr) return false;
    for (const auto& labelValue : *labels)
    {
        auto* label = labelValue.getDynamicObject();
        if (label == nullptr) return false;
        ++labelCount;
        const auto kind = label->getProperty("kind").toString();
        if (kind != "type" && kind != "tag") continue;
        const auto name = label->getProperty("label").toString().trim();
        if (name.isEmpty()) return false;
        const auto vectorsValue = label->getProperty("prototypes");
        auto* vectors = vectorsValue.getArray();
        if (vectors == nullptr) return false;
        for (const auto& vectorValue : *vectors)
        {
            auto* values = vectorValue.getArray();
            if (values == nullptr || values->size() != contribute::featureCount) return false;
            Prototype prototype;
            prototype.sampleId = syntheticId--;
            if (kind == "type") prototype.targetType = name;
            else prototype.tags.add(name);
            prototype.features.reserve(contribute::featureCount);
            for (const auto& value : *values)
            {
                if (! value.isInt() && ! value.isDouble()) return false;
                const auto number = (float) (double) value;
                if (! std::isfinite(number) || number < 0.0f || number > 1.0f) return false;
                prototype.features.push_back(number);
            }
            (kind == "type" ? loadedTypes : loadedTags).push_back(std::move(prototype));
        }
    }

    std::lock_guard lock(impl->mutex);
    impl->globalPrototypes = std::move(loadedTypes);
    impl->globalTagPrototypes = std::move(loadedTags);
    impl->globalGeneratedAt = document->getProperty("generatedAt").toString();
    impl->globalLabelCount = labelCount;
    return true;
}

void AdaptiveClassifier::updatePrototype(int64_t sampleId, const juce::String& targetType,
                                         const juce::StringArray& tags, const std::vector<float>& features)
{
    updatePrototype(sampleId, targetType, tags, features, {}, true, tags, {});
}

void AdaptiveClassifier::updatePrototype(int64_t sampleId, const juce::String& targetType,
                                         const juce::StringArray& tags, const std::vector<float>& features,
                                         const std::vector<float>& featuresV2)
{
    updatePrototype(sampleId, targetType, tags, features, featuresV2, true, tags, {});
}

void AdaptiveClassifier::updatePrototype(int64_t sampleId, const juce::String& targetType,
                                         const juce::StringArray& tags, const std::vector<float>& features,
                                         const std::vector<float>& featuresV2, bool typeConfirmed,
                                         const juce::StringArray& confirmedTags, const juce::String& groupKey)
{
    std::lock_guard lock(impl->mutex);
    const auto schema = featuresV2.empty() ? 1 : 2;
    for (auto& p : impl->prototypes)
    {
        if (p.sampleId == sampleId)
        {
            p.targetType = targetType.trim();
            p.typeConfirmed = typeConfirmed && p.targetType.isNotEmpty();
            p.tags = tags;
            p.confirmedTags = confirmedTags;
            p.features = features;
            p.featuresV2 = featuresV2;
            p.schema = schema;
            if (groupKey.isNotEmpty()) p.groupKey = groupKey;
            return;
        }
    }
    Prototype p;
    p.sampleId = sampleId;
    p.targetType = targetType.trim();
    p.typeConfirmed = typeConfirmed && p.targetType.isNotEmpty();
    p.tags = tags;
    p.confirmedTags = confirmedTags;
    p.features = features;
    p.featuresV2 = featuresV2;
    p.schema = schema;
    p.groupKey = groupKey;
    impl->prototypes.push_back(std::move(p));
}

void AdaptiveClassifier::updatePrototypeTags(int64_t sampleId, const juce::StringArray& tags)
{
    updatePrototypeEvidence(sampleId, tags, {});
}

void AdaptiveClassifier::updatePrototypeEvidence(int64_t sampleId, const juce::StringArray& confirmedTags,
                                                 const juce::String& groupKey)
{
    std::lock_guard lock(impl->mutex);
    for (auto& p : impl->prototypes)
        if (p.sampleId == sampleId)
        {
            p.confirmedTags = confirmedTags;
            if (groupKey.isNotEmpty()) p.groupKey = groupKey;
            return;
        }
}

void AdaptiveClassifier::removePrototype(int64_t sampleId)
{
    std::lock_guard lock(impl->mutex);
    impl->prototypes.erase(
        std::remove_if(impl->prototypes.begin(), impl->prototypes.end(),
                       [sampleId](const Prototype& p) { return p.sampleId == sampleId; }),
        impl->prototypes.end());
}

void AdaptiveClassifier::clear()
{
    std::lock_guard lock(impl->mutex);
    impl->prototypes.clear();
    impl->globalPrototypes.clear();
    impl->globalTagPrototypes.clear();
    impl->globalGeneratedAt.clear();
    impl->globalLabelCount = 0;
    impl->globalModel.clear();
    impl->learning.clear();
}

bool AdaptiveClassifier::hasPrototypes() const
{
    std::lock_guard lock(impl->mutex);
    return ! impl->prototypes.empty();
}

bool AdaptiveClassifier::hasTypePrototypes() const
{
    std::lock_guard lock(impl->mutex);
    const auto hasType = [](const std::vector<Prototype>& list)
    {
        return std::any_of(list.begin(), list.end(),
                           [](const Prototype& p) { return p.targetType.isNotEmpty(); });
    };
    return hasType(impl->prototypes) || hasType(impl->globalPrototypes) || impl->globalModel.loaded();
}
bool AdaptiveClassifier::hasGlobalModel() const
{
    std::lock_guard lock(impl->mutex);
    return impl->globalModel.loaded();
}

bool AdaptiveClassifier::hasV2TypePrototypes() const
{
    std::lock_guard lock(impl->mutex);
    return std::any_of(impl->prototypes.begin(), impl->prototypes.end(), [](const Prototype& p)
    {
        return p.schema == 2 && p.typeConfirmed && p.targetType.isNotEmpty() && ! p.featuresV2.empty();
    });
}

bool AdaptiveClassifier::hasV2TagPrototypes() const
{
    std::lock_guard lock(impl->mutex);
    return std::any_of(impl->prototypes.begin(), impl->prototypes.end(), [](const Prototype& p)
    {
        return p.schema == 2 && ! p.confirmedTags.isEmpty() && ! p.featuresV2.empty();
    });
}

bool AdaptiveClassifier::hasTagPrototypes() const
{
    std::lock_guard lock(impl->mutex);
    const auto hasTag = [](const std::vector<Prototype>& list)
    {
        return std::any_of(list.begin(), list.end(),
                           [](const Prototype& p) { return ! p.confirmedTags.isEmpty(); });
    };
    return hasTag(impl->prototypes) || ! impl->globalTagPrototypes.empty()
        || impl->learning.hasTagModel();
}

bool AdaptiveClassifier::hasGlobalPrototypes() const
{
    std::lock_guard lock(impl->mutex);
    return ! impl->globalPrototypes.empty();
}

int AdaptiveClassifier::globalLabelCount() const
{
    std::lock_guard lock(impl->mutex);
    return impl->globalModel.loaded() ? impl->globalModel.labelCount() : impl->globalLabelCount;
}

juce::String AdaptiveClassifier::globalGeneratedAt() const
{
    std::lock_guard lock(impl->mutex);
    return impl->globalModel.loaded() ? impl->globalModel.generatedAt() : impl->globalGeneratedAt;
}

size_t AdaptiveClassifier::prototypeCount() const
{
    std::lock_guard lock(impl->mutex);
    return impl->prototypes.size();
}

bool AdaptiveClassifier::loadGlobalModel(const juce::String& json)
{
    GlobalLinearModel model;
    juce::String error;
    if (! model.load(json, error))
    {
        juce::Logger::writeToLog("global model refused: " + error);
        return false;
    }
    std::lock_guard lock(impl->mutex);
    impl->globalModel = std::move(model);
    return true;
}

bool AdaptiveClassifier::loadLearningModel(const juce::String& json)
{
    LearningModel model;
    juce::String error;
    if (! model.load(json, error))
    {
        juce::Logger::writeToLog("learning model refused: " + error);
        return false;
    }
    std::lock_guard lock(impl->mutex);
    impl->learning = std::move(model);
    return true;
}

bool AdaptiveClassifier::hasLearningModel() const
{
    std::lock_guard lock(impl->mutex);
    return impl->learning.hasTagModel() || impl->learning.hasLocalCalibration();
}

bool AdaptiveClassifier::hasSharedTagModel() const
{
    std::lock_guard lock(impl->mutex);
    return impl->learning.hasTagModel();
}

juce::String AdaptiveClassifier::learningTier() const
{
    std::lock_guard lock(impl->mutex);
    return impl->learning.tier();
}

juce::String AdaptiveClassifier::learningGeneratedAt() const
{
    std::lock_guard lock(impl->mutex);
    return impl->learning.generatedAt();
}

int AdaptiveClassifier::sharedTagLabelCount() const
{
    std::lock_guard lock(impl->mutex);
    return impl->learning.tagLabelCount();
}

float AdaptiveClassifier::tagAcceptThreshold() const
{
    std::lock_guard lock(impl->mutex);
    return impl->learning.tagAcceptThreshold();
}

std::vector<AdaptiveClassifier::Prediction> AdaptiveClassifier::predictType(
    const std::vector<float>& features, int topK) const
{
    return predictTypeWithSchema(features, 1, topK);
}

std::vector<AdaptiveClassifier::Prediction> AdaptiveClassifier::predictTypeV2(
    const std::vector<float>& features, int topK) const
{
    return predictTypeWithSchema(features, 2, topK);
}

std::vector<AdaptiveClassifier::Prediction> AdaptiveClassifier::predictTypeWithSchema(
    const std::vector<float>& features, int schema, int topK) const
{
    if (features.empty() || topK <= 0) return {};
    std::lock_guard lock(impl->mutex);
    if (impl->prototypes.empty() && impl->globalPrototypes.empty() && ! impl->globalModel.loaded())
        return {};

    // Schema 1 keeps its historical raw-cosine merge. Schema 2 is different: a local label is only
    // allowed to speak after its cosine was mapped to the precision local examples actually carried,
    // so it can be compared with the model's calibrated score instead of a probability.
    if (schema == 1)
    {
        struct LabelAgg {
            juce::String display;
            float localScore = 0.0f, globalScore = 0.0f;
            float score() const { return std::max(localScore, globalScore); }
            juce::String source() const { return localScore >= globalScore ? "user_adaptive" : "global_adaptive"; }
        };
        std::map<juce::String, LabelAgg> best;
        const auto accumulate = [&](const std::vector<Prototype>& list, bool global)
        {
            for (const auto& p : list)
            {
                if (p.schema != 1 || p.targetType.isEmpty() || p.features.empty()) continue;
                if (! isPlausibleAdaptiveTag(p.targetType, features)) continue;
                const float sim = computeCosineSimilarity(features, p.features);
                if (sim <= 0.0f) continue;
                auto& agg = best[p.targetType.toLowerCase()];
                if (agg.display.isEmpty()) agg.display = p.targetType;
                if (global) agg.globalScore = std::max(agg.globalScore, sim * globalPenalty);
                else agg.localScore = std::max(agg.localScore, sim);
            }
        };
        accumulate(impl->prototypes, false);
        accumulate(impl->globalPrototypes, true);

        struct Candidate { juce::String display; float score, localScore; juce::String source; };
        std::vector<Candidate> results;
        for (const auto& [key, agg] : best)
        {
            juce::ignoreUnused(key);
            results.push_back({ agg.display, agg.score(), agg.localScore, agg.source() });
        }
        std::sort(results.begin(), results.end(), [](const Candidate& a, const Candidate& b) {
            if (std::abs(a.score - b.score) > 1e-6f) return a.score > b.score;
            return a.display.compareIgnoreCase(b.display) < 0;
        });
        if (! results.empty() && results.front().source != "user_adaptive")
        {
            size_t bestLocal = results.size();
            for (size_t i = 0; i < results.size(); ++i)
                if (results[i].localScore > 0.0f
                    && (bestLocal == results.size() || results[i].localScore > results[bestLocal].localScore))
                    bestLocal = i;
            if (bestLocal < results.size()
                && results.front().score - results[bestLocal].localScore <= localPriorityMargin + 1e-6f)
            {
                auto local = results[bestLocal];
                local.score = local.localScore;
                local.source = "user_adaptive";
                results.erase(results.begin() + (long) bestLocal);
                results.insert(results.begin(), std::move(local));
            }
        }
        std::vector<Prediction> out;
        out.reserve(results.size());
        for (const auto& candidate : results)
            out.push_back({ candidate.display, candidate.score, candidate.source });
        if (static_cast<size_t>(topK) < out.size()) out.resize(static_cast<size_t>(topK));
        return out;
    }

    struct GlobalCandidate {
        juce::String display;
        float score = 0.0f;
    };
    std::vector<GlobalCandidate> globals;
    if (impl->globalModel.loaded())
    {
        for (const auto& prediction : impl->globalModel.rank(features, impl->globalModel.labelCount()))
        {
            if (! isPlausibleAdaptiveTag(prediction.label, features)) continue;
            globals.push_back({ prediction.label, prediction.score * globalPenalty });
        }
    }
    std::sort(globals.begin(), globals.end(), [](const GlobalCandidate& a, const GlobalCandidate& b) {
        if (std::abs(a.score - b.score) > 1e-6f) return a.score > b.score;
        return a.display.compareIgnoreCase(b.display) < 0;
    });

    // Local evidence: one bounded nearest-neighbour vote per label, counted by distinct audio
    // group. A copy of the query, or of another example, is not a second opinion.
    struct LocalCandidate {
        juce::String display;
        float cosine = 0.0f, precision = -1.0f;
        int groups = 0, examples = 0;
        bool eligible = false;
    };
    std::map<juce::String, LocalCandidate> locals;
    std::vector<float> standardisedQuery;
    const bool scaled = impl->learning.hasLocalCalibration()
        && impl->learning.standardise(features, standardisedQuery);
    if (scaled)
    {
        std::map<juce::String, std::set<juce::String>> labelGroups;
        for (const auto& p : impl->prototypes)
        {
            if (p.schema != 2 || ! p.typeConfirmed || p.targetType.isEmpty() || p.featuresV2.empty())
                continue;
            if (! isPlausibleAdaptiveTag(p.targetType, features)) continue;
            std::vector<float> standardisedPrototype;
            if (! impl->learning.standardise(p.featuresV2, standardisedPrototype)) continue;
            if (standardisedPrototype.size() != standardisedQuery.size()) continue;
            // The query itself, or a byte-identical copy of it, is not independent evidence.
            bool identical = true;
            for (size_t i = 0; i < standardisedPrototype.size(); ++i)
                if (std::abs(standardisedPrototype[i] - standardisedQuery[i]) > 1e-6f)
                {
                    identical = false;
                    break;
                }
            if (identical) continue;
            const float sim = computeCosineSimilarity(standardisedQuery, standardisedPrototype);
            if (sim <= 0.0f) continue;
            const auto key = p.targetType.toLowerCase();
            auto& entry = locals[key];
            if (entry.display.isEmpty()) entry.display = p.targetType;
            entry.cosine = std::max(entry.cosine, sim);
            ++entry.examples;
            labelGroups[key].insert(p.audioGroup());
        }
        for (auto& [key, entry] : locals)
        {
            entry.groups = static_cast<int>(labelGroups[key].size());
            entry.precision = impl->learning.localTypePrecision(entry.cosine);
            entry.eligible = entry.precision >= 0.0f
                && entry.groups >= impl->learning.minimumGroups()
                && entry.examples >= impl->learning.minimumExamples();
        }
    }
    else if (! impl->globalModel.loaded())
    {
        // With no shared model and no calibration there is no second scale to compare against: the
        // historical local-only path answers from raw cosine, exactly as the build did before the
        // model existed. Once either exists, a local label must be calibrated to speak.
        for (const auto& p : impl->prototypes)
        {
            if (p.schema != 2 || ! p.typeConfirmed || p.targetType.isEmpty() || p.featuresV2.empty())
                continue;
            if (! isPlausibleAdaptiveTag(p.targetType, features)) continue;
            const float sim = computeCosineSimilarity(features, p.featuresV2);
            if (sim <= 0.0f) continue;
            auto& entry = locals[p.targetType.toLowerCase()];
            if (entry.display.isEmpty()) entry.display = p.targetType;
            entry.cosine = std::max(entry.cosine, sim);
            entry.precision = std::max(entry.precision, sim);
            ++entry.examples;
            entry.eligible = entry.precision > 0.0f;
        }
    }

    // The shared answer is the anchor. A local label may replace it only when it is supported by
    // enough independent examples and its calibrated precision beats a floor that rises with the
    // shared model's confidence.
    const GlobalCandidate* bestGlobal = globals.empty() ? nullptr : &globals.front();
    LocalCandidate* bestLocal = nullptr;
    for (auto& [key, entry] : locals)
    {
        juce::ignoreUnused(key);
        if (! entry.eligible) continue;
        if (bestLocal == nullptr || entry.precision > bestLocal->precision) bestLocal = &entry;
    }

    bool promoteLocal = false;
    if (bestLocal != nullptr)
    {
        const float globalScore = bestGlobal == nullptr ? 0.0f : bestGlobal->score;
        const float required = globalScore >= impl->learning.strongGlobalScore()
            ? impl->learning.strongOverrideFloor() : impl->learning.overrideFloor();
        promoteLocal = bestLocal->precision > globalScore && bestLocal->precision >= required;
    }

    std::vector<Prediction> out;
    if (promoteLocal && bestLocal != nullptr)
    {
        out.push_back({ bestLocal->display, bestLocal->precision, "user_adaptive" });
        for (const auto& candidate : globals)
        {
            if (candidate.display.equalsIgnoreCase(bestLocal->display)) continue;
            out.push_back({ candidate.display, candidate.score,
                            schema == 2 ? "global_model" : "global_adaptive" });
        }
    }
    else
    {
        for (const auto& candidate : globals)
            out.push_back({ candidate.display, candidate.score,
                            schema == 2 ? "global_model" : "global_adaptive" });
    }
    if (static_cast<size_t>(topK) < out.size()) out.resize(static_cast<size_t>(topK));
    return out;
}

std::vector<AdaptiveClassifier::Prediction> AdaptiveClassifier::predictTags(
    const std::vector<float>& features, int topK) const
{
    if (features.empty() || topK <= 0) return {};
    std::lock_guard lock(impl->mutex);
    if (impl->prototypes.empty() && impl->globalTagPrototypes.empty()) return {};

    struct LabelAgg {
        juce::String display;
        float localScore = 0.0f;
        float globalScore = 0.0f;
        float score() const { return std::max(localScore, globalScore); }
        juce::String source() const { return localScore >= globalScore ? "user_adaptive" : "global_adaptive"; }
    };
    std::map<juce::String, LabelAgg> tagBestScore;

    const auto accumulate = [&](const std::vector<Prototype>& list, bool global)
    {
        for (const auto& p : list)
        {
            const auto& tagList = global ? p.tags : p.confirmedTags;
            if (tagList.isEmpty() || p.features.empty()) continue;
            const float sim = computeCosineSimilarity(features, p.features);
            if (sim <= 0.0f) continue;
            for (const auto& tag : tagList)
            {
                const auto trimmed = tag.trim();
                if (trimmed.isEmpty()) continue;
                if (! isPlausibleAdaptiveTag(trimmed, features)) continue;
                const auto key = trimmed.toLowerCase();
                auto& agg = tagBestScore[key];
                if (agg.display.isEmpty()) agg.display = trimmed;
                if (global) agg.globalScore = std::max(agg.globalScore, sim * globalPenalty);
                else agg.localScore = std::max(agg.localScore, sim);
            }
        }
    };
    accumulate(impl->prototypes, false);
    accumulate(impl->globalTagPrototypes, true);

    struct Candidate {
        juce::String display;
        float score = 0.0f;
        float localScore = 0.0f;
        juce::String source;
    };
    std::vector<Candidate> results;
    results.reserve(tagBestScore.size());
    for (const auto& [key, agg] : tagBestScore)
    {
        juce::ignoreUnused(key);
        results.push_back({ agg.display, agg.score(), agg.localScore, agg.source() });
    }

    std::sort(results.begin(), results.end(), [](const Candidate& a, const Candidate& b) {
        if (std::abs(a.score - b.score) > 1e-6f) return a.score > b.score;
        return a.display.compareIgnoreCase(b.display) < 0;
    });

    // A person's own tag wins over a global prototype that is not clearly better.
    if (! results.empty() && results.front().source == "global_adaptive")
    {
        size_t bestLocal = results.size();
        for (size_t i = 0; i < results.size(); ++i)
            if (results[i].localScore > 0.0f
                && (bestLocal == results.size() || results[i].localScore > results[bestLocal].localScore))
                bestLocal = i;
        if (bestLocal < results.size()
            && results.front().score - results[bestLocal].localScore <= localPriorityMargin + 1e-6f)
        {
            auto local = results[bestLocal];
            local.score = local.localScore;
            local.source = "user_adaptive";
            results.erase(results.begin() + (long) bestLocal);
            results.insert(results.begin(), std::move(local));
        }
    }

    std::vector<Prediction> out;
    out.reserve(results.size());
    for (const auto& candidate : results)
        out.push_back({ candidate.display, candidate.score, candidate.source });
    if (static_cast<size_t>(topK) < out.size())
        out.resize(static_cast<size_t>(topK));
    return out;
}

std::vector<AdaptiveClassifier::Prediction> AdaptiveClassifier::predictTagsV2(
    const std::vector<float>& features, int topK) const
{
    if (features.empty() || topK <= 0) return {};
    std::lock_guard lock(impl->mutex);
    if (impl->learning.tagLabelCount() == 0
        && impl->prototypes.end() == std::find_if(impl->prototypes.begin(), impl->prototypes.end(),
            [](const Prototype& p) { return p.schema == 2 && ! p.confirmedTags.isEmpty(); }))
        return {};

    struct TagAgg {
        juce::String display;
        float shared = 0.0f, local = -1.0f;
        juce::String source;
    };
    std::map<juce::String, TagAgg> best;

    for (const auto& prediction : impl->learning.predictTags(features))
    {
        auto& entry = best[prediction.label.toLowerCase()];
        if (entry.display.isEmpty()) entry.display = prediction.label;
        entry.shared = std::max(entry.shared, prediction.score);
        entry.source = "shared_tag";
    }

    std::vector<float> standardisedQuery;
    const bool scaled = impl->learning.hasLocalCalibration()
        && impl->learning.standardise(features, standardisedQuery);
    if (scaled)
    {
        struct LocalTag { float cosine = 0.0f; int examples = 0; std::set<juce::String> groups; };
        std::map<juce::String, LocalTag> localTags;
        std::map<juce::String, juce::String> displayNames;
        for (const auto& p : impl->prototypes)
        {
            if (p.schema != 2 || p.confirmedTags.isEmpty() || p.featuresV2.empty()) continue;
            std::vector<float> standardisedPrototype;
            if (! impl->learning.standardise(p.featuresV2, standardisedPrototype)) continue;
            if (standardisedPrototype.size() != standardisedQuery.size()) continue;
            bool same = true;
            for (size_t i = 0; i < standardisedQuery.size(); ++i)
            {
                if (std::abs(standardisedQuery[i] - standardisedPrototype[i]) > 1e-6f)
                {
                    same = false;
                    break;
                }
            }
            if (same) continue;
            const float sim = computeCosineSimilarity(standardisedQuery, standardisedPrototype);
            if (sim <= 0.0f) continue;
            for (const auto& tag : p.confirmedTags)
            {
                const auto trimmed = tag.trim();
                if (trimmed.isEmpty() || ! isPlausibleAdaptiveTag(trimmed, features)) continue;
                const auto key = trimmed.toLowerCase();
                auto& entry = localTags[key];
                entry.cosine = std::max(entry.cosine, sim);
                ++entry.examples;
                entry.groups.insert(p.audioGroup());
                displayNames[key] = trimmed;
            }
        }
        for (const auto& [key, entry] : localTags)
        {
            if (entry.examples < impl->learning.minimumExamples()
                || static_cast<int>(entry.groups.size()) < impl->learning.minimumGroups())
                continue;
            const auto precision = impl->learning.localTagPrecision(entry.cosine);
            if (precision < 0.0f) continue;
            auto& agg = best[key];
            if (agg.display.isEmpty()) agg.display = displayNames[key];
            if (precision > agg.local) agg.local = precision;
            if (precision >= agg.shared) agg.source = "local_tag";
        }
    }

    std::vector<Prediction> out;
    out.reserve(best.size());
    for (const auto& [key, entry] : best)
    {
        juce::ignoreUnused(key);
        if (! isPlausibleAdaptiveTag(entry.display, features)) continue;
        const auto score = std::max(entry.shared, std::max(0.0f, entry.local));
        if (score <= 0.0f) continue;
        const auto source = entry.local >= entry.shared && entry.local >= 0.0f
            ? "local_tag" : "shared_tag";
        out.push_back({ entry.display, score, source });
    }
    std::sort(out.begin(), out.end(), [](const Prediction& a, const Prediction& b)
    {
        if (std::abs(a.score - b.score) > 1e-6f) return a.score > b.score;
        return a.label.compareIgnoreCase(b.label) < 0;
    });
    if (static_cast<size_t>(topK) < out.size()) out.resize(static_cast<size_t>(topK));
    return out;
}

std::vector<float> AdaptiveClassifier::extractFeatures(const juce::AudioBuffer<float>& buffer, double sampleRate,
                                                         const AcousticSpectrum* spectrum)
{
    if (buffer.getNumSamples() == 0 || sampleRate <= 0.0) return {};

    float rms = 0.0f;
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        rms = std::max(rms, buffer.getRMSLevel(ch, 0, buffer.getNumSamples()));

    if (rms < 1e-4f) return {};

    const auto desc = AcousticFeatures::extract(buffer, sampleRate, spectrum);
    const double duration = static_cast<double>(buffer.getNumSamples()) / sampleRate;

    // Normalize feature dimensions into comparable ranges around [0..1]
    const float normAttack = static_cast<float>(std::clamp((desc.logAttackTime + 4.0) / 4.0, 0.0, 1.0));
    const float normDecay = static_cast<float>(std::clamp(desc.decayRate / 500.0, 0.0, 1.0));
    const float normCrest = static_cast<float>(std::clamp(std::log1p(desc.crestFactor) / 4.0, 0.0, 1.0));
    const float normTemporal = static_cast<float>(std::clamp(desc.temporalCentroid, 0.0, 1.0));
    const float normZcr = static_cast<float>(std::clamp(desc.zeroCrossingRate / 10000.0, 0.0, 1.0));
    const float normFlux = static_cast<float>(std::clamp(desc.spectralFlux / 100.0, 0.0, 1.0));
    const float normClarity = static_cast<float>(std::clamp(desc.pitchClarity, 0.0, 1.0));
    const float normDuration = static_cast<float>(std::clamp(duration / 30.0, 0.0, 1.0));

    std::vector<float> vec;
    vec.reserve(14);
    vec.push_back(normAttack);
    vec.push_back(normDecay);
    vec.push_back(normCrest);
    vec.push_back(normTemporal);
    vec.push_back(static_cast<float>(desc.subBandEnergy[0]));
    vec.push_back(static_cast<float>(desc.subBandEnergy[1]));
    vec.push_back(static_cast<float>(desc.subBandEnergy[2]));
    vec.push_back(static_cast<float>(desc.subBandEnergy[3]));
    vec.push_back(static_cast<float>(desc.subBandEnergy[4]));
    vec.push_back(normZcr);
    vec.push_back(normFlux);
    vec.push_back(normClarity);
    vec.push_back(normDuration);
    vec.push_back(std::min(1.0f, rms * 2.0f));

    return vec;
}

} // namespace sonicator
