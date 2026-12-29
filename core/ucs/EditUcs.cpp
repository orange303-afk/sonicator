#include "EditUcs.h"
#include "EmbeddedUcs.h"
#include "UcsCatalog.h"
#include "core/audio/SonicatorFormats.h"
#include "core/files/FileDisposal.h"
#include "core/export/AudioExporter.h"
#include <filesystem>

namespace sonicator::ucs {
namespace {
using namespace juce;
extern "C" bool son_edit_tags(const char*, const char*, const char*, const char*, const char*);

bool writeWave(const File& original, const File& output, const StringArray& values)
{
    FileInputStream in(original);
    FileOutputStream out(output);
    auto end = in.getTotalLength();
    if (!in.openedOk() || !out.openedOk() || end < 12 || end > UINT32_MAX
        || in.readInt() != 0x46464952 || (uint32_t)in.readInt() != end - 8
        || in.readInt() != 0x45564157 || !out.write("RIFF\0\0\0\0WAVE", 12)) return false;
    auto emit = [&](XmlElement& root)
    {
        if (!root.hasTagName("BWFXML")) return false;
        auto* user = root.getChildByName("USER");
        if (user && user->getNextElementWithTagName("USER")) return false;
        if (!user) user = root.createNewChildElement("USER");
        const char* keys[] = { "CATID", "CATEGORY", "SUBCATEGORY", "CATEGORYFULL" };
        for (int i = 0; i < 4; ++i)
        {
            for (int j = user->getNumChildElements(); --j >= 0;)
                if (auto* child = user->getChildElement(j); child->getTagName().equalsIgnoreCase(keys[i]))
                    user->removeChildElement(child, true);
            if (values[i].isNotEmpty()) user->createNewChildElement(keys[i])->addTextElement(values[i]);
        }
        auto xml = root.toString(XmlElement::TextFormat().singleLine());
        auto size = xml.getNumBytesAsUTF8();
        return size <= 4194304 && out.write("iXML", 4) && out.writeInt((int)size)
            && out.write(xml.toRawUTF8(), size) && (!(size & 1) || out.writeByte(0));
    };
    bool found = false;
    while (in.getPosition() < end)
    {
        if (end - in.getPosition() < 8) return false;
        auto key = in.readInt();
        const auto size = (uint32_t)in.readInt();
        const int64 padded = (int64)size + (size & 1);
        if (padded > end - in.getPosition()) return false;
        if ((key == 0x20334449 || key == 0x20336469) && !waveId3AllowsEdit(in, size)) return false;
        if (key == 0x4c4d5869) // iXML
        {
            if (found || size > 4194304) return false;
            found = true;
            std::string text((size_t)padded, 0);
            if (in.read(text.data(), (int)padded) != padded || text.find("<!DOCTYPE") != std::string::npos
                || !CharPointer_UTF8::isValidString(text.data(), (int)size)) return false;
            auto root = parseXML(String::fromUTF8(text.data(), (int)size));
            if (!root || !emit(*root)) return false;
        }
        else if (!out.writeInt(key) || !out.writeInt((int)size)
                 || out.writeFromInputStream(in, padded) != padded) return false;
    }
    XmlElement root("BWFXML");
    if (!found && (values[0].isEmpty() || !emit(root))) return false;
    const auto length = out.getPosition();
    if (length > UINT32_MAX || !out.setPosition(4) || !out.writeInt((int)(length - 8))) return false;
    out.flush();
    return out.getStatus().wasOk();
}

bool sameAudio(const File& before, const File& after)
{
    AudioFormatManager formats;
    registerSonicatorFormats(formats);
    std::unique_ptr<AudioFormatReader> a(formats.createReaderFor(before)), b(formats.createReaderFor(after));
    if (!a || !b || a->numChannels != b->numChannels || a->sampleRate != b->sampleRate
        || a->lengthInSamples <= 0 || a->lengthInSamples != b->lengthInSamples
        || a->bitsPerSample != b->bitsPerSample || !a->numChannels || a->numChannels > 32) return false;
    AudioBuffer<float> x((int)a->numChannels, 8192), y((int)a->numChannels, 8192);
    for (int64 pos = 0; pos < a->lengthInSamples; pos += 8192)
    {
        int n = (int)jmin<int64>(8192, a->lengthInSamples - pos);
        if (!a->read(x.getArrayOfWritePointers(), x.getNumChannels(), pos, n)
            || !b->read(y.getArrayOfWritePointers(), y.getNumChannels(), pos, n)) return false;
        for (int ch = 0; ch < x.getNumChannels(); ++ch)
            if (std::memcmp(x.getReadPointer(ch), y.getReadPointer(ch), sizeof(float)*(size_t)n)) return false;
    }
    return true;
}
bool regular(const File& f)
{
    std::error_code ec;
    auto path = std::filesystem::u8path(f.getFullPathName().toRawUTF8());
    return f.existsAsFile() && !f.isSymbolicLink() && !files::hasLinkedParent(f)
        && std::filesystem::is_regular_file(path, ec) && std::filesystem::hard_link_count(path, ec) == 1;
}
}

juce::Result editEmbedded(const File& source, const String& stamp, const String& catId, const File& backup)
{
    auto entry = Catalog::get().find(catId);
    if (!entry && catId.isNotEmpty()) return Result::fail("Invalid CatID");
    if (stamp.isEmpty() || !regular(source) || stamp != files::deletionStamp(source)
        || !source.hasWriteAccess() || !source.hasFileExtension("wav;aif;aiff;flac;ogg;mp3;m4a;aac")
        || files::intersectsProtectedPath(source, AudioExporter::defaultExportFolder(), true))
        return Result::fail("Unsupported, protected or changed file");
    if (!source.hasFileExtension("wav") && source.getSize() > 256 * 1024 * 1024)
        return Result::fail("Tag editor size limit");
    auto previous = readEmbedded(source);
    if (!previous || (catId.isEmpty() && previous->isEmpty())) return Result::fail("No readable UCS tag to remove or update");
    const auto e = entry.value_or(Entry{});
    StringArray v { e.catId, e.category, e.subCategory, entry ? e.category + "-" + e.subCategory : String() };
    const auto file = source.getSiblingFile(".ucs-" + Uuid().toString() + source.getFileExtension());
    if (file.exists() || file.isSymbolicLink()) return Result::fail("Staging path occupied");
    TemporaryFile temp(source, file);
    bool ok = source.hasFileExtension("wav") ? writeWave(source, file, v)
        : source.copyFileTo(file) && son_edit_tags(file.getFullPathName().toRawUTF8(), v[0].toRawUTF8(),
            v[1].toRawUTF8(), v[2].toRawUTF8(), v[3].toRawUTF8());
    const auto staged = files::deletionStamp(file);
    if (!ok || staged.isEmpty() || !regular(file) || readEmbedded(file) != catId || !sameAudio(source, file))
        return Result::fail("Tag or audio verification failed");
    if (backup.exists() || backup.isSymbolicLink() || files::hasLinkedParent(backup)
        || backup.getParentDirectory().createDirectory().failed()
        || files::hasLinkedParent(backup) || !source.copyFileTo(backup) || !source.hasIdenticalContentTo(backup))
        return Result::fail("Backup failed");
    if (!regular(source) || stamp != files::deletionStamp(source) || !regular(file)
        || staged != files::deletionStamp(file) || !file.replaceFileIn(source))
        return Result::fail("File changed or replacement failed");
    return Result::ok();
}
} // namespace sonicator::ucs
