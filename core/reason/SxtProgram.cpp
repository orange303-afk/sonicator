#include "SxtProgram.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>

namespace sonicator {
namespace {

constexpr int64_t maxSxtFileSize = 64 * 1024 * 1024;
constexpr size_t maxChunks = 20000;
constexpr int maxZones = 65536;

uint32_t u32be(const uint8_t* p)
{
    return ((uint32_t) p[0] << 24)
         | ((uint32_t) p[1] << 16)
         | ((uint32_t) p[2] << 8)
         | (uint32_t) p[3];
}

bool tagIs(const uint8_t* p, const char* tag)
{
    return std::memcmp(p, tag, 4) == 0;
}

juce::String normalisePath(juce::String s)
{
    s = s.replaceCharacter('\\', '/').replaceCharacter(':', '/');
    while (s.contains("//"))
        s = s.replace("//", "/");
    return s.trim();
}

bool isSupportedAudioRef(const juce::String& s)
{
    static constexpr std::array<const char*, 12> exts {
        ".wav", ".wave", ".aif", ".aiff", ".aifc", ".rx2", ".flac", ".ogg", ".mp3", ".caf", ".iff", ".snd"
    };
    const auto lower = s.toLowerCase();
    for (const char* ext : exts)
        if (lower.endsWith(ext))
            return true;
    return false;
}

juce::StringArray extractRefeStrings(const uint8_t* data, size_t size)
{
    juce::StringArray out;
    auto pushUnique = [&out](const juce::String& s)
    {
        const auto trimmed = s.trim();
        if (trimmed.isNotEmpty() && ! out.contains(trimmed))
            out.add(trimmed);
    };

    // Pass 1: Reason length-prefixed UTF-8 strings (BE uint32 length + bytes).
    for (size_t i = 0; i + 4 <= size; ++i)
    {
        const uint32_t len = u32be(data + i);
        if (len == 0 || len > 4096 || (size_t) len > size - i - 4)
            continue;
        const char* s = reinterpret_cast<const char*>(data + i + 4);
        bool printable = true;
        for (size_t j = 0; j < len; ++j)
        {
            const auto c = (unsigned char) s[j];
            if (c < 32 && c != '\r' && c != '\n')
            {
                printable = false;
                break;
            }
        }
        if (! printable || ! juce::CharPointer_UTF8::isValidString(s, (int) len))
            continue;
        pushUnique(juce::String::fromUTF8(s, (int) len));
        i += 3 + (size_t) len;
    }

    // Pass 2: NUL-terminated ASCII fallback for paths written without a length prefix.
    size_t start = 0;
    while (start < size)
    {
        while (start < size && (data[start] < 0x20 || data[start] > 0x7E))
            ++start;
        size_t end = start;
        while (end < size && data[end] >= 0x20 && data[end] <= 0x7E)
            ++end;
        if (end - start >= 5)
            pushUnique(juce::String::fromUTF8(reinterpret_cast<const char*>(data + start), (int) (end - start)));
        start = end + 1;
    }
    return out;
}

SxtSampleRef parseRefeEntry(const uint8_t* data, size_t size)
{
    SxtSampleRef ref;
    juce::String bestRelativePath;
    int bestSegmentCount = 999;

    // Real Reason REFE payloads store path segments as:
    //   u32be segmentCount (1..20), followed by segmentCount x (u32be len + UTF-8 bytes)
    // usually twice: first the relative pack path, then the full machine path.
    for (size_t i = 0; i + 4 <= size; ++i)
    {
        const uint32_t segCount = u32be(data + i);
        if (segCount < 1 || segCount > 20)
            continue;
        size_t j = i + 4;
        juce::StringArray segs;
        bool validRun = true;
        for (uint32_t s = 0; s < segCount; ++s)
        {
            if (j + 4 > size)
            {
                validRun = false;
                break;
            }
            const uint32_t slen = u32be(data + j);
            j += 4;
            if (slen == 0 || slen > 512 || slen > size - j)
            {
                validRun = false;
                break;
            }
            const char* raw = reinterpret_cast<const char*>(data + j);
            for (uint32_t k = 0; k < slen; ++k)
            {
                const auto c = (unsigned char) raw[k];
                if (c < 0x20 && c != '\r' && c != '\n')
                {
                    validRun = false;
                    break;
                }
            }
            if (! validRun || ! juce::CharPointer_UTF8::isValidString(raw, (int) slen))
            {
                validRun = false;
                break;
            }
            segs.add(normalisePath(juce::String::fromUTF8(raw, (int) slen)));
            j += slen;
        }
        if (! validRun || segs.isEmpty())
            continue;

        const auto& lastSeg = segs[segs.size() - 1];
        if (lastSeg.endsWithIgnoreCase(".rfl") && ref.refill.isEmpty())
            ref.refill = juce::File(lastSeg).getFileName();

        if (isSupportedAudioRef(lastSeg))
        {
            const int count = segs.size();
            if (count < bestSegmentCount)
            {
                bestSegmentCount = count;
                bestRelativePath = segs.joinIntoString("/");
            }
        }
        i = j - 1;
    }

    if (bestRelativePath.isNotEmpty())
    {
        ref.storedPath = normalisePath(bestRelativePath);
        ref.fileName = juce::File(ref.storedPath).getFileName();
    }

    if (ref.fileName.isEmpty() || ref.refill.isEmpty())
    {
        const auto fallbackStrings = extractRefeStrings(data, size);
        for (const auto& raw : fallbackStrings)
        {
            const auto norm = normalisePath(raw);
            const auto leaf = juce::File(norm).getFileName();
            if (leaf.endsWithIgnoreCase(".rfl") && ref.refill.isEmpty())
                ref.refill = leaf;
            else if (isSupportedAudioRef(norm) && ref.fileName.isEmpty())
            {
                ref.storedPath = norm;
                ref.fileName = leaf;
            }
        }
    }
    return ref;
}

int parseMidiNoteFromFilename(const juce::String& fileName)
{
    const auto stem = juce::File(fileName).getFileNameWithoutExtension();
    const int n = stem.length();
    int found = -1;

    for (int i = 0; i < n; ++i)
    {
        const auto ch = stem[i];
        int baseSemi = -1;
        switch (juce::CharacterFunctions::toUpperCase(ch))
        {
            case 'C': baseSemi = 0; break;
            case 'D': baseSemi = 2; break;
            case 'E': baseSemi = 4; break;
            case 'F': baseSemi = 5; break;
            case 'G': baseSemi = 7; break;
            case 'A': baseSemi = 9; break;
            case 'B': baseSemi = 11; break;
            default: break;
        }
        if (baseSemi < 0)
            continue;
        if (i > 0 && juce::CharacterFunctions::isLetterOrDigit(stem[i - 1]))
            continue;

        int pos = i + 1;
        if (pos < n && (stem[pos] == '#' || stem[pos] == 'b' || stem[pos] == 'B'))
        {
            if (stem[pos] == '#')
                ++baseSemi;
            else if (stem[pos] == 'b' || (stem[pos] == 'B' && pos + 1 < n
                                          && (stem[pos + 1] == '-' || juce::CharacterFunctions::isDigit(stem[pos + 1]))))
                --baseSemi;
            ++pos;
        }

        bool negOctave = false;
        if (pos < n && stem[pos] == '-')
        {
            negOctave = true;
            ++pos;
        }
        if (pos >= n || ! juce::CharacterFunctions::isDigit(stem[pos]))
            continue;
        const int octave = (negOctave ? -1 : 1) * (int) (stem[pos] - '0');
        ++pos;
        if (pos < n && juce::CharacterFunctions::isLetterOrDigit(stem[pos]))
            continue;

        const int midi = (octave + 1) * 12 + baseSemi;
        if (midi >= 0 && midi <= 127)
            found = midi;
    }
    return found;
}

bool tryParseBinaryNnxtBody(const uint8_t* body, size_t size, int refCount,
                              std::vector<SxtZoneSpec>& zones)
{
    zones.clear();
    if (body == nullptr || size < 16 || refCount <= 0)
        return false;

    const size_t scanLimit = std::min<size_t>(size, 512);
    size_t markerOffset = size;
    for (size_t i = 0; i + 9 <= scanLimit; ++i)
    {
        if (body[i] == 0xBC && body[i + 1] == 0x02 && body[i + 2] == 0x02
            && body[i + 3] == 0x00 && body[i + 4] == 0x00)
        {
            markerOffset = i;
            break;
        }
    }
    if (markerOffset >= size)
        return false;

    const uint32_t numZones = u32be(body + markerOffset + 5);
    const size_t zonesStart = markerOffset + 9;
    constexpr size_t zoneRecordSize = 241;
    if (numZones == 0 || numZones > (uint32_t) maxZones)
        return false;
    if ((size_t) numZones > (size - zonesStart) / zoneRecordSize)
        return false;

    const size_t tailStart = zonesStart + (size_t) numZones * zoneRecordSize;
    size_t tp = tailStart;
    std::vector<int> sampleRefs((size_t) numZones, -1);
    for (uint32_t i = 0; i < numZones; ++i)
    {
        if (tp >= size)
            return false;
        const uint8_t hasRef = body[tp++];
        if (hasRef == 0)
        {
            sampleRefs[(size_t) i] = -1;
            continue;
        }
        if (hasRef == 1 && tp + 10 <= size && body[tp] == 0xBC && body[tp + 1] == 0x04)
        {
            const uint32_t sref = u32be(body + tp + 6);
            if (sref >= (uint32_t) refCount)
                return false;
            sampleRefs[(size_t) i] = (int) sref;
            tp += 10;
        }
        else
        {
            return false;
        }
    }

    zones.reserve((size_t) numZones);
    for (uint32_t i = 0; i < numZones; ++i)
    {
        const int sref = sampleRefs[(size_t) i];
        if (sref < 0)
            continue;
        const uint8_t* rec = body + zonesStart + (size_t) i * zoneRecordSize;
        SxtZoneSpec spec;
        spec.sampleRef = sref;
        spec.keyLow = juce::jlimit(0, 127, (int) rec[4]);
        spec.keyHigh = juce::jlimit(0, 127, (int) rec[5]);
        if (spec.keyLow > spec.keyHigh)
            std::swap(spec.keyLow, spec.keyHigh);
        spec.velocityLow = juce::jlimit(0, 127, (int) rec[6]);
        spec.velocityHigh = juce::jlimit(0, 127, (int) rec[7]);
        if (spec.velocityLow > spec.velocityHigh)
            std::swap(spec.velocityLow, spec.velocityHigh);
        spec.rootKey = juce::jlimit(0, 127, (int) rec[8]);
        spec.oneShot = (spec.keyLow == spec.keyHigh);
        zones.push_back(spec);
    }
    return ! zones.empty();
}

bool tryParseStructuredBody(const uint8_t* body, size_t size, int refCount,
                            std::vector<SxtZoneSpec>& zones)
{
    zones.clear();
    if (body == nullptr || size < 16 || refCount <= 0)
        return false;

    if (tryParseBinaryNnxtBody(body, size, refCount, zones))
        return true;

    // 1. Sub-chunked ZONE blocks inside BODY: "ZONE" + u32be size (at least 16 bytes payload:
    //    sampleRef(i32be), keyLow(u8), keyHigh(u8), rootKey(u8), velLow(u8), velHigh(u8),
    //    flags(u8), pan(i8), atten(u8), tuneCents(i16be), reserved(u16)).
    if (size >= 24 && tagIs(body, "ZONE"))
    {
        size_t pos = 0;
        while (pos + 8 <= size && (int) zones.size() < maxZones)
        {
            if (! tagIs(body + pos, "ZONE"))
                break;
            const uint32_t zSize = u32be(body + pos + 4);
            if (zSize < 14 || pos + 8 + zSize > size)
            {
                zones.clear();
                return false;
            }
            const uint8_t* zp = body + pos + 8;
            const int sampleRef = (int) (int32_t) u32be(zp);
            if (sampleRef >= 0 && sampleRef < refCount)
            {
                SxtZoneSpec spec;
                spec.sampleRef = sampleRef;
                spec.keyLow = juce::jlimit(0, 127, (int) zp[4]);
                spec.keyHigh = juce::jlimit(0, 127, (int) zp[5]);
                if (spec.keyLow > spec.keyHigh)
                    std::swap(spec.keyLow, spec.keyHigh);
                spec.rootKey = juce::jlimit(0, 127, (int) zp[6]);
                spec.velocityLow = juce::jlimit(0, 127, (int) zp[7]);
                spec.velocityHigh = juce::jlimit(0, 127, (int) zp[8]);
                if (spec.velocityLow > spec.velocityHigh)
                    std::swap(spec.velocityLow, spec.velocityHigh);
                spec.oneShot = (zp[9] & 1u) != 0;
                spec.looping = (zp[9] & 2u) != 0;
                spec.pan = juce::jlimit(-1.0, 1.0, (double) (int8_t) zp[10] / 64.0);
                spec.attenuationDb = (double) zp[11] * 0.5;
                spec.tuningCents = (double) (int16_t) (((uint16_t) zp[12] << 8) | zp[13]);
                zones.push_back(spec);
            }
            const size_t padded = (size_t) zSize + (zSize & 1u);
            pos += 8 + padded;
        }
        if (! zones.empty())
            return true;
    }

    // 2. ASCII key-value BODY blocks (if present in text-encoded patches).
    bool printable = true;
    for (size_t i = 0; i < std::min<size_t>(size, 64); ++i)
    {
        const uint8_t c = body[i];
        if (c == 0)
            break;
        if (c < 0x09 || (c > 0x0D && c < 0x20) || c > 0x7E)
        {
            printable = false;
            break;
        }
    }
    if (printable)
    {
        const auto text = juce::String::fromUTF8(reinterpret_cast<const char*>(body), (int) size);
        if (text.contains("SampleRef=") && (text.contains("LowKey=") || text.contains("RootKey=")))
        {
            juce::StringArray lines;
            lines.addLines(text);
            SxtZoneSpec current;
            bool inZone = false;
            auto flush = [&]()
            {
                if (inZone && current.sampleRef >= 0 && current.sampleRef < refCount)
                {
                    if (current.keyLow > current.keyHigh)
                        std::swap(current.keyLow, current.keyHigh);
                    if (current.velocityLow > current.velocityHigh)
                        std::swap(current.velocityLow, current.velocityHigh);
                    zones.push_back(current);
                }
                current = {};
                inZone = false;
            };
            for (const auto& rawLine : lines)
            {
                const auto line = rawLine.trim();
                if (line.isEmpty())
                    continue;
                if (line.equalsIgnoreCase("[Zone]") || line.equalsIgnoreCase("Zone"))
                {
                    flush();
                    inZone = true;
                    continue;
                }
                const int eq = line.indexOfChar('=');
                if (eq <= 0)
                    continue;
                inZone = true;
                const auto key = line.substring(0, eq).trim();
                const auto val = line.substring(eq + 1).trim();
                if (key.equalsIgnoreCase("SampleRef")) current.sampleRef = val.getIntValue();
                else if (key.equalsIgnoreCase("LowKey")) current.keyLow = juce::jlimit(0, 127, val.getIntValue());
                else if (key.equalsIgnoreCase("HighKey")) current.keyHigh = juce::jlimit(0, 127, val.getIntValue());
                else if (key.equalsIgnoreCase("RootKey")) current.rootKey = juce::jlimit(0, 127, val.getIntValue());
                else if (key.equalsIgnoreCase("LowVel")) current.velocityLow = juce::jlimit(0, 127, val.getIntValue());
                else if (key.equalsIgnoreCase("HighVel")) current.velocityHigh = juce::jlimit(0, 127, val.getIntValue());
                else if (key.equalsIgnoreCase("OneShot")) current.oneShot = val.getIntValue() != 0;
            }
            flush();
            if (! zones.empty())
                return true;
        }
    }

    zones.clear();
    return false;
}

void buildFallbackZones(const std::vector<SxtSampleRef>& refs, std::vector<SxtZoneSpec>& zones)
{
    zones.clear();
    if (refs.empty())
        return;

    if (refs.size() == 1)
    {
        SxtZoneSpec spec;
        spec.sampleRef = 0;
        spec.keyLow = 0;
        spec.keyHigh = 127;
        const int note = parseMidiNoteFromFilename(refs[0].fileName);
        if (note >= 0)
        {
            spec.rootKey = note;
            spec.rootFromFilename = true;
        }
        zones.push_back(spec);
        return;
    }

    struct NoteEntry
    {
        int refIndex = 0;
        int rootKey = -1;
    };
    std::vector<NoteEntry> entries;
    int notedCount = 0;
    for (int i = 0; i < (int) refs.size(); ++i)
    {
        const int note = parseMidiNoteFromFilename(refs[(size_t) i].fileName);
        if (note >= 0)
            ++notedCount;
        entries.push_back({ i, note });
    }

    if (notedCount * 2 >= (int) refs.size() && notedCount >= 2)
    {
        std::vector<NoteEntry> pitched;
        std::vector<int> unpitched;
        for (const auto& entry : entries)
        {
            if (entry.rootKey >= 0)
                pitched.push_back(entry);
            else
                unpitched.push_back(entry.refIndex);
        }
        std::stable_sort(pitched.begin(), pitched.end(),
                         [](const NoteEntry& a, const NoteEntry& b) { return a.rootKey < b.rootKey; });

        for (size_t i = 0; i < pitched.size(); ++i)
        {
            SxtZoneSpec spec;
            spec.sampleRef = pitched[i].refIndex;
            spec.rootKey = pitched[i].rootKey;
            spec.rootFromFilename = true;
            spec.keyLow = i == 0 ? 0 : (pitched[i - 1].rootKey + pitched[i].rootKey) / 2 + 1;
            spec.keyHigh = i + 1 == pitched.size()
                ? 127
                : (pitched[i].rootKey + pitched[i + 1].rootKey) / 2;
            spec.keyLow = juce::jlimit(0, 127, spec.keyLow);
            spec.keyHigh = juce::jlimit(spec.keyLow, 127, spec.keyHigh);
            zones.push_back(spec);
        }
        int nextKey = 36;
        for (int refIdx : unpitched)
        {
            SxtZoneSpec spec;
            spec.sampleRef = refIdx;
            spec.keyLow = spec.keyHigh = spec.rootKey = juce::jlimit(0, 127, nextKey++);
            spec.oneShot = true;
            zones.push_back(spec);
        }
        return;
    }

    for (int i = 0; i < (int) refs.size(); ++i)
    {
        SxtZoneSpec spec;
        spec.sampleRef = i;
        const int key = juce::jlimit(0, 127, 36 + i);
        spec.keyLow = key;
        spec.keyHigh = key;
        spec.rootKey = key;
        spec.oneShot = true;
        zones.push_back(spec);
    }
}

} // namespace

bool isSxtFile(const juce::File& file, juce::String* detail)
{
    if (detail != nullptr)
        detail->clear();
    if (! file.existsAsFile())
    {
        if (detail != nullptr)
            *detail = "Cannot open Reason NN-XT .sxt file";
        return false;
    }
    const int64_t size = file.getSize();
    if (size < 16 || size > maxSxtFileSize)
    {
        if (detail != nullptr)
            *detail = "Reason NN-XT .sxt file has an invalid size";
        return false;
    }
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
    {
        if (detail != nullptr)
            *detail = "Cannot read Reason NN-XT .sxt file";
        return false;
    }
    uint8_t header[12] {};
    if (stream.read(header, 12) != 12)
    {
        if (detail != nullptr)
            *detail = "Truncated Reason NN-XT .sxt header";
        return false;
    }
    if (! tagIs(header, "FORM") || ! tagIs(header + 8, "PTCH"))
    {
        if (detail != nullptr)
            *detail = "Not a recognised Reason NN-XT .sxt patch (expected FORM/PTCH)";
        return false;
    }
    const int64_t formEnd = 8 + (int64_t) u32be(header + 4);
    if (formEnd < 12 || formEnd > size)
    {
        if (detail != nullptr)
            *detail = "Truncated Reason NN-XT .sxt container";
        return false;
    }
    return true;
}

bool parseSxt(const std::vector<std::byte>& input, const juce::String& fallbackName,
              SxtProgramData& out, juce::String& error)
{
    error.clear();
    out = {};
    out.name = fallbackName;

    if (input.size() < 16 || input.size() > (size_t) maxSxtFileSize)
    {
        error = "Reason NN-XT .sxt file has an invalid size";
        return false;
    }

    const auto* bytes = reinterpret_cast<const uint8_t*>(input.data());
    const size_t total = input.size();
    if (! tagIs(bytes, "FORM") || ! tagIs(bytes + 8, "PTCH"))
    {
        error = "Not a valid Reason NN-XT FORM/PTCH file";
        return false;
    }
    const size_t formEnd = 8 + (size_t) u32be(bytes + 4);
    if (formEnd < 12 || formEnd > total)
    {
        error = "Truncated Reason NN-XT .sxt container";
        return false;
    }

    struct Range
    {
        size_t pos = 0;
        size_t end = 0;
        juce::String type;
        int depth = 0;
    };

    std::vector<Range> stack { { 12, formEnd, "PTCH", 0 } };
    size_t chunks = 0;
    const uint8_t* bodyData = nullptr;
    size_t bodySize = 0;

    while (! stack.empty())
    {
        auto range = stack.back();
        stack.pop_back();
        while (range.pos < range.end)
        {
            if (++chunks > maxChunks || range.end - range.pos < 8)
            {
                error = "Corrupt Reason NN-XT chunk layout";
                return false;
            }
            const uint8_t* hdr = bytes + range.pos;
            const uint32_t size = u32be(hdr + 4);
            const size_t payloadStart = range.pos + 8;
            if ((size_t) size > range.end - payloadStart)
            {
                error = "Truncated chunk inside Reason NN-XT .sxt file";
                return false;
            }
            const size_t next = payloadStart + (size_t) size
                + (((size & 1u) != 0 && payloadStart + size + 1 <= range.end) ? 1u : 0u);

            if (tagIs(hdr, "FORM") || tagIs(hdr, "CAT "))
            {
                if (size < 4)
                {
                    error = "Invalid nested container inside Reason NN-XT .sxt";
                    return false;
                }
                const auto containerType = juce::String::fromUTF8(
                    reinterpret_cast<const char*>(bytes + payloadStart), 4);
                if (range.depth == 0 && (containerType == "REFS" || containerType == "DEVL"))
                    stack.push_back({ payloadStart + 4, payloadStart + size, containerType, range.depth + 1 });
            }
            else if (tagIs(hdr, "DESC") && range.depth == 0)
            {
                const auto values = extractRefeStrings(bytes + payloadStart, size);
                if (! values.isEmpty() && values[0].isNotEmpty())
                    out.name = values[0];
            }
            else if (tagIs(hdr, "BODY") && range.depth == 0)
            {
                bodyData = bytes + payloadStart;
                bodySize = (size_t) size;
            }
            else if (tagIs(hdr, "REFE") && range.type == "REFS")
            {
                // Keep exact 0-based REFE indices so NN-XT BODY sample references align 1-to-1.
                out.refs.push_back(parseRefeEntry(bytes + payloadStart, size));
            }
            range.pos = next;
        }
    }

    const bool anyNamedRef = std::any_of(out.refs.begin(), out.refs.end(),
        [](const SxtSampleRef& r) { return r.fileName.isNotEmpty() || r.refill.isNotEmpty(); });
    if (! anyNamedRef)
    {
        error = "Reason NN-XT .sxt patch references no samples";
        return false;
    }

    if (bodyData != nullptr && tryParseStructuredBody(bodyData, bodySize, (int) out.refs.size(), out.zones))
    {
        out.bodyZonesDecoded = true;
    }
    else
    {
        out.bodyZonesDecoded = false;
        buildFallbackZones(out.refs, out.zones);
        out.warnings.add("NN-XT BODY zone layout not decoded; mapped REFS samples automatically");
    }
    return true;
}

} // namespace sonicator
