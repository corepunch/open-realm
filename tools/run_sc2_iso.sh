#!/bin/sh
set -eu

if [ "$#" -lt 2 ]; then
    echo "usage: run_sc2_iso.sh <opensc2> <data-directory-or-image.iso> [game arguments...]" >&2
    exit 2
fi

binary=$1
input=$2
shift 2
hdiutil_cmd=${SC2_HDIUTIL:-hdiutil}
make_cmd=${SC2_MAKE:-make}
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
repo_root=$(CDPATH= cd -- "$script_dir/.." && pwd -P)
stage=
mount_dir=
owned_mount=0

cleanup() {
    status=$?
    trap - EXIT HUP INT TERM
    if [ "$owned_mount" -eq 1 ] && ! "$hdiutil_cmd" detach "$mount_dir" >/dev/null; then
        echo "could not detach SC2 ISO mount $mount_dir" >&2
        status=1
    fi
    if [ -n "$stage" ] && [ -d "$stage" ]; then rm -rf "$stage"; fi
    if [ "$owned_mount" -eq 1 ] && [ -d "$mount_dir" ]; then rmdir "$mount_dir" 2>/dev/null || status=1; fi
    exit "$status"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

is_casc_root() {
    [ -f "$1/.build.info" ] && [ -d "$1/SC2Data/data" ]
}

is_mpq_root() {
    [ -d "$1/Mods/Core.SC2Mod" ]
}

find_data_root() {
    if is_casc_root "$1" || is_mpq_root "$1"; then
        printf '%s\n' "$1"
    elif is_casc_root "$1/StarCraft II" || is_mpq_root "$1/StarCraft II"; then
        printf '%s\n' "$1/StarCraft II"
    else
        return 1
    fi
}

stage_casc_root() {
    source_root=$1
    if [ ! -d "$source_root/SC2Data/config" ] ||
       [ ! -d "$source_root/SC2Data/indices" ] ||
       [ ! -d "$source_root/SC2Data/ecache" ]; then
        echo "incomplete SC2 CASC storage at $source_root" >&2
        return 2
    fi
    stage=$(mktemp -d "${TMPDIR:-/tmp}/openwarcraft3-sc2-casc.XXXXXX")
    mkdir -p "$stage/SC2Data"
    cp "$source_root/.build.info" "$stage/.build.info"
    cp -R "$source_root/SC2Data/config" "$stage/SC2Data/config"
    chmod -R u+rwX "$stage/.build.info" "$stage/SC2Data/config"
    ln -s "$source_root/SC2Data/data" "$stage/SC2Data/data"
    ln -s "$source_root/SC2Data/indices" "$stage/SC2Data/indices"
    ln -s "$source_root/SC2Data/ecache" "$stage/SC2Data/ecache"
}

find_existing_mount() {
    image_path=$1
    info=$("$hdiutil_cmd" info -plist 2>/dev/null) || return 0
    printf '%s' "$info" | python3 -c '
import os, plistlib, sys
try:
    data = plistlib.loads(sys.stdin.buffer.read())
    wanted = os.path.realpath(sys.argv[1])
    for image in data.get("images", []):
        if os.path.realpath(image.get("image-path", "")) != wanted:
            continue
        for entity in image.get("system-entities", []):
            path = entity.get("mount-point")
            if not path:
                continue
            candidates = (path, os.path.join(path, "StarCraft II"))
            if any((os.path.isfile(os.path.join(root, ".build.info")) and
                    os.path.isdir(os.path.join(root, "SC2Data", "data"))) or
                   os.path.isdir(os.path.join(root, "Mods", "Core.SC2Mod"))
                   for root in candidates):
                print(path)
                raise SystemExit(0)
except (OSError, ValueError, TypeError):
    pass
' "$image_path"
}

if [ -d "$input" ]; then
    if is_casc_root "$input"; then
        data_root=$(CDPATH= cd -- "$input" && pwd -P)
    else
        exec "$binary" -data "$input" "$@"
    fi
else
    case "$input" in
        *.iso|*.ISO) ;;
        *) echo "SC2_DATA must be a directory or an ISO image: $input" >&2; exit 2 ;;
    esac
    if [ "$(uname -s)" != Darwin ]; then
        echo "ISO mounting for run-sc2 requires macOS hdiutil" >&2
        exit 2
    fi
    if [ ! -f "$input" ]; then
        echo "SC2 ISO not found: $input" >&2
        exit 2
    fi
    mount_dir=$(find_existing_mount "$input")
    if [ -z "$mount_dir" ]; then
        mount_dir=$(mktemp -d "${TMPDIR:-/tmp}/openwarcraft3-sc2.XXXXXX")
        if ! "$hdiutil_cmd" attach -readonly -nobrowse -mountpoint "$mount_dir" "$input" >/dev/null; then
            rmdir "$mount_dir" 2>/dev/null || true
            echo "could not mount SC2 ISO: $input" >&2
            exit 1
        fi
        owned_mount=1
    fi
    data_root=$(find_data_root "$mount_dir") || {
        echo "SC2 ISO does not contain retail game data: $input" >&2
        exit 1
    }
fi

if is_casc_root "$data_root"; then
    stage_casc_root "$data_root"
    "$make_cmd" -C "$repo_root" opensc2-casc
    case "$binary" in
        */*) binary_dir=${binary%/*} ;;
        *) binary_dir=. ;;
    esac
    casc_binary=${SC2_CASC_BINARY:-$binary_dir/opensc2-casc}
    if [ ! -x "$casc_binary" ]; then
        echo "CASC launcher binary not found or not executable: $casc_binary" >&2
        exit 127
    fi
    "$casc_binary" -data "$stage" "$@"
else
    "$binary" -data "$data_root" "$@"
fi
