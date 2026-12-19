#include "PlayState.h"

namespace sonicator::play {
namespace {

juce::XmlElement* writeEnvelopeXml(const char* tag, const EnvelopeCurve& env)
{
    auto* el = new juce::XmlElement(tag);
    el->setAttribute("count", env.count);
    for (int i = 0; i < env.count && i < maxEnvelopeNodes; ++i)
    {
        auto* n = el->createNewChildElement("N");
        n->setAttribute("t", (double) env.nodes[(size_t) i].timeNorm);
        n->setAttribute("l", (double) env.nodes[(size_t) i].level);
        n->setAttribute("c", (double) env.nodes[(size_t) i].curve);
    }
    return el;
}

EnvelopeCurve readEnvelopeXml(const juce::XmlElement* el, const EnvelopeCurve& fallback)
{
    if (el == nullptr) return fallback;
    EnvelopeCurve env;
    int idx = 0;
    for (const auto* n = el->getChildByName("N"); n != nullptr && idx < maxEnvelopeNodes; n = n->getNextElementWithTagName("N"))
    {
        env.nodes[(size_t) idx].timeNorm = (float) n->getDoubleAttribute("t", 0.0);
        env.nodes[(size_t) idx].level = (float) n->getDoubleAttribute("l", 1.0);
        env.nodes[(size_t) idx].curve = (float) n->getDoubleAttribute("c", 0.0);
        ++idx;
    }
    if (idx < 2) return fallback;
    env.count = idx;
    env.sanitise();
    return env;
}

} // namespace

juce::MemoryBlock PlayExtraState::serialize(const PlayExtraState& extra,
                                            const juce::ValueTree& apvtsState)
{
    juce::XmlElement root("SONICATOR_PLAY_STATE");
    root.setAttribute("version", currentVersion);
    root.setAttribute("sourcePath", extra.sourcePath);
    root.setAttribute("subIndex", extra.subIndex);
    root.setAttribute("sampleIndex", extra.sampleIndex);
    root.setAttribute("presetName", extra.presetName);
    root.setAttribute("browserFolder", extra.browserFolder);
    root.setAttribute("browserSearch", extra.browserSearch);
    root.setAttribute("browserStarredOnly", extra.browserStarredOnly);
    root.setAttribute("selectedSlice", extra.selectedSlice);
    root.setAttribute("windowWidth", juce::jlimit(minimumWidth, maximumWidth, extra.windowWidth));
    root.setAttribute("windowHeight", juce::jlimit(minimumHeight, maximumHeight, extra.windowHeight));
    root.setAttribute("sidebarWidth", juce::jlimit(200, 420, extra.sidebarWidth));
    // Placeholder for future multi-layer expansion.
    root.setAttribute("layerCount", 1);

    root.addChildElement(writeEnvelopeXml("SingleEnvelope", extra.singleEnvelope));

    auto* slicesEl = root.createNewChildElement("Slices");
    const size_t sc = std::min<size_t>(extra.sliceStarts.size(), maxPlaySlices);
    for (size_t i = 0; i < sc; ++i)
    {
        auto* sl = slicesEl->createNewChildElement("S");
        sl->setAttribute("start", juce::String(extra.sliceStarts[i]));
        const auto env = (i < extra.sliceEnvelopes.size())
                             ? extra.sliceEnvelopes[i]
                             : EnvelopeCurve::makeDefaultSlice();
        sl->addChildElement(writeEnvelopeXml("Env", env));
    }

    if (auto apvtsXml = apvtsState.createXml())
        root.addChildElement(apvtsXml.release());

    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(root, block);
    return block;
}

bool PlayExtraState::deserialize(const void* data, size_t size,
                                 PlayExtraState& outExtra,
                                 juce::ValueTree& outApvtsState)
{
    if (data == nullptr || size == 0 || size > maxSerializedBytes)
        return false;

    std::unique_ptr<juce::XmlElement> root(
        juce::AudioProcessor::getXmlFromBinary(data, (int) size));
    if (root == nullptr || root->getTagName() != "SONICATOR_PLAY_STATE")
        return false;

    const int ver = root->getIntAttribute("version", 0);
    if (ver <= 0 || ver > currentVersion + 4)
        return false;

    PlayExtraState parsed;
    parsed.sourcePath = root->getStringAttribute("sourcePath");
    parsed.subIndex = juce::jmax(0, root->getIntAttribute("subIndex", 0));
    parsed.sampleIndex = juce::jmax(0, root->getIntAttribute("sampleIndex", 0));
    parsed.presetName = root->getStringAttribute("presetName", "Init");
    parsed.browserFolder = root->getStringAttribute("browserFolder");
    parsed.browserSearch = root->getStringAttribute("browserSearch");
    parsed.browserStarredOnly = root->getBoolAttribute("browserStarredOnly", false);
    parsed.selectedSlice = juce::jlimit(0, maxPlaySlices - 1, root->getIntAttribute("selectedSlice", 0));
    parsed.windowWidth = juce::jlimit(minimumWidth, maximumWidth,
                                      root->getIntAttribute("windowWidth", defaultWidth));
    parsed.windowHeight = juce::jlimit(minimumHeight, maximumHeight,
                                       root->getIntAttribute("windowHeight", defaultHeight));
    parsed.sidebarWidth = juce::jlimit(200, 420, root->getIntAttribute("sidebarWidth", 252));

    parsed.singleEnvelope = readEnvelopeXml(root->getChildByName("SingleEnvelope"),
                                            EnvelopeCurve::makeDefaultOneshot());

    if (const auto* slicesEl = root->getChildByName("Slices"))
    {
        for (const auto* s = slicesEl->getChildByName("S");
             s != nullptr && (int) parsed.sliceStarts.size() < maxPlaySlices;
             s = s->getNextElementWithTagName("S"))
        {
            const int64_t st = juce::jmax<int64_t>(0, s->getStringAttribute("start").getLargeIntValue());
            parsed.sliceStarts.push_back(st);
            parsed.sliceEnvelopes.push_back(readEnvelopeXml(s->getChildByName("Env"),
                                                            EnvelopeCurve::makeDefaultSlice()));
        }
    }

    if (const auto* paramsXml = root->getChildByName("PARAMETERS"))
        outApvtsState = juce::ValueTree::fromXml(*paramsXml);
    else if (const auto* paramsXml2 = root->getChildByName("SONICATOR_PLAY_PARAMS"))
        outApvtsState = juce::ValueTree::fromXml(*paramsXml2);

    outExtra = std::move(parsed);
    return true;
}

} // namespace sonicator::play
