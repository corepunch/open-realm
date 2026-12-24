#!/bin/bash
# Import Warcraft III ISOs during PortMaster's first-run patcher.

TOOLDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GAMEDIR="$(dirname "$TOOLDIR")"
DATA="$GAMEDIR/gamefiles/warcraft-3"
STAGING="$GAMEDIR/gamefiles/.wc3import-staging"
ISOEXTRACT="$TOOLDIR/isoextract.${DEVICE_ARCH}"
SETUPREADER="$TOOLDIR/wc3setup.${DEVICE_ARCH}"
MARKER="$DATA/.portmaster-iso-import-v2"
ARCHIVES=(War3.mpq War3Local.mpq War3x.mpq War3xLocal.mpq War3Patch.mpq)

> "$GAMEDIR/patchlog.txt"
exec > >(tee -a "$GAMEDIR/patchlog.txt") 2>&1

fail() {
  rm -rf -- "$STAGING"
  echo "PATCH_FAIL_MSG:$1"
  echo "Patching process failed!"
  sleep 5
  exit 1
}

# The PortMaster UI may mask the child exit status. Publish success only after
# verification (also for the interrupted-cleanup path). Direct developer
# invocation needs no receipt.
confirm_import() {
  if [ -n "$PATCHER_RESULT" ]; then
    printf '%s\n' success > "$PATCHER_RESULT" || fail "Could not report verified import."
  fi
}

# Keep the marker while any verified disc could not be removed. Once cleanup
# is complete it must not suppress a later, deliberate restore of the same ISO.
cleanup_isos() {
  local removed=1
  for iso in "${ISOS[@]}"; do
    if ! rm -- "$iso"; then
      echo "Could not delete ${iso##*/}; remove it manually"
      removed=0
    fi
  done
  if [ "$removed" -eq 1 ]; then
    rm -f -- "$MARKER" || echo "Could not remove the completed import marker"
  fi
}

mkdir -p "$DATA" || fail "Could not create the Warcraft III data folder."
shopt -s nullglob nocaseglob
ISOS=("$GAMEDIR"/gamefiles/*.iso)
shopt -u nullglob nocaseglob
[ "${#ISOS[@]}" -gt 0 ] || fail "No ISO files found. Copy them into gamefiles/."
[ -x "$ISOEXTRACT" ] && [ -x "$SETUPREADER" ] || fail "The ISO importer tools are missing for ${DEVICE_ARCH}."

declare -a SIGNATURES=()
for iso in "${ISOS[@]}"; do
  stamp=$(stat -c '%s:%Y' "$iso" 2>/dev/null || stat -f '%z:%m' "$iso" 2>/dev/null) || fail "Could not identify ${iso##*/}."
  SIGNATURES+=("$iso:$stamp")
done

# Finish cleanup after a successful import interrupted during ISO deletion.
if [ -f "$MARKER" ] && [ -s "$DATA/War3.mpq" ]; then
  marker_matches=1
  for signature in "${SIGNATURES[@]}"; do
    grep -Fxq -- "$signature" "$MARKER" || marker_matches=0
  done
  old_count=$(grep -c '^' "$MARKER" || true)
  if [ "$marker_matches" -eq 1 ] && { [ "$old_count" -le 1 ] || [ -s "$DATA/War3x.mpq" ]; }; then
    for name in "${ARCHIVES[@]}" Setup.mpq; do
      if [ -e "$DATA/$name" ] && { [ ! -s "$DATA/$name" ] || ! "$SETUPREADER" verify "$DATA/$name"; }; then
        marker_matches=0
        break
      fi
    done
    if [ "$marker_matches" -eq 1 ]; then
      confirm_import
      cleanup_isos
      echo "Warcraft III data was already imported."
      exit 0
    fi
  fi
fi

rm -rf -- "$STAGING"
mkdir -p "$STAGING/archives" "$STAGING/movies" || fail "Could not create temporary import folders."
index=0

for iso in "${ISOS[@]}"; do
  index=$((index + 1))
  source="$STAGING/disc-$index"
  mkdir -p "$source" || fail "Could not create a temporary disc folder."
  recognized=0
  echo "Importing ${iso##*/}"

  rc=0
  "$ISOEXTRACT" extract-dir "$iso" Movies "$source/movies" || rc=$?
  if [ "$rc" -eq 0 ]; then
    for candidate in "$source"/movies/*; do
      [ -f "$candidate" ] || continue
      movie_name=${candidate##*/}
      case "$movie_name" in *.[mM][pP][qQ]) ;; *) continue ;; esac
      [ -e "$STAGING/movies/$movie_name" ] || mv -- "$candidate" "$STAGING/movies/$movie_name" || fail "Could not stage movie $movie_name."
    done
  elif [ "$rc" -ne 2 ]; then
    fail "Could not read Movies from ${iso##*/}."
  fi

  for name in "${ARCHIVES[@]}"; do
    target="$STAGING/archives/$name"
    duplicate=0
    if [ -s "$DATA/$name" ] || [ -s "$target" ]; then
      # An already installed loose-archive disc can still restore movies.
      # Verify its actual archive, not just its filename, before deleting it.
      target="$source/$name"
      duplicate=1
    fi
    rc=0
    "$ISOEXTRACT" extract-file "$iso" "$name" "$target" || rc=$?
    case "$rc" in
      0)
        if [ "$duplicate" -eq 1 ]; then
          "$SETUPREADER" verify "$target" || fail "$name on ${iso##*/} is not a valid archive."
          rm -- "$target" || fail "Could not release temporary archive $name."
        fi
        recognized=1 ;;
      2) ;;
      *) fail "Could not read $name from ${iso##*/}." ;;
    esac
  done

  rc=0
  "$ISOEXTRACT" extract-file "$iso" Setup.mpq "$source/Setup.mpq" || rc=$?
  if [ "$rc" -eq 0 ]; then
    keep_roc=0
    if "$SETUPREADER" maps "$source/Setup.mpq"; then
      recognized=1
      if [ ! -s "$DATA/Setup.mpq" ] && [ ! -s "$STAGING/Setup.mpq" ]; then keep_roc=1; fi
    fi
    missing_before_setup=()
    for name in "${ARCHIVES[@]}"; do
      [ -s "$STAGING/archives/$name" ] || missing_before_setup+=("$name")
    done
    "$SETUPREADER" extract "$source/Setup.mpq" "$STAGING/archives" || fail "Could not read embedded MPQs in ${iso##*/}."
    for name in "${missing_before_setup[@]}"; do
      [ -s "$STAGING/archives/$name" ] && recognized=1
    done
    if [ "$keep_roc" -eq 1 ]; then
      mv -- "$source/Setup.mpq" "$STAGING/Setup.mpq" || fail "Could not stage Reign of Chaos Setup.mpq."
    else
      rm -f -- "$source/Setup.mpq"
    fi
  elif [ "$rc" -ne 2 ]; then
    fail "Could not read Setup.mpq from ${iso##*/}."
  fi
  [ "$recognized" -eq 1 ] || fail "No new Warcraft III data found in ${iso##*/}. Check that the correct disc was supplied."
done

[ -s "$DATA/War3.mpq" ] || [ -s "$STAGING/archives/War3.mpq" ] || fail "War3.mpq is missing. Add the Reign of Chaos ISO."
if [ "${#ISOS[@]}" -gt 1 ] && [ ! -s "$DATA/War3x.mpq" ] && [ ! -s "$STAGING/archives/War3x.mpq" ]; then
  fail "Frozen Throne data was not recovered. Check its ISO and patchlog.txt."
fi
for candidate in "$STAGING"/archives/*.mpq; do
  [ -f "$candidate" ] || continue
  "$SETUPREADER" verify "$candidate" || fail "${candidate##*/} did not extract correctly."
done

for name in "${ARCHIVES[@]}" Setup.mpq; do
  candidate="$STAGING/archives/$name"
  [ "$name" = Setup.mpq ] && candidate="$STAGING/Setup.mpq"
  [ -s "$candidate" ] || continue
  if [ -e "$DATA/$name" ]; then
    echo "Preserving existing $name"
  else
    mv -n -- "$candidate" "$DATA/$name" || fail "Could not install $name."
  fi
done

mkdir -p "$DATA/Movies" || fail "Could not create the Movies folder."
for candidate in "$STAGING"/movies/*; do
  [ -f "$candidate" ] || continue
  movie_name=${candidate##*/}
  if [ ! -e "$DATA/Movies/$movie_name" ]; then
    mv -- "$candidate" "$DATA/Movies/$movie_name" || fail "Could not install movie $movie_name."
  fi
done

[ -s "$DATA/War3.mpq" ] && "$SETUPREADER" verify "$DATA/War3.mpq" || fail "War3.mpq did not install correctly. The ISO files were kept."
for name in "${ARCHIVES[@]}" Setup.mpq; do
  if [ -e "$DATA/$name" ] && { [ ! -s "$DATA/$name" ] || ! "$SETUPREADER" verify "$DATA/$name"; }; then
    fail "$name did not install correctly. The ISO files were kept."
  fi
done
printf '%s\n' "${SIGNATURES[@]}" > "$MARKER.part" || fail "Could not record the successful import."
mv -f -- "$MARKER.part" "$MARKER" || fail "Could not record the successful import."
rm -rf -- "$STAGING"
confirm_import
echo "Warcraft III import complete; deleting original ISO files."
cleanup_isos
echo "Warcraft III import finished."
