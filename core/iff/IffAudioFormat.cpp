#include "IffAudioFormat.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>

namespace sonicator {
namespace {

constexpr int64_t maxFileBytes = 256 * 1024 * 1024;
constexpr int64_t maxDecodedFrames = 128LL * 1024 * 1024;
constexpr int maxChunkCount = 100000;

uint16_t u16be(const juce::uint8* p)
{
    return (uint16_t) (((uint16_t) p[0] << 8) | p[1]);
}

uint32_t u32be(const juce::uint8* p)
{
    return ((uint32_t) p[0] << 24)
         | ((uint32_t) p[1] << 16)
         | ((uint32_t) p[2] << 8)
         | (uint32_t) p[3];
}

int16_t i16be(const juce::uint8* p)
{
    return (int16_t) u16be(p);
}

bool tagIs(const void* ptr, const char* tag)
{
    return std::memcmp(ptr, tag, 4) == 0;
}

juce::String readIffText(const juce::uint8* data, size_t size)
{
    size_t len = 0;
    while (len < size && data[len] != 0)
        ++len;
    juce::String text;
    for (size_t i = 0; i < len; ++i)
    {
        const auto c = data[i];
        text << juce::String::charToString(c < 0x20 ? 0x20 : (juce::juce_wchar) c);
    }
    return text.trim();
}

bool decodeDeltaPlane(const juce::uint8* plane, size_t planeBytes, int compression,
                      std::vector<float>& dest, juce::String& error)
{
    static constexpr std::array<int8_t, 16> fibTable {
        -34, -21, -13, -8, -5, -3, -2, -1, 0, 1, 2, 3, 5, 8, 13, 21
    };
    static constexpr std::array<int8_t, 16> expTable {
        -128, -64, -32, -16, -8, -4, -2, -1, 0, 1, 2, 4, 8, 16, 32, 64
    };
    const auto& table = compression == 1 ? fibTable : expTable;
    if (planeBytes < 2)
    {
        error = "IFF compressed BODY plane is too short";
        return false;
    }
    const size_t dataBytes = planeBytes - 2;
    const size_t outSamples = dataBytes * 2;
    if (outSamples == 0 || (int64_t) outSamples > maxDecodedFrames)
    {
        error = outSamples == 0 ? "IFF compressed BODY has no samples"
                                : "IFF exceeds the 128 MiB decoded audio limit";
        return false;
    }
    dest.resize(outSamples);
    uint8_t state = plane[1];
    size_t outIdx = 0;
    for (size_t i = 2; i < planeBytes; ++i)
    {
        const uint8_t packed = plane[i];
        state = (uint8_t) (state + (uint8_t) table[(packed >> 4) & 0x0F]);
        dest[outIdx++] = (float) (int8_t) state / 128.0f;
        state = (uint8_t) (state + (uint8_t) table[packed & 0x0F]);
        dest[outIdx++] = (float) (int8_t) state / 128.0f;
    }
    return true;
}

bool decodePcmPlane(const juce::uint8* plane, size_t planeBytes, bool is16Bit,
                    std::vector<float>& dest, juce::String& error)
{
    const size_t bytesPerFrame = is16Bit ? 2 : 1;
    const size_t frames = planeBytes / bytesPerFrame;
    if (frames == 0)
    {
        error = "IFF BODY chunk has no audio frames";
        return false;
    }
    if ((int64_t) frames > maxDecodedFrames)
    {
        error = "IFF exceeds the 128 MiB decoded audio limit";
        return false;
    }
    dest.resize(frames);
    if (is16Bit)
    {
        for (size_t i = 0; i < frames; ++i)
            dest[i] = (float) i16be(plane + i * 2) / 32768.0f;
    }
    else
    {
        for (size_t i = 0; i < frames; ++i)
            dest[i] = (float) (int8_t) plane[i] / 128.0f;
    }
    return true;
}

class IffAudioReader final : public juce::AudioFormatReader
{
public:
    IffAudioReader(IffAudio audio, juce::InputStream* stream)
        : juce::AudioFormatReader(stream, "Amiga IFF 8SVX/16SV"), audio(std::move(audio))
    {
        sampleRate = this->audio.sampleRate;
        bitsPerSample = this->audio.bitsPerSample;
        usesFloatingPointData = false;
        lengthInSamples = this->audio.frames;
        numChannels = (unsigned int) this->audio.channels;
    }

    bool readSamples(int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                     juce::int64 startSampleInFile, int numSamples) override
    {
        const auto available = lengthInSamples - startSampleInFile;
        const int toRead = (int) juce::jlimit<juce::int64>(0, numSamples, available);
        for (int channel = 0; channel < numDestChannels; ++channel)
        {
            if (destChannels[channel] == nullptr)
                continue;
            const auto& source = channel == 1 && audio.right.size() == audio.left.size()
                ? audio.right : audio.left;
            for (int i = 0; i < toRead; ++i)
            {
                const float value = source[(size_t) (startSampleInFile + i)];
                const float scaled = juce::jlimit(-1.0f, 1.0f, value) * 2147483647.0f;
                destChannels[channel][startOffsetInDestBuffer + i] = (int) std::lround(scaled);
            }
            juce::zeromem(destChannels[channel] + startOffsetInDestBuffer + toRead,
                          (size_t) (numSamples - toRead) * sizeof(int));
        }
        return true;
    }

private:
    IffAudio audio;
};

} // namespace

IffProbeResult probeIffFile(const juce::File& file)
{
    IffProbeResult result;
    if (! file.existsAsFile())
    {
        result.detail = "Cannot open IFF file";
        return result;
    }
    const int64_t totalLength = file.getSize();
    if (totalLength < 12)
    {
        result.detail = "Truncated IFF header";
        result.truncated = true;
        return result;
    }
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
    {
        result.detail = "Cannot open IFF file";
        return result;
    }
    juce::uint8 header[12] {};
    if (stream.read(header, 12) != 12)
    {
        result.detail = "Truncated IFF header";
        result.truncated = true;
        return result;
    }
    if (! tagIs(header, "FORM"))
    {
        result.detail = "Not an IFF FORM container";
        return result;
    }
    const bool is8Svx = tagIs(header + 8, "8SVX");
    const bool is16Sv = tagIs(header + 8, "16SV");
    if (! is8Svx && ! is16Sv)
    {
        result.detail = "Unsupported IFF FORM type (" + juce::String::fromUTF8((const char*) header + 8, 4) + ")";
        return result;
    }

    result.isIffAudio = true;
    result.is16Bit = is16Sv;

    bool haveVhdr = false;
    bool haveBody = false;
    int chunks = 0;
    for (int64_t offset = 12; offset < totalLength && chunks < maxChunkCount; ++chunks)
    {
        if (totalLength - offset < 8)
        {
            result.truncated = true;
            result.detail = "Truncated IFF chunk header";
            return result;
        }
        stream.setPosition(offset);
        juce::uint8 chunkHeader[8] {};
        if (stream.read(chunkHeader, 8) != 8)
        {
            result.truncated = true;
            result.detail = "Truncated IFF chunk header";
            return result;
        }
        const uint64_t chunkSize = u32be(chunkHeader + 4);
        const uint64_t available = (uint64_t) (totalLength - offset - 8);
        if (chunkSize > available)
        {
            if (tagIs(chunkHeader, "VHDR") || tagIs(chunkHeader, "BODY"))
            {
                result.truncated = true;
                result.detail = tagIs(chunkHeader, "BODY") ? "Truncated IFF BODY audio chunk"
                                                          : "Truncated IFF VHDR header chunk";
                return result;
            }
            break;
        }
        if (tagIs(chunkHeader, "VHDR"))
        {
            if (chunkSize < 20)
            {
                result.truncated = true;
                result.detail = "Truncated IFF VHDR header chunk";
                return result;
            }
            haveVhdr = true;
        }
        else if (tagIs(chunkHeader, "BODY"))
        {
            haveBody = true;
        }
        const uint64_t padded = chunkSize + (chunkSize & 1u);
        if (padded > available)
            break; // tolerate an omitted final alignment byte
        offset += 8 + (int64_t) padded;
    }

    if (! haveVhdr || ! haveBody)
    {
        result.truncated = true;
        result.detail = ! haveVhdr ? "IFF file is missing VHDR header" : "IFF file is missing BODY audio";
    }
    return result;
}

bool decodeIff(const std::vector<std::byte>& input, IffAudio& out, juce::String& error)
{
    error.clear();
    out = {};
    if (input.size() < 12 || input.size() > (size_t) maxFileBytes)
    {
        error = "Not an IFF 8SVX/16SV file or the file is too large";
        return false;
    }

    const auto* bytes = (const juce::uint8*) input.data();
    const size_t totalSize = input.size();
    if (! tagIs(bytes, "FORM"))
    {
        error = "Not an IFF FORM container";
        return false;
    }
    const bool is8Svx = tagIs(bytes + 8, "8SVX");
    const bool is16Sv = tagIs(bytes + 8, "16SV");
    if (! is8Svx && ! is16Sv)
    {
        error = "Unsupported IFF FORM type";
        return false;
    }

    bool haveVhdr = false;
    uint32_t oneShotHiSamples = 0;
    uint32_t repeatHiSamples = 0;
    int sampleRate = 0;
    int octaves = 1;
    int compression = 0;
    int channels = 1;
    juce::String name;

    bool haveBody = false;
    size_t bodyOffset = 0;
    size_t bodySize = 0;

    size_t offset = 12;
    int chunks = 0;
    while (offset < totalSize)
    {
        if (++chunks > maxChunkCount)
        {
            error = "IFF file has too many chunks";
            return false;
        }
        if (totalSize - offset < 8)
        {
            error = "Truncated IFF chunk header";
            return false;
        }
        const auto* hdr = bytes + offset;
        const size_t chunkSize = u32be(hdr + 4);
        const size_t available = totalSize - offset - 8;
        if (chunkSize > available)
        {
            if (tagIs(hdr, "VHDR") || tagIs(hdr, "BODY"))
            {
                error = tagIs(hdr, "BODY") ? "Truncated IFF BODY audio chunk"
                                           : "Truncated IFF VHDR chunk";
                return false;
            }
            break;
        }
        const auto* payload = bytes + offset + 8;
        if (tagIs(hdr, "VHDR"))
        {
            if (chunkSize < 20)
            {
                error = "IFF VHDR chunk is too short";
                return false;
            }
            oneShotHiSamples = u32be(payload + 0);
            repeatHiSamples = u32be(payload + 4);
            sampleRate = (int) u16be(payload + 12);
            octaves = payload[14];
            compression = payload[15];
            haveVhdr = true;
        }
        else if (tagIs(hdr, "CHAN") && chunkSize >= 4)
        {
            const uint32_t chanValue = u32be(payload);
            if (chanValue == 6)
                channels = 2;
            else if (chanValue == 2 || chanValue == 4 || chanValue == 0)
                channels = 1;
            else
            {
                error = "Unsupported IFF CHAN value (" + juce::String((int64_t) chanValue) + ")";
                return false;
            }
        }
        else if (tagIs(hdr, "NAME"))
        {
            if (name.isEmpty())
                name = readIffText(payload, chunkSize);
        }
        else if (tagIs(hdr, "BODY"))
        {
            if (! haveBody)
            {
                haveBody = true;
                bodyOffset = offset + 8;
                bodySize = chunkSize;
            }
        }

        const size_t padded = chunkSize + (chunkSize & 1u);
        if (padded > available)
            break;
        offset += 8 + padded;
    }

    if (! haveVhdr)
    {
        error = "IFF file has no VHDR header";
        return false;
    }
    if (sampleRate <= 0)
    {
        error = "IFF VHDR has an invalid sample rate";
        return false;
    }
    if (! haveBody || bodySize == 0)
    {
        error = "IFF file has no BODY audio data";
        return false;
    }
    if (is16Sv && compression != 0)
    {
        error = "Compressed 16SV audio is not supported";
        return false;
    }
    if (compression != 0 && compression != 1 && compression != 2)
    {
        error = "Unsupported IFF compression type " + juce::String(compression);
        return false;
    }

    const auto* body = bytes + bodyOffset;
    std::vector<float> left, right;
    if (channels == 2)
    {
        size_t planeBytes = bodySize / 2;
        if (is16Sv)
            planeBytes -= planeBytes % 2;
        if (planeBytes == 0 || planeBytes * 2 > bodySize)
        {
            error = "Stereo IFF BODY chunk is too short";
            return false;
        }
        const auto* leftPlane = body;
        const auto* rightPlane = body + planeBytes;
        if (compression == 0)
        {
            if (! decodePcmPlane(leftPlane, planeBytes, is16Sv, left, error)
                || ! decodePcmPlane(rightPlane, planeBytes, is16Sv, right, error))
                return false;
        }
        else
        {
            if (! decodeDeltaPlane(leftPlane, planeBytes, compression, left, error)
                || ! decodeDeltaPlane(rightPlane, planeBytes, compression, right, error))
                return false;
        }
        const size_t minFrames = std::min(left.size(), right.size());
        left.resize(minFrames);
        right.resize(minFrames);
    }
    else
    {
        if (compression == 0)
        {
            if (! decodePcmPlane(body, bodySize, is16Sv, left, error))
                return false;
        }
        else
        {
            if (! decodeDeltaPlane(body, bodySize, compression, left, error))
                return false;
        }
    }

    if (left.empty())
    {
        error = "IFF file decoded zero frames";
        return false;
    }

    // Multi-octave 8SVX/16SV stores octave 0 (oneShotHiSamples + repeatHiSamples) first,
    // followed by higher octaves. Keep only the base octave for playback and analysis.
    if (octaves > 1)
    {
        const uint64_t baseOctaveFrames = (uint64_t) oneShotHiSamples + (uint64_t) repeatHiSamples;
        if (baseOctaveFrames > 0 && baseOctaveFrames < left.size())
        {
            left.resize((size_t) baseOctaveFrames);
            if (channels == 2)
                right.resize((size_t) baseOctaveFrames);
        }
    }

    out.sampleRate = sampleRate;
    out.channels = channels;
    out.bitsPerSample = is16Sv ? 16 : 8;
    out.frames = (int64_t) left.size();
    out.name = std::move(name);
    if (repeatHiSamples > 0)
    {
        const int64_t loopStart = (int64_t) oneShotHiSamples;
        const int64_t loopEnd = loopStart + (int64_t) repeatHiSamples;
        if (loopStart >= 0 && loopEnd <= out.frames && loopEnd > loopStart)
        {
            out.looping = true;
            out.loopStart = loopStart;
            out.loopEnd = loopEnd;
        }
    }
    out.left = std::move(left);
    out.right = std::move(right);
    return true;
}

IffAudioFormat::IffAudioFormat()
    : juce::AudioFormat("Amiga IFF 8SVX/16SV", juce::StringArray { ".iff", ".8svx", ".16sv", ".svx" })
{
}

juce::Array<int> IffAudioFormat::getPossibleSampleRates() { return {}; }
juce::Array<int> IffAudioFormat::getPossibleBitDepths() { return { 8, 16 }; }

juce::AudioFormatReader* IffAudioFormat::createReaderFor(juce::InputStream* sourceStream,
                                                         bool deleteStreamIfOpeningFails)
{
    auto refuse = [sourceStream, deleteStreamIfOpeningFails]() -> juce::AudioFormatReader*
    {
        if (deleteStreamIfOpeningFails)
            delete sourceStream;
        return nullptr;
    };
    if (sourceStream == nullptr)
        return nullptr;
    const auto total = sourceStream->getTotalLength();
    if (total < 12 || total > maxFileBytes)
        return refuse();
    sourceStream->setPosition(0);
    std::vector<std::byte> bytes((size_t) total);
    size_t done = 0;
    while (done < bytes.size())
    {
        const int n = sourceStream->read(bytes.data() + done,
                                         (int) std::min<size_t>(bytes.size() - done, 1u << 20));
        if (n <= 0)
            break;
        done += (size_t) n;
    }
    if (done != bytes.size())
        return refuse();
    IffAudio audio;
    juce::String error;
    if (! decodeIff(bytes, audio, error))
        return refuse();
    return new IffAudioReader(std::move(audio), sourceStream);
}

std::unique_ptr<juce::AudioFormatWriter> IffAudioFormat::createWriterFor(
    std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&)
{
    return nullptr; // IFF 8SVX/16SV is read-only in Sonicator.
}

} // namespace sonicator
