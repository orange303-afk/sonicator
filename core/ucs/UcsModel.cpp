#include "UcsModel.h"
#include "UcsCatalog.h"
#include <cmath>
namespace sonicator::ucs {
namespace {
bool readNumbers(const juce::var& value, std::vector<float>& out, int expected)
{
    auto* array = value.getArray();
    if (array == nullptr || (int) array->size() != expected) return false;
    out.clear();
    out.reserve(array->size());
    for (const auto& item : *array)
    {
        if (! item.isDouble() && ! item.isInt()) return false;
        const auto number = (double) item;
        if (! std::isfinite(number)) return false;
        out.push_back((float) number);
    }
    return true;
}
} // namespace
AudioModel& AudioModel::get()
{
    static AudioModel model;
    return model;
}
bool AudioModel::load(const juce::String& json, juce::String* error)
{
    if (json.isEmpty())
    {
        if (error) *error = "empty model";
        return false;
    }
    const auto parsed = juce::JSON::parse(json);
    auto* document = parsed.getDynamicObject();
    if (document == nullptr)
    {
        if (error) *error = "model is not an object";
        return false;
    }
    if (document->getProperty("schema").toString() != "ucs_model.v1")
    {
        if (error) *error = "unknown model schema";
        return false;
    }
    if ((int) document->getProperty("featureSchema") != 2
        || (int) document->getProperty("dimensions") != 84)
    {
        if (error) *error = "model is not an 84-value schema-2 head";
        return false;
    }
    std::vector<float> nextMu, nextSd;
    if (! readNumbers(document->getProperty("mu"), nextMu, 84)
        || ! readNumbers(document->getProperty("sd"), nextSd, 84))
    {
        if (error) *error = "model scaler is malformed";
        return false;
    }
    auto* labelArray = document->getProperty("labels").getArray();
    auto* biasArray = document->getProperty("b").getArray();
    auto* weightArray = document->getProperty("W").getArray();
    if (labelArray == nullptr || biasArray == nullptr || weightArray == nullptr
        || labelArray->size() == 0 || biasArray->size() != labelArray->size()
        || weightArray->size() != labelArray->size())
    {
        if (error) *error = "model classes are malformed";
        return false;
    }
    std::vector<juce::String> nextLabels;
    std::vector<std::vector<float>> nextWeights;
    std::vector<float> nextBias;
    for (size_t i = 0; i < labelArray->size(); ++i)
    {
        const auto label = labelArray->getReference((int) i).toString().trim();
        // A label the table does not know could never be written as a category; refusing it also
        // catches an artifact trained against a different vocabulary.
        if (! Catalog::get().contains(label))
        {
            if (error) *error = "model label is not a UCS CatID: " + label;
            return false;
        }
        nextLabels.push_back(label);
        std::vector<float> row;
        if (! readNumbers(weightArray->getReference((int) i), row, 84))
        {
            if (error) *error = "model weights are malformed";
            return false;
        }
        nextWeights.push_back(std::move(row));
        double biasValue = (double) biasArray->getReference((int) i);
        if (! std::isfinite(biasValue))
        {
            if (error) *error = "model bias is malformed";
            return false;
        }
        nextBias.push_back((float) biasValue);
    }
    double acceptValue = 0.5;
    if (document->hasProperty("threshold")) acceptValue = (double) document->getProperty("threshold");
    if (! std::isfinite(acceptValue) || acceptValue <= 0.0 || acceptValue >= 1.0)
    {
        if (error) *error = "model threshold is outside 0..1";
        return false;
    }
    std::lock_guard lock(mutex);
    mu = std::move(nextMu);
    sd = std::move(nextSd);
    labels = std::move(nextLabels);
    weights = std::move(nextWeights);
    bias = std::move(nextBias);
    dims = 84;
    accept = (float) acceptValue;
    return true;
}
juce::StringArray AudioModel::labelList() const
{
    std::lock_guard lock(mutex);
    juce::StringArray out;
    for (const auto& label : labels) out.add(label);
    return out;
}
std::optional<Prediction> AudioModel::predict(const std::vector<float>& features) const
{
    std::lock_guard lock(mutex);
    if (labels.empty() || (int) features.size() != dims) return std::nullopt;
    Prediction best;
    for (size_t label = 0; label < labels.size(); ++label)
    {
        double score = bias[label];
        for (int i = 0; i < dims; ++i)
            score += (double) weights[label][i]
                     * ((features[(size_t) i] - mu[(size_t) i]) / sd[(size_t) i]);
        const auto probability = 1.0 / (1.0 + std::exp(-std::clamp(score, -30.0, 30.0)));
        if (probability > best.probability)
            best = { labels[label], (float) probability };
    }
    if (best.catId.isEmpty() || best.probability < accept) return std::nullopt;
    return best;
}
} // namespace sonicator::ucs
