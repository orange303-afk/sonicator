#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/sf2/Sf2Bank.h"
#include "core/sampler/FileInstrument.h"
#include "TestHelpers.h"
#include <cmath>
#include <vector>

using namespace sonicator;

namespace {
struct Bytes
{
    std::vector<juce::uint8> v;
    void ascii(const juce::String& s) { v.insert(v.end(), s.toRawUTF8(), s.toRawUTF8() + s.getNumBytesAsUTF8()); }
    void u16(juce::uint16 x) { v.push_back(x & 0xff); v.push_back(x >> 8); }
    void u32(juce::uint32 x) { for (int i = 0; i < 4; ++i) v.push_back((x >> (8 * i)) & 0xff); }
    void i16(juce::int16 x) { u16((juce::uint16) x); }
    void name20(const juce::String& name)
    {
        auto bytes = name.toRawUTF8();
        const int count = juce::jmin(19, (int) name.getNumBytesAsUTF8());
        v.insert(v.end(), bytes, bytes + count);
        while (v.size() % 20 != 0) v.push_back(0);
    }
};
void chunk(Bytes& out, const char* id, Bytes payload)
{
    out.ascii(id); out.u32((juce::uint32) payload.v.size());
    out.v.insert(out.v.end(), payload.v.begin(), payload.v.end());
    if (payload.v.size() & 1) out.v.push_back(0);
}
juce::File writeExpressiveSf2(TestDirectory& t)
{
    Bytes pcm;
    for (int i = 0; i < 2048; ++i)
    {
        const double s = 0.6 * std::sin(2.0 * juce::MathConstants<double>::pi * 220.0 * i / 44100.0)
                       + 0.3 * std::sin(2.0 * juce::MathConstants<double>::pi * 660.0 * i / 44100.0);
        pcm.i16((juce::int16) std::lround(s * 32767.0));
    }
    Bytes sdta; sdta.ascii("sdta"); chunk(sdta, "smpl", pcm);
    Bytes info; info.ascii("INFO"); Bytes inam; inam.ascii("Expressive"); inam.v.push_back(0); chunk(info, "INAM", inam);

    Bytes pbag; pbag.u16(0); pbag.u16(0); pbag.u16(1); pbag.u16(0);
    Bytes pgen; pgen.u16(41); pgen.u16(0);

    // Instrument 0: bag 0 is GLOBAL ZONE (no op 53), bag 1 is local zone referencing sample 0.
    // Global zone sets filterFc = 8400 cents (~1046 Hz), filterQ = 120 cB, attack = -1200 tc (0.5s),
    // release = 0 tc (1.0s), vibLfoToPitch = 30 cents.
    Bytes igen;
    auto addGen = [&](int oper, juce::int16 amt) { igen.u16((juce::uint16) oper); igen.i16(amt); };
    addGen(8, 8400);   // initialFilterFc
    addGen(9, 120);    // initialFilterQ
    addGen(34, -1200); // attackVolEnv = 0.5s
    addGen(38, 0);     // releaseVolEnv = 1.0s
    addGen(6, 30);     // vibLfoToPitch = 30 cents
    // Local zone (starts at gen 5)
    addGen(43, (juce::int16) (0 | (127 << 8)));
    addGen(57, 3);     // exclusiveClass = 3
    addGen(53, 0);     // sampleID = 0

    Bytes ibag;
    ibag.u16(0); ibag.u16(0); // global bag [0..5)
    ibag.u16(5); ibag.u16(0); // local bag [5..8)
    ibag.u16(8); ibag.u16(0); // terminal

    Bytes inst; inst.name20("Lead"); inst.u16(0);
    Bytes eot; eot.name20("EOT"); eot.u16(2);
    inst.v.insert(inst.v.end(), eot.v.begin(), eot.v.end());

    Bytes shdr;
    shdr.name20("saw"); shdr.u32(0); shdr.u32(2048); shdr.u32(256); shdr.u32(1792); shdr.u32(44100);
    shdr.v.push_back(60); shdr.v.push_back(0); shdr.u16(0); shdr.u16(1);
    Bytes eos; eos.name20("EOS"); for (int i = 0; i < 26; ++i) eos.v.push_back(0);
    shdr.v.insert(shdr.v.end(), eos.v.begin(), eos.v.end());

    Bytes pdta; pdta.ascii("pdta");
    Bytes phdr;
    phdr.name20("Expressive Lead"); phdr.u16(0); phdr.u16(0); phdr.u16(0); phdr.u32(0); phdr.u32(0); phdr.u32(0);
    Bytes eop; eop.name20("EOP"); eop.u16(0); eop.u16(0); eop.u16(1); eop.u32(0); eop.u32(0); eop.u32(0);
    phdr.v.insert(phdr.v.end(), eop.v.begin(), eop.v.end());

    chunk(pdta, "phdr", phdr); chunk(pdta, "pbag", pbag); chunk(pdta, "pgen", pgen);
    chunk(pdta, "inst", inst); chunk(pdta, "ibag", ibag); chunk(pdta, "igen", igen); chunk(pdta, "shdr", shdr);

    Bytes body; body.ascii("sfbk");
    chunk(body, "LIST", info);
    chunk(body, "LIST", sdta);
    chunk(body, "LIST", pdta);
    Bytes file; file.ascii("RIFF"); file.u32((juce::uint32) body.v.size());
    file.v.insert(file.v.end(), body.v.begin(), body.v.end());
    auto path = t.dir.getChildFile("expr.sf2");
    path.replaceWithData(file.v.data(), file.v.size());
    return path;
}
} // namespace

TEST_CASE("SF2 global zone merges AHDSR, filter, LFO and choke articulation", "[play][articulation][sf2]")
{
    TestDirectory t;
    const auto path = writeExpressiveSf2(t);
    Sf2Bank bank;
    juce::String err;
    REQUIRE(bank.load(path, err));
    REQUIRE(bank.presets().size() == 1);
    REQUIRE(bank.presets()[0].zones.size() == 1);

    const auto& z = bank.presets()[0].zones[0];
    const auto& a = z.articulation;
    CHECK(a.filterMode == FilterMode::LowPass);
    CHECK(a.filterCutoffHz == Catch::Approx(1046.5f).margin(25.0f));
    CHECK(a.filterResonance > 0.1f);
    CHECK(a.ampEnv.specified);
    CHECK(a.ampEnv.attackSec == Catch::Approx(0.5f).margin(0.02f));
    CHECK(a.ampEnv.releaseSec == Catch::Approx(1.0f).margin(0.02f));
    CHECK(a.vibLfoToPitchCents == Catch::Approx(30.0f));
    CHECK(a.exclusiveClass == 3);
    CHECK(a.velToFilterCents < 0.0f);
}

TEST_CASE("SFZ articulation opcodes populate AHDSR, filter, LFOs, choke and pitch bend", "[play][articulation][sfz]")
{
    TestDirectory t;
    t.wave("Kit/lead.wav", 440, 1, 2000);
    auto sfz = t.dir.getChildFile("Kit/lead.sfz");
    sfz.replaceWithText(
        "<global> ampeg_attack=0.12 ampeg_decay=0.35 ampeg_sustain=60 ampeg_release=0.8 "
        "amp_veltrack=85 fil_type=lpf_2p cutoff=900 resonance=6 fil_keytrack=50 "
        "fil_veltrack=1800 pitchlfo_freq=6.2 pitchlfo_depthcc1=75 "
        "pitchlfo_depthchanaft=40 group=2 off_by=2 bend_up=1200\n"
        "<region> sample=lead.wav lokey=36 hikey=84 pitch_keycenter=60\n");

    FileInstrument inst;
    juce::String err;
    REQUIRE(loadFileInstrument(sfz, FileInstrumentFormat::sfz, inst, err));
    REQUIRE(inst.zones.size() == 1);

    const auto& a = inst.zones[0].articulation;
    CHECK(a.ampEnv.specified);
    CHECK(a.ampEnv.attackSec == Catch::Approx(0.12f));
    CHECK(a.ampEnv.decaySec == Catch::Approx(0.35f));
    CHECK(a.ampEnv.sustainLevel == Catch::Approx(0.6f));
    CHECK(a.ampEnv.releaseSec == Catch::Approx(0.8f));
    CHECK(a.velToAmp == Catch::Approx(0.85f));
    CHECK(a.filterMode == FilterMode::LowPass);
    CHECK(a.filterCutoffHz == Catch::Approx(900.0f));
    CHECK(a.filterResonance == Catch::Approx(0.15f));
    CHECK(a.filterKeyTrack == Catch::Approx(0.5f));
    CHECK(a.velToFilterCents == Catch::Approx(-1800.0f));
    CHECK(a.vibLfoFreqHz == Catch::Approx(6.2f));
    CHECK(a.modWheelToVibCents == Catch::Approx(75.0f));
    CHECK(a.aftertouchToVibCents == Catch::Approx(40.0f));
    CHECK(a.exclusiveClass == 2);
    CHECK(a.pitchBendRangeSemitones == Catch::Approx(12.0f));
}

TEST_CASE("SF2 preset additive releaseVolEnv merges in raw timecents and pan is signed", "[play][articulation][sf2]")
{
    TestDirectory t;
    Bytes pcm;
    for (int i = 0; i < 1024; ++i) pcm.i16((juce::int16) (std::sin(0.1 * i) * 16000.0));
    Bytes sdta; sdta.ascii("sdta"); chunk(sdta, "smpl", pcm);
    Bytes info; info.ascii("INFO"); Bytes inam; inam.ascii("PresetEnv"); inam.v.push_back(0); chunk(info, "INAM", inam);

    // Preset adds +6000 timecents to releaseVolEnv (-12000 + 6000 = -6000 -> ~31 ms, NOT seconds!)
    Bytes pgen;
    auto addPGen = [&](int op, juce::int16 amt) { pgen.u16((juce::uint16) op); pgen.i16(amt); };
    addPGen(38, 6000);
    addPGen(41, 0);
    Bytes pbag; pbag.u16(0); pbag.u16(0); pbag.u16(2); pbag.u16(0);

    // Instrument leaves releaseVolEnv at default (-12000) and sets pan = -500 (hard left)
    Bytes igen;
    auto addIGen = [&](int op, juce::int16 amt) { igen.u16((juce::uint16) op); igen.i16(amt); };
    addIGen(17, -500); // signed pan = -1.0
    addIGen(53, 0);
    Bytes ibag; ibag.u16(0); ibag.u16(0); ibag.u16(2); ibag.u16(0);

    Bytes inst; inst.name20("Short"); inst.u16(0);
    Bytes eot; eot.name20("EOT"); eot.u16(1);
    inst.v.insert(inst.v.end(), eot.v.begin(), eot.v.end());

    Bytes shdr;
    shdr.name20("s"); shdr.u32(0); shdr.u32(1024); shdr.u32(0); shdr.u32(1024); shdr.u32(44100);
    shdr.v.push_back(60); shdr.v.push_back(0); shdr.u16(0); shdr.u16(1);
    Bytes eos; eos.name20("EOS"); for (int i = 0; i < 26; ++i) eos.v.push_back(0);
    shdr.v.insert(shdr.v.end(), eos.v.begin(), eos.v.end());

    Bytes phdr;
    phdr.name20("ShortPreset"); phdr.u16(0); phdr.u16(0); phdr.u16(0); phdr.u32(0); phdr.u32(0); phdr.u32(0);
    Bytes eop; eop.name20("EOP"); eop.u16(0); eop.u16(0); eop.u16(1); eop.u32(0); eop.u32(0); eop.u32(0);
    phdr.v.insert(phdr.v.end(), eop.v.begin(), eop.v.end());

    Bytes pdta; pdta.ascii("pdta");
    chunk(pdta, "phdr", phdr); chunk(pdta, "pbag", pbag); chunk(pdta, "pgen", pgen);
    chunk(pdta, "inst", inst); chunk(pdta, "ibag", ibag); chunk(pdta, "igen", igen); chunk(pdta, "shdr", shdr);

    Bytes body; body.ascii("sfbk");
    chunk(body, "LIST", info); chunk(body, "LIST", sdta); chunk(body, "LIST", pdta);
    Bytes file; file.ascii("RIFF"); file.u32((juce::uint32) body.v.size());
    file.v.insert(file.v.end(), body.v.begin(), body.v.end());
    auto path = t.dir.getChildFile("preset_env.sf2");
    path.replaceWithData(file.v.data(), file.v.size());

    Sf2Bank bank;
    juce::String err;
    REQUIRE(bank.load(path, err));
    const auto& z = bank.presets()[0].zones[0];
    CHECK(z.pan == Catch::Approx(-1.0).margin(0.01));
    CHECK(z.articulation.ampEnv.specified);
    CHECK(z.articulation.ampEnv.releaseSec == Catch::Approx(0.03125f).margin(0.005f));
}

TEST_CASE("EXS24 reader parses group choke and marker-4 ENV1/filter params", "[play][articulation][exs]")
{
    TestDirectory t;
    t.wave("ExsEnv/tone.wav", 440, 1, 2000);

    auto writeBlock = [](Bytes& out, int marker, int index, const juce::String& name, const Bytes& payload)
    {
        out.v.push_back(1); out.v.push_back(1); out.v.push_back(0); out.v.push_back((juce::uint8) marker);
        out.u16((juce::uint16) payload.v.size()); out.u16(0);
        out.u32((juce::uint32) index); out.u32(0);
        out.ascii("TBOS");
        auto nb = name.toRawUTF8();
        const int len = juce::jmin(63, (int) name.getNumBytesAsUTF8());
        out.v.insert(out.v.end(), nb, nb + len);
        for (int i = len; i < 64; ++i) out.v.push_back(0);
        out.v.insert(out.v.end(), payload.v.begin(), payload.v.end());
    };
    auto padTo = [](Bytes& b, size_t n) { while (b.v.size() < n) b.v.push_back(0); };

    Bytes file;
    Bytes instP; padTo(instP, 40);
    writeBlock(file, 0, 0, "EnvExs", instP);

    Bytes zP; padTo(zP, 108);
    zP.v[0] = 0x48; // not oneshot
    zP.v[1] = 60; zP.v[6] = 36; zP.v[7] = 84; zP.v[9] = 0; zP.v[10] = 127;
    // end=2000 at 16, start=0 at 20, group=0 at 88, sample=0 at 92
    zP.v[16] = 2000 & 0xff; zP.v[17] = (2000 >> 8) & 0xff;
    writeBlock(file, 1, 0, "zone0", zP);

    Bytes gP; padTo(gP, 80);
    gP.v[4] = 5; // exclusiveClass = 5
    writeBlock(file, 2, 0, "grp0", gP);

    Bytes sP; padTo(sP, 336);
    writeBlock(file, 3, 0, "tone.wav", sP);

    // Params chunk (marker 4): 4 old params: ENV1_ATK(0x52)=30, ENV1_DEC(0x54)=40, ENV1_SUS(0x51)=64, ENV1_REL(0x55)=63
    // Plus filter toggle(0x2c)=1, cutoff(0x1e)=500
    Bytes pP;
    const std::vector<std::pair<int, int>> oldParams {
        { 0x52, 30 }, { 0x54, 40 }, { 0x51, 64 }, { 0x55, 63 }, { 0x2c, 1 }, { 0x1e, 500 }
    };
    pP.u32((juce::uint32) oldParams.size());
    for (const auto& [id, _] : oldParams) pP.v.push_back((juce::uint8) id);
    for (const auto& [_, val] : oldParams) pP.i16((juce::int16) val);
    writeBlock(file, 4, 0, "params", pP);

    auto exsFile = t.dir.getChildFile("ExsEnv/test.exs");
    exsFile.replaceWithData(file.v.data(), file.v.size());

    FileInstrument inst;
    juce::String err;
    REQUIRE(loadFileInstrument(exsFile, FileInstrumentFormat::exs24, inst, err));
    REQUIRE(inst.zones.size() == 1);
    const auto& a = inst.zones[0].articulation;
    CHECK(a.exclusiveClass == 5);
    CHECK(a.ampEnv.specified);
    // EXS 4th-power curve: 10 * (63/127)^4 ~= 0.605s
    CHECK(a.ampEnv.releaseSec == Catch::Approx(0.605f).margin(0.03f));
    CHECK(a.ampEnv.sustainLevel == Catch::Approx(64.0f / 127.0f).margin(0.01f));
    CHECK(a.filterMode == FilterMode::LowPass);
    CHECK(a.filterCutoffHz == Catch::Approx(632.0f).margin(25.0f));
}

TEST_CASE("NKI K2 XML parses group AHDSR envelope and zone loop points", "[play][articulation][nki]")
{
    TestDirectory t;
    t.wave("NkiEnv/pad.wav", 220, 1, 4000);
    const juce::String xml =
        "<?xml version=\"1.0\"?>\n"
        "<K2_Container name=\"PadTest\" version=\"2.0\">\n"
        "<Programs><K2_Program name=\"Pad\">\n"
        "<Groups><K2_Group index=\"0\" name=\"Main\">\n"
        "<Parameters><V name=\"voiceGroup\" value=\"4\"/></Parameters>\n"
        "<IntModulators><K2_IntMod>\n"
        "<Targets><Target><V name=\"target\" value=\"volume\"/><V name=\"intensity\" value=\"1.0\"/></Target></Targets>\n"
        "<Envelope type=\"ahdsr\"><Parameters>\n"
        "<V name=\"attack\" value=\"25\"/><V name=\"hold\" value=\"10\"/>"
        "<V name=\"decay\" value=\"80\"/><V name=\"sustain\" value=\"0.65\"/>"
        "<V name=\"release\" value=\"140\"/>\n"
        "</Parameters></Envelope>\n"
        "</K2_IntMod></IntModulators>\n"
        "</K2_Group></Groups>\n"
        "<Zones><K2_Zone index=\"0\"><Parameters>\n"
        "<V name=\"groupIdx\" value=\"0\"/><V name=\"lowKey\" value=\"36\"/><V name=\"highKey\" value=\"84\"/>"
        "<V name=\"rootKey\" value=\"60\"/><V name=\"lowVelocity\" value=\"1\"/><V name=\"highVelocity\" value=\"127\"/>"
        "<V name=\"sampleStart\" value=\"0\"/><V name=\"sampleEnd\" value=\"4000\"/>\n"
        "</Parameters><Loops><Loop>\n"
        "<V name=\"loopStart\" value=\"500\"/><V name=\"loopLength\" value=\"2000\"/><V name=\"mode\" value=\"until_end\"/>\n"
        "</Loop></Loops><Sample><V name=\"file\" value=\"pad.wav\"/></Sample></K2_Zone></Zones>\n"
        "</K2_Program></Programs></K2_Container>\n";

    // Compress XML payload using JUCE's built-in deflate helper
    juce::MemoryOutputStream comp;
    {
        juce::GZIPCompressorOutputStream gz(comp, 6, false);
        gz.write(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    }
    Bytes file;
    file.u32(0x7fa89012u);
    while (file.v.size() < 16) file.v.push_back(0);
    const auto* cd = (const juce::uint8*) comp.getData();
    file.v.insert(file.v.end(), cd, cd + comp.getDataSize());
    auto nki = t.dir.getChildFile("NkiEnv/pad.nki");
    nki.replaceWithData(file.v.data(), file.v.size());

    FileInstrument inst;
    juce::String err;
    REQUIRE(loadFileInstrument(nki, FileInstrumentFormat::nki, inst, err));
    REQUIRE(inst.zones.size() == 1);
    const auto& z = inst.zones[0];
    CHECK(z.looping);
    CHECK(z.loopStart == 500);
    CHECK(z.loopEnd == 2500);
    CHECK(z.articulation.exclusiveClass == 4);
    CHECK(z.articulation.ampEnv.specified);
    CHECK(z.articulation.ampEnv.attackSec == Catch::Approx(0.025f).margin(0.002f));
    CHECK(z.articulation.ampEnv.decaySec == Catch::Approx(0.080f).margin(0.002f));
    CHECK(z.articulation.ampEnv.sustainLevel == Catch::Approx(0.65f).margin(0.01f));
    CHECK(z.articulation.ampEnv.releaseSec == Catch::Approx(0.140f).margin(0.002f));
}
