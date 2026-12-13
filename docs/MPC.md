# Akai MPC formats (`.xpm`, `.pgm`, `.snd`)

Sonicator supports both modern XML Akai MPC programs and classic hardware MPC programs and sample files read-only.

## Supported Formats

### 1. Classic Akai MPC `.snd` samples (`AudioPcm`)
Decoded via `core/mpc/MpcSndAudioFormat.{h,cpp}` and registered in `FormatRegistry` alongside WAV/AIFF/CAF/VOC/EBL:
- **MPC2000 / MPC2000XL (`0x01 0x04`, 42-byte header):** mono and stereo interleaved signed 16-bit LE PCM, arbitrary sample rate (`4000–192000 Hz`), start/end and loop bounds.
- **MPC3000 (`0x01 0x02`, 38-byte header):** mono and stereo interleaved signed 16-bit LE PCM at `44100 Hz`.
- **MPC60 (`0x01 0x01`, 39-byte header):** mono packed 12-bit sample pairs (`2 samples per 3 bytes`) at `40000 Hz`, converted with the MPC2000XL firmware fixed-point decoder (`MPC60_12BIT_SAMPLE_DECODER`).
- **Honest refusal:** `ContainerValidation` inspects `.snd` files before decoding. Sun/NeXT `".snd"` containers and headerless raw DOS `.snd` files are never guessed and are indexed with `AssetCompatibility::unsupported`; truncated MPC `.snd` files are marked `AssetCompatibility::invalid`.

### 2. Classic Akai MPC `.pgm` programs (`FileInstrument`)
Parsed via `core/mpc/MpcProgram.{h,cpp}` and loaded via `core/mpc/MpcInstrument.{h,cpp}`:
- **MPC500 / MPC1000 / MPC2500 (`"MPC1000 PGM 1.00"` / `"MPC1000 PGM 1.01"`):** 10,756-byte (`0x2A04`) binary layout with 64 pads × 4 sample layers, velocity splits, cent tuning, mixer level/pan/filter attenuation, One-Shot vs Note-On trigger mode, and `0x2958` MIDI note-to-pad mapping (falling back to `0x2918` when blank).
- **MPC2000 / MPC2000XL (`0x07 0x04`):** `soundCount` 17-byte ASCII sample names, program name, 64 × 25-byte note parameters (notes `35–98`, 10-cent tuning, voice overlap Poly/Mono/Note-Off, Simultaneous and Velocity-Switch secondary notes), 64 × 6-byte pad mixers, and 64-byte pad-to-note map.
- **MPC3000 v3 (`0x07 0x00`):** 128 × 17-byte sample names, `0xA82` program name (`0xFF`/`0x00` terminated), `0xAC0` sound assignments (`64 × 24` bytes), `0x10C0` mixer screens (`64 × 4` bytes), and `0x11C0` pad note assignments.

### 3. Modern Akai MPC `.xpm` programs (`FileInstrument`)
Parsed via `core/mpc/MpcProgram.{h,cpp}`:
- **Supported `<Program>` types:** `Drum` (mapped via `<PadNoteMap>`, falling back to GM/MPC bank order `35 + N` when absent) and `Keygroup` (honouring `<KeygroupNumKeygroups>`, `<LowNote>`, `<HighNote>`, and Akai's 1-based `<RootNote>` where `61 → 60`).
- **Layer fields:** `<Active>`, `<SampleFile>` / `<SampleName>`, `<VelStart>`/`<VelEnd>`, `<Volume>`, `<Pan>`, `<Pitch>` / `<TuneCoarse>` + `<TuneFine>`, `<TriggerMode>` / `<OneShot>`, `<SliceStart>`/`<SliceEnd>` (fallback `<SampleStart>`/`<SampleEnd>`), and `<SliceLoop>`/`<SliceLoopStart>` / `<Loop>`/`<LoopStart>`/`<LoopEnd>`.
- **Large embedded blobs:** `<ProgramPads*>` JSON blocks are stripped before XML parsing so multi-megabyte `.xpm` programs parse quickly with minimal memory overhead.
- **Honest refusal:** non-sample `.xpm` programs (`Plugin`, `Clip`, `MIDI`, `CV`) and MPC 3 JSON/gzipped `.xpm` files report a clear diagnostic (`unsupported` for MPC 3 JSON/gzip containers).

## External Sample Resolution
Programs reference external `.wav`, `.snd`, `.aif`, `.aiff`, `.flac`, `.mp3`, or `.ogg` files (often without an extension in `<SampleName>` or classic 16-byte `.pgm` tables). `MpcInstrument` probes the program directory, `Samples/`/`Audio/` subfolders, up to 3 ancestor levels, and a bounded recursive search (`depth <= 4`, `<= 20,000` files). Multiple matching basenames are refused as explicit ambiguity errors rather than guessing.
