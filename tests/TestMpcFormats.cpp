#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/audio/AudioEngine.h"
#include "core/audio/ContainerValidation.h"
#include "core/audio/SonicatorFormats.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/mpc/MpcProgram.h"
#include "core/mpc/MpcSndAudioFormat.h"
#include "core/sampler/ExternalKitSampler.h"
#include "core/sampler/FileInstrument.h"
#include "core/scanner/FileScanner.h"
#include "core/smart/AssetAnalyzer.h"
#include "ui/preview/PreviewPanel.h"
#include "TestHelpers.h"
#include <cmath>
#include <cstring>
#include <vector>

using namespace sonicator;

namespace {

struct ByteBuilder
{
    std::vector<juce::uint8> v;

    void resize(size_t n, juce::uint8 fill = 0) { v.assign(n, fill); }
    void u8(size_t offset, juce::uint8 val) { v[offset] = val; }
    void s8(size_t offset, int8_t val) { v[offset] = (juce::uint8) val; }
    void u16le(size_t offset, uint16_t val)
    {
        v[offset + 0] = (juce::uint8) (val & 0xffu);
        v[offset + 1] = (juce::uint8) ((val >> 8) & 0xffu);
    }
    void s16le(size_t offset, int16_t val) { u16le(offset, (uint16_t) val); }
    void u32le(size_t offset, uint32_t val)
    {
        v[offset + 0] = (juce::uint8) (val & 0xffu);
        v[offset + 1] = (juce::uint8) ((val >> 8) & 0xffu);
        v[offset + 2] = (juce::uint8) ((val >> 16) & 0xffu);
        v[offset + 3] = (juce::uint8) ((val >> 24) & 0xffu);
    }
    void ascii(size_t offset, const char* text, size_t maxLen)
    {
        const size_t n = std::min(maxLen, std::strlen(text));
        for (size_t i = 0; i < n; ++i)
            v[offset + i] = (juce::uint8) text[i];
    }
    std::vector<std::byte> toBytes() const
    {
        std::vector<std::byte> out(v.size());
        if (! v.empty())
            std::memcpy(out.data(), v.data(), v.size());
        return out;
    }
};

std::vector<std::byte> buildMpc2000Snd(const char* name, int sampleRate, int channels,
                                       int frames, bool looping, int loopLength,
                                       int start = 0, int end = 0)
{
    ByteBuilder b;
    b.resize((size_t) (42 + frames * channels * 2), 0);
    b.u8(0x00, 0x01);
    b.u8(0x01, 0x04);
    b.ascii(0x02, name, 16);
    b.u8(0x13, 100);
    b.s8(0x14, 0);
    b.u8(0x15, (juce::uint8) (channels == 2 ? 1 : 0));
    b.u32le(0x16, (uint32_t) start);
    b.u32le(0x1a, (uint32_t) (end > 0 ? end : frames));
    b.u32le(0x1e, (uint32_t) frames);
    b.u32le(0x22, (uint32_t) loopLength);
    b.u8(0x26, looping ? 1 : 0);
    b.u8(0x27, 1);
    b.u16le(0x28, (uint16_t) sampleRate);

    for (int i = 0; i < frames; ++i)
    {
        const double phase = 2.0 * juce::MathConstants<double>::pi * (double) i / 32.0;
        const int16_t l = (int16_t) std::lround(12000.0 * std::sin(phase));
        if (channels == 1)
        {
            b.s16le((size_t) (42 + i * 2), l);
        }
        else
        {
            const int16_t r = (int16_t) std::lround(9000.0 * std::cos(phase));
            b.s16le((size_t) (42 + i * 4), l);
            b.s16le((size_t) (42 + i * 4 + 2), r);
        }
    }
    return b.toBytes();
}

std::vector<std::byte> buildMpc3000Snd(const char* name, int channels, int frames)
{
    ByteBuilder b;
    b.resize((size_t) (38 + frames * channels * 2), 0);
    b.u8(0x00, 0x01);
    b.u8(0x01, 0x02);
    b.ascii(0x02, name, 16);
    b.u8(0x13, 100);
    b.s8(0x14, -5);
    b.u8(0x15, (juce::uint8) (channels == 2 ? 1 : 0));
    b.u32le(0x16, 0);
    b.u32le(0x1a, (uint32_t) frames);
    b.u32le(0x1e, (uint32_t) frames);
    b.u32le(0x22, 0x1000);
    for (int i = 0; i < frames; ++i)
    {
        const int16_t val = (int16_t) (i % 2 == 0 ? 8000 : -8000);
        if (channels == 1)
        {
            b.s16le((size_t) (38 + i * 2), val);
        }
        else
        {
            b.s16le((size_t) (38 + i * 4), val);
            b.s16le((size_t) (38 + i * 4 + 2), (int16_t) (-val / 2));
        }
    }
    return b.toBytes();
}

std::vector<std::byte> buildMpc60Snd(const char* name, int frames)
{
    const int pairCount = (frames + 1) / 2;
    ByteBuilder b;
    b.resize((size_t) (39 + pairCount * 3), 0);
    b.u8(0x00, 0x01);
    b.u8(0x01, 0x01);
    b.ascii(0x02, name, 16);
    b.u32le(0x13, (uint32_t) frames);
    b.u16le(0x17, 0);
    b.u32le(0x19, 100);
    b.u16le(0x1d, 0);
    b.u8(0x1f, 100);
    b.s8(0x20, 0);
    // bytes 0x21..0x25 stay 0
    for (int pair = 0; pair < pairCount; ++pair)
    {
        const uint16_t w0 = (uint16_t) ((pair * 211) & 0x0FFFu);
        const uint16_t w1 = (uint16_t) ((0x0800u + pair * 97) & 0x0FFFu);
        const size_t off = (size_t) (39 + pair * 3);
        b.u8(off + 0, (juce::uint8) (w0 & 0xFFu));
        b.u8(off + 1, (juce::uint8) (((w0 >> 8) & 0x0Fu) | ((w1 & 0x0Fu) << 4)));
        b.u8(off + 2, (juce::uint8) ((w1 >> 4) & 0xFFu));
    }
    return b.toBytes();
}

juce::File writeBytes(TestDirectory& t, const juce::String& relative, const std::vector<std::byte>& bytes)
{
    auto file = t.dir.getChildFile(relative);
    file.getParentDirectory().createDirectory();
    REQUIRE(file.replaceWithData(bytes.data(), bytes.size()));
    return file;
}

juce::File writeText(TestDirectory& t, const juce::String& relative, const juce::String& text)
{
    auto file = t.dir.getChildFile(relative);
    file.getParentDirectory().createDirectory();
    REQUIRE(file.replaceWithText(text));
    return file;
}

std::vector<std::byte> buildMpc1000Pgm(const char* magic, bool populateNoteTable)
{
    ByteBuilder b;
    b.resize(0x2A04, 0);
    b.u16le(0x00, 0x2A04);
    b.ascii(0x04, magic, 16);

    // Default all MIDI notes table entries to 64 (unassigned)
    for (size_t n = 0; n < 128; ++n)
        b.u8(0x2958 + n, 64);

    // Pad 0: two velocity-layered samples
    const size_t pad0 = 0x18;
    // Layer 0: soft kick
    b.ascii(pad0 + 0x00, "Kick_Soft", 16);
    b.u8(pad0 + 0x11, 100);
    b.u8(pad0 + 0x12, 0);
    b.u8(pad0 + 0x13, 79);
    b.s16le(pad0 + 0x14, -200); // -2 semitones
    b.u8(pad0 + 0x16, 0);       // One Shot

    // Layer 1: hard kick
    b.ascii(pad0 + 0x18 + 0x00, "Kick_Hard", 16);
    b.u8(pad0 + 0x18 + 0x11, 50); // layer level 50 -> -6.02 dB
    b.u8(pad0 + 0x18 + 0x12, 80);
    b.u8(pad0 + 0x18 + 0x13, 127);
    b.s16le(pad0 + 0x18 + 0x14, 150);
    b.u8(pad0 + 0x18 + 0x16, 1); // Note On

    b.u8(pad0 + 0x8F, 100); // mixer level
    b.u8(pad0 + 0x90, 25);  // pan left -> -0.5
    b.u8(pad0 + 0x94, 1);   // -6 dB filter attenuation

    b.u8(0x2918 + 0, 36);
    if (populateNoteTable)
        b.u8(0x2958 + 36, 0);

    // Pad 1: snare resolving an MPC .snd sample
    const size_t pad1 = 0x18 + 0xA4;
    b.ascii(pad1 + 0x00, "Snare01", 16);
    b.u8(pad1 + 0x11, 100);
    b.u8(pad1 + 0x12, 0);
    b.u8(pad1 + 0x13, 127);
    b.u8(pad1 + 0x8F, 100);
    b.u8(pad1 + 0x90, 75); // pan right -> +0.5
    b.u8(0x2918 + 1, 38);
    if (populateNoteTable)
        b.u8(0x2958 + 38, 1);

    return b.toBytes();
}

std::vector<std::byte> buildMpc2000Pgm()
{
    const int soundCount = 3;
    const size_t soundNamesStart = 4;
    const size_t progNameStart = soundNamesStart + (size_t) soundCount * 17 + 2;
    const size_t noteParamsStart = progNameStart + 32;
    const size_t mixerStart = noteParamsStart + 64 * 25 + 1;
    const size_t padToNoteStart = mixerStart + 64 * 6 + 3;
    const size_t totalSize = padToNoteStart + 64 + 200;

    ByteBuilder b;
    b.resize(totalSize, 0);
    b.u8(0x00, 0x07);
    b.u8(0x01, 0x04);
    b.u16le(0x02, (uint16_t) soundCount);
    b.ascii(soundNamesStart + 0 * 17, "Kick2000", 16);
    b.ascii(soundNamesStart + 1 * 17, "Snare2000", 16);
    b.ascii(soundNamesStart + 2 * 17, "Rim2000", 16);
    b.ascii(progNameStart, "XL Kit", 16);

    // Initialize all 64 note records with soundIdx = 255 (OFF)
    for (size_t i = 0; i < 64; ++i)
        b.u8(noteParamsStart + i * 25 + 0, 255);

    // Initialize pad-to-note mapping to -1 (unassigned)
    for (size_t p = 0; p < 64; ++p)
        b.s8(padToNoteStart + p, -1);

    // Note 36 (rec index 1): primary Kick2000 + vel_sw to Note 38 (Snare2000) above 90
    const size_t rec36 = noteParamsStart + 1 * 25;
    b.u8(rec36 + 0, 0);      // sound 0 = Kick2000
    b.u8(rec36 + 1, 2);      // vel_sw
    b.u8(rec36 + 2, 90);     // vel_sw1 threshold
    b.u8(rec36 + 3, 38);     // note1
    b.u8(rec36 + 6, 2);      // voice_overlap = note_off -> oneShot=false
    b.s16le(rec36 + 9, -15); // -150 cents

    // Note 38 (rec index 3): normal Snare2000 + simult Rim2000 (note 40)
    const size_t rec38 = noteParamsStart + 3 * 25;
    b.u8(rec38 + 0, 1); // Snare2000
    b.u8(rec38 + 1, 1); // simult
    b.u8(rec38 + 3, 40);
    b.u8(rec38 + 6, 0); // poly -> oneShot=true

    // Note 40 (rec index 5): Rim2000
    const size_t rec40 = noteParamsStart + 5 * 25;
    b.u8(rec40 + 0, 2);

    // Pad 0 mapped to note 36 with pan = 25 (-0.5)
    b.u8(mixerStart + 0 * 6 + 1, 100);
    b.u8(mixerStart + 0 * 6 + 2, 25);
    b.s8(padToNoteStart + 0, 36);

    // Pad 1 mapped to note 38 with pan = 75 (+0.5)
    b.u8(mixerStart + 1 * 6 + 1, 80);
    b.u8(mixerStart + 1 * 6 + 2, 75);
    b.s8(padToNoteStart + 1, 38);

    return b.toBytes();
}

std::vector<std::byte> buildMpc3000Pgm()
{
    ByteBuilder b;
    b.resize(0x1200, 0);
    b.u8(0x00, 0x07);
    b.u8(0x01, 0x00);
    b.ascii(0x02 + 0 * 17, "Mpc3kKick", 16);
    b.ascii(0x02 + 1 * 17, "Mpc3kHat", 16);
    b.ascii(0xA82, "3000 Program", 16);

    for (size_t i = 0; i < 64; ++i)
        b.u8(0xAC0 + i * 24 + 0, 255);

    // Note 35 (rec 0): Mpc3kKick
    b.u8(0xAC0 + 0 * 24 + 0, 0);
    b.s16le(0xAC0 + 0 * 24 + 9, 20); // +200 cents

    // Note 37 (rec 2): Mpc3kHat
    b.u8(0xAC0 + 2 * 24 + 0, 1);

    b.u8(0x10C0 + 0 * 4 + 0, 100);
    b.u8(0x10C0 + 0 * 4 + 1, 50);
    b.u8(0x11C0 + 0, 35);

    b.u8(0x10C0 + 1 * 4 + 0, 100);
    b.u8(0x10C0 + 1 * 4 + 1, 80);
    b.u8(0x11C0 + 1, 37);

    return b.toBytes();
}

} // namespace

TEST_CASE("MPC .snd decodes MPC2000, MPC3000, and MPC60 while rejecting non-MPC files", "[mpc][audio][formats][catalog]")
{
    SECTION("MPC2000XL mono and stereo with loop")
    {
        const auto monoBytes = buildMpc2000Snd("Kick_2K", 44100, 1, 640, true, 320, 40, 600);
        MpcSndAudio mono;
        juce::String error;
        REQUIRE(decodeMpcSnd(monoBytes, mono, error));
        CHECK(error.isEmpty());
        CHECK(mono.variant == MpcSndVariant::mpc2000);
        CHECK(mono.name == "Kick_2K");
        CHECK(mono.sampleRate == 44100);
        CHECK(mono.channels == 1);
        CHECK(mono.frames() == 640);
        CHECK(mono.looping);
        CHECK(mono.loopEnd == 600);
        CHECK(mono.loopStart == 280);

        const auto stereoBytes = buildMpc2000Snd("StereoPad", 22050, 2, 512, false, 0);
        MpcSndAudio stereo;
        REQUIRE(decodeMpcSnd(stereoBytes, stereo, error));
        CHECK(stereo.channels == 2);
        CHECK(stereo.sampleRate == 22050);
        CHECK(stereo.frames() == 512);
        CHECK(stereo.right.size() == 512);
        CHECK_FALSE(stereo.looping);
        CHECK(stereo.left[1] != Catch::Approx(stereo.right[1]).margin(0.01f));
    }

    SECTION("MPC3000 mono & stereo")
    {
        const auto bytes = buildMpc3000Snd("Mpc3K_Snare", 2, 256);
        MpcSndAudio audio;
        juce::String error;
        REQUIRE(decodeMpcSnd(bytes, audio, error));
        CHECK(audio.variant == MpcSndVariant::mpc3000);
        CHECK(audio.name == "Mpc3K_Snare");
        CHECK(audio.sampleRate == 44100);
        CHECK(audio.channels == 2);
        CHECK(audio.frames() == 256);
    }

    SECTION("MPC60 12-bit fixed-point decode")
    {
        const auto bytes = buildMpc60Snd("MPC60_KICK", 401); // odd count exercises trailing half-pair
        MpcSndAudio audio;
        juce::String error;
        REQUIRE(decodeMpcSnd(bytes, audio, error));
        CHECK(audio.variant == MpcSndVariant::mpc60);
        CHECK(audio.name == "MPC60_KICK");
        CHECK(audio.sampleRate == 40000);
        CHECK(audio.channels == 1);
        CHECK(audio.bitsPerSample == 12);
        CHECK(audio.frames() == 401);
        float maxAbs = 0.0f;
        for (float s : audio.left)
        {
            REQUIRE(std::isfinite(s));
            maxAbs = std::max(maxAbs, std::abs(s));
        }
        CHECK(maxAbs > 0.001f);
    }

    SECTION("FormatRegistry + BasicAnalyzer handle valid, truncated, Sun/NeXT, and raw DOS .snd")
    {
        TestDirectory t;
        const auto validSnd = writeBytes(t, "Valid2K.snd",
                                         buildMpc2000Snd("Valid2K", 44100, 1, 1024, false, 0));
        auto truncBytes = buildMpc2000Snd("Trunc2K", 44100, 1, 1024, false, 0);
        truncBytes.resize(120);
        const auto truncSnd = writeBytes(t, "Trunc2K.snd", truncBytes);

        std::vector<std::byte> dosRaw(256, std::byte { 0x80 });
        dosRaw[0] = std::byte { 0x7F };
        const auto dosSnd = writeBytes(t, "RawDos.snd", dosRaw);

        std::vector<std::byte> sunBytes {
            std::byte { '.' }, std::byte { 's' }, std::byte { 'n' }, std::byte { 'd' },
            std::byte { 0 }, std::byte { 0 }, std::byte { 0 }, std::byte { 24 }
        };
        const auto sunSnd = writeBytes(t, "Sun.snd", sunBytes);

        juce::AudioFormatManager formats;
        registerSonicatorFormats(formats);
        {
            std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(validSnd));
            REQUIRE(r != nullptr);
            CHECK(r->sampleRate == 44100.0);
            CHECK(r->lengthInSamples == 1024);
        }
        CHECK(formats.createReaderFor(dosSnd) == nullptr);
        CHECK(formats.createReaderFor(sunSnd) == nullptr);
        CHECK(formats.createReaderFor(truncSnd) == nullptr);

        BasicAnalyzer analyzer;
        const auto validRec = analyzer.analyze(validSnd, {});
        CHECK(validRec.error.isEmpty());
        CHECK(validRec.compatibility == AssetCompatibility::supported);
        CHECK(validRec.sampleRate == 44100.0);

        const auto truncRec = analyzer.analyze(truncSnd, {});
        CHECK(truncRec.compatibility == AssetCompatibility::invalid);

        const auto dosRec = analyzer.analyze(dosSnd, {});
        CHECK(dosRec.compatibility == AssetCompatibility::unsupported);

        const auto sunRec = analyzer.analyze(sunSnd, {});
        CHECK(sunRec.compatibility == AssetCompatibility::unsupported);
    }
}

TEST_CASE("Classic MPC .pgm programs (MPC1000/2500, MPC2000XL, MPC3000) load zones and play", "[mpc][sampler][preview]")
{
    SECTION("MPC1000 / MPC2500 velocity layers, tuning, pan, and .snd resolution")
    {
        TestDirectory t;
        t.wave("Kit1000/Kick_Soft.wav", 110, 1, 800);
        t.wave("Kit1000/Kick_Hard.wav", 220, 1, 800);
        writeBytes(t, "Kit1000/Snare01.snd",
                   buildMpc2000Snd("Snare01", 44100, 1, 800, false, 0));
        const auto pgm = writeBytes(t, "Kit1000/Drums.pgm", buildMpc1000Pgm("MPC1000 PGM 1.01", true));

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(pgm, FileInstrumentFormat::mpcPgm, inst, error));
        REQUIRE(error.isEmpty());
        CHECK(inst.sources.size() == 3);
        REQUIRE(inst.zones.size() == 3);

        const auto& kickSoft = inst.zones[0];
        CHECK(kickSoft.keyLow == 36);
        CHECK(kickSoft.keyHigh == 36);
        CHECK(kickSoft.velocityLow == 0);
        CHECK(kickSoft.velocityHigh == 79);
        CHECK(kickSoft.tuningCents == Catch::Approx(-200.0));
        CHECK(kickSoft.pan == Catch::Approx(-0.5));
        CHECK(kickSoft.oneShot);

        const auto& kickHard = inst.zones[1];
        CHECK(kickHard.velocityLow == 80);
        CHECK(kickHard.velocityHigh == 127);
        CHECK(kickHard.tuningCents == Catch::Approx(150.0));
        CHECK_FALSE(kickHard.oneShot);
        CHECK(kickHard.attenuationDb == Catch::Approx(12.0206).margin(0.05)); // 50% level + 6 dB filter atten

        const auto& snare = inst.zones[2];
        CHECK(snare.keyLow == 38);
        CHECK(snare.pan == Catch::Approx(0.5));

        // MPC1000 fallback when 0x2958 note-to-pad table is blank
        const auto fallbackPgm = writeBytes(t, "Kit1000/Fallback.pgm",
                                            buildMpc1000Pgm("MPC1000 PGM 1.00", false));
        FileInstrument fbInst;
        REQUIRE(loadFileInstrument(fallbackPgm, FileInstrumentFormat::mpcPgm, fbInst, error));
        CHECK(fbInst.zones.size() == 3);

        // Preview playback through AudioEngine (backing samples include .snd)
        AudioEngine engine(false);
        PreviewPanel preview(engine, t.dir.getChildFile("cache"));
        REQUIRE(preview.loadFile(pgm, false));
        CHECK(engine.isExternalInstrumentMode());
        CHECK(preview.instrumentSampleCount() == 3);
    }

    SECTION("MPC2000XL vel_sw, simult, and pad mixer")
    {
        TestDirectory t;
        writeBytes(t, "Kit2000/Kick2000.SND", buildMpc2000Snd("Kick2000", 44100, 1, 600, false, 0));
        writeBytes(t, "Kit2000/Snare2000.SND", buildMpc2000Snd("Snare2000", 44100, 1, 600, false, 0));
        writeBytes(t, "Kit2000/Rim2000.SND", buildMpc2000Snd("Rim2000", 44100, 1, 600, false, 0));
        const auto pgm = writeBytes(t, "Kit2000/XL.pgm", buildMpc2000Pgm());

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(pgm, FileInstrumentFormat::mpcPgm, inst, error));
        CHECK(inst.name == "XL Kit");
        REQUIRE(inst.zones.size() == 5); // note 36 (2 layers), note 38 (2 simult layers), note 40 (1 layer)

        CHECK(inst.zones[0].keyLow == 36);
        CHECK(inst.zones[0].velocityLow == 0);
        CHECK(inst.zones[0].velocityHigh == 89);
        CHECK(inst.zones[0].tuningCents == Catch::Approx(-150.0));
        CHECK_FALSE(inst.zones[0].oneShot);
        CHECK(inst.zones[0].pan == Catch::Approx(-0.5));

        CHECK(inst.zones[1].keyLow == 36);
        CHECK(inst.zones[1].velocityLow == 90);
        CHECK(inst.zones[1].velocityHigh == 127);

        CHECK(inst.zones[2].keyLow == 38);
        CHECK(inst.zones[3].keyLow == 38);
    }

    SECTION("MPC3000 v3 binary layout")
    {
        TestDirectory t;
        writeBytes(t, "Kit3000/Mpc3kKick.SND", buildMpc3000Snd("Mpc3kKick", 1, 500));
        writeBytes(t, "Kit3000/Mpc3kHat.SND", buildMpc3000Snd("Mpc3kHat", 1, 500));
        const auto pgm = writeBytes(t, "Kit3000/Kit3k.pgm", buildMpc3000Pgm());

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(pgm, FileInstrumentFormat::mpcPgm, inst, error));
        CHECK(inst.name == "3000 Program");
        REQUIRE(inst.zones.size() == 2);
        CHECK(inst.zones[0].keyLow == 35);
        CHECK(inst.zones[0].tuningCents == Catch::Approx(200.0));
        CHECK(inst.zones[1].keyLow == 37);
        CHECK(inst.zones[1].pan == Catch::Approx(0.6).margin(0.02));
    }

    SECTION("Corrupt .pgm fails cleanly")
    {
        TestDirectory t;
        const auto bad = writeBytes(t, "Bad/Broken.pgm",
                                    std::vector<std::byte>(64, std::byte { 0x42 }));
        CHECK_FALSE(isMpcPgmFile(bad));
        const auto rec = analyzeMetadataAsset(bad, {});
        CHECK(rec.compatibility == AssetCompatibility::invalid);
    }
}

TEST_CASE("Modern MPC .xpm Drum and Keygroup programs parse, strip JSON blobs, and play", "[mpc][sampler][preview][catalog]")
{
    SECTION("Drum program with PadNoteMap, velocity layers, slices, loops, and big ProgramPads JSON")
    {
        TestDirectory t;
        t.wave("DrumXpm/Samples/Kick_Lo.wav", 100, 1, 1200);
        t.wave("DrumXpm/Samples/Kick_Hi.wav", 150, 1, 1200);
        writeBytes(t, "DrumXpm/Samples/Clap.snd",
                   buildMpc2000Snd("Clap", 44100, 1, 1000, false, 0));

        const juce::String jsonPadBlob(std::string(2000000, ' ').c_str());
        const juce::String xpmText =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<MPCVObject>\n"
            "  <Version><File_Version>2.1</File_Version><Platform>OSX</Platform></Version>\n"
            "  <Program type=\"Drum\">\n"
            "    <ProgramName>909 Club Kit</ProgramName>\n"
            "    <ProgramPads-v2.10>{\"pads\":[1,2,3]" + jsonPadBlob + "}</ProgramPads-v2.10>\n"
            "    <PadNoteMap>\n"
            "      <PadNote number=\"1\"><Note>36</Note></PadNote>\n"
            "      <PadNote number=\"2\"><Note>39</Note></PadNote>\n"
            "    </PadNoteMap>\n"
            "    <Instruments>\n"
            "      <Instrument number=\"1\">\n"
            "        <TriggerMode>0</TriggerMode>\n"
            "        <Layers>\n"
            "          <Layer number=\"1\">\n"
            "            <Active>True</Active>\n"
            "            <Volume>0.5</Volume>\n"
            "            <Pan>0.25</Pan>\n"
            "            <Pitch>-1.5</Pitch>\n"
            "            <VelStart>1</VelStart>\n"
            "            <VelEnd>70</VelEnd>\n"
            "            <SampleName>Kick_Lo</SampleName>\n"
            "          </Layer>\n"
            "          <Layer number=\"2\">\n"
            "            <Active>True</Active>\n"
            "            <Volume>1.0</Volume>\n"
            "            <Pan>0.75</Pan>\n"
            "            <TuneCoarse>2</TuneCoarse>\n"
            "            <TuneFine>25</TuneFine>\n"
            "            <VelStart>71</VelStart>\n"
            "            <VelEnd>127</VelEnd>\n"
            "            <SampleName>Kick_Hi</SampleName>\n"
            "          </Layer>\n"
            "          <Layer number=\"3\">\n"
            "            <Active>False</Active>\n"
            "            <SampleName>ShouldBeSkipped</SampleName>\n"
            "          </Layer>\n"
            "        </Layers>\n"
            "      </Instrument>\n"
            "      <Instrument number=\"2\">\n"
            "        <TriggerMode>2</TriggerMode>\n"
            "        <Layers>\n"
            "          <Layer number=\"1\">\n"
            "            <Active>True</Active>\n"
            "            <SampleName>Clap</SampleName>\n"
            "            <SliceStart>100</SliceStart>\n"
            "            <SliceEnd>900</SliceEnd>\n"
            "            <SliceLoop>1</SliceLoop>\n"
            "            <SliceLoopStart>250</SliceLoopStart>\n"
            "          </Layer>\n"
            "        </Layers>\n"
            "      </Instrument>\n"
            "    </Instruments>\n"
            "  </Program>\n"
            "</MPCVObject>\n";

        const auto xpm = writeText(t, "DrumXpm/Kit909.xpm", xpmText);
        REQUIRE(isMpcXpmFile(xpm));

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(xpm, FileInstrumentFormat::mpcXpm, inst, error));
        CHECK(inst.name == "909 Club Kit");
        CHECK_FALSE(inst.partial);
        REQUIRE(inst.zones.size() == 3);

        CHECK(inst.zones[0].keyLow == 36);
        CHECK(inst.zones[0].keyHigh == 36);
        CHECK(inst.zones[0].rootKey == 36);
        CHECK(inst.zones[0].velocityLow == 1);
        CHECK(inst.zones[0].velocityHigh == 70);
        CHECK(inst.zones[0].pan == Catch::Approx(-0.5));
        CHECK(inst.zones[0].attenuationDb == Catch::Approx(6.0206).margin(0.05));
        CHECK(inst.zones[0].tuningCents == Catch::Approx(-150.0));
        CHECK(inst.zones[0].oneShot);

        CHECK(inst.zones[1].tuningCents == Catch::Approx(225.0));
        CHECK(inst.zones[1].pan == Catch::Approx(0.5));

        CHECK(inst.zones[2].keyLow == 39);
        CHECK_FALSE(inst.zones[2].oneShot);
        CHECK(inst.zones[2].start == 100);
        CHECK(inst.zones[2].end == 900);
        CHECK(inst.zones[2].looping);
        CHECK(inst.zones[2].loopStart == 250);
        CHECK(inst.zones[2].loopEnd == 900);

        AudioEngine engine(false);
        PreviewPanel preview(engine, t.dir.getChildFile("cache"));
        REQUIRE(preview.loadFile(xpm, false));
        CHECK(engine.isExternalInstrumentMode());
        CHECK(engine.instrumentName() == "909 Club Kit");

        const auto record = analyzeMetadataAsset(xpm, {});
        CHECK(record.format == "XPM");
        CHECK(record.compatibility == AssetCompatibility::supported);
    }

    SECTION("Keygroup program applies KeygroupNumKeygroups and 1-based RootNote")
    {
        TestDirectory t;
        t.wave("Keys/BassC3.wav", 261.63, 1, 1000);
        t.wave("Keys/Unused.wav", 440.0, 1, 1000);

        const juce::String keygroupXml =
            "<MPCVObject>\n"
            "  <Version><File_Version>2.1</File_Version></Version>\n"
            "  <Program type=\"Keygroup\">\n"
            "    <ProgramName>Analog Bass</ProgramName>\n"
            "    <KeygroupNumKeygroups>1</KeygroupNumKeygroups>\n"
            "    <Instruments>\n"
            "      <Instrument number=\"1\">\n"
            "        <LowNote>36</LowNote>\n"
            "        <HighNote>72</HighNote>\n"
            "        <Layers>\n"
            "          <Layer number=\"1\">\n"
            "            <Active>True</Active>\n"
            "            <RootNote>61</RootNote>\n"
            "            <SampleFile>BassC3.wav</SampleFile>\n"
            "          </Layer>\n"
            "        </Layers>\n"
            "      </Instrument>\n"
            "      <Instrument number=\"2\">\n"
            "        <LowNote>73</LowNote>\n"
            "        <HighNote>96</HighNote>\n"
            "        <Layers>\n"
            "          <Layer number=\"1\">\n"
            "            <Active>True</Active>\n"
            "            <SampleFile>Unused.wav</SampleFile>\n"
            "          </Layer>\n"
            "        </Layers>\n"
            "      </Instrument>\n"
            "    </Instruments>\n"
            "  </Program>\n"
            "</MPCVObject>\n";

        const auto file = writeText(t, "Keys/Bass.xpm", keygroupXml);
        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(file, FileInstrumentFormat::mpcXpm, inst, error));
        REQUIRE(inst.zones.size() == 1);
        CHECK(inst.zones[0].keyLow == 36);
        CHECK(inst.zones[0].keyHigh == 72);
        CHECK(inst.zones[0].rootKey == 60); // 1-based 61 -> MIDI 60
    }

    SECTION("Partial kits, unsupported XPM types, and MPC 3 JSON refusal")
    {
        TestDirectory t;
        t.wave("Partial/Hit.wav", 330, 1, 500);

        const auto partial = writeText(t, "Partial/Part.xpm",
            "<MPCVObject><Program type=\"Drum\"><Instruments>"
            "<Instrument number=\"1\"><Layers><Layer number=\"1\"><Active>True</Active><SampleName>Hit</SampleName></Layer></Layers></Instrument>"
            "<Instrument number=\"2\"><Layers><Layer number=\"1\"><Active>True</Active><SampleName>MissingOne</SampleName></Layer></Layers></Instrument>"
            "</Instruments></Program></MPCVObject>");
        FileInstrument partialInst;
        juce::String error;
        REQUIRE(loadFileInstrument(partial, FileInstrumentFormat::mpcXpm, partialInst, error));
        CHECK(partialInst.partial);
        CHECK(partialInst.zones.size() == 1);

        const auto pluginXpm = writeText(t, "Bad/Synth.xpm",
            "<MPCVObject><Program type=\"Plugin\"><ProgramName>Hype</ProgramName></Program></MPCVObject>");
        FileInstrument badInst;
        REQUIRE_FALSE(loadFileInstrument(pluginXpm, FileInstrumentFormat::mpcXpm, badInst, error));
        CHECK(error.containsIgnoreCase("Plugin"));

        const auto mpc3Json = writeText(t, "Mpc3/Json.xpm", "{ \"program\": {} }");
        juce::String detail;
        CHECK_FALSE(isMpcXpmFile(mpc3Json, &detail));
        CHECK(detail.containsIgnoreCase("MPC 3"));
        const auto mpc3Rec = analyzeMetadataAsset(mpc3Json, {});
        CHECK(mpc3Rec.compatibility == AssetCompatibility::unsupported);
    }
}
