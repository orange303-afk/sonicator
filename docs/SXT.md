# Reason NN-XT (`.sxt`)

Sonicator reads Reason NN-XT sampler patches (`.sxt`, `FORM/PTCH` IFF container) read-only as `FileInstrument` assets (`core/reason/SxtProgram.{h,cpp}`, `core/reason/SxtInstrument.{h,cpp}`).

## Supported layout & resolution
- **Container & naming:** Validates `FORM/PTCH` boundaries and extracts the patch title from `DESC` (falling back to the filename).
- **Sample references (`FORM/REFS` → `REFE`):** Extracts multi-segment Reason path runs (`u32be count + segments`, keeping the shortest relative path) as well as length-prefixed UTF-8 strings and NUL-terminated ASCII fallback paths, preserving 0-based `REFE` indexing, `.rfl` ReFill identifiers, and relative sample paths.
- **External sample resolution:** Searches relative to the `.sxt` folder, Reason pack roots (`_samples/`, `Packs`), `Samples/`/`Audio/`, up to 5 ancestor folders, and a bounded recursive basename search (`depth <= 4`, `<= 20,000` files). Ambiguous basenames are refused explicitly rather than guessing.
- **Zone mapping:** Decodes real NN-XT binary `BODY` zone tables (`0xBC 0x02 0x02 0x00 0x00`, 241-byte records + `0xBC 0x04` sample-reference bindings: key range, velocity range, root key, single-key one-shot), plus structured `ZONE`/key-value `BODY` blocks, falling back to note-name splits / WAV `smpl` / chromatic drum keys only when `BODY` lacks a zone table.
- **Honest refusal:** Samples locked inside Reason `.rfl` ReFills are reported explicitly (`Sample is inside Reason ReFill: ...`).

## Corpus check (`D:\Samples`)
- `481 / 481` `.sxt` patches parsed with `bodyZonesDecoded == true` (3,784 zones).
- `477` loaded all samples, `3` loaded partially, `1` (`HOOK+SHOUT20.sxt`) failed cleanly due to ambiguous sample names across sibling packs.
