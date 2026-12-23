#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#if JUCE_MAC
 #include <filesystem>
#endif
#include <vector>
// The catalog stores the separator of the platform, so a test that builds a path from a folder and
// a relative name joins them the same way instead of hard-coding '/'. On macOS and Linux the result
// is byte-identical to the old string, which keeps those expectations readable.
inline juce::String testPath(const juce::String& folder, const juce::String& relative)
{
    return juce::File(folder).getChildFile(relative).getFullPathName();
}
// A path written with '/' in a test, as it ends up in the catalog on this platform.
inline juce::String testCatalogPath(const juce::String& path)
{
    return path.replaceCharacter('/', juce::File::getSeparatorChar());
}
// Recursive component-ID lookup: JUCE's own findChildWithID only searches direct children.
inline juce::Component* findDescendantWithID(juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id) return &root;
    for (int i = 0; i < root.getNumChildComponents(); ++i)
        if (auto* found = findDescendantWithID(*root.getChildComponent(i), id)) return found;
    return nullptr;
}

// Runs the message loop until `done` is true or the timeout passes. Background work that posts
// its result through MessageManager (the folder tree, disc decoding) needs this in tests.
inline bool pumpUntil(const std::function<bool()>& done, int timeoutMs = 5000)
{
    const auto start = juce::Time::getMillisecondCounter();
    while (! done() && juce::Time::getMillisecondCounter() - start < (juce::uint32) timeoutMs)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
    return done();
}

struct TestDirectory
{
    juce::File dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-test", "");
    TestDirectory()
    {
        dir.createDirectory();
       #if JUCE_MAC
        // macOS puts temporary files under /var, a symlink rejected by the deletion guards.
        dir = juce::File(std::filesystem::canonical(dir.getFullPathName().toRawUTF8()).string());
       #endif
    }
    ~TestDirectory() { dir.deleteRecursively(); }
    juce::File wave(juce::String name = "sine.wav", double hz = 440.0, int channels = 1,
                    int samples = 44100, bool invertedStereo = false)
    {
        auto f = dir.getChildFile(name);
        f.getParentDirectory().createDirectory();
        f.deleteFile(); // FileOutputStream appends to existing files; fixtures are replaced, never appended.
        auto out = f.createOutputStream();
        const int bytes = samples * channels * 2;
        out->write("RIFF", 4); out->writeInt(bytes + 36); out->write("WAVEfmt ", 8);
        out->writeInt(16); out->writeShort(1); out->writeShort((short) channels);
        out->writeInt(44100); out->writeInt(44100 * channels * 2);
        out->writeShort((short) (channels * 2)); out->writeShort(16);
        out->write("data", 4); out->writeInt(bytes);
        for (int i = 0; i < samples; ++i)
            for (int c = 0; c < channels; ++c)
            {
                double value = hz == 0 ? 0 : 0.8 * std::sin(2 * juce::MathConstants<double>::pi * hz * i / 44100);
                if (invertedStereo && c == 1) value = -value;
                out->writeShort((short) std::lround(value * 32767));
            }
        return f;
    }
    // Writes zero PCM frames over an existing mono/stereo 16-bit WAV fixture.
    static bool zeroFrames(const juce::File& file, int firstFrame, int frames, int channels = 1)
    {
        juce::FileOutputStream out(file);
        std::vector<char> zeros((size_t) frames * (size_t) channels * 2, 0);
        return out.setPosition(44 + (juce::int64) firstFrame * channels * 2)
            && out.write(zeros.data(), (int) zeros.size());
    }
    // Minimal AIFC with a COMM compression type. Used to test codecs without decoding audio.
    juce::File aifc(const juce::String& name, const char* codec)
    {
        auto be32 = [](std::vector<unsigned char>& b, juce::uint32 x)
        { for (int i = 3; i >= 0; --i) b.push_back((unsigned char) ((x >> (8 * i)) & 0xff)); };
        auto ascii = [](std::vector<unsigned char>& b, const char* text)
        { b.insert(b.end(), text, text + 4); };
        std::vector<unsigned char> comm { 0, 2 };
        be32(comm, 1000);
        comm.push_back(0); comm.push_back(16);
        const unsigned char rate[10] { 0x40, 0x0e, 0xac, 0x44, 0, 0, 0, 0, 0, 0 };
        comm.insert(comm.end(), rate, rate + 10);
        ascii(comm, codec);
        std::vector<unsigned char> body;
        ascii(body, "FVER"); be32(body, 4); be32(body, 0xa2805140);
        ascii(body, "COMM"); be32(body, (juce::uint32) comm.size());
        body.insert(body.end(), comm.begin(), comm.end());
        std::vector<unsigned char> file;
        ascii(file, "FORM"); be32(file, (juce::uint32) body.size() + 4); ascii(file, "AIFC");
        file.insert(file.end(), body.begin(), body.end());
        auto f = dir.getChildFile(name);
        f.replaceWithData(file.data(), file.size());
        return f;
    }
};
