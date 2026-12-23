#include "PlayPresetStore.h"

namespace sonicator::play {
namespace {

juce::var envelopeToVar(const EnvelopeCurve& env)
{
    juce::Array<juce::var> arr;
    for (int i = 0; i < env.count && i < maxEnvelopeNodes; ++i)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty("t", (double) env.nodes[(size_t) i].timeNorm);
        o->setProperty("l", (double) env.nodes[(size_t) i].level);
        o->setProperty("c", (double) env.nodes[(size_t) i].curve);
        arr.add(juce::var(o));
    }
    return arr;
}

EnvelopeCurve envelopeFromVar(const juce::var& v, const EnvelopeCurve& fallback)
{
    const auto* arr = v.getArray();
    if (arr == nullptr || arr->size() < 2) return fallback;
    EnvelopeCurve env;
    const int n = juce::jmin(maxEnvelopeNodes, arr->size());
    for (int i = 0; i < n; ++i)
    {
        const auto* o = (*arr)[i].getDynamicObject();
        if (o == nullptr) return fallback;
        env.nodes[(size_t) i].timeNorm = (float) (double) o->getProperty("t");
        env.nodes[(size_t) i].level = (float) (double) o->getProperty("l");
        env.nodes[(size_t) i].curve = (float) (double) o->getProperty("c");
    }
    env.count = n;
    env.sanitise();
    return env;
}

} // namespace

PlayPresetStore::PlayPresetStore(juce::File directory) : dir(std::move(directory)) {}

juce::File PlayPresetStore::defaultDirectory(const juce::File& settingsFile)
{
    return settingsFile.getParentDirectory().getChildFile("play-presets");
}

juce::String PlayPresetStore::sanitiseFileName(const juce::String& name)
{
    juce::String clean = name.trim();
    for (auto ch : juce::String("<>:\"/\\|?*"))
        clean = clean.replaceCharacter(ch, '_');
    clean = clean.trim().substring(0, 80);
    return clean.isNotEmpty() ? clean : "Preset";
}

std::vector<PlayPresetEntry> PlayPresetStore::list() const
{
    std::vector<PlayPresetEntry> entries;
    if (! dir.isDirectory()) return entries;
    for (const auto& entry : juce::RangedDirectoryIterator(dir, false, "*.splay", juce::File::findFiles))
    {
        const auto file = entry.getFile();
        const auto json = juce::JSON::parse(file.loadFileAsString());
        const auto* obj = json.getDynamicObject();
        PlayPresetEntry pe;
        pe.file = file;
        pe.name = obj != nullptr ? obj->getProperty("name").toString() : file.getFileNameWithoutExtension();
        if (pe.name.isEmpty()) pe.name = file.getFileNameWithoutExtension();
        if (obj != nullptr)
        {
            pe.sourceName = juce::File(obj->getProperty("sourcePath").toString()).getFileName();
            pe.modeLabel = obj->getProperty("modeLabel").toString();
        }
        entries.push_back(std::move(pe));
    }
    std::sort(entries.begin(), entries.end(), [](const PlayPresetEntry& a, const PlayPresetEntry& b) {
        return a.name.compareIgnoreCase(b.name) < 0;
    });
    return entries;
}

bool PlayPresetStore::save(const juce::String& name,
                           const PlayExtraState& extra,
                           juce::AudioProcessorValueTreeState& apvts,
                           juce::String& error)
{
    error.clear();
    if (! dir.createDirectory())
    {
        error = "Cannot create preset folder: " + dir.getFullPathName();
        return false;
    }

    auto* root = new juce::DynamicObject();
    root->setProperty("format", "sonicator-play-preset");
    root->setProperty("version", 1);
    root->setProperty("name", name.trim().isNotEmpty() ? name.trim() : "Preset");
    root->setProperty("sourcePath", extra.sourcePath);
    root->setProperty("subIndex", extra.subIndex);
    root->setProperty("sampleIndex", extra.sampleIndex);
    root->setProperty("selectedSlice", extra.selectedSlice);
    root->setProperty("layerCount", 1);
    root->setProperty("msegEnabled", extra.mseg.enabled);
    root->setProperty("msegTarget", (int) extra.mseg.target);
    root->setProperty("msegDepth", extra.mseg.depth);
    root->setProperty("msegCurve", envelopeToVar(extra.mseg.curve));
    root->setProperty("singleEnvelope", envelopeToVar(extra.singleEnvelope));

    static const char* modeNames[] = { "Oneshot", "Loop", "Slice", "Instrument" };
    int modeIdx = 0;
    if (auto* mp = apvts.getRawParameterValue("mode"))
        modeIdx = juce::jlimit(0, 3, (int) std::lround(mp->load()));
    root->setProperty("modeLabel", modeNames[modeIdx]);

    juce::Array<juce::var> slicesArr;
    const size_t sc = std::min<size_t>(extra.sliceStarts.size(), maxPlaySlices);
    for (size_t i = 0; i < sc; ++i)
    {
        auto* sObj = new juce::DynamicObject();
        sObj->setProperty("start", juce::var((juce::int64) extra.sliceStarts[i]));
        sObj->setProperty("env", envelopeToVar(i < extra.sliceEnvelopes.size()
                                                   ? extra.sliceEnvelopes[i]
                                                   : EnvelopeCurve::makeDefaultSlice()));
        slicesArr.add(juce::var(sObj));
    }
    root->setProperty("slices", slicesArr);

    auto* paramObj = new juce::DynamicObject();
    const auto state = apvts.copyState();
    for (int i = 0; i < state.getNumChildren(); ++i)
    {
        const auto child = state.getChild(i);
        const auto id = child.getProperty("id").toString();
        if (id.isNotEmpty())
            paramObj->setProperty(id, child.getProperty("value"));
    }
    root->setProperty("parameters", juce::var(paramObj));

    const auto text = juce::JSON::toString(juce::var(root), false);
    const auto target = dir.getChildFile(sanitiseFileName(name) + ".splay");
    const auto temp = dir.getChildFile(sanitiseFileName(name) + ".splay.tmp");
    if (! temp.replaceWithText(text))
    {
        error = "Failed to write preset file";
        return false;
    }
    if (! temp.moveFileTo(target))
    {
        temp.deleteFile();
        error = "Failed to finalize preset file";
        return false;
    }
    return true;
}

bool PlayPresetStore::load(const juce::File& file,
                           PlayExtraState& outExtra,
                           juce::AudioProcessorValueTreeState& apvts,
                           juce::String& error,
                           bool* hadModMatrix) const
{
    error.clear();
    if (hadModMatrix != nullptr) *hadModMatrix = false;
    if (! file.existsAsFile()) { error = "Preset file not found"; return false; }
    const auto parsed = juce::JSON::parse(file.loadFileAsString());
    const auto* root = parsed.getDynamicObject();
    if (root == nullptr || root->getProperty("format").toString() != "sonicator-play-preset")
    {
        error = "Not a valid SONICATOR Play preset";
        return false;
    }

    PlayExtraState extra;
    extra.presetName = root->getProperty("name").toString();
    extra.sourcePath = root->getProperty("sourcePath").toString();
    extra.subIndex = juce::jmax(0, (int) root->getProperty("subIndex"));
    extra.sampleIndex = juce::jmax(0, (int) root->getProperty("sampleIndex"));
    extra.selectedSlice = juce::jlimit(0, maxPlaySlices - 1, (int) root->getProperty("selectedSlice"));
    if (root->hasProperty("msegCurve"))
    {
        extra.mseg.enabled = root->getProperty("msegEnabled");
        extra.mseg.target = (ModTarget) (int) root->getProperty("msegTarget");
        extra.mseg.depth = juce::jlimit(-1.0f, 1.0f, (float) root->getProperty("msegDepth"));
        extra.mseg.curve = envelopeFromVar(root->getProperty("msegCurve"), {});
        extra.mseg.validate();
    }
    extra.singleEnvelope = envelopeFromVar(root->getProperty("singleEnvelope"),
                                           EnvelopeCurve::makeDefaultOneshot());

    if (const auto* arr = root->getProperty("slices").getArray())
    {
        for (int i = 0; i < arr->size() && i < maxPlaySlices; ++i)
        {
            const auto* so = (*arr)[i].getDynamicObject();
            if (so == nullptr) continue;
            extra.sliceStarts.push_back(juce::jmax<int64_t>(0, (int64_t) (juce::int64) so->getProperty("start")));
            extra.sliceEnvelopes.push_back(envelopeFromVar(so->getProperty("env"),
                                                           EnvelopeCurve::makeDefaultSlice()));
        }
    }

    if (const auto* pObj = root->getProperty("parameters").getDynamicObject())
    {
        if (hadModMatrix != nullptr)
            *hadModMatrix = pObj->hasProperty("modSlot0Src");
        for (const auto& prop : pObj->getProperties())
        {
            if (auto* param = apvts.getParameter(prop.name.toString()))
            {
                const float raw = (float) (double) prop.value;
                const auto& range = param->getNormalisableRange();
                param->setValueNotifyingHost(range.convertTo0to1(raw));
            }
        }
    }

    outExtra = std::move(extra);
    return true;
}

bool PlayPresetStore::remove(const juce::File& file) const
{
    if (! file.existsAsFile()) return false;
    return file.deleteFile();
}

} // namespace sonicator::play
