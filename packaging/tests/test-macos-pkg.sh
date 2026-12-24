#!/bin/sh
# Inspect and exercise an actual PKG without installing over the owner's components.
set -eu
package="${1:?Usage: test-macos-pkg.sh INSTALLER.pkg [VARIANT]}"
variant="${2:-universal}"
case "$variant" in
    universal)
        expected_archs="arm64,x86_64"
        host_archs="arm64,x86_64"
        # Flipped to 1 below when the built binary actually links libonnxruntime.
        require_runtime=0
        min_os="11.0"
        max_minos="" ;;
    legacy-x86_64)
        expected_archs="x86_64"
        host_archs="x86_64"
        require_runtime=0
        min_os="10.15"
        max_minos="10.15" ;;
    *)
        echo "Unknown variant: $variant" >&2
        exit 1 ;;
esac
here="$(CDPATH='' cd -- "$(dirname "$0")" && pwd -P)"
temporary="$(mktemp -d "${TMPDIR:-/tmp}/sonicator-pkg-test.XXXXXX")"
trap 'rm -rf "$temporary"' EXIT HUP INT TERM
/usr/sbin/pkgutil --expand-full "$package" "$temporary/expanded"
python3 - "$temporary/expanded" "$min_os" "$host_archs" <<'PY'
import pathlib
import sys
import xml.etree.ElementTree as ET
root = pathlib.Path(sys.argv[1])
min_os = sys.argv[2]
host_archs = sys.argv[3]
distribution = ET.parse(root / "Distribution")
choices = {c.attrib["id"]: c for c in distribution.findall("choice")}
assert set(choices) == {"app", "vst3", "au", "play-vst3", "play-au", "reaper", "reaper-startup"}
for cid in ("app", "vst3", "au", "reaper"):
    assert choices[cid].attrib["start_selected"] == "true"
for cid in ("play-vst3", "play-au", "reaper-startup"):
    assert choices[cid].attrib["start_selected"] == "false"
# Keep reaper-startup a sibling of reaper: nesting it makes Apple Installer abort with an infinite
# loop between start_* attributes and mixed state, skipping reaper.pkg during CLI installs.
for line in distribution.findall("choices-outline/line"):
    assert len(line.findall("line")) == 0, f"Unexpected nested choice under {line.attrib.get('choice')}"
allowed = distribution.find("allowed-os-versions/os-version")
assert allowed is not None and allowed.attrib["min"] == min_os, allowed
options = distribution.find("options")
assert options is not None and options.attrib["hostArchitectures"] == host_archs, options
for component in ("app", "vst3", "au", "play-vst3", "play-au"):
    info = ET.parse(root / (component + ".pkg") / "PackageInfo")
    assert info.getroot().attrib["relocatable"] == "false"
    assert info.getroot().attrib["install-location"] == "/"
    assert len(info.findall("bundle")) == 1
    assert len(info.findall("relocate/bundle")) == 0
    assert (root / (component + ".pkg") / "Scripts/component").read_text().strip() == component
# ReaSonicator is a plain file plus a script, not a bundle: it carries no relocate entry and keeps
# the same fixed install location.
reaper_info = ET.parse(root / "reaper.pkg" / "PackageInfo")
assert reaper_info.getroot().attrib["install-location"] == "/"
assert len(reaper_info.findall("bundle")) == 0
assert (root / "reaper.pkg" / "Scripts/component").read_text().strip() == "reaper"
reaper_startup_info = ET.parse(root / "reaper-startup.pkg" / "PackageInfo")
assert reaper_startup_info.getroot().attrib["install-location"] == "/"
assert (root / "reaper-startup.pkg" / "Scripts/component").read_text().strip() == "reaper-startup"
PY
if test "$variant" = universal; then
    if /usr/bin/otool -L "$temporary/expanded/app.pkg/Payload/Applications/SONICATOR.app/Contents/MacOS/SONICATOR" | /usr/bin/grep -qi onnxruntime; then
        require_runtime=1
    fi
fi
for component in app vst3 au play-vst3 play-au; do
    root="$temporary/expanded/$component.pkg/Payload"
    scripts="$temporary/expanded/$component.pkg/Scripts"
    case "$component" in
        app) bundle="$root/Applications/SONICATOR.app" ;;
        vst3) bundle="$root/Library/Audio/Plug-Ins/VST3/SONICATOR.vst3" ;;
        au) bundle="$root/Library/Audio/Plug-Ins/Components/SONICATOR.component" ;;
        play-vst3) bundle="$root/Library/Audio/Plug-Ins/VST3/SONICATOR Play.vst3" ;;
        play-au) bundle="$root/Library/Audio/Plug-Ins/Components/SONICATOR Play.component" ;;
    esac
    # macOS /var is a symlink: pass the canonical volume path, as Installer does for /.
    root="$(CDPATH='' cd -- "$root" && pwd -P)"
    /bin/sh "$here/../macos/verify-bundle.sh" "$bundle" "$expected_archs" "$require_runtime" "$max_minos"
    /usr/bin/xattr -w com.apple.quarantine '0081;test;test;' "$bundle"
    /bin/sh "$scripts/postinstall" "$package" / "$root"
    if /usr/bin/xattr -r "$bundle" | grep -q com.apple.quarantine; then exit 1; fi
    /bin/sh "$scripts/postinstall" "$package" / "$root"
    /usr/bin/codesign --verify --deep --strict "$bundle"
    test -f "$bundle/Contents/Resources/Licenses/SONICATOR-AGPL.txt"
done
# ReaSonicator: the payload is a dylib and the integration script, and the packaged postinstall must
# run cleanly where REAPER is absent (it reports that state instead of failing the install).
reaper_payload="$temporary/expanded/reaper.pkg/Payload"
reaper_root="$reaper_payload/Library/Application Support/SONICATOR/REAPER"
test -f "$reaper_root/reaper_reasonicator.dylib"
test -f "$reaper_root/reaper-integration.sh"
test -f "$reaper_root/README.txt"
for wanted in $(echo "$expected_archs" | /usr/bin/tr ',' ' '); do
    /usr/bin/lipo -archs "$reaper_root/reaper_reasonicator.dylib" | /usr/bin/grep -qw "$wanted"
done
/usr/bin/codesign --verify --strict "$reaper_root/reaper_reasonicator.dylib"
# What ships must load where it is installed: a runtime it links travels beside it, and no rpath
# points back at the build tree.
if /usr/bin/otool -L "$reaper_root/reaper_reasonicator.dylib" | /usr/bin/grep -qi onnxruntime; then
    test -f "$reaper_root/libonnxruntime.dylib" || { echo 'ReaSonicator payload links a runtime it does not carry' >&2; exit 1; }
    /usr/bin/codesign --verify --strict "$reaper_root/libonnxruntime.dylib"
fi
/usr/bin/otool -l "$reaper_root/reaper_reasonicator.dylib" | /usr/bin/grep -q -e '@loader_path' \
    || { echo 'ReaSonicator payload lacks an @loader_path rpath' >&2; exit 1; }
if /usr/bin/otool -l "$reaper_root/reaper_reasonicator.dylib" | /usr/bin/grep -q -e '/Users/'; then
    echo 'ReaSonicator payload carries a build-tree rpath' >&2
    exit 1
fi
# The integration script resolves the console user's home independently of the
# staging volume. Redirect only the extracted copy to a disposable REAPER tree.
fixture="$temporary/reaper-fixture"
mv "$reaper_root/reaper-integration.sh" "$reaper_root/integration-under-test.sh"
cat > "$reaper_root/reaper-integration.sh" <<'SH'
#!/bin/sh
exec /bin/sh "$(dirname "$0")/integration-under-test.sh" "$@" --reaper-root "${fixture:?}"
SH
export fixture
postinstall="$temporary/expanded/reaper.pkg/Scripts/postinstall"
/bin/sh "$postinstall" "$package" / "$reaper_payload" | grep -q 'state=reaper-not-found'
mkdir -p "$fixture"
/bin/sh "$postinstall" "$package" / "$reaper_payload"
cmp "$reaper_root/reaper_reasonicator.dylib" "$fixture/UserPlugins/reaper_reasonicator.dylib"
echo 'PASS: product choices, fixed payload locations, architecture and signature checks, licences and packaged postinstall scripts'
