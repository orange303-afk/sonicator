#!/bin/sh
# Package existing Release artifacts. Does not install or publish anything.
set -eu
here="$(CDPATH='' cd -- "$(dirname "$0")" && pwd -P)"
repo="$(CDPATH='' cd -- "$here/../.." && pwd -P)"
build="${1:?Usage: build-pkg.sh BUILD_DIR OUTPUT_DIR [VARIANT]}"
output="${2:?Usage: build-pkg.sh BUILD_DIR OUTPUT_DIR [VARIANT]}"
variant="${3:-universal}"
# The universal release package is the default. A legacy variant serves the Intel Macs that
# cannot install it: one architecture and a system floor the build itself was produced against.
case "$variant" in
    universal)
        expected_archs="arm64,x86_64"
        host_archs="arm64,x86_64"
        require_runtime=0
        min_os="11.0"
        # ONNX Runtime is OFF by default until a model ships; require_runtime flips to 1 below
        # when the built binary actually links libonnxruntime.
        max_minos=""
        file_suffix="macOS-universal" ;;
    legacy-x86_64)
        expected_archs="x86_64"
        host_archs="x86_64"
        require_runtime=0
        min_os="10.15"
        max_minos="10.15"
        file_suffix="macOS-x86_64-10.15" ;;
    *)
        echo "Unknown variant: $variant" >&2
        exit 1 ;;
esac
test -d "$build" || { echo "Missing build directory: $build" >&2; exit 1; }
version="$(sed -n 's/^project(Sonicator VERSION \([0-9][0-9.]*\) .*/\1/p' "$repo/CMakeLists.txt")"
test -n "$version"
app="$build/Sonicator_artefacts/Release/SONICATOR.app"
vst3="$build/plugin/SonicatorPlugin_artefacts/Release/VST3/SONICATOR.vst3"
au="$build/plugin/SonicatorPlugin_artefacts/Release/AU/SONICATOR.component"
play_vst3="$build/play/SonicatorPlay_artefacts/Release/VST3/SONICATOR Play.vst3"
play_au="$build/play/SonicatorPlay_artefacts/Release/AU/SONICATOR Play.component"
if test "$variant" = universal; then
    if /usr/bin/otool -L "$app/Contents/MacOS/SONICATOR" | /usr/bin/grep -qi onnxruntime; then
        require_runtime=1
    else
        require_runtime=0
    fi
fi
for bundle in "$app" "$vst3" "$au" "$play_vst3" "$play_au"; do
    /bin/sh "$here/verify-bundle.sh" "$bundle" "$expected_archs" "$require_runtime" "$max_minos"
    actual="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$bundle/Contents/Info.plist")"
    test "$actual" = "$version" || { echo "Version mismatch: $bundle ($actual != $version)" >&2; exit 1; }
done
test -f "$vst3/Contents/Resources/moduleinfo.json"
test -f "$play_vst3/Contents/Resources/moduleinfo.json"
# ReaSonicator: the release always carries it, and the packaging run says so plainly when the build
# did not produce it, instead of shipping a package with a missing component.
reaper_dylib="$build/reasonicator/Release/reaper_reasonicator.dylib"
test -f "$reaper_dylib" || reaper_dylib="$build/reasonicator/reaper_reasonicator.dylib"
test -f "$reaper_dylib" || { echo "Missing build artifact: reaper_reasonicator.dylib (configure with -DSONICATOR_BUILD_REASONICATOR=ON and build the Reasonicator target)" >&2; exit 1; }
dylib_archs="$(/usr/bin/lipo -archs "$reaper_dylib" 2>/dev/null || echo '')"
for wanted in $(echo "$expected_archs" | /usr/bin/tr ',' ' '); do
    case " $dylib_archs " in
        *" $wanted "*) : ;;
        *) echo "ReaSonicator lacks the $wanted slice ($dylib_archs)" >&2; exit 1 ;;
    esac
done
available="$(df -Pk "$build" | awk 'NR==2 {print $4}')"
test "$available" -ge 8388608 || { echo 'Less than 8 GiB free; refusing to stage payloads' >&2; exit 1; }
# The module may resolve the ONNX runtime through the shared core. If it does, the runtime travels
# with it into UserPlugins: a Mac that never built SONICATOR has no other copy. If it does not, the
# package must not carry one.
reaper_onnx=''
if /usr/bin/otool -L "$reaper_dylib" | /usr/bin/grep -qi onnxruntime; then
    reaper_onnx="$(ls -d "$build"/onnxruntime-*-src/lib/libonnxruntime.dylib 2>/dev/null | /usr/bin/head -1)"
    test -n "$reaper_onnx" || { echo "ReaSonicator links ONNX Runtime but the build tree has no libonnxruntime.dylib" >&2; exit 1; }
    /usr/bin/lipo -archs "$reaper_onnx" | /usr/bin/grep -q x86_64 || { echo "libonnxruntime.dylib is not universal" >&2; exit 1; }
fi
if ! /usr/bin/otool -l "$reaper_dylib" | /usr/bin/grep -q -e '@loader_path'; then
    echo "ReaSonicator does not carry an @loader_path rpath; it cannot find a library beside itself" >&2
    exit 1
fi
if /usr/bin/otool -l "$reaper_dylib" | /usr/bin/grep -q -e '/Users/'; then
    echo "ReaSonicator carries a build-tree rpath" >&2
    exit 1
fi
stage="$(mktemp -d "${TMPDIR:-/tmp}/sonicator-pkg.XXXXXX")"
trap 'rm -rf "$stage"' EXIT HUP INT TERM
mkdir -p "$stage/packages" "$stage/resources"
cp "$here/README.txt" "$stage/resources/README.txt"
for component in app vst3 au play-vst3 play-au; do
    root="$stage/$component/root"
    scripts="$stage/$component/scripts"
    case "$component" in
        app) source="$app"; relative='Applications/SONICATOR.app' ;;
        vst3) source="$vst3"; relative='Library/Audio/Plug-Ins/VST3/SONICATOR.vst3' ;;
        au) source="$au"; relative='Library/Audio/Plug-Ins/Components/SONICATOR.component' ;;
        play-vst3) source="$play_vst3"; relative='Library/Audio/Plug-Ins/VST3/SONICATOR Play.vst3' ;;
        play-au) source="$play_au"; relative='Library/Audio/Plug-Ins/Components/SONICATOR Play.component' ;;
    esac
    target="$root/$relative"
    mkdir -p "$(dirname "$target")" "$scripts"
    /usr/bin/ditto --norsrc --noextattr "$source" "$target"
    # Each component is independently valid and carries its notices inside its own bundle.
    python3 "$repo/packaging/collect-licenses.py" "$build" "$target/Contents/Resources/Licenses"
    executable="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$target/Contents/Info.plist")"
    chmod 755 "$target/Contents/MacOS/$executable"
    # A build without ONNX Runtime carries no nested dylib; nothing to sign before the bundle.
    if test -f "$target/Contents/Frameworks/libonnxruntime.dylib"; then
        /usr/bin/codesign --force --sign - "$target/Contents/Frameworks/libonnxruntime.dylib"
    fi
    /usr/bin/codesign --force --sign - "$target"
    /bin/sh "$here/verify-bundle.sh" "$target" "$expected_archs" "$require_runtime" "$max_minos"
    cp "$here/postinstall" "$scripts/postinstall"
    printf '%s\n' "$component" > "$scripts/component"
    chmod 755 "$scripts/postinstall"
    /usr/bin/pkgbuild --analyze --root "$root" "$stage/$component.plist"
    # pkgbuild recognizes .app bundles for relocation, not JUCE's plugin BNDL payloads.
    if test "$component" = app; then
        # Recent pkgbuild releases omit the relocation key from the generated plist.
        /usr/libexec/PlistBuddy -c 'Set :0:BundleIsRelocatable false' "$stage/$component.plist" 2>/dev/null ||
            /usr/libexec/PlistBuddy -c 'Add :0:BundleIsRelocatable bool false' "$stage/$component.plist"
        /usr/libexec/PlistBuddy -c 'Set :0:BundleOverwriteAction upgrade' "$stage/$component.plist"
    fi
    /usr/bin/pkgbuild --root "$root" --component-plist "$stage/$component.plist" \
        --scripts "$scripts" --identifier "com.sonicator.installer.$component" \
        --version "$version" --install-location / --ownership recommended "$stage/packages/$component.pkg"
done
# ReaSonicator: a plain dylib cannot be built as a bundle component, and it belongs in REAPER's
# per-user folder, which a system installer may not write itself. The payload stays in a system
# folder and the component's postinstall hands it to the console user.
reaper_root="$stage/reaper/root/Library/Application Support/SONICATOR/REAPER"
mkdir -p "$reaper_root" "$stage/reaper/scripts"
/usr/bin/ditto --norsrc --noextattr "$reaper_dylib" "$reaper_root/reaper_reasonicator.dylib"
/bin/cp "$here/reaper-integration.sh" "$reaper_root/reaper-integration.sh"
/bin/cp "$here/reaper-README.txt" "$reaper_root/README.txt"
chmod 755 "$reaper_root/reaper-integration.sh"
/usr/bin/codesign --force --sign - "$reaper_root/reaper_reasonicator.dylib"
# A nested library is signed before the module that loads it, exactly like the app bundles.
if test -n "$reaper_onnx"; then
    /usr/bin/ditto --norsrc --noextattr "$reaper_onnx" "$reaper_root/libonnxruntime.dylib"
    /usr/bin/codesign --force --sign - "$reaper_root/libonnxruntime.dylib"
    /usr/bin/codesign --force --sign - "$reaper_root/reaper_reasonicator.dylib"
fi
/bin/sh "$here/reaper-integration.sh" --status --reaper-root /nonexistent > /dev/null
/bin/cp "$here/postinstall" "$stage/reaper/scripts/postinstall"
printf '%s\n' 'reaper' > "$stage/reaper/scripts/component"
chmod 755 "$stage/reaper/scripts/postinstall"
/usr/bin/pkgbuild --root "$stage/reaper/root" --scripts "$stage/reaper/scripts" \
    --identifier "com.sonicator.installer.reaper" --version "$version" \
    --install-location / --ownership recommended "$stage/packages/reaper.pkg"
mkdir -p "$stage/reaper-startup/scripts"
/bin/cp "$here/postinstall" "$stage/reaper-startup/scripts/postinstall"
printf '%s\n' 'reaper-startup' > "$stage/reaper-startup/scripts/component"
chmod 755 "$stage/reaper-startup/scripts/postinstall"
/usr/bin/pkgbuild --nopayload --scripts "$stage/reaper-startup/scripts" \
    --identifier "com.sonicator.installer.reaper-startup" --version "$version" \
    --install-location / "$stage/packages/reaper-startup.pkg"
sed -e "s/@VERSION@/$version/g" -e "s/@MIN_OS@/$min_os/g" -e "s/@HOST_ARCHS@/$host_archs/g" \
    "$here/Distribution.xml.in" > "$stage/Distribution.xml"
mkdir -p "$output"
result="$output/SONICATOR-$version-$file_suffix.pkg"
test ! -e "$result" || { echo "Refusing to overwrite $result" >&2; exit 1; }
/usr/bin/productbuild --distribution "$stage/Distribution.xml" --package-path "$stage/packages" \
    --resources "$stage/resources" "$result"
(cd "$output" && /usr/bin/shasum -a 256 "$(basename "$result")" > "$(basename "$result").sha256")
echo "Created unsigned installer: $result"
