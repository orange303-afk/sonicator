#!/bin/sh
# ReaSonicator: the macOS side of the extension's installation.
#
# The package carries the extension at /Library/Application Support/SONICATOR/REAPER and runs this
# script from the component's postinstall, where it runs as root: the copy therefore has to be made
# into the logged-in console user's own REAPER folder and handed back to that user. The same script
# runs by hand when the automatic step was skipped (no user logged in, or REAPER installed later).
#
#   --install          copy the extension into UserPlugins (leaves __startup.lua alone)
#   --with-startup     with --install, also append the marked auto-open block to __startup.lua
#   --install-startup  append only the marked auto-open block to __startup.lua
#   --remove-startup   remove only the marked auto-open block from __startup.lua
#   --uninstall        remove the copy and any startup block; the rest of the file stays
#   --status           report what is there; changes nothing
#
# Exit code 0 means "nothing went wrong", including "REAPER is not installed for this user".
set -eu

begin_marker='-- ReaSonicator startup begin'
end_marker='-- ReaSonicator startup end'
here="$(CDPATH='' cd -- "$(dirname "$0")" && pwd -P)"
action='--status'
with_startup=0
source_dylib=''
root_override=''
while test "$#" -gt 0; do
    case "$1" in
        --install|--uninstall|--install-startup|--remove-startup|--status) action="$1" ;;
        --with-startup) with_startup=1 ;;
        --source) shift; source_dylib="${1:?--source needs a path}" ;;
        --reaper-root) shift; root_override="${1:?--reaper-root needs a path}" ;;
        *) echo "Unknown argument: $1" >&2; exit 2 ;;
    esac
    shift
done
test -n "$source_dylib" || source_dylib="$here/reaper_reasonicator.dylib"

fail() { echo "ReaSonicator: $*" >&2; exit 1; }

# The package installs for the whole machine, so the REAPER folder belongs to whoever is logged in.
console_user() { /usr/bin/stat -f%Su /dev/console 2>/dev/null || echo root; }

reaper_root() {
    if test -n "$root_override"; then printf '%s\n' "$root_override"; return; fi
    user="$(console_user)"
    case "$user" in ''|root|loginwindow) return 1 ;; esac
    home="$(/usr/bin/dscl . -read "/Users/$user" NFSHomeDirectory 2>/dev/null | /usr/bin/sed 's/^NFSHomeDirectory: //')"
    test -n "$home" && test -d "$home" || return 1
    printf '%s\n' "$home/Library/Application Support/REAPER"
}

owner_user() { if test -n "$root_override"; then echo ''; else console_user; fi; }

hand_back() {
    user="$(owner_user)"
    case "$user" in ''|root|loginwindow) return 0 ;; esac
    /usr/sbin/chown "$user":staff "$@" 2>/dev/null || true
}

startup_block() {
    cat <<EOF
$begin_marker
-- Added by the SONICATOR installer: opens the browser when REAPER starts. Delete this block to stop
-- that and keep the rest of the file. The extension itself loads from UserPlugins on its own.
local function reasonicator_show_browser()
  local command = reaper.NamedCommandLookup("_REASONICATOR_SHOW")
  if command == 0 then command = reaper.NamedCommandLookup("_REASONICATOR_BROWSER") end
  if command ~= 0 then reaper.Main_OnCommand(command, 0) end
end
reaper.defer(reasonicator_show_browser)
$end_marker
EOF
}

append_startup_block() {
    root="$1"
    script="$root/Scripts/__startup.lua"
    if test -f "$script" && /usr/bin/grep -qF -e "$begin_marker" "$script"; then
        echo 'present'
        return 0
    fi
    /bin/mkdir -p "$root/Scripts" || fail "Cannot create $root/Scripts"
    # The user's own startup script is never rewritten from a copy: one backup of what was there
    # before the first change, and after that only the marked block is added or removed.
    if test -f "$script" && ! test -f "$script.bak"; then /bin/cp "$script" "$script.bak"; fi
    if test -f "$script"; then
        # A file that does not end with a newline would glue the marker onto the user's last line.
        if test -n "$(/usr/bin/tail -c 1 "$script" | /usr/bin/tr -d '\n')"; then printf '\n' >> "$script"; fi
    fi
    startup_block >> "$script" || fail 'Cannot write the startup block'
    hand_back "$root/Scripts" "$script" "$script.bak"
    echo 'added'
}

remove_startup_block() {
    root="$1"
    script="$root/Scripts/__startup.lua"
    if test -f "$script" && /usr/bin/grep -qF -e "$begin_marker" "$script"; then
        if ! /usr/bin/grep -qF -e "$end_marker" "$script"; then
            # A half-written block is left alone rather than guessed at.
            echo 'warning=startup-block-end-missing'
            return 1
        fi
        tmp="$script.reasonicator.tmp"
        /usr/bin/awk -v b="$begin_marker" -v e="$end_marker" '
            index($0, b) { skip = 1 }
            skip && index($0, e) { skip = 0; next }
            !skip { print }
        ' "$script" > "$tmp" && /bin/mv -f "$tmp" "$script" || fail 'Cannot rewrite the startup script'
        hand_back "$script"
        return 0
    fi
    return 1
}

install_extension() {
    root="$(reaper_root)" || { echo 'state=reaper-not-found user=none'; return 0; }
    if ! test -d "$root"; then echo "state=reaper-not-found root=$root"; return 0; fi
    test -f "$source_dylib" || fail "Extension file is missing: $source_dylib"
    userplugins="$root/UserPlugins"
    /bin/mkdir -p "$userplugins" || fail "Cannot create $userplugins"
    /bin/cp -f "$source_dylib" "$userplugins/reaper_reasonicator.dylib" || fail 'Cannot copy the extension'
    hand_back "$userplugins" "$userplugins/reaper_reasonicator.dylib"
    # The runtime the module resolves through @loader_path travels with it, because a Mac that never
    # built SONICATOR has no other copy. A runtime that already lives in UserPlugins belongs to
    # another extension: it is kept aside and restored on removal.
    installed='reaper_reasonicator.dylib'
    source_onnx="$(/usr/bin/dirname "$source_dylib")/libonnxruntime.dylib"
    if test -f "$source_onnx"; then
        onnx_dest="$userplugins/libonnxruntime.dylib"
        if test -f "$onnx_dest" && ! /usr/bin/cmp -s "$onnx_dest" "$source_onnx"; then
            if ! test -f "$onnx_dest.reasonicator-backup"; then
                /bin/mv "$onnx_dest" "$onnx_dest.reasonicator-backup" || fail 'Cannot keep the existing libonnxruntime.dylib'
                echo 'note=kept existing libonnxruntime.dylib as .reasonicator-backup'
            fi
        fi
        /bin/cp -f "$source_onnx" "$onnx_dest" || fail 'Cannot copy libonnxruntime.dylib'
        hand_back "$userplugins" "$onnx_dest"
        installed="$installed
libonnxruntime.dylib"
    fi
    # Exactly what this install put there, so removal never guesses.
    printf '%s\n' "$installed" > "$userplugins/.reasonicator-files"
    hand_back "$userplugins/.reasonicator-files"
    script="$root/Scripts/__startup.lua"
    if test "$with_startup" -eq 0; then
        block_state='skipped'
        if test -f "$script" && /usr/bin/grep -qF -e "$begin_marker" "$script"; then
            block_state='present'
        fi
        echo "state=installed block=$block_state root=$root"
        return 0
    fi
    block_state="$(append_startup_block "$root")"
    echo "state=installed block=$block_state root=$root"
}

install_startup() {
    root="$(reaper_root)" || { echo 'state=reaper-not-found user=none'; return 0; }
    if ! test -d "$root"; then echo "state=reaper-not-found root=$root"; return 0; fi
    block_state="$(append_startup_block "$root")"
    echo "state=startup block=$block_state root=$root"
}

remove_startup() {
    root="$(reaper_root)" || { echo 'state=reaper-not-found user=none'; return 0; }
    if ! test -d "$root"; then echo "state=reaper-not-found root=$root"; return 0; fi
    if remove_startup_block "$root"; then
        echo "state=removed block root=$root"
    else
        echo "state=not-installed root=$root"
    fi
}

uninstall_extension() {
    root="$(reaper_root)" || { echo 'state=reaper-not-found user=none'; return 0; }
    removed=''
    userplugins="$root/UserPlugins"
    manifest="$userplugins/.reasonicator-files"
    if test -f "$manifest"; then
        while IFS= read -r name; do
            case "$name" in ''|*/*|.*) continue ;; esac
            if test -f "$userplugins/$name"; then
                /bin/rm -f "$userplugins/$name" && removed="${removed:+$removed,}$name"
            fi
        done < "$manifest"
        /bin/rm -f "$manifest"
    elif test -f "$userplugins/reaper_reasonicator.dylib"; then
        # An install made by an older package has no manifest but is still ours.
        /bin/rm -f "$userplugins/reaper_reasonicator.dylib" && removed='reaper_reasonicator.dylib'
    fi
    if test -f "$userplugins/libonnxruntime.dylib.reasonicator-backup"; then
        /bin/mv -f "$userplugins/libonnxruntime.dylib.reasonicator-backup" \
            "$userplugins/libonnxruntime.dylib" && removed="${removed:+$removed,}restored-libonnxruntime"
    fi
    if remove_startup_block "$root"; then
        removed="${removed:+$removed,}block"
    fi
    if test -z "$removed"; then echo "state=not-installed root=$root"; return 0; fi
    echo "state=removed $removed root=$root"
}

show_status() {
    root="$(reaper_root)" || { echo 'state=not-found reaper=false dll=false block=false root=none'; return 0; }
    reaper=0; dll=0; block=0; onnx=0
    test -d "$root" && reaper=1
    test -f "$root/UserPlugins/reaper_reasonicator.dylib" && dll=1
    test -f "$root/UserPlugins/libonnxruntime.dylib" && onnx=1
    if test -f "$root/Scripts/__startup.lua" && /usr/bin/grep -qF -e "$begin_marker" "$root/Scripts/__startup.lua"; then block=1; fi
    echo "state=$reaper$dll$block reaper=$reaper dll=$dll onnx=$onnx block=$block root=$root"
}

case "$action" in
    --install) install_extension ;;
    --uninstall) uninstall_extension ;;
    --install-startup) install_startup ;;
    --remove-startup) remove_startup ;;
    --status) show_status ;;
esac
