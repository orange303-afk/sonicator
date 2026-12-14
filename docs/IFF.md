# Amiga IFF `8SVX` / `16SV`

Sonicator decodes Amiga IFF `8SVX` and `16SV` audio files (`core/iff/IffAudioFormat.{h,cpp}`) through JUCE's `AudioFormat` layer (`AudioPcm`).

## Supported features
- **Containers:** Big-endian EA IFF-85 `FORM/8SVX` (8-bit) and `FORM/16SV` (16-bit), for `.iff`, `.8svx`, `.16sv`, and `.svx` extensions as well as damaged extensions detected by content sniffing.
- **Codecs:** Uncompressed signed 8-bit PCM (`8SVX`), uncompressed big-endian signed 16-bit PCM (`16SV`), Fibonacci Delta compression (`sCompression == 1`), and Exponential Delta compression (`sCompression == 2`).
- **Channels & octaves:** Mono (`CHAN` 0/2/4 or omitted) and planar stereo (`CHAN == 6`, split into Left then Right planes). Multi-octave `VHDR` waveforms (`ctOctave > 1`) trim cleanly to the base octave (`oneShotHiSamples + repeatHiSamples`), and `repeatHiSamples > 0` populates loop bounds.
- **Validation:** `ContainerValidation` separates valid `8SVX`/`16SV` audio, truncated `VHDR`/`BODY` chunks (`invalid`), and non-audio `FORM` containers such as `ILBM` pictures (`unsupported`).

## Corpus check (`D:\Samples`)
- `18 / 18` `.iff` files (`8SVX` and `16SV`) validated and decoded (`808,930` frames, `0` rejections).
