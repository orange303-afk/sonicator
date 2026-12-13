#include "MpcProgram.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace sonicator {
namespace {

constexpr int64_t maxProgramFileSize = 64 * 1024 * 1024;
constexpr int maxZones = 65536;
constexpr int mpc1000PgmMinSize = 0x2A04; // 10756 bytes
constexpr int mpc3000PgmMinSize = 0x1200; // 4608 bytes

uint16_t readU16Le(const juce::uint8* p) noexcept
{
    return (uint16_t) p[0] | ((uint16_t) p[1] << 8);
}

int16_t readS16Le(const juce::uint8* p) noexcept
{
    return (int16_t) readU16Le(p);
}

juce::String readFixedAscii(const juce::uint8* p, int maxLen, bool stopOnFf = false)
{
    int len = 0;
    while (len < maxLen && p[len] != 0 && (! stopOnFf || p[len] != 0xff))
        ++len;
    return juce::String::fromUTF8((const char*) p, len).trimEnd();
}

juce::String stripLargePadBlobs(const juce::String& xmlText)
{
    // Modern Akai .xpm files often embed a multi-megabyte JSON blob inside
    // `<ProgramPads-v2.10>{...}</ProgramPads-v2.10>` (or `<ProgramPads>...`). Stripping it
    // before XML parsing keeps memory low and avoids choking the DOM parser on huge text nodes.
    juce::String stripped;
    int cursor = 0;
    while (cursor < xmlText.length())
    {
        const int openPos = xmlText.indexOf(cursor, "<ProgramPads");
        if (openPos < 0)
        {
            if (cursor == 0)
                return xmlText;
            stripped << xmlText.substring(cursor);
            break;
        }
        const int afterTagPrefix = openPos + 12;
        if (afterTagPrefix < xmlText.length())
        {
            const auto nextChar = xmlText[afterTagPrefix];
            if (nextChar != '>' && nextChar != '-' && ! juce::CharacterFunctions::isWhitespace(nextChar))
            {
                stripped << xmlText.substring(cursor, afterTagPrefix);
                cursor = afterTagPrefix;
                continue;
            }
        }
        stripped << xmlText.substring(cursor, openPos);

        const int startCloseBracket = xmlText.indexOfChar(openPos, '>');
        if (startCloseBracket < 0)
            break;
        if (startCloseBracket > openPos && xmlText[startCloseBracket - 1] == '/')
        {
            cursor = startCloseBracket + 1;
            continue;
        }

        const int closeTag = xmlText.indexOf(startCloseBracket + 1, "</ProgramPads");
        if (closeTag < 0)
        {
            // No matching closing tag; keep remainder intact so XmlDocument reports cleanly.
            stripped << xmlText.substring(openPos);
            break;
        }
        const int endCloseBracket = xmlText.indexOfChar(closeTag, '>');
        if (endCloseBracket < 0)
            break;
        cursor = endCloseBracket + 1;
    }
    return stripped;
}

juce::String childText(const juce::XmlElement& parent, juce::StringRef tagName)
{
    if (const auto* child = parent.getChildByName(tagName))
        return child->getAllSubText();
    return {};
}

bool hasChildText(const juce::XmlElement& parent, juce::StringRef tagName, juce::String& value)
{
    if (const auto* child = parent.getChildByName(tagName))
    {
        value = child->getAllSubText().trim();
        return value.isNotEmpty();
    }
    return false;
}

int childInt(const juce::XmlElement& parent, juce::StringRef tagName, int fallback)
{
    juce::String text;
    if (! hasChildText(parent, tagName, text))
        return fallback;
    return text.getIntValue();
}

int64_t childInt64(const juce::XmlElement& parent, juce::StringRef tagName, int64_t fallback)
{
    juce::String text;
    if (! hasChildText(parent, tagName, text))
        return fallback;
    return text.getLargeIntValue();
}

double childDouble(const juce::XmlElement& parent, juce::StringRef tagName, double fallback)
{
    juce::String text;
    if (! hasChildText(parent, tagName, text))
        return fallback;
    return text.getDoubleValue();
}

bool isMpc2000Header(const juce::uint8* bytes, int64_t fileSize, int& soundCountOut, int64_t& minSizeOut) noexcept
{
    if (fileSize < 4 || bytes[0] != 0x07 || bytes[1] != 0x04)
        return false;
    const int soundCount = (int) readU16Le(bytes + 2);
    if (soundCount < 0 || soundCount > 128)
        return false;
    const int64_t soundNamesEnd = 4 + (int64_t) soundCount * 17;
    const int64_t noteParamsStart = soundNamesEnd + 2 + 32;
    const int64_t padToNoteStart = noteParamsStart + 64 * 25 + 1 + 64 * 6 + 3;
    const int64_t minSize = padToNoteStart + 64;
    if (fileSize < minSize)
        return false;
    soundCountOut = soundCount;
    minSizeOut = minSize;
    return true;
}

bool parseMpc1000Pgm(const juce::uint8* bytes, int64_t size, const juce::String& fallbackName,
                     MpcProgramData& out, juce::String& error)
{
    if (size < mpc1000PgmMinSize)
    {
        error = "Truncated MPC1000/2500/500 .pgm program";
        return false;
    }
    const auto magic = juce::String::fromUTF8((const char*) bytes + 4, 16);
    if (magic != "MPC1000 PGM 1.00" && magic != "MPC1000 PGM 1.01")
    {
        error = "Not a valid MPC1000/2500/500 .pgm header";
        return false;
    }

    out.variant = MpcProgramVariant::pgmMpc1000;
    out.name = fallbackName;

    std::vector<std::vector<int>> padToNotes(64);
    int mappedFromNoteTable = 0;
    for (int note = 0; note < 128; ++note)
    {
        const int pad = (int) bytes[0x2958 + note];
        if (pad >= 0 && pad < 64)
        {
            padToNotes[(size_t) pad].push_back(note);
            ++mappedFromNoteTable;
        }
    }
    if (mappedFromNoteTable == 0)
    {
        for (int pad = 0; pad < 64; ++pad)
        {
            const int note = (int) bytes[0x2918 + pad];
            if (note >= 0 && note <= 127)
                padToNotes[(size_t) pad].push_back(note);
        }
    }

    for (int pad = 0; pad < 64; ++pad)
    {
        const auto& notes = padToNotes[(size_t) pad];
        if (notes.empty())
            continue;
        const int padBase = 0x18 + pad * 0xA4;
        const int mixerLevel = juce::jlimit(0, 100, (int) bytes[padBase + 0x8F]);
        const int mixerPan = juce::jlimit(0, 100, (int) bytes[padBase + 0x90]);
        const int filterAttenCode = (int) bytes[padBase + 0x94];
        const double filterAttenDb = filterAttenCode == 1 ? 6.0
                                   : (filterAttenCode == 2 ? 12.0 : 0.0);
        const double pan = juce::jlimit(-1.0, 1.0, ((double) mixerPan - 50.0) / 50.0);

        for (int layer = 0; layer < 4; ++layer)
        {
            const int slot = padBase + layer * 0x18;
            const auto sampleName = readFixedAscii(bytes + slot, 16);
            if (sampleName.isEmpty())
                continue;

            const int layerLevel = juce::jlimit(0, 100, (int) bytes[slot + 0x11]);
            int velLow = juce::jlimit(0, 127, (int) bytes[slot + 0x12]);
            int velHigh = juce::jlimit(0, 127, (int) bytes[slot + 0x13]);
            if (velLow == 0 && velHigh == 0)
            {
                velLow = 0;
                velHigh = 127;
            }
            if (velLow > velHigh)
                std::swap(velLow, velHigh);

            const double tuneCents = juce::jlimit(-3600.0, 3600.0,
                                                  (double) readS16Le(bytes + slot + 0x14));
            const bool oneShot = bytes[slot + 0x16] == 0;
            const double linearGain = ((double) layerLevel / 100.0) * ((double) mixerLevel / 100.0);
            const double attenDb = linearGain <= 0.0
                ? 96.0
                : (-20.0 * std::log10(linearGain) + filterAttenDb);

            for (int midiNote : notes)
            {
                if ((int) out.zones.size() >= maxZones)
                {
                    error = "MPC .pgm program exceeds zone limit";
                    return false;
                }
                MpcZoneSpec zone;
                zone.sampleName = sampleName;
                zone.keyLow = midiNote;
                zone.keyHigh = midiNote;
                zone.rootKey = midiNote;
                zone.velocityLow = velLow;
                zone.velocityHigh = velHigh;
                zone.tuningCents = tuneCents;
                zone.attenuationDb = attenDb;
                zone.pan = pan;
                zone.oneShot = oneShot;
                out.zones.push_back(std::move(zone));
            }
        }
    }

    if (out.zones.empty())
    {
        error = "MPC1000/2500/500 .pgm program has no sample assignments";
        return false;
    }
    return true;
}

bool parseMpc2000Or3000Pgm(const juce::uint8* bytes, int64_t size, const juce::String& fallbackName,
                           MpcProgramData& out, juce::String& error)
{
    const bool isMpc3000 = (bytes[1] == 0x00);
    std::vector<juce::String> soundNames;
    int64_t noteRecordsOffset = 0;
    int noteRecordStride = 25;
    int64_t mixerOffset = 0;
    int mixerStride = 6;
    std::map<int, std::pair<int, int>> mixerByMidiNote; // midiNote -> {volume(0..100), pan(0..100)}

    if (! isMpc3000)
    {
        int soundCount = 0;
        int64_t minSize = 0;
        if (! isMpc2000Header(bytes, size, soundCount, minSize))
        {
            error = "Truncated or invalid MPC2000/2000XL .pgm program";
            return false;
        }
        out.variant = MpcProgramVariant::pgmMpc2000;
        soundNames.reserve((size_t) soundCount);
        for (int i = 0; i < soundCount; ++i)
            soundNames.push_back(readFixedAscii(bytes + 4 + i * 17, 17));

        const int64_t programNameOffset = 4 + (int64_t) soundCount * 17 + 2;
        out.name = readFixedAscii(bytes + programNameOffset, 17);
        if (out.name.isEmpty())
            out.name = fallbackName;

        noteRecordsOffset = programNameOffset + 32;
        noteRecordStride = 25;
        mixerOffset = noteRecordsOffset + 64 * 25 + 1;
        mixerStride = 6;
        const int64_t padToNoteOffset = mixerOffset + 64 * 6 + 3;

        for (int pad = 0; pad < 64; ++pad)
        {
            const int mappedNote = (int) (int8_t) bytes[padToNoteOffset + pad];
            if (mappedNote < 35 || mappedNote > 98)
                continue;
            const int vol = juce::jlimit(0, 100, (int) bytes[mixerOffset + pad * mixerStride + 1]);
            const int pan = juce::jlimit(0, 100, (int) bytes[mixerOffset + pad * mixerStride + 2]);
            mixerByMidiNote[mappedNote] = { vol, pan };
        }
    }
    else
    {
        if (size < mpc3000PgmMinSize)
        {
            error = "Truncated MPC3000 .pgm program";
            return false;
        }
        out.variant = MpcProgramVariant::pgmMpc3000;
        soundNames.reserve(128);
        for (int i = 0; i < 128; ++i)
            soundNames.push_back(readFixedAscii(bytes + 2 + i * 17, 17));

        out.name = readFixedAscii(bytes + 0xA82, 17, true);
        if (out.name.isEmpty())
            out.name = fallbackName;

        noteRecordsOffset = 0xAC0;
        noteRecordStride = 24;
        mixerOffset = 0x10C0;
        mixerStride = 4;
        const int64_t padToNoteOffset = 0x11C0;

        for (int pad = 0; pad < 64; ++pad)
        {
            const int mappedNote = (int) bytes[padToNoteOffset + pad];
            if (mappedNote < 35 || mappedNote > 98)
                continue;
            const int vol = juce::jlimit(0, 100, (int) bytes[mixerOffset + pad * mixerStride + 0]);
            const int pan = juce::jlimit(0, 100, (int) bytes[mixerOffset + pad * mixerStride + 1]);
            mixerByMidiNote[mappedNote] = { vol, pan };
        }
    }

    auto emitNoteRecord = [&] (int targetMidiNote, int sourceRecIndex, int velLow, int velHigh) -> bool
    {
        if (sourceRecIndex < 0 || sourceRecIndex >= 64)
            return true;
        const juce::uint8* rec = bytes + noteRecordsOffset + sourceRecIndex * noteRecordStride;
        const int soundIdx = (int) rec[0];
        if (soundIdx < 0 || soundIdx >= (int) soundNames.size())
            return true;
        const auto& sampleName = soundNames[(size_t) soundIdx];
        if (sampleName.isEmpty())
            return true;

        if ((int) out.zones.size() >= maxZones)
        {
            error = "MPC .pgm program exceeds zone limit";
            return false;
        }

        const int voiceOverlap = (int) rec[6];
        const bool oneShot = voiceOverlap != 2; // 2 = note_off
        const double tuneCents = (double) readS16Le(rec + 9) * 10.0;

        int mixVol = 100;
        int mixPan = 50;
        if (const auto it = mixerByMidiNote.find(targetMidiNote); it != mixerByMidiNote.end())
        {
            mixVol = it->second.first;
            mixPan = it->second.second;
        }

        MpcZoneSpec zone;
        zone.sampleName = sampleName;
        zone.keyLow = targetMidiNote;
        zone.keyHigh = targetMidiNote;
        zone.rootKey = targetMidiNote;
        zone.velocityLow = juce::jlimit(0, 127, velLow);
        zone.velocityHigh = juce::jlimit(0, 127, velHigh);
        if (zone.velocityLow > zone.velocityHigh)
            std::swap(zone.velocityLow, zone.velocityHigh);
        zone.tuningCents = tuneCents;
        zone.attenuationDb = mixVol <= 0 ? 96.0 : -20.0 * std::log10((double) mixVol / 100.0);
        zone.pan = juce::jlimit(-1.0, 1.0, ((double) mixPan - 50.0) / 50.0);
        zone.oneShot = oneShot;
        out.zones.push_back(std::move(zone));
        return true;
    };

    for (int i = 0; i < 64; ++i)
    {
        const int midiNote = 35 + i;
        const juce::uint8* rec = bytes + noteRecordsOffset + i * noteRecordStride;
        const int genMode = (int) rec[1];
        const int th1 = juce::jlimit(0, 127, (int) rec[2]);
        const int note1 = (int) rec[3];
        const int th2 = juce::jlimit(0, 127, (int) rec[4]);
        const int note2 = (int) rec[5];

        if (genMode == 1) // simultaneous
        {
            if (! emitNoteRecord(midiNote, i, 0, 127)) return false;
            if (note1 >= 35 && note1 <= 98 && note1 != midiNote)
                if (! emitNoteRecord(midiNote, note1 - 35, 0, 127)) return false;
            if (note2 >= 35 && note2 <= 98 && note2 != midiNote)
                if (! emitNoteRecord(midiNote, note2 - 35, 0, 127)) return false;
        }
        else if (genMode == 2) // velocity switch
        {
            const bool valid1 = (note1 >= 35 && note1 <= 98 && note1 != midiNote && th1 > 0);
            const bool valid2 = (note2 >= 35 && note2 <= 98 && note2 != midiNote && th2 > th1);
            if (! valid1 && ! valid2)
            {
                if (! emitNoteRecord(midiNote, i, 0, 127)) return false;
            }
            else if (valid1 && ! valid2)
            {
                if (! emitNoteRecord(midiNote, i, 0, th1 - 1)) return false;
                if (! emitNoteRecord(midiNote, note1 - 35, th1, 127)) return false;
            }
            else if (! valid1 && valid2)
            {
                if (! emitNoteRecord(midiNote, i, 0, th2 - 1)) return false;
                if (! emitNoteRecord(midiNote, note2 - 35, th2, 127)) return false;
            }
            else
            {
                if (! emitNoteRecord(midiNote, i, 0, th1 - 1)) return false;
                if (! emitNoteRecord(midiNote, note1 - 35, th1, th2 - 1)) return false;
                if (! emitNoteRecord(midiNote, note2 - 35, th2, 127)) return false;
            }
        }
        else
        {
            if (! emitNoteRecord(midiNote, i, 0, 127)) return false;
        }
    }

    if (out.zones.empty())
    {
        error = "Akai MPC .pgm program has no sample assignments";
        return false;
    }
    return true;
}

} // namespace

bool isMpcXpmFile(const juce::File& file, juce::String* detail)
{
    if (detail != nullptr)
        detail->clear();
    if (! file.existsAsFile() || file.getSize() <= 0 || file.getSize() > maxProgramFileSize)
    {
        if (detail != nullptr) *detail = "Akai MPC .xpm file has an invalid size";
        return false;
    }
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
    {
        if (detail != nullptr) *detail = "Cannot read the Akai MPC .xpm file";
        return false;
    }
    const int toRead = (int) juce::jmin<int64_t>(file.getSize(), 64 * 1024);
    juce::MemoryBlock block((size_t) toRead);
    const int read = stream.read(block.getData(), toRead);
    if (read <= 0)
    {
        if (detail != nullptr) *detail = "Cannot read the Akai MPC .xpm file";
        return false;
    }
    const auto* raw = (const juce::uint8*) block.getData();
    if (read >= 2 && raw[0] == 0x1f && raw[1] == 0x8b)
    {
        if (detail != nullptr) *detail = "MPC 3 JSON/compressed .xpm format is not yet supported";
        return false;
    }
    int offset = 0;
    if (read >= 3 && raw[0] == 0xef && raw[1] == 0xbb && raw[2] == 0xbf)
        offset = 3;
    const auto text = juce::String::fromUTF8((const char*) (raw + offset), read - offset);
    const auto trimmed = text.trimStart();
    if (trimmed.startsWithChar('{'))
    {
        if (detail != nullptr) *detail = "MPC 3 JSON/compressed .xpm format is not yet supported";
        return false;
    }
    if (text.contains("<MPCVObject") && text.contains("<Program"))
        return true;

    if (detail != nullptr) *detail = "Not a recognised Akai MPC .xpm program";
    return false;
}

bool isMpcPgmFile(const juce::File& file, juce::String* detail)
{
    if (detail != nullptr)
        detail->clear();
    if (! file.existsAsFile())
    {
        if (detail != nullptr) *detail = "Cannot open Akai MPC .pgm program";
        return false;
    }
    const int64_t size = file.getSize();
    if (size < 24 || size > maxProgramFileSize)
    {
        if (detail != nullptr) *detail = "Not a recognised Akai MPC .pgm program";
        return false;
    }
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
    {
        if (detail != nullptr) *detail = "Cannot read Akai MPC .pgm program";
        return false;
    }
    juce::uint8 header[24] {};
    if (stream.read(header, 24) != 24)
    {
        if (detail != nullptr) *detail = "Cannot read Akai MPC .pgm header";
        return false;
    }

    if (size >= mpc1000PgmMinSize)
    {
        const auto magic = juce::String::fromUTF8((const char*) header + 4, 16);
        if (magic == "MPC1000 PGM 1.00" || magic == "MPC1000 PGM 1.01")
            return true;
    }
    if (header[0] == 0x07 && header[1] == 0x04)
    {
        int soundCount = 0;
        int64_t minSize = 0;
        if (isMpc2000Header(header, size, soundCount, minSize))
            return true;
        if (detail != nullptr) *detail = "Truncated or invalid MPC2000/2000XL .pgm program";
        return false;
    }
    if (header[0] == 0x07 && header[1] == 0x00)
    {
        if (size >= mpc3000PgmMinSize)
            return true;
        if (detail != nullptr) *detail = "Truncated MPC3000 .pgm program";
        return false;
    }

    if (detail != nullptr) *detail = "Not a recognised Akai MPC .pgm program";
    return false;
}

bool parseMpcXpm(const juce::String& xmlText, const juce::String& fallbackName,
                 MpcProgramData& out, juce::String& error)
{
    error.clear();
    out = {};

    auto cleanText = xmlText;
    if (cleanText.startsWithChar(0xfeff))
        cleanText = cleanText.substring(1);
    const auto trimmed = cleanText.trimStart();
    if (trimmed.isEmpty())
    {
        error = "Akai MPC .xpm file is empty";
        return false;
    }
    if (trimmed.startsWithChar('{'))
    {
        error = "MPC 3 JSON/compressed .xpm format is not yet supported";
        return false;
    }

    const auto cleanedXml = stripLargePadBlobs(cleanText);
    const auto root = juce::XmlDocument::parse(cleanedXml);
    if (root == nullptr || root->getTagName() != "MPCVObject")
    {
        error = "Not a valid Akai MPC XML .xpm document";
        return false;
    }
    const auto* program = root->getChildByName("Program");
    if (program == nullptr)
    {
        error = "Akai MPC .xpm file has no <Program> element";
        return false;
    }

    auto type = program->getStringAttribute("type").trim();
    if (type.isEmpty())
        type = "Keygroup";
    const bool isDrum = type == "Drum";
    const bool isKeygroup = type == "Keygroup";
    if (! isDrum && ! isKeygroup)
    {
        error = "Unsupported Akai MPC program type: " + type;
        return false;
    }

    out.variant = isDrum ? MpcProgramVariant::xpmDrum : MpcProgramVariant::xpmKeygroup;
    out.name = childText(*program, "ProgramName").trim();
    if (out.name.isEmpty())
        out.name = fallbackName;

    std::map<int, int> padNoteMap;
    if (isDrum)
    {
        if (const auto* mapNode = program->getChildByName("PadNoteMap"))
        {
            for (const auto* padNode = mapNode->getChildByName("PadNote");
                 padNode != nullptr;
                 padNode = padNode->getNextElementWithTagName("PadNote"))
            {
                const int padNumber = padNode->getIntAttribute("number", 0);
                const int note = childInt(*padNode, "Note", -1);
                if (padNumber >= 1 && padNumber <= 128 && note >= 0 && note <= 127)
                    padNoteMap[padNumber] = note;
            }
        }
    }

    const int numKeygroups = isKeygroup
        ? juce::jlimit(1, 128, childInt(*program, "KeygroupNumKeygroups", 128))
        : 128;

    const auto* instrumentsNode = program->getChildByName("Instruments");
    if (instrumentsNode == nullptr)
    {
        error = "Akai MPC .xpm program has no <Instruments> definitions";
        return false;
    }

    for (const auto* inst = instrumentsNode->getChildByName("Instrument");
         inst != nullptr;
         inst = inst->getNextElementWithTagName("Instrument"))
    {
        const int instNumber = inst->getIntAttribute("number", 0);
        if (isKeygroup && instNumber > 0 && instNumber > numKeygroups)
            continue;

        int keyLow = 0;
        int keyHigh = 127;
        int mappedDrumNote = 60;
        if (isDrum)
        {
            if (const auto it = padNoteMap.find(instNumber); it != padNoteMap.end())
                mappedDrumNote = it->second;
            else if (instNumber >= 1 && instNumber <= 64)
                mappedDrumNote = juce::jlimit(0, 127, 35 + instNumber);
            else
                mappedDrumNote = juce::jlimit(0, 127, instNumber - 1);
            keyLow = mappedDrumNote;
            keyHigh = mappedDrumNote;
        }
        else
        {
            keyLow = juce::jlimit(0, 127, childInt(*inst, "LowNote", 0));
            keyHigh = juce::jlimit(0, 127, childInt(*inst, "HighNote", 127));
            if (keyLow > keyHigh)
                std::swap(keyLow, keyHigh);
        }

        const int triggerMode = childInt(*inst, "TriggerMode", -1);
        bool oneShot = false;
        if (triggerMode >= 0)
            oneShot = (triggerMode == 0);
        else
            oneShot = childText(*inst, "OneShot").trim().equalsIgnoreCase("True");

        const auto* layersNode = inst->getChildByName("Layers");
        if (layersNode == nullptr)
            continue;

        for (const auto* layer = layersNode->getChildByName("Layer");
             layer != nullptr;
             layer = layer->getNextElementWithTagName("Layer"))
        {
            juce::String activeStr;
            if (hasChildText(*layer, "Active", activeStr)
                && ! activeStr.equalsIgnoreCase("True")
                && activeStr != "1")
            {
                continue;
            }

            // Preserve leading/trailing spaces inside SampleName if present, strip only newlines.
            auto sampleName = childText(*layer, "SampleName").removeCharacters("\r\n");
            auto sampleFile = childText(*layer, "SampleFile").removeCharacters("\r\n").trim();
            if (sampleName.trim().isEmpty() && sampleFile.isEmpty())
                continue;

            if ((int) out.zones.size() >= maxZones)
            {
                error = "Akai MPC .xpm program exceeds zone limit";
                return false;
            }

            juce::String velStartText, velEndText;
            const bool hasVelStart = hasChildText(*layer, "VelStart", velStartText);
            const bool hasVelEnd = hasChildText(*layer, "VelEnd", velEndText);
            int velLow = 0;
            int velHigh = 127;
            if (hasVelStart || hasVelEnd)
            {
                velLow = juce::jlimit(0, 127, hasVelStart ? velStartText.getIntValue() : 0);
                velHigh = juce::jlimit(0, 127, hasVelEnd ? velEndText.getIntValue() : 127);
                if (velLow == 0 && velHigh == 0)
                {
                    velLow = 0;
                    velHigh = 127;
                }
                else if (velLow > velHigh)
                {
                    std::swap(velLow, velHigh);
                }
            }

            const double volume = childDouble(*layer, "Volume", 1.0);
            const double attenDb = volume <= 0.0
                ? 96.0
                : -20.0 * std::log10(juce::jlimit(1e-4, 2.0, volume));

            const double panValue = childDouble(*layer, "Pan", 0.5);
            const double pan = juce::jlimit(-1.0, 1.0, panValue * 2.0 - 1.0);

            double tuningCents = 0.0;
            juce::String pitchText;
            if (hasChildText(*layer, "Pitch", pitchText))
                tuningCents = pitchText.getDoubleValue() * 100.0;
            else
                tuningCents = childDouble(*layer, "TuneCoarse", 0.0) * 100.0
                            + childDouble(*layer, "TuneFine", 0.0);

            int rootKey = keyLow;
            if (isDrum)
            {
                rootKey = mappedDrumNote;
            }
            else
            {
                const int rawRoot = childInt(*layer, "RootNote", 0);
                // Akai .xpm Keygroups store RootNote 1-based (61 = MIDI note 60 / C3, 0 = unset).
                rootKey = rawRoot > 0 ? juce::jlimit(0, 127, rawRoot - 1) : keyLow;
            }

            const int64_t sliceStart = juce::jmax<int64_t>(0, childInt64(*layer, "SliceStart", 0));
            const int64_t sampleStart = juce::jmax<int64_t>(0, childInt64(*layer, "SampleStart", 0));
            const int64_t startFrame = sliceStart > 0 ? sliceStart : sampleStart;

            const int64_t sliceEnd = juce::jmax<int64_t>(0, childInt64(*layer, "SliceEnd", 0));
            const int64_t sampleEnd = juce::jmax<int64_t>(0, childInt64(*layer, "SampleEnd", 0));
            const int64_t endFrame = sliceEnd > 0 ? sliceEnd : sampleEnd;

            bool looping = false;
            int64_t loopStart = 0;
            int64_t loopEnd = 0;
            const int sliceLoop = childInt(*layer, "SliceLoop", 0);
            if (sliceLoop > 0)
            {
                looping = true;
                const int64_t sliceLoopStart = childInt64(*layer, "SliceLoopStart", -1);
                loopStart = sliceLoopStart >= 0 ? sliceLoopStart : startFrame;
                loopEnd = endFrame;
            }
            else
            {
                const bool loopTag = childText(*layer, "Loop").trim().equalsIgnoreCase("True");
                const int64_t rawLoopStart = juce::jmax<int64_t>(0, childInt64(*layer, "LoopStart", 0));
                const int64_t rawLoopEnd = juce::jmax<int64_t>(0, childInt64(*layer, "LoopEnd", 0));
                if (loopTag || rawLoopEnd > rawLoopStart)
                {
                    looping = true;
                    loopStart = rawLoopStart > 0 ? rawLoopStart : startFrame;
                    loopEnd = rawLoopEnd > 0 ? rawLoopEnd : endFrame;
                }
            }

            MpcZoneSpec zone;
            zone.sampleName = sampleName;
            zone.sampleFile = sampleFile;
            zone.keyLow = keyLow;
            zone.keyHigh = keyHigh;
            zone.rootKey = rootKey;
            zone.velocityLow = velLow;
            zone.velocityHigh = velHigh;
            zone.tuningCents = tuningCents;
            zone.attenuationDb = attenDb;
            zone.pan = pan;
            zone.startFrame = startFrame;
            zone.endFrame = endFrame;
            zone.looping = looping;
            zone.loopStart = loopStart;
            zone.loopEnd = loopEnd;
            zone.oneShot = oneShot;
            out.zones.push_back(std::move(zone));
        }
    }

    if (out.zones.empty())
    {
        error = "Akai MPC .xpm program has no active sample layers";
        return false;
    }
    return true;
}

bool parseMpcPgm(const std::vector<std::byte>& input, const juce::String& fallbackName,
                 MpcProgramData& out, juce::String& error)
{
    error.clear();
    out = {};
    if (input.size() < 24 || input.size() > (size_t) maxProgramFileSize)
    {
        error = "Not an Akai MPC .pgm program or the file is too large";
        return false;
    }
    const auto* bytes = (const juce::uint8*) input.data();
    const int64_t size = (int64_t) input.size();

    if (size >= mpc1000PgmMinSize)
    {
        const auto magic = juce::String::fromUTF8((const char*) bytes + 4, 16);
        if (magic == "MPC1000 PGM 1.00" || magic == "MPC1000 PGM 1.01")
            return parseMpc1000Pgm(bytes, size, fallbackName, out, error);
    }
    if (bytes[0] == 0x07 && (bytes[1] == 0x04 || bytes[1] == 0x00))
        return parseMpc2000Or3000Pgm(bytes, size, fallbackName, out, error);

    error = "Not a recognised Akai MPC .pgm program";
    return false;
}

} // namespace sonicator
