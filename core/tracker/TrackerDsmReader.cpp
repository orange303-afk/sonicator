#include "TrackerDsmReader.h"
#include <algorithm>
#include <cctype>
#include <cstring>

namespace sonicator {
namespace {

constexpr int maxDsmChunks = 4096;
constexpr int maxDsmSamples = 256;

bool isValidChunkId(const uint8_t* id)
{
    for (int i = 0; i < 4; ++i)
    {
        if (! std::isalnum(id[i]) && id[i] != ' ')
            return false;
    }
    return true;
}

uint16_t readU16Le(const uint8_t* p)
{
    return (uint16_t) (p[0] | ((uint16_t) p[1] << 8));
}

uint32_t readU32Le(const uint8_t* p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8)
         | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

juce::String readDsmText(const uint8_t* p, size_t n)
{
    size_t len = 0;
    while (len < n && p[len] != 0)
        ++len;
    juce::String s;
    for (size_t i = 0; i < len; ++i)
    {
        const auto c = p[i];
        s << juce::String::charToString(c < 0x20 ? 0x20 : (juce::juce_wchar) c);
    }
    return s.trim();
}

} // namespace

bool isDsmHeader(const uint8_t* data, size_t size)
{
    return data != nullptr && size >= 12
        && std::memcmp(data, "RIFF", 4) == 0
        && std::memcmp(data + 8, "DSMF", 4) == 0;
}

bool parseDsm(const std::vector<uint8_t>& bytes, TrackerDocumentData& out, juce::String& error)
{
    error.clear();
    out = {};
    if (! isDsmHeader(bytes.data(), bytes.size()))
    {
        error = "Not a DSIK RIFF/DSMF module";
        return false;
    }

    out.info.format = TrackerFormat::dsm;
    out.info.formatName = "DSIK DSM";
    out.bytes = bytes;

    bool haveSong = false;
    int patternCount = 0;
    size_t pos = 12;
    int chunks = 0;

    while (pos + 8 <= bytes.size())
    {
        if (++chunks > maxDsmChunks)
        {
            error = "DSM file has too many chunks";
            return false;
        }
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t chunkSize = readU32Le(hdr + 4);
        const size_t payloadOffset = pos + 8;
        const size_t available = bytes.size() - payloadOffset;
        if ((size_t) chunkSize > available)
        {
            error = "DSM chunk exceeds the file size";
            return false;
        }
        const uint8_t* payload = bytes.data() + payloadOffset;

        if (std::memcmp(hdr, "SONG", 4) == 0)
        {
            if (chunkSize < 44)
            {
                error = "DSM SONG chunk is truncated";
                return false;
            }
            haveSong = true;
            out.info.title = readDsmText(payload, 28);
            out.info.orders = (int) readU16Le(payload + 34);
            out.info.sampleSlots = (int) readU16Le(payload + 36);
            out.info.patterns = (int) readU16Le(payload + 38);
            out.info.channels = (int) readU16Le(payload + 40);
        }
        else if (std::memcmp(hdr, "INST", 4) == 0)
        {
            if ((int) out.slots.size() >= maxDsmSamples)
            {
                error = "DSM has too many INST chunks";
                return false;
            }
            if (chunkSize < 64)
            {
                error = "DSM INST chunk is truncated";
                return false;
            }
            TrackerSampleSlot slot;
            slot.slot = (int) out.slots.size();
            const auto fileName = readDsmText(payload + 0, 13);
            const auto sampleName = readDsmText(payload + 36, 28);
            slot.displayText = sampleName.isNotEmpty() ? sampleName : fileName;
            slot.name = slot.displayText;

            const uint16_t flags = readU16Le(payload + 13);
            const uint32_t length = readU32Le(payload + 16);
            const uint32_t loopStart = readU32Le(payload + 20);
            const uint32_t loopEnd = readU32Le(payload + 24);
            const uint16_t midCRate = readU16Le(payload + 32);
            slot.sampleRate = midCRate > 0 ? (int) midCRate : 8363;
            slot.rootKey = 60;
            slot.channels = 1;
            slot.bitsPerSample = 8;

            const size_t pcmAvailable = (size_t) chunkSize - 64;
            const size_t pcmLength = std::min<size_t>(length, pcmAvailable);
            if (pcmLength == 0)
            {
                slot.empty = true;
            }
            else if ((flags & 0x0004u) != 0)
            {
                slot.empty = false;
                slot.error = "Packed DSM sample is not supported";
            }
            else
            {
                slot.empty = false;
                slot.pcmOffset = (int64_t) (payloadOffset + 64);
                slot.frames = (int64_t) pcmLength;
                if ((flags & 0x0040u) != 0)
                    slot.encoding = TrackerPcmEncoding::deltaInt8;
                else if ((flags & 0x0002u) != 0)
                    slot.encoding = TrackerPcmEncoding::signedInt8;
                else
                    slot.encoding = TrackerPcmEncoding::unsignedInt8;

                if ((flags & 0x0001u) != 0 && loopEnd > loopStart)
                {
                    slot.looping = true;
                    slot.loopStart = juce::jlimit<int64_t>(0, slot.frames, loopStart);
                    slot.loopEnd = juce::jlimit<int64_t>(0, slot.frames, loopEnd);
                    slot.looping = slot.loopEnd > slot.loopStart;
                }
            }
            out.slots.push_back(std::move(slot));
        }
        else if (std::memcmp(hdr, "PATT", 4) == 0)
        {
            ++patternCount;
        }

        size_t next = payloadOffset + (size_t) chunkSize;
        // DSIK omits RIFF word-alignment padding in most files; if a writer added one pad byte on
        // an odd-sized chunk, step over it when the next chunk ID sits at +1 instead.
        if ((chunkSize & 1u) != 0 && next + 8 <= bytes.size() && ! isValidChunkId(bytes.data() + next)
            && next + 9 <= bytes.size() && isValidChunkId(bytes.data() + next + 1))
        {
            ++next;
        }
        pos = next;
    }

    if (! haveSong && out.slots.empty())
    {
        error = "DSM module has no SONG or INST chunks";
        return false;
    }
    if (out.info.patterns <= 0)
        out.info.patterns = patternCount;
    if (out.info.sampleSlots <= 0)
        out.info.sampleSlots = (int) out.slots.size();
    out.info.warnings.add("DSIK DSM song playback is not supported by libxmp; individual samples are playable");
    return true;
}

} // namespace sonicator
