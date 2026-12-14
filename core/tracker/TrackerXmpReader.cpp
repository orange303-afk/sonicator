#include "TrackerXmpReader.h"
#include <xmp.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sonicator {
namespace {

constexpr int64_t maxExtractedBytes = 128LL * 1024 * 1024;

juce::String readXmpText(const char* raw, size_t maxLen)
{
    juce::String text;
    for (size_t i = 0; i < maxLen && raw[i] != 0; ++i)
    {
        const auto c = (unsigned char) raw[i];
        text << juce::String::charToString(c < 0x20 ? 0x20 : (juce::juce_wchar) c);
    }
    return text.trim();
}

struct XmpScope
{
    xmp_context ctx = nullptr;
    bool loaded = false;

    ~XmpScope()
    {
        if (ctx != nullptr)
        {
            if (loaded)
                xmp_release_module(ctx);
            xmp_free_context(ctx);
        }
    }
};

} // namespace

bool parseXmpModule(const std::vector<uint8_t>& bytes, TrackerFormat expectedFormat,
                    TrackerDocumentData& out, juce::String& error)
{
    error.clear();
    out = {};
    if (bytes.empty() || bytes.size() > 64u * 1024u * 1024u)
    {
        error = "Tracker module has an invalid size";
        return false;
    }

    XmpScope xmp;
    xmp.ctx = xmp_create_context();
    if (xmp.ctx == nullptr)
    {
        error = "Cannot create the tracker decoder";
        return false;
    }
    if (xmp_load_module_from_memory(xmp.ctx, bytes.data(), (long) bytes.size()) != 0)
    {
        error = "The tracker decoder cannot open this " + trackerFormatName(expectedFormat) + " module";
        return false;
    }
    xmp.loaded = true;

    xmp_module_info info {};
    xmp_get_module_info(xmp.ctx, &info);
    if (info.mod == nullptr)
    {
        error = "Tracker module contains no header";
        return false;
    }

    const auto& mod = *info.mod;
    out.info.format = expectedFormat;
    out.info.formatName = readXmpText(mod.type, XMP_NAME_SIZE);
    if (out.info.formatName.isEmpty())
        out.info.formatName = trackerFormatName(expectedFormat);
    out.info.title = readXmpText(mod.name, XMP_NAME_SIZE);
    out.info.channels = mod.chn;
    out.info.patterns = mod.pat;
    out.info.orders = mod.len;
    out.info.instruments = mod.ins;
    out.info.sampleSlots = mod.smp;

    struct TuningHint
    {
        int xpo = 0;
        int fin = 0;
        juce::String instrumentName;
    };
    std::vector<TuningHint> hints((size_t) juce::jmax(0, mod.smp));
    if (mod.xxi != nullptr)
    {
        for (int ins = 0; ins < mod.ins; ++ins)
        {
            const auto& xi = mod.xxi[ins];
            if (xi.sub == nullptr)
                continue;
            const auto insName = readXmpText(xi.name, 32);
            for (int sub = 0; sub < xi.nsm; ++sub)
            {
                const int sid = xi.sub[sub].sid;
                if (sid >= 0 && sid < mod.smp && hints[(size_t) sid].instrumentName.isEmpty())
                {
                    hints[(size_t) sid].xpo = xi.sub[sub].xpo;
                    hints[(size_t) sid].fin = xi.sub[sub].fin;
                    hints[(size_t) sid].instrumentName = insName;
                }
            }
        }
    }

    out.slots.reserve((size_t) juce::jmax(0, mod.smp));
    int64_t totalCopied = 0;
    for (int i = 0; i < mod.smp; ++i)
    {
        TrackerSampleSlot slot;
        slot.slot = i;
        const auto& xxs = mod.xxs[i];
        slot.displayText = readXmpText(xxs.name, 32);
        slot.name = slot.displayText.isNotEmpty() ? slot.displayText
                                                  : hints[(size_t) i].instrumentName;

        const double semi = (double) hints[(size_t) i].xpo + (double) hints[(size_t) i].fin / 128.0;
        slot.sampleRate = juce::jlimit(1000, 192000,
                                       (int) std::lround(8363.0 * std::pow(2.0, semi / 12.0)));
        slot.rootKey = 60;

        if ((xxs.flg & XMP_SAMPLE_SYNTH) != 0)
        {
            slot.empty = false;
            slot.fmInstrument = true;
            slot.error = "Synthesized tracker instrument has no PCM sample";
            out.slots.push_back(std::move(slot));
            continue;
        }

        if (xxs.len <= 0 || xxs.data == nullptr)
        {
            slot.empty = true;
            out.slots.push_back(std::move(slot));
            continue;
        }

        const bool is16 = (xxs.flg & XMP_SAMPLE_16BIT) != 0;
        const bool isStereo = (xxs.flg & XMP_SAMPLE_STEREO) != 0;
        const int64_t frames = xxs.len;
        const int64_t bytesPerFrame = is16 ? 2 : 1;
        const int64_t needed = frames * bytesPerFrame;
        if (needed <= 0 || totalCopied + needed > maxExtractedBytes)
        {
            slot.empty = false;
            slot.error = "Sample exceeds the 128 MiB decoded buffer limit";
            out.slots.push_back(std::move(slot));
            continue;
        }

        slot.empty = false;
        slot.channels = 1;
        slot.bitsPerSample = is16 ? 16 : 8;
        slot.encoding = is16 ? TrackerPcmEncoding::signedInt16LE : TrackerPcmEncoding::signedInt8;
        slot.frames = frames;
        slot.pcmOffset = (int64_t) out.bytes.size();

        out.bytes.resize(out.bytes.size() + (size_t) needed);
        uint8_t* dst = out.bytes.data() + slot.pcmOffset;
        if (is16)
        {
            const auto* src = reinterpret_cast<const int16_t*>(xxs.data);
            for (int64_t f = 0; f < frames; ++f)
            {
                const int16_t v = isStereo
                    ? (int16_t) (((int32_t) src[f * 2] + (int32_t) src[f * 2 + 1]) / 2)
                    : src[f];
                const auto u = (uint16_t) v;
                dst[f * 2] = (uint8_t) (u & 0xFFu);
                dst[f * 2 + 1] = (uint8_t) ((u >> 8) & 0xFFu);
            }
        }
        else
        {
            const auto* src = reinterpret_cast<const int8_t*>(xxs.data);
            if (isStereo)
            {
                for (int64_t f = 0; f < frames; ++f)
                    dst[f] = (uint8_t) (int8_t) (((int) src[f * 2] + (int) src[f * 2 + 1]) / 2);
            }
            else
            {
                std::memcpy(dst, src, (size_t) frames);
            }
        }
        totalCopied += needed;

        const int64_t loopStart = juce::jlimit<int64_t>(0, frames, xxs.lps);
        const int64_t loopEnd = juce::jlimit<int64_t>(0, frames, xxs.lpe);
        if ((xxs.flg & XMP_SAMPLE_LOOP) != 0 && loopEnd > loopStart)
        {
            slot.looping = true;
            slot.pingPong = (xxs.flg & XMP_SAMPLE_LOOP_BIDIR) != 0;
            slot.loopStart = loopStart;
            slot.loopEnd = loopEnd;
        }
        out.slots.push_back(std::move(slot));
    }

    return true;
}

} // namespace sonicator
