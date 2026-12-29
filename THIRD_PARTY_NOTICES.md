# Third-party components

SONICATOR is distributed under the GNU Affero General Public License v3.0 or later; see
[LICENSE](LICENSE). The binary also contains the third-party code listed here. Each entry names the
version that is compiled into the build, how it is obtained, and where its licence text lives.

This file is an inventory for distribution, not legal advice. `docs/DEPENDENCIES.md` explains why each
component is present and what the project does not ship.

## Compiled into the application, the tests and the plugin

| Component | Version | Included as | Licence | Licence text |
|---|---|---|---|---|
| JUCE | 9.0.5 | FetchContent, static modules | AGPL-3.0-only or JUCE commercial | <https://github.com/juce-framework/JUCE/blob/9.0.5/LICENSE.md> |
| SQLite | 3.47.2 | `resources/sqlite/` amalgamation | Public domain | <https://sqlite.org/copyright.html> |
| libxmp | 4.6.2 | FetchContent, linked statically | LGPL-2.1-or-later | <https://github.com/libxmp/libxmp/blob/libxmp-4.6.2/docs/COPYING> |
| ONNX Runtime | 1.20.1 | NuGet package `Microsoft.ML.OnnxRuntime`, per-platform native libraries (macOS arm64 + x64 combined, Windows x64, Linux x64) | MIT | <https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime/1.20.1> (`LICENSE` in the package) |
| Manrope | 4 static faces (Regular, Medium, SemiBold, Bold) | Embedded in the binary as `resources/fonts/*.ttf` | SIL Open Font License 1.1 | [`resources/fonts/OFL.txt`](resources/fonts/OFL.txt) |
| zlib | system copy on macOS (1.2.12 in the SDK), fetched 1.3.1 on Windows | Linked by JUCE and by `core/sampler/FileInstrument.cpp` | Zlib | <https://zlib.net/zlib_license.html> |
| WavPack | 5.9.0 | FetchContent archive pinned by SHA256, linked statically | BSD-3-Clause | <https://github.com/dbry/WavPack/blob/5.9.0/COPYING> |
| libsamplerate | 0.2.2 | FetchContent archive pinned by SHA256, linked statically | BSD-2-Clause | <https://github.com/libsndfile/libsamplerate/blob/0.2.2/COPYING> |
| LAME | 3.100 | Pinned archive, encoder sources compiled into a static library | LGPL-2.1-or-later | <https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz> (`COPYING` in the archive) |
| Rubber Band Library | 3.3.0 | FetchContent archive pinned by SHA256, single-file amalgamation compiled into a static library for the plugin's offline Match renderer | GPL-2.0-or-later | <https://github.com/breakfastquay/rubberband/blob/v3.3.0/COPYING> |

### MPEG-4 audio and embedded tags

The static media reader uses Symphonia 0.5.5 (MPL-2.0, https://mozilla.org/MPL/2.0/),
Lofty 0.22.4 (MIT or Apache-2.0) and id3 1.16.3 (MIT). Cargo.lock pins the
dependencies. Source for Symphonia and the other crates is in the matching source
archive under dependencies/rust. See Rust-media.txt for individual notices.

### Manrope and the OFL

The interface font is embedded in the binary from `resources/fonts/`. The four faces are static
instances of Manrope whose name tables were unified so the family resolves by weight; the SIL Open
Font License permits that, the fonts are not sold on their own, and the licence text ships in
`resources/fonts/OFL.txt`.

### LAME and the LGPL

LAME is linked statically and is used only as the MP3 encoder: the pinned archive is compiled from
its `libmp3lame` encoder sources, without the mpglib decoder, the CLI frontend or any modification
to its source. Distribution keeps LAME's source and licence available and lets a recipient relink
the application against a modified LAME. The archive is fetched by the build and verified by SHA256.

### WavPack

```text
Copyright (c) 1998 - 2025 David Bryant
                          All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

    * Redistributions of source code must retain the above copyright notice,
      this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright notice,
      this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of the copyright holder nor the names of its
      contributors may be used to endorse or promote products derived from
      this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### libxmp and the LGPL

libxmp is linked statically. The project compiles it with depackers and the ProWizard loader disabled
(`LIBXMP_DISABLE_DEPACKERS`, `LIBXMP_DISABLE_PROWIZARD`) and does not
modify its source. Distribution therefore keeps libxmp's source and licence available, and anyone who
receives the binary may relink it against a modified libxmp. The libxmp sources are fetched from
<https://github.com/libxmp/libxmp> at tag `libxmp-4.6.2` by the build.

### Rubber Band and the GPL

Rubber Band 3.3.0 is compiled from the pinned archive
<https://github.com/breakfastquay/rubberband/archive/refs/tags/v3.3.0.tar.gz> (SHA256
`2bb837fe00932442ca90e185af8a468f7591df0c002b4a9e27a1bced1563ac84`) as the `single/RubberBandSingle.cpp`
amalgamation with the built-in FFT and resampler, no CLI, LADSPA, LV2, VAMP or JNI targets and no
system/homebrew copy. It is used only for the plugin's offline Match BPM / Match Scale renderer,
never on the audio thread. Its GPL-2.0-or-later licence is compatible with distributing this
AGPL-3.0-or-later project, and the full upstream source remains available at the URL above.

## Third-party code inside JUCE modules

The JUCE modules compiled by this project bundle the code below. Names, versions and licence identifiers
are taken from `JUCE.spdx.json` in the JUCE 9.0.5 sources.

| Component | Version | Licence |
|---|---|---|
| zlib | 1.3.2 | Zlib |
| HarfBuzz | 15.0.0 | MIT (Modern Variant) |
| SheenBidi | 2.9.0 | Apache-2.0 |
| LunaSVG | 3.5.0 | MIT |
| PlutoVG | 1.3.2 | MIT |
| libpng | 1.6.58 | libpng-2.0 |
| jpeglib | 10.0 | IJG |
| libwebp | 1.6.0 | BSD-3-Clause |
| Chromium `cubic_bezier` | pinned commit | BSD-3-Clause |
| FLAC | 1.5.0 | BSD-3-Clause |
| libogg | 1.3.6 | BSD-3-Clause |
| libvorbis | 1.3.7 | BSD-3-Clause |
| Opus / opusfile / libopusenc | 1.6.1 / 0.12 / 0.3 | BSD-3-Clause |
| VST3 SDK | 3.8.0 | MIT |
| AudioUnitSDK | 1.1.0 | Apache-2.0 |

Full per-file notices, including the copyright lines each licence requires, ship with the JUCE sources:
`JUCE.spdx.json` and the `LICENSE.md` files inside each module's source directory. A binary distribution
must keep those notices next to the binary.

## Development and test only (not in the shipped binary)

| Component | Version | Licence | Licence text |
|---|---|---|---|
| Catch2 | 3.7.1 | Boost Software License 1.0 | <https://github.com/catchorg/Catch2/blob/v3.7.1/LICENSE.txt> |

## Reference implementations

| Source | Used for | Licence |
|---|---|---|
| [VelociLoops](https://github.com/kunitoki/VelociLoops) | The DWOP predictive decoder in `core/rex/Rex2Decoder.cpp` is adapted from `src/velociloops.cpp` | The Unlicense (public-domain dedication) |
| [samplerdisc](https://github.com/bmxcode/samplerdisc) | E-mu Emulator X `.ebl` format documentation only (`docs/formats/emu-ebl.md`, `sample/emu_ebl.py`); the C++ decoder in `core/emu/` is an independent implementation, no code copied, linked or executed | MIT |
| Kurzweil «KurzFile» notes (Geoffrey Mayer) | Kurzweil K2000/K2500/K2600 `.krz` object layout, keymap entry methods and sample header fields, recorded in `docs/KURZWEIL_KRZ.md`; the reader in `core/kurzweil/` is an independent implementation, no code copied | Publicly circulated format notes |
| [acidcat «krz anatomy»](https://hed0rah.github.io/audio_files_anatomy/krz-anatomy.html) | Object framing, keymap methods, program segment table and the sample-period encoding; documentation only | Reference documentation |
| [SFZ format reference](https://sfzformat.com/opcodes/) | SFZ opcode names, value ranges and loop-mode semantics recorded in `docs/SFZ.md`; the reader in `core/sfz/` is an independent implementation, no code copied | Public format documentation |
| Creative VOC.TXT (reproduced in the libsndfile documentation) | Creative Voice File header, block types, block 8/9 layouts and compression numbers recorded in `docs/VOC.md`; the decoder in `core/voc/` is an independent implementation, no code copied | Public format documentation |
| [FFmpeg `libavcodec/adpcm.c`](https://github.com/FFmpeg/FFmpeg/blob/master/libavcodec/adpcm.c) | Reference for the Sound Blaster Pro ADPCM predictor/step rule (`adpcm_sbpro_expand_nibble`); the decoder in `core/voc/` was written independently from that description and is tested with hand-computed vectors, no code copied | LGPL-2.1-or-later (reference only) |
| FastTracker II XI instrument layout (XI.TXT / ModdingWiki) | Header offsets, 40-byte sample header and delta PCM encoding recorded in `docs/XI.md`; the reader in `core/tracker/` is an independent implementation, no code copied | Public format documentation |

No other source code was copied into this repository. Format specifications and public documentation were
used as references; they are not redistributed.

## Media and branding

All audio fixtures in `tests/fixtures/` are generated tones created for this project. The application
icon and wordmark in `resources/branding/` are original artwork by the project author.

## Category vocabulary

The Sound Design module ships the Universal Category System v8.2.1 category table
(`resources/ucs/ucs_v8.2.1.tsv`, generated into `core/ucs/UcsTable.inc`): 715 CatIDs across 82
categories, published as a public-domain initiative at <https://universalcategorysystem.com>. Only the
category, subcategory, CatID and short-form columns are included; explanations and synonyms are not.

## Training data

The shipped global model is built from public audio datasets and from contributed records. Every
dataset, its version, its licence and the attribution line the licence requires are listed in
[docs/DATA_CREDITS.md](docs/DATA_CREDITS.md); that file is generated from
`services/training/datasets/manifest.json`. No dataset audio is redistributed with this repository or
with the application: only feature statistics derived from it.
