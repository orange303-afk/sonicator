#!/bin/sh
# Local check of ReaSonicator's integration script, on a throwaway REAPER root.
#
# Runs on any POSIX shell, including Git Bash on Windows, so the copy, the startup block and the
# removal can be verified without a Mac. It does not touch a real REAPER folder.
set -eu
here="$(CDPATH='' cd -- "$(dirname "$0")" && pwd -P)"
script="$here/../macos/reaper-integration.sh"
work="$(mktemp -d "${TMPDIR:-/tmp}/reasonicator-integration.XXXXXX")"
trap 'rm -rf "$work"' EXIT HUP INT TERM

fake="$work/reaper"
payload="$work/payload"
mkdir -p "$fake/Scripts" "$fake/UserPlugins" "$payload"
printf -- '-- the user own line\n' > "$fake/Scripts/__startup.lua"
# Another extension's runtime and module: neither may be touched.
printf 'other runtime\n' > "$fake/UserPlugins/libonnxruntime.dylib"
printf 'other module\n' > "$fake/UserPlugins/reaper_sws-x64.dylib"
# A stand-in for the module and its runtime; the script copies bytes, not code.
printf 'module\n' > "$payload/reaper_reasonicator.dylib"
printf 'runtime\n' > "$payload/libonnxruntime.dylib"

run() { /bin/sh "$script" "$@" --reaper-root "$fake" --source "$payload/reaper_reasonicator.dylib"; }

status="$(run --status)"
echo "status before: $status"
case "$status" in *dll=0*) : ;; *) echo 'expected nothing installed yet' >&2; exit 1 ;; esac

install_out="$(run --install)"
echo "install (default): $install_out"
test -f "$fake/UserPlugins/reaper_reasonicator.dylib"
test -f "$fake/UserPlugins/libonnxruntime.dylib"
grep -q '^runtime$' "$fake/UserPlugins/libonnxruntime.dylib" || { echo 'runtime not replaced' >&2; exit 1; }
test -f "$fake/UserPlugins/libonnxruntime.dylib.reasonicator-backup" || { echo 'foreign runtime not kept aside' >&2; exit 1; }
grep -q '^other runtime$' "$fake/UserPlugins/libonnxruntime.dylib.reasonicator-backup"
! grep -q -e 'ReaSonicator startup begin' "$fake/Scripts/__startup.lua" || { echo 'default install touched __startup.lua' >&2; exit 1; }
test ! -f "$fake/Scripts/__startup.lua.bak" || { echo 'default install created a backup' >&2; exit 1; }

startup_out="$(run --install --with-startup)"
echo "install --with-startup: $startup_out"
grep -q -e 'ReaSonicator startup begin' "$fake/Scripts/__startup.lua"
grep -q 'the user own line' "$fake/Scripts/__startup.lua"
test -f "$fake/Scripts/__startup.lua.bak"

again="$(run --install-startup)"
echo "install-startup again: $again"
test "$(grep -c -e 'ReaSonicator startup begin' "$fake/Scripts/__startup.lua")" -eq 1

remove_startup_out="$(run --remove-startup)"
echo "remove-startup: $remove_startup_out"
test -f "$fake/UserPlugins/reaper_reasonicator.dylib" || { echo 'remove-startup removed dylib' >&2; exit 1; }
! grep -q -e 'ReaSonicator startup begin' "$fake/Scripts/__startup.lua"
grep -q 'the user own line' "$fake/Scripts/__startup.lua"

startup2_out="$(run --install-startup)"
echo "install-startup: $startup2_out"
grep -q -e 'ReaSonicator startup begin' "$fake/Scripts/__startup.lua"

remove_out="$(run --uninstall)"
echo "uninstall: $remove_out"
test ! -f "$fake/UserPlugins/reaper_reasonicator.dylib" || { echo 'module left behind' >&2; exit 1; }
grep -q '^other runtime$' "$fake/UserPlugins/libonnxruntime.dylib" || { echo 'foreign runtime not restored' >&2; exit 1; }
test -f "$fake/UserPlugins/reaper_sws-x64.dylib" || { echo 'another extension was removed' >&2; exit 1; }
! grep -q -e 'ReaSonicator startup begin' "$fake/Scripts/__startup.lua"
grep -q 'the user own line' "$fake/Scripts/__startup.lua"
test ! -f "$fake/UserPlugins/.reasonicator-files" || { echo 'manifest left behind' >&2; exit 1; }

echo 'PASS: install, idempotency, foreign runtime kept aside and restored, safe uninstall'
