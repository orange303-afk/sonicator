#!/usr/bin/env python3
"""Collect pinned dependency notices into a payload (packaging-time only)."""
import json
import subprocess
import pathlib
import shutil
import sys

repo = pathlib.Path(__file__).resolve().parents[1]
build, output = map(pathlib.Path, sys.argv[1:])
# The ONNX Runtime NuGet package is extracted into a versioned directory; the newest one is the
# runtime this build used. A build without the classifier never downloads it and ships no notice.
cache_file = build / "CMakeCache.txt"
onnx_disabled = (cache_file.is_file()
                 and "SONICATOR_ENABLE_ONNX:BOOL=OFF" in cache_file.read_text(encoding="utf-8", errors="ignore"))
onnx_sources = [] if onnx_disabled else sorted(build.glob("onnxruntime-*-src"))
onnx_source = onnx_sources[-1] if onnx_sources else None
files = {
    repo / "LICENSE": "SONICATOR-AGPL.txt",
    repo / "THIRD_PARTY_NOTICES.md": "THIRD_PARTY_NOTICES.md",
    repo / "docs/DATA_CREDITS.md": "DATA_CREDITS.md",
    repo / "resources/fonts/OFL.txt": "Manrope-OFL.txt",
    build / "lame-src/COPYING": "LAME-COPYING.txt",
    build / "_deps/libxmp-src/docs/COPYING": "libxmp-COPYING.txt",
    build / "_deps/libsamplerate-src/COPYING": "libsamplerate-COPYING.txt",
    build / "_deps/wavpack-src/COPYING": "WavPack-COPYING.txt",
    build / "_deps/rubberband-src/COPYING": "RubberBand-COPYING.txt",
    build / "_deps/juce-src/LICENSE.md": "JUCE/LICENSE.md",
    build / "_deps/juce-src/JUCE.spdx.json": "JUCE/JUCE.spdx.json",
}
if onnx_source is not None:
    files[onnx_source / "LICENSE"] = "ONNX-LICENSE.txt"
    files[onnx_source / "ThirdPartyNotices.txt"] = "ONNX-ThirdPartyNotices.txt"
# Include nested codec/SDK/graphics notices, preserving their source paths. Some licences
# (JPEG, FLAC etc.) live in headers/readmes, so retain those too, not just LICENSE files.
modules = build / "_deps/juce-src/modules"
for path in modules.rglob("*"):
    if path.is_file() and (path.name.lower().startswith(("license", "copying", "copyright", "readme"))
                           or path.suffix.lower() in {".h", ".hpp"}):
        files[path] = "JUCE/modules/" + path.relative_to(modules).as_posix()
zlib = build / "_deps/zlib-src/LICENSE"
if zlib.exists():
    files[zlib] = "zlib-LICENSE.txt"
for source in files:
    if not source.is_file():
        sys.exit(f"Missing licence material: {source}")
if output.exists():
    sys.exit(f"Licence destination already exists: {output}")
for source, name in files.items():
    destination = output / name
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)
# Keep crate notices together so that installer file lists stay stable.
metadata = json.loads(subprocess.check_output([
    "cargo", "metadata", "--locked", "--format-version", "1",
    "--manifest-path", str(repo / "core/media/Cargo.toml")
]))
notices = ["Rust media dependencies", "MPL-2.0 terms are at https://mozilla.org/MPL/2.0/"]
for crate in metadata["packages"]:
    if not crate["source"]:
        continue
    notices.append(f"{crate['name']} {crate['version']} ({crate['license']})")
    notices.append(", ".join(crate["authors"]))
    for notice in sorted(pathlib.Path(crate["manifest_path"]).parent.iterdir()):
        if notice.is_file() and notice.name.upper().startswith(("LICENSE", "LICENCE", "COPYING", "NOTICE")):
            notices.append(notice.read_text(encoding="utf-8", errors="replace"))
(output / "Rust-media.txt").write_text("\n\n".join(notices), encoding="utf-8")
(output / "SOURCE.txt").write_text(
    "SONICATOR is AGPL-3.0-or-later. Source: https://github.com/orange303-afk/sonicator\n"
    "Distribute the matching SONICATOR-<version>-sources.tar.gz alongside the installer.\n"
    "It includes the application and pinned dependency sources so recipients can rebuild\n"
    "and relink against modified LGPL libraries (LAME and libxmp). See SOURCE_BUILD.md\n"
    "inside that archive. No Developer ID approval or vendor key is required to rebuild.\n",
    encoding="utf-8")
print(f"Collected {len(files)} licence/notice files into {output}")
