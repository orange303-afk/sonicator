#include "AkpProgram.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace sonicator {
namespace {

constexpr int64_t maxAkpFileSize = 64 * 1024 * 1024;
constexpr int maxChunks = 10000;
constexpr int maxZones = 65536;

uint32_t u32le(const uint8_t* p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8)
         | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

bool tagIs(const uint8_t* p, const char* tag)
{
    return std::memcmp(p, tag, 4) == 0;
}

bool isPrintableTag(const uint8_t* p)
{
    for (int i = 0; i < 4; ++i)
    {
        if (p[i] < 0x20 || p[i] > 0x7E)
            return false;
    }
    return true;
}

juce::String readAscii(const uint8_t* p, size_t maxBytes)
{
    size_t len = 0;
    while (len < maxBytes && p[len] != 0)
        ++len;
    juce::String s;
    for (size_t i = 0; i < len; ++i)
    {
        const auto c = p[i];
        s << juce::String::charToString(c < 0x20 ? 0x20 : (juce::juce_wchar) c);
    }
    return s.trim();
}

size_t advanceChunk(const uint8_t* base, size_t total, size_t payloadOffset, size_t chunkSize)
{
    const size_t unpadded = payloadOffset + chunkSize;
    if ((chunkSize & 1u) == 0)
        return unpadded;
    const size_t padded = unpadded + 1;
    if (padded + 8 <= total && isPrintableTag(base + padded))
        return padded;
    if (unpadded + 8 <= total && isPrintableTag(base + unpadded))
        return unpadded;
    return std::min(padded, total);
}

} // namespace

bool isAkpFile(const juce::File& file, juce::String* detail)
{
    if (detail != nullptr)
        detail->clear();
    if (! file.existsAsFile())
    {
        if (detail != nullptr)
            *detail = "Cannot open Akai .akp file";
        return false;
    }
    const int64_t size = file.getSize();
    if (size < 20 || size > maxAkpFileSize)
    {
        if (detail != nullptr)
            *detail = "Akai .akp file has an invalid size";
        return false;
    }
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
    {
        if (detail != nullptr)
            *detail = "Cannot read Akai .akp file";
        return false;
    }
    uint8_t header[12] {};
    if (stream.read(header, 12) != 12)
    {
        if (detail != nullptr)
            *detail = "Truncated Akai .akp header";
        return false;
    }
    if (! tagIs(header, "RIFF") || ! tagIs(header + 8, "APRG"))
    {
        if (detail != nullptr)
            *detail = "Not a recognised Akai S5000/S6000 .akp program";
        return false;
    }
    return true;
}

bool parseAkp(const std::vector<std::byte>& input, const juce::String& fallbackName,
              AkpProgramData& out, juce::String& error)
{
    error.clear();
    out = {};
    out.name = fallbackName;

    if (input.size() < 20 || input.size() > (size_t) maxAkpFileSize)
    {
        error = "Akai .akp file has an invalid size";
        return false;
    }

    const auto* bytes = reinterpret_cast<const uint8_t*>(input.data());
    const size_t total = input.size();
    if (! tagIs(bytes, "RIFF") || ! tagIs(bytes + 8, "APRG"))
    {
        error = "Not a valid Akai S5000/S6000 RIFF APRG file";
        return false;
    }

    // S5000/S6000 hardware frequently writes 0x00000000 for the outer RIFF size, so walk to EOF
    // bounded by chunk sizes rather than trusting bytes 4..7.
    int progSemi = 0;
    int progFine = 0;
    int chunkCount = 0;
    size_t offset = 12;

    while (offset + 8 <= total)
    {
        if (++chunkCount > maxChunks)
        {
            error = "Akai .akp file has too many chunks";
            return false;
        }
        const uint8_t* hdr = bytes + offset;
        if (! isPrintableTag(hdr))
            break;

        const uint32_t rawSize = u32le(hdr + 4);
        const size_t payloadOffset = offset + 8;
        const size_t available = total - payloadOffset;
        if ((size_t) rawSize > available)
        {
            error = "Akai .akp chunk exceeds file size";
            return false;
        }
        const size_t chunkSize = (size_t) rawSize;
        const uint8_t* p = bytes + payloadOffset;

        if (tagIs(hdr, "prg ") && chunkSize >= 3)
        {
            out.midiProgram = (int) p[1];
        }
        else if (tagIs(hdr, "tune") && chunkSize >= 3)
        {
            progSemi = juce::jlimit(-36, 36, (int) (int8_t) p[1]);
            progFine = juce::jlimit(-50, 50, (int) (int8_t) p[2]);
        }
        else if (tagIs(hdr, "kgrp"))
        {
            int kgLow = 21;
            int kgHigh = 127;
            int kgSemi = 0;
            int kgFine = 0;

            size_t subOffset = 0;
            int subCount = 0;
            while (subOffset + 8 <= chunkSize)
            {
                if (++subCount > maxChunks)
                {
                    error = "Akai .akp keygroup has too many sub-chunks";
                    return false;
                }
                const uint8_t* subHdr = p + subOffset;
                if (! isPrintableTag(subHdr))
                    break;
                const uint32_t subSizeRaw = u32le(subHdr + 4);
                const size_t subPayloadOffset = subOffset + 8;
                const size_t subAvailable = chunkSize - subPayloadOffset;
                if ((size_t) subSizeRaw > subAvailable)
                {
                    error = "Akai .akp keygroup sub-chunk exceeds kgrp size";
                    return false;
                }
                const size_t subSize = (size_t) subSizeRaw;
                const uint8_t* sp = p + subPayloadOffset;

                if (tagIs(subHdr, "kloc") && subSize >= 8)
                {
                    kgLow = juce::jlimit(0, 127, (int) sp[4]);
                    kgHigh = juce::jlimit(0, 127, (int) sp[5]);
                    if (kgLow > kgHigh)
                        std::swap(kgLow, kgHigh);
                    kgSemi = juce::jlimit(-36, 36, (int) (int8_t) sp[6]);
                    kgFine = juce::jlimit(-50, 50, (int) (int8_t) sp[7]);
                }
                else if (tagIs(subHdr, "zone") && subSize >= 44)
                {
                    const size_t declaredLen = sp[1];
                    const size_t maxNameBytes = declaredLen > 0 ? std::min<size_t>(20, declaredLen) : 20;
                    const auto sampleName = readAscii(sp + 2, std::min(maxNameBytes, subSize - 2));
                    if (sampleName.isNotEmpty())
                    {
                        if ((int) out.zones.size() >= maxZones)
                        {
                            error = "Akai .akp program exceeds zone limit";
                            return false;
                        }
                        AkpZoneSpec spec;
                        spec.sampleName = sampleName;
                        spec.keyLow = kgLow;
                        spec.keyHigh = kgHigh;

                        int velLow = juce::jlimit(0, 127, (int) sp[34]);
                        int velHigh = juce::jlimit(0, 127, (int) sp[35]);
                        if (velLow == 0 && velHigh == 0)
                        {
                            velLow = 0;
                            velHigh = 127;
                        }
                        else if (velLow > velHigh)
                        {
                            std::swap(velLow, velHigh);
                        }
                        spec.velocityLow = velLow;
                        spec.velocityHigh = velHigh;

                        const int zoneFine = juce::jlimit(-50, 50, (int) (int8_t) sp[36]);
                        const int zoneSemi = juce::jlimit(-36, 36, (int) (int8_t) sp[37]);
                        spec.tuningCents = (double) (kgSemi + zoneSemi) * 100.0
                                         + (double) (kgFine + zoneFine);
                        spec.pan = juce::jlimit(-1.0, 1.0, (double) (int8_t) sp[39] / 50.0);
                        spec.playbackMode = (int) sp[40];

                        const int level = (int) (int8_t) sp[42];
                        if (level < 0)
                        {
                            const double linear = std::max(0.01, (100.0 + (double) level) / 100.0);
                            spec.attenuationDb = -20.0 * std::log10(linear);
                        }
                        spec.keyboardTrack = sp[43] != 0;
                        out.zones.push_back(std::move(spec));
                    }
                }

                subOffset = advanceChunk(p, chunkSize, subPayloadOffset, subSize);
            }
        }

        offset = advanceChunk(bytes, total, payloadOffset, chunkSize);
    }

    if (progSemi != 0 || progFine != 0)
    {
        const double progCents = (double) progSemi * 100.0 + (double) progFine;
        for (auto& zone : out.zones)
            zone.tuningCents += progCents;
    }

    if (out.zones.empty())
    {
        error = "Akai .akp program has no active sample zones";
        return false;
    }
    return true;
}

} // namespace sonicator
