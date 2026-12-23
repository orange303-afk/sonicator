#include "ContentSniffer.h"
#include "WavPackAudioFormat.h"
#include "core/caf/CafAudioFormat.h"
#include "core/iff/IffAudioFormat.h"
#include "core/voc/VocAudioFormat.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace sonicator {
namespace {

constexpr size_t maxSzddSize = 64u * 1024u * 1024u;

uint32_t u32le(const uint8_t* p)
{
    return (uint32_t) p[0]
         | ((uint32_t) p[1] << 8)
         | ((uint32_t) p[2] << 16)
         | ((uint32_t) p[3] << 24);
}

bool isSzddHeader(const uint8_t* data, size_t size)
{
    static constexpr uint8_t magic[8] { 0x53, 0x5A, 0x44, 0x44, 0x88, 0xF0, 0x27, 0x33 };
    return data != nullptr && size >= 14
        && std::memcmp(data, magic, 8) == 0
        && data[8] == 0x41;
}

bool expandSzdd(const uint8_t* input, size_t inputSize, size_t maxOutputBytes,
                std::vector<uint8_t>& out, uint32_t* declaredOutSize = nullptr)
{
    out.clear();
    if (! isSzddHeader(input, inputSize))
        return false;
    const uint32_t declared = u32le(input + 10);
    if (declared < 12 || declared > maxSzddSize)
        return false;
    if (declaredOutSize != nullptr)
        *declaredOutSize = declared;

    const size_t limit = std::min<size_t>(declared, maxOutputBytes);
    out.reserve(limit);

    uint8_t ring[4096];
    std::memset(ring, 0x20, sizeof(ring));
    size_t rpos = 4096u - 16u;

    size_t i = 14;
    while (i < inputSize && out.size() < limit)
    {
        const uint8_t flags = input[i++];
        for (int bit = 0; bit < 8; ++bit)
        {
            if (i >= inputSize || out.size() >= limit)
                break;
            if ((flags & (1u << bit)) != 0)
            {
                const uint8_t b = input[i++];
                out.push_back(b);
                ring[rpos] = b;
                rpos = (rpos + 1u) & 4095u;
            }
            else
            {
                if (i + 1 >= inputSize)
                    break;
                const uint8_t b1 = input[i++];
                const uint8_t b2 = input[i++];
                size_t pos = (size_t) b1 | (((size_t) (b2 & 0xF0u)) << 4);
                const size_t len = (size_t) (b2 & 0x0Fu) + 3u;
                for (size_t k = 0; k < len; ++k)
                {
                    if (out.size() >= limit)
                        break;
                    const uint8_t b = ring[pos];
                    pos = (pos + 1u) & 4095u;
                    out.push_back(b);
                    ring[rpos] = b;
                    rpos = (rpos + 1u) & 4095u;
                }
            }
        }
    }
    return ! out.empty();
}

juce::AudioFormatReader* createConcreteReader(SniffedContainer container,
                                              juce::InputStream* stream,
                                              bool deleteStreamOnFail)
{
    switch (container)
    {
        case SniffedContainer::wav:
            return juce::WavAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::aiff:
            return juce::AiffAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::iff:
            return IffAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::wavpack:
            return WavPackAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::flac:
            return juce::FlacAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::ogg:
            return juce::OggVorbisAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::caf:
            return CafAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        case SniffedContainer::voc:
            return VocAudioFormat().createReaderFor(stream, deleteStreamOnFail);
        default:
            if (deleteStreamOnFail)
                delete stream;
            return nullptr;
    }
}

bool bytesMatch(const uint8_t* data, size_t size, size_t offset, const char* tag, size_t len)
{
    return offset + len <= size && std::memcmp(data + offset, tag, len) == 0;
}

bool containsTag(const uint8_t* data, size_t size, size_t start, const char* tag, size_t len)
{
    if (size < start + len)
        return false;
    const size_t limit = std::min<size_t>(size, 36);
    for (size_t i = start; i + len <= limit; ++i)
    {
        if (std::memcmp(data + i, tag, len) == 0)
            return true;
    }
    return false;
}

} // namespace

ContentSniffResult sniffAudioBytes(const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 4)
        return {};

    if ((bytesMatch(data, size, 0, "RIFF", 4)
         || bytesMatch(data, size, 0, "RIFX", 4)
         || bytesMatch(data, size, 0, "RF64", 4))
        && bytesMatch(data, size, 8, "WAVE", 4))
        return { SniffedContainer::wav, FormatKind::AudioPcm, "WAV" };

    if (bytesMatch(data, size, 0, "FORM", 4)
        && (bytesMatch(data, size, 8, "AIFF", 4) || bytesMatch(data, size, 8, "AIFC", 4)))
        return { SniffedContainer::aiff, FormatKind::AudioPcm, "AIFF" };

    if (bytesMatch(data, size, 0, "FORM", 4)
        && (bytesMatch(data, size, 8, "8SVX", 4) || bytesMatch(data, size, 8, "16SV", 4)))
        return { SniffedContainer::iff, FormatKind::AudioPcm, "IFF" };

    if (size >= 32 && bytesMatch(data, size, 0, "wvpk", 4) && data[9] == 4)
        return { SniffedContainer::wavpack, FormatKind::AudioPcm, "WV" };

    if (bytesMatch(data, size, 0, "fLaC", 4))
        return { SniffedContainer::flac, FormatKind::AudioPcm, "FLAC" };

    if (bytesMatch(data, size, 0, "OggS", 4) && containsTag(data, size, 4, "\x01vorbis", 7))
        return { SniffedContainer::ogg, FormatKind::AudioPcm, "OGG" };

    if (bytesMatch(data, size, 0, "caff", 4) && size >= 6 && data[4] == 0x00 && data[5] == 0x01)
        return { SniffedContainer::caf, FormatKind::AudioPcm, "CAF" };

    if (bytesMatch(data, size, 0, "Creative Voice File", 19))
        return { SniffedContainer::voc, FormatKind::AudioPcm, "VOC" };

    if (bytesMatch(data, size, 0, "RIFF", 4) && bytesMatch(data, size, 8, "sfbk", 4))
        return { SniffedContainer::sf2, FormatKind::SoundFont, "SF2" };

    if (bytesMatch(data, size, 0, "CAT ", 4) && bytesMatch(data, size, 8, "REX2", 4))
        return { SniffedContainer::rex2, FormatKind::Rex2, "RX2" };

    if (bytesMatch(data, size, 0, "RIFF", 4) && bytesMatch(data, size, 8, "APRG", 4))
        return { SniffedContainer::akp, FormatKind::FileInstrument, "AKP" };

    if (size >= 20 && data[0] == 1 && data[1] == 1
        && (bytesMatch(data, size, 16, "TBOS", 4) || bytesMatch(data, size, 16, "JBOS", 4)))
        return { SniffedContainer::exs24, FormatKind::FileInstrument, "EXS" };

    if (bytesMatch(data, size, 0, "Extended Module: ", 17))
        return { SniffedContainer::xm, FormatKind::Tracker, "XM" };

    if (bytesMatch(data, size, 0, "Extended Instrument: ", 21))
        return { SniffedContainer::xi, FormatKind::Tracker, "XI" };

    if (bytesMatch(data, size, 0, "DMDL", 4) && size >= 5
        && (data[4] == 0x00 || data[4] == 0x10 || data[4] == 0x11))
        return { SniffedContainer::mdl, FormatKind::Tracker, "MDL" };

    if (bytesMatch(data, size, 0, "RIFF", 4) && bytesMatch(data, size, 8, "DSMF", 4))
        return { SniffedContainer::dsm, FormatKind::Tracker, "DSM" };

    return {};
}

bool shouldSniffFileExtension(const juce::File& file)
{
    const auto name = file.getFileName();
    if (name.startsWith("._") || name.containsIgnoreCase(".batchtmp"))
        return false;

    auto ext = file.getFileExtension().toLowerCase();
    if (ext.startsWithChar('.'))
        ext = ext.substring(1);
    if (ext.isEmpty())
        return true;

    static constexpr const char* blocklist[] {
        "txt", "pdf", "md", "rtf", "doc", "docx", "html", "htm", "css", "js", "ts",
        "json", "xml", "yaml", "yml", "ini", "cfg", "log", "nfo", "diz", "url", "lnk",
        "jpg", "jpeg", "png", "gif", "bmp", "webp", "tif", "tiff", "svg", "ico", "psd",
        "mp4", "mov", "avi", "mkv", "zip", "rar", "7z", "tar", "gz", "bz2", "xz",
        "dmg", "pkg", "msi", "exe", "dll", "dylib", "so", "app",
        "mid", "midi", "syx", "asd", "als", "cpr", "rpp", "bwproject", "ptx", "logicx", "flp",
        "fxp", "fxb", "vstpreset", "aupreset", "ens", "ism", "nks", "nkm", "nkx", "nkr",
        "nabs", "glo", "nfm8", "ksd", "nmsv", "dat", "db", "sqlite",
        "wvc", "reapeaks", "peak", "pkf", "sfk", "ovw", "bak", "part", "ds_store"
    };
    for (const char* blocked : blocklist)
    {
        if (ext == blocked)
            return false;
    }
    return true;
}

ContentSniffResult sniffFileContent(const juce::File& file)
{
    if (! shouldSniffFileExtension(file) || ! file.existsAsFile() || file.getSize() < 12)
        return {};
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
        return {};
    uint8_t header[128] {};
    const int read = stream.read(header, (int) sizeof(header));
    if (read < 12)
        return {};
    if (isSzddHeader(header, (size_t) read))
    {
        std::vector<uint8_t> expanded;
        if (! expandSzdd(header, (size_t) read, 40u, expanded))
            return {};
        const auto res = sniffAudioBytes(expanded.data(), expanded.size());
        return res.kind == FormatKind::AudioPcm ? res : ContentSniffResult {};
    }
    return sniffAudioBytes(header, std::min<size_t>((size_t) read, 36u));
}

SniffedAudioFormat::SniffedAudioFormat()
    : juce::AudioFormat("Sniffed Audio Container", juce::StringArray())
{
}

juce::Array<int> SniffedAudioFormat::getPossibleSampleRates() { return {}; }
juce::Array<int> SniffedAudioFormat::getPossibleBitDepths() { return { 8, 16, 24, 32 }; }

bool SniffedAudioFormat::canHandleFile(const juce::File& file)
{
    return sniffFileContent(file).kind == FormatKind::AudioPcm;
}

juce::AudioFormatReader* SniffedAudioFormat::createReaderFor(juce::InputStream* sourceStream,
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

    sourceStream->setPosition(0);
    uint8_t header[36] {};
    const int read = sourceStream->read(header, (int) sizeof(header));
    sourceStream->setPosition(0);
    if (read < 12)
        return refuse();

    if (isSzddHeader(header, (size_t) read))
    {
        const auto total = sourceStream->getTotalLength();
        if (total < 14 || total > (int64_t) maxSzddSize)
            return refuse();
        std::vector<uint8_t> compressed((size_t) total);
        size_t done = 0;
        while (done < compressed.size())
        {
            const int n = sourceStream->read(compressed.data() + done,
                                             (int) std::min<size_t>(compressed.size() - done, 1u << 20));
            if (n <= 0)
                break;
            done += (size_t) n;
        }
        if (done != compressed.size())
            return refuse();
        std::vector<uint8_t> expanded;
        uint32_t declaredSize = 0;
        if (! expandSzdd(compressed.data(), compressed.size(), maxSzddSize, expanded, &declaredSize)
            || expanded.size() != (size_t) declaredSize)
            return refuse();
        const auto sniff = sniffAudioBytes(expanded.data(), expanded.size());
        if (sniff.kind != FormatKind::AudioPcm)
            return refuse();
        auto mem = std::make_unique<juce::MemoryInputStream>(expanded.data(), expanded.size(), true);
        if (auto* reader = createConcreteReader(sniff.container, mem.release(), true))
        {
            delete sourceStream;
            return reader;
        }
        return refuse();
    }

    const auto sniff = sniffAudioBytes(header, (size_t) read);
    if (sniff.kind != FormatKind::AudioPcm)
        return refuse();

    return createConcreteReader(sniff.container, sourceStream, deleteStreamIfOpeningFails);
}

std::unique_ptr<juce::AudioFormatWriter> SniffedAudioFormat::createWriterFor(
    std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&)
{
    return nullptr;
}

} // namespace sonicator
