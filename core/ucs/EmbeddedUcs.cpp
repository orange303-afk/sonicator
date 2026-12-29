#include "EmbeddedUcs.h"
#include "UcsCatalog.h"
#include <string_view>

namespace sonicator::ucs {
namespace {
using Bytes = std::string_view;
using Tag = std::optional<juce::String>;
using juce::String;
constexpr int limit = 4 * 1024 * 1024;

Tag validated(const String& text)
{
    const auto code = text.trim();
    if (Catalog::get().contains(code)) return code;
    return std::nullopt;
}

// Only four-byte fields whose enclosing header has already been checked.
uint32_t number(Bytes field, bool syncSafe = false)
{
    uint32_t n = 0;
    for (unsigned char c : field.substr(0, 4))
        n = syncSafe ? (n << 7) | (c & 127u) : (n << 8) | c;
    return n;
}

String textField(Bytes& bytes, bool wide)
{
    const size_t step = wide ? 2 : 1;
    size_t i = 0;
    while (i + step <= bytes.size() && (bytes[i] || (wide && bytes[i + 1]))) i += step;
    const auto field = bytes.substr(0, i);
    bytes.remove_prefix(std::min(bytes.size(), i + step));
    if (field.empty() || field.size() > 128) return {};
    if (!wide) return String::fromUTF8(field.data(), (int) field.size());
    const bool little = field.starts_with("\xff\xfe");
    String result;
    for (size_t j = little || field.starts_with("\xfe\xff") ? 2 : 0; j < i; j += 2)
    {
        const auto c = (unsigned char) field[j + (little ? 0 : 1)];
        if (field[j + (little ? 1 : 0)] || c > 127) return {};
        result += (juce::juce_wchar) c;
    }
    return result;
}

Tag id3(juce::FileInputStream& in, int64_t available)
{
    char header[10];
    if (available < 10 || in.read(header, 10) != 10) return std::nullopt;
    Bytes h(header, 10);
    if (!h.starts_with("ID3")) return String();
    if ((h[3] != 3 && h[3] != 4) || (h[5] & 0x80)) return std::nullopt;
    const bool v4 = h[3] == 4;
    auto length = number(h.substr(6), true);
    if (length > limit || length > available - 10) return std::nullopt;
    std::string buffer(length, '\0');
    if (in.read(buffer.data(), (int) length) != (int) length) return std::nullopt;
    Bytes frames(buffer);
    if (h[5] & 0x40)
    {
        if (frames.size() < 4) return std::nullopt;
        const size_t skip = (size_t) number(frames, v4) + (v4 ? 0 : 4);
        if (skip > frames.size()) return std::nullopt;
        frames.remove_prefix(skip);
    }
    while (frames.size() >= 10 && frames.front())
    {
        const auto size = number(frames.substr(4), v4);
        if (size > frames.size() - 10) return std::nullopt;
        auto body = frames.substr(10, size);
        const bool custom = frames.starts_with("TXXX") && frames[9] == 0;
        frames.remove_prefix(10 + size);
        if (!custom || body.empty()) continue;
        const bool wide = body[0] == 1 || body[0] == 2;
        body.remove_prefix(1);
        if (textField(body, wide).equalsIgnoreCase("CATID"))
            return validated(textField(body, wide));
    }
    return String();
}

Tag chunks(juce::FileInputStream& in, bool wave)
{
    auto end = (int64_t) (uint32_t) (wave ? in.readInt() : in.readIntBigEndian()) + 8;
    // Some AIFF writers include the eight-byte FORM header in the declared size.
    // Always check individual chunks against the actual end of the stream.
    if (!wave && end == in.getTotalLength() + 8) end -= 8;
    if (end > in.getTotalLength() || end < 12) return std::nullopt;
    in.setPosition(12);
    // A WAV can carry unrelated ID3 frames before its authoritative iXML block.
    int64_t id3Start = 0;
    uint32_t id3Size = 0;
    int budget = limit;
    for (int i = 0; i < 8192; ++i)
    {
        if (in.getPosition() + 8 > end)
        {
            if (!id3Start) return String();
            if (!in.setPosition(id3Start)) return std::nullopt;
            return id3(in, id3Size);
        }
        char name[4];
        if (in.read(name, 4) != 4) return std::nullopt;
        const auto size = (uint32_t) (wave ? in.readInt() : in.readIntBigEndian());
        const auto next = in.getPosition() + size;
        if (next > end) return std::nullopt;
        const Bytes key(name, 4);
        if (key == "iXML" && size)
        {
            if (size > (unsigned) budget) return std::nullopt;
            budget -= (int) size;
            std::string xml(size, '\0');
            if (in.read(xml.data(), (int) size) != (int) size) return std::nullopt;
            if (xml.find("<!DOCTYPE") != std::string::npos)
                return std::nullopt;
            auto root = juce::parseXML(String::fromUTF8(xml.data(), (int) size));
            if (!root) return std::nullopt;
            if (auto* user = root->getChildByName("USER"))
                for (auto* field : user->getChildIterator())
                    if (field->getTagName().equalsIgnoreCase("CATID"))
                        return validated(field->getAllSubText());
        }
        if (key == "ID3 " || key == "id3 ")
        {
            id3Start = in.getPosition();
            id3Size = size;
        }
        if (!in.setPosition(next + (size & 1))) return std::nullopt;
    }
    return std::nullopt;
}

Tag comments(Bytes data)
{
    const auto readLength = [&]() -> size_t
    {
        if (data.size() < 4) return SIZE_MAX;
        auto n = juce::ByteOrder::littleEndianInt(data.data());
        data.remove_prefix(4);
        return n;
    };
    const auto vendor = readLength();
    if (vendor > data.size()) return std::nullopt;
    data.remove_prefix(vendor);
    const auto count = readLength();
    if (count > data.size() / 4) return std::nullopt;
    for (size_t i = 0; i < count; ++i)
    {
        const auto n = readLength();
        if (n > data.size()) return std::nullopt;
        if (n >= 6 && n < 128 && String::fromUTF8(data.data(), 6).equalsIgnoreCase("CATID="))
            return validated(String::fromUTF8(data.data() + 6, (int) n - 6));
        data.remove_prefix(n);
    }
    return String();
}

Tag flac(juce::FileInputStream& in)
{
    for (int i = 0; i < 1024; ++i)
    {
        if (in.getNumBytesRemaining() < 4) return std::nullopt;
        const auto header = (uint32_t) in.readIntBigEndian();
        const int n = (int) (header & 0xffffff);
        if (((header >> 24) & 127) == 4)
        {
            if (n > limit) return std::nullopt;
            std::string block((size_t) n, '\0');
            if (in.read(block.data(), n) != n) return std::nullopt;
            return comments(block);
        }
        if (header >> 31) return String();
        if (!in.setPosition(in.getPosition() + n)) return std::nullopt;
    }
    return std::nullopt;
}

Tag ogg(juce::FileInputStream& in)
{
    in.setPosition(0);
    std::string packet;
    bool first = true;
    while (in.getPosition() < limit)
    {
        char page[27];
        if (in.read(page, 27) != 27 || Bytes(page, 4) != "OggS") return std::nullopt;
        const int count = (unsigned char) page[26];
        unsigned char lengths[255];
        if (count == 0 || in.read(lengths, count) != count) return std::nullopt;
        for (int i = 0; i < count; ++i)
        {
            const auto start = packet.size();
            packet.resize(start + lengths[i]);
            if (in.read(packet.data() + start, lengths[i]) != lengths[i]) return std::nullopt;
            if (lengths[i] == 255) continue;
            if (!first)
            {
                if (!packet.starts_with("\x03vorbis")) return String();
                return comments(Bytes(packet).substr(7));
            }
            if (!packet.starts_with("\x01vorbis")) return String();
            first = false;
            packet.clear();
        }
    }
    return std::nullopt;
}
}

bool waveId3AllowsEdit(juce::FileInputStream& in, int64_t size)
{
    const auto start = in.getPosition();
    const auto value = id3(in, size);
    return in.setPosition(start) && value && value->isEmpty();
}

extern "C" bool son_mp4_cat(const char*, char*);

Tag readEmbedded(const juce::File& file)
{
    if (file.hasFileExtension("m4a"))
    {
        char value[64] {};
        if (!son_mp4_cat(file.getFullPathName().toRawUTF8(), value)) return std::nullopt;
        if (!value[0]) return String();
        return validated(String::fromUTF8(value));
    }
    if (!file.hasFileExtension("aac;wav;wave;bwf;aif;aiff;mp3;flac;ogg")) return String();
    juce::FileInputStream in(file);
    char magic[4];
    if (in.read(magic, 4) != 4) return std::nullopt;
    const Bytes signature(magic, 4);
    if (signature == "RIFF" || signature == "FORM") return chunks(in, signature == "RIFF");
    if (signature == "fLaC") return flac(in);
    if (signature == "OggS") return ogg(in);
    if (!signature.starts_with("ID3")) return String();
    in.setPosition(0);
    return id3(in, in.getTotalLength());
}
} // namespace sonicator::ucs
