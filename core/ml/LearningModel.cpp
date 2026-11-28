#include "LearningModel.h"
#include <algorithm>
#include <cmath>

namespace sonicator {
namespace {

bool finiteNumber(const juce::var& value)
{
    if (! value.isDouble() && ! value.isInt() && ! value.isInt64()) return false;
    return std::isfinite(static_cast<double>(value));
}

bool readNumbers(const juce::var& value, std::vector<float>& out)
{
    auto* array = value.getArray();
    if (array == nullptr) return false;
    out.clear();
    out.reserve(static_cast<size_t>(array->size()));
    for (const auto& entry : *array)
    {
        if (! finiteNumber(entry)) return false;
        out.push_back(static_cast<float>(static_cast<double>(entry)));
    }
    return true;
}

bool readMap(const juce::var& value, std::vector<std::pair<float, float>>& out, bool allowEmpty)
{
    auto* array = value.getArray();
    if (array == nullptr) return false;
    if (array->isEmpty()) return allowEmpty;
    if (array->size() < 2) return false;
    out.clear();
    float lastX = -1.0f, lastY = -1.0f;
    for (const auto& entry : *array)
    {
        auto* pair = entry.getArray();
        if (pair == nullptr || pair->size() != 2) return false;
        if (! finiteNumber((*pair)[0]) || ! finiteNumber((*pair)[1])) return false;
        const auto x = static_cast<float>(static_cast<double>((*pair)[0]));
        const auto y = static_cast<float>(static_cast<double>((*pair)[1]));
        if (x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f) return false;
        if (x < lastX - 1e-6f || y < lastY - 1e-6f) return false;
        lastX = x;
        lastY = y;
        out.emplace_back(x, y);
    }
    return true;
}

float sigmoid(float value)
{
    if (value < -40.0f) return 0.0f;
    if (value > 40.0f) return 1.0f;
    return 1.0f / (1.0f + std::exp(-value));
}

} // namespace

void LearningModel::clear()
{
    loaded_ = false;
    generatedAt_.clear();
    tier_.clear();
    indices_.clear();
    mu_.clear();
    sd_.clear();
    tagLabels_.clear();
    tagWeights_.clear();
    tagBias_.clear();
    tagTemperature_ = 1.0f;
    tagMap_.clear();
    typeMap_.clear();
    localTagMap_.clear();
    minimumGroups_ = 2;
    minimumExamples_ = 3;
    strongGlobal_ = 0.8f;
    overrideFloor_ = 0.8f;
    strongOverrideFloor_ = 0.9f;
    tagAcceptThreshold_ = 0.6f;
}

float LearningModel::applyMap(const std::vector<std::pair<float, float>>& map, float value)
{
    if (map.size() < 2) return -1.0f;
    const auto x = std::min(1.0f, std::max(0.0f, value));
    if (x <= map.front().first) return map.front().second;
    for (size_t i = 1; i < map.size(); ++i)
        if (x <= map[i].first)
        {
            const auto& left = map[i - 1];
            const auto& right = map[i];
            const auto span = right.first - left.first;
            if (span < 1e-9f) return right.second;
            return left.second + (right.second - left.second) * ((x - left.first) / span);
        }
    return map.back().second;
}

bool LearningModel::load(const juce::String& json, juce::String& error)
{
    error.clear();
    const auto parsed = juce::JSON::parse(json);
    auto* document = parsed.getDynamicObject();
    if (document == nullptr) { error = "learning model is not a JSON object"; return false; }
    if (document->getProperty("schema").toString() != "learning_model.v1")
    {
        error = "schema is not learning_model.v1";
        return false;
    }
    if (static_cast<int>(document->getProperty("featureSchema")) != 2)
    {
        error = "featureSchema is not 2";
        return false;
    }

    auto* indexArray = document->getProperty("featureIndices").getArray();
    if (indexArray == nullptr || indexArray->isEmpty()) { error = "featureIndices are missing"; return false; }
    std::vector<int> indices;
    for (const auto& entry : *indexArray)
    {
        if (! entry.isInt() && ! entry.isInt64()) { error = "featureIndices are not integers"; return false; }
        const auto index = static_cast<int>(entry);
        if (index < 0 || index >= 84) { error = "feature index is outside 0..83"; return false; }
        indices.push_back(index);
    }
    const auto dimensions = static_cast<int>(indices.size());
    std::vector<float> mu, sd;
    if (! readNumbers(document->getProperty("mu"), mu) || static_cast<int>(mu.size()) != dimensions)
    {
        error = "mu does not match featureIndices";
        return false;
    }
    if (! readNumbers(document->getProperty("sd"), sd) || static_cast<int>(sd.size()) != dimensions)
    {
        error = "sd does not match featureIndices";
        return false;
    }
    for (const auto value : sd)
        if (! (value >= 1e-6f)) { error = "sd is not positive"; return false; }

    juce::StringArray tagLabels;
    std::vector<float> tagWeights, tagBias;
    float tagTemperature = 1.0f;
    std::vector<std::pair<float, float>> tagMap;
    const auto tagValue = document->getProperty("tagModel");
    if (auto* tagModel = tagValue.getDynamicObject())
    {
        if (auto* labels = tagModel->getProperty("labels").getArray())
        {
            for (const auto& entry : *labels)
            {
                const auto label = entry.toString().trim();
                if (label.isEmpty()) { error = "a tag label is empty"; return false; }
                tagLabels.add(label);
            }
        }
        else if (tagModel->hasProperty("labels"))
        {
            error = "tag labels are malformed";
            return false;
        }
        if (! tagLabels.isEmpty())
        {
            auto* matrix = tagModel->getProperty("W").getArray();
            if (matrix == nullptr || matrix->size() != tagLabels.size())
            {
                error = "tag W does not match labels";
                return false;
            }
            tagWeights.reserve(static_cast<size_t>(tagLabels.size()) * static_cast<size_t>(dimensions));
            for (const auto& rowValue : *matrix)
            {
                std::vector<float> row;
                if (! readNumbers(rowValue, row) || static_cast<int>(row.size()) != dimensions)
                {
                    error = "a tag W row does not match featureIndices";
                    return false;
                }
                tagWeights.insert(tagWeights.end(), row.begin(), row.end());
            }
            if (! readNumbers(tagModel->getProperty("b"), tagBias) || tagBias.size() != (size_t) tagLabels.size())
            {
                error = "tag b does not match labels";
                return false;
            }
            tagTemperature = static_cast<float>(static_cast<double>(tagModel->getProperty("temperature")));
            if (! std::isfinite(tagTemperature) || tagTemperature <= 0.0f)
            {
                error = "tag temperature is not positive";
                return false;
            }
            if (! readMap(tagModel->getProperty("similarityMap"), tagMap, true))
            {
                error = "tag similarityMap is missing or not monotone";
                return false;
            }
        }
    }
    else if (tagValue.isVoid() == false)
    {
        error = "tagModel is not an object";
        return false;
    }

    std::vector<std::pair<float, float>> typeMap, localTagMap;
    int minimumGroups = 2, minimumExamples = 3;
    float strongGlobal = 0.8f, overrideFloor = 0.8f, strongOverrideFloor = 0.9f, accept = 0.6f;
    const auto localValue = document->getProperty("local");
    if (auto* local = localValue.getDynamicObject())
    {
        if (! readMap(local->getProperty("typeMap"), typeMap, true)) { error = "typeMap is malformed"; return false; }
        if (! readMap(local->getProperty("tagMap"), localTagMap, true)) { error = "tagMap is malformed"; return false; }
        const auto readInt = [&](const char* name, int& target) -> bool
        {
            const auto value = local->getProperty(name);
            if (value.isVoid()) return true;
            if (! value.isInt() && ! value.isInt64()) return false;
            target = static_cast<int>(value);
            return target >= 1 && target <= 1000;
        };
        if (! readInt("minimumGroups", minimumGroups) || ! readInt("minimumExamples", minimumExamples))
        {
            error = "local support thresholds are malformed";
            return false;
        }
        const auto readUnit = [&](const char* name, float& target) -> bool
        {
            const auto value = local->getProperty(name);
            if (value.isVoid()) return true;
            if (! finiteNumber(value)) return false;
            target = static_cast<float>(static_cast<double>(value));
            return target >= 0.0f && target <= 1.0f;
        };
        if (! readUnit("strongGlobal", strongGlobal) || ! readUnit("overrideFloor", overrideFloor)
            || ! readUnit("strongOverrideFloor", strongOverrideFloor)
            || ! readUnit("tagAcceptThreshold", accept))
        {
            error = "local calibration rules are malformed";
            return false;
        }
    }
    else if (! localValue.isVoid())
    {
        error = "local is not an object";
        return false;
    }

    // Commit only after the whole document validated, so a bad field never leaves half a model.
    indices_ = std::move(indices);
    mu_ = std::move(mu);
    sd_ = std::move(sd);
    tagLabels_ = tagLabels;
    tagWeights_ = std::move(tagWeights);
    tagBias_ = std::move(tagBias);
    tagTemperature_ = tagTemperature;
    tagMap_ = std::move(tagMap);
    typeMap_ = std::move(typeMap);
    localTagMap_ = std::move(localTagMap);
    minimumGroups_ = minimumGroups;
    minimumExamples_ = minimumExamples;
    strongGlobal_ = strongGlobal;
    overrideFloor_ = overrideFloor;
    strongOverrideFloor_ = strongOverrideFloor;
    tagAcceptThreshold_ = accept;
    generatedAt_ = document->getProperty("generatedAt").toString();
    tier_ = document->getProperty("tier").toString();
    loaded_ = true;
    return true;
}

bool LearningModel::standardise(const std::vector<float>& raw, std::vector<float>& out) const
{
    if (! loaded_ || indices_.empty() || raw.empty()) return false;
    out.resize(indices_.size());
    for (size_t i = 0; i < indices_.size(); ++i)
    {
        const auto index = static_cast<size_t>(indices_[i]);
        const auto value = index < raw.size() ? raw[index] : 0.0f;
        out[i] = (value - mu_[i]) / sd_[i];
    }
    return true;
}

std::vector<LearningModel::Prediction> LearningModel::predictTags(const std::vector<float>& features) const
{
    std::vector<Prediction> out;
    if (! loaded_ || tagLabels_.isEmpty()) return out;
    std::vector<float> vector;
    if (! standardise(features, vector)) return out;
    out.reserve(static_cast<size_t>(tagLabels_.size()));
    const auto dimensions = indices_.size();
    for (size_t label = 0; label < static_cast<size_t>(tagLabels_.size()); ++label)
    {
        float logit = tagBias_[label];
        const auto offset = label * dimensions;
        for (size_t j = 0; j < dimensions; ++j) logit += tagWeights_[offset + j] * vector[j];
        const auto probability = sigmoid(logit / tagTemperature_);
        auto score = tagMap_.size() >= 2 ? applyMap(tagMap_, probability) : probability;
        score = std::min(1.0f, std::max(0.0f, score));
        out.push_back({ tagLabels_[static_cast<int>(label)], score });
    }
    std::sort(out.begin(), out.end(), [](const Prediction& a, const Prediction& b)
    {
        if (std::abs(a.score - b.score) > 1e-6f) return a.score > b.score;
        return a.label.compareIgnoreCase(b.label) < 0;
    });
    return out;
}

float LearningModel::localTypePrecision(float cosine) const
{
    if (! loaded_ || typeMap_.size() < 2) return -1.0f;
    return applyMap(typeMap_, cosine);
}

float LearningModel::localTagPrecision(float cosine) const
{
    if (! loaded_ || localTagMap_.size() < 2) return -1.0f;
    return applyMap(localTagMap_, cosine);
}

} // namespace sonicator
