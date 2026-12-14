# Akai S5000 / S6000 (`.akp`)

Sonicator reads Akai S5000 / S6000 program files (`.akp`, `RIFF/APRG`) read-only as `FileInstrument` assets (`core/akai/AkpProgram.{h,cpp}`, `core/akai/AkpInstrument.{h,cpp}`).

## Supported layout & features
- **Header quirk handling:** Akai hardware frequently leaves the outer `RIFF` size field (`bytes 4..7`) as `0`; the parser validates `RIFF` + `APRG` and walks chunks safely to EOF without rejecting `riffSize == 0`.
- **Program & keygroup chunks:** Reads `prg `, `tune` (program coarse/fine tuning), and each `kgrp` container (`kloc` key low/high + keygroup tuning, and up to 4 `zone` velocity layers per keygroup with sample name, velocity range, coarse/fine tuning, pan, level attenuation, playback mode, and keyboard tracking).
- **Sample resolution & WAV metadata:** Resolves external `.wav`, `.aif`, `.aiff`, `.flac`, `.mp3`, `.ogg`, `.snd`, and `.caf` samples in the program folder, `Samples/`/`Audio/` subfolders, ancestors, and bounded recursive basename search (refusing ambiguous matches). Extracts unity note (`rootKey`), pitch fraction, and sample loops from WAV `smpl` chunks when playback mode allows looping.

## Corpus check (`D:\Samples`)
- `2,394 / 2,394` `.akp` programs parsed cleanly (`22,157` zones).
- On a 240-program decode sample (every 10th file): `233` loaded completely, `6` loaded partially, `1` (`ANAPOP.akp`) refused ambiguous sample names.
