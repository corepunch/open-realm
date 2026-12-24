#!/bin/bash
# Import Warcraft III ISOs during PortMaster's first-run patcher.

TOOLDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GAMEDIR="$(dirname "$TOOLDIR")"
DATA="$GAMEDIR/gamefiles/warcraft-3"
STAGING="$GAMEDIR/gamefiles/.wc3import-staging"
ISOEXTRACT="$TOOLDIR/isoextract.${DEVICE_ARCH}"
SETUPREADER="$TOOLDIR/wc3setup.${DEVICE_ARCH}"
MARKER="$DATA/.portmaster-iso-import-v3" # never trust the old size/mtime-only marker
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

# Hash bytes, not the filename or timestamps. Both GNU/BusyBox and BSD tools
# can hash stdin without ambiguities from escaping unusual filenames.
sha_file() {
  local result digest rest
  if result=$(sha256sum < "$1" 2>/dev/null); then :
  elif result=$(shasum -a 256 < "$1" 2>/dev/null); then :
  else return 1
  fi
  read -r digest rest <<< "$result"
  [[ "$digest" =~ ^[0-9a-f]{64}$ ]] || return 1
  printf '%s' "$digest"
}

iso_signature() {
  local digest
  case "$1" in *$'\n'*|*$'\r'*) return 1 ;; esac
  digest=$(sha_file "$1") || return 1
  printf 'I %s %s' "$digest" "$1"
}

# A pending cleanup is authorized only by the exact installed bytes verified
# at the original import. Even replacing an MPQ with another valid MPQ must
# invalidate the old receipt. Any changed data falls back to full import.
installed_manifest() {
  local file name digest
  for file in "${ARCHIVES[@]/#/$DATA/}" "$DATA/Setup.mpq" "$DATA"/Movies/*.[mM][pP][qQ]; do
    [ -e "$file" ] || continue
    [ -f "$file" ] || return 1
    name=${file#"$DATA/"}
    case "$name" in *$'\n'*|*$'\r'*) return 1 ;; esac
    digest=$(sha_file "$file") || return 1
    printf 'D %s %s\n' "$digest" "$name"
  done
}

# Keep the marker while eligible discs remain after interrupted deletion.
# Retained/disagreeing discs are never entered into the marker at all.
cleanup_isos() {
  local removed=1 i disc signature
  for ((i=0; i<${#CLEANUP_ISOS[@]}; i++)); do
    disc=${CLEANUP_ISOS[i]}
    if ! signature=$(iso_signature "$disc") || [ "$signature" != "${CLEANUP_SIGNATURES[i]}" ]; then
      echo "Retaining ${disc##*/}: disc content changed or could not be verified before deletion."
      removed=0
    elif ! rm -- "$disc"; then
      echo "Could not delete ${disc##*/}; remove it manually"
      removed=0
    fi
  done
  if [ "$removed" -eq 1 ]; then
    rm -f -- "$MARKER" || echo "Could not remove the completed import marker"
  fi
}

# Preserve the first installed/staged payload, but do not delete the source
# disc if the discarded copy is different, even when both archives are valid.
stage_payload() {
  local candidate=$1 installed=$2 staged=$3 existing
  for existing in "$installed" "$staged"; do
    if [ -e "$existing" ] || [ -L "$existing" ]; then
      if ! cmp -s -- "$candidate" "$existing"; then
        keep_disc=1
        echo "Retaining ${iso##*/}: different ${installed#"$DATA/"}; preserving existing data."
      fi
      rm -- "$candidate" || fail "Could not release temporary ${candidate##*/}."
      return
    fi
  done
  mv -- "$candidate" "$staged" || fail "Could not stage ${candidate##*/}."
}

stage_archive() {
  local candidate=$1 name=$2
  "$SETUPREADER" verify "$candidate" || fail "$name on ${iso##*/} is not a valid archive."
  stage_payload "$candidate" "$DATA/$name" "$STAGING/archives/$name"
  recognized=1
}

mkdir -p "$DATA" || fail "Could not create the Warcraft III data folder."
shopt -s nullglob nocaseglob
ISOS=("$GAMEDIR"/gamefiles/*.iso)
shopt -u nullglob nocaseglob
[ "${#ISOS[@]}" -gt 0 ] || fail "No ISO files found. Copy them into gamefiles/."
[ -x "$ISOEXTRACT" ] && [ -x "$SETUPREADER" ] || fail "The ISO importer tools are missing for ${DEVICE_ARCH}."

declare -a SIGNATURES=() CLEANUP_ISOS=() CLEANUP_SIGNATURES=()
for iso in "${ISOS[@]}"; do
  signature=$(iso_signature "$iso") || signature=''
  SIGNATURES+=("$signature")
done

# Finish a verified import interrupted during ISO deletion. An old v2 marker,
# changed ISO, changed installed payload, or unavailable SHA256 simply causes
# a complete new comparison instead of authorizing deletion.
if [ -f "$MARKER" ] && [ -s "$DATA/War3.mpq" ]; then
  marker_matches=1
  for signature in "${SIGNATURES[@]}"; do
    [ -n "$signature" ] && grep -Fxq -- "$signature" "$MARKER" || marker_matches=0
  done
  old_count=$(grep -c '^I ' "$MARKER" || true)
  if [ "$marker_matches" -eq 1 ] && { [ "$old_count" -le 1 ] || [ -s "$DATA/War3x.mpq" ]; }; then
    for name in "${ARCHIVES[@]}" Setup.mpq; do
      if [ -e "$DATA/$name" ] && { [ ! -s "$DATA/$name" ] || ! "$SETUPREADER" verify "$DATA/$name"; }; then
        marker_matches=0
        break
      fi
    done
    if [ "$marker_matches" -eq 1 ]; then
      manifest=$(installed_manifest) || marker_matches=0
      if [ -z "$manifest" ] || [ "$manifest" != "$(grep '^D ' "$MARKER")" ]; then marker_matches=0; fi
    fi
    if [ "$marker_matches" -eq 1 ]; then
      CLEANUP_ISOS=("${ISOS[@]}")
      CLEANUP_SIGNATURES=("${SIGNATURES[@]}")
      confirm_import
      cleanup_isos
      echo "Warcraft III data was already imported."
      exit 0
    fi
  fi
fi

rm -rf -- "$STAGING"
mkdir -p "$STAGING/archives" "$STAGING/movies" || fail "Could not create temporary import folders."
for index in "${!ISOS[@]}"; do
  iso=${ISOS[index]}
  source="$STAGING/disc-$index"
  mkdir -p "$source" || fail "Could not create a temporary disc folder."
  recognized=0
  keep_disc=0
  if [ -z "${SIGNATURES[index]}" ]; then
    keep_disc=1
    echo "Retaining ${iso##*/}: could not establish SHA256 identity."
  fi
  echo "Importing ${iso##*/}"

  rc=0
  "$ISOEXTRACT" extract-dir "$iso" Movies "$source/movies" || rc=$?
  if [ "$rc" -eq 0 ]; then
    for candidate in "$source"/movies/*; do
      [ -f "$candidate" ] || continue
      movie_name=${candidate##*/}
      case "$movie_name" in *.[mM][pP][qQ]) ;; *) continue ;; esac
      stage_payload "$candidate" "$DATA/Movies/$movie_name" "$STAGING/movies/$movie_name"
    done
  elif [ "$rc" -ne 2 ]; then
    fail "Could not read Movies from ${iso##*/}."
  fi

  for name in "${ARCHIVES[@]}"; do
    target="$source/$name"
    rc=0
    "$ISOEXTRACT" extract-file "$iso" "$name" "$target" || rc=$?
    case "$rc" in
      0) stage_archive "$target" "$name" ;;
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
      keep_roc=1
    fi
    # Recover into a fresh per-disc folder; a shared output directory would
    # hide different duplicate inner MPQs behind wc3setup's existing-file guard.
    mkdir -p "$source/setup-archives" || fail "Could not create temporary archive folder."
    "$SETUPREADER" extract "$source/Setup.mpq" "$source/setup-archives" || fail "Could not read embedded MPQs in ${iso##*/}."
    for name in "${ARCHIVES[@]}"; do
      candidate="$source/setup-archives/$name"
      [ -f "$candidate" ] && stage_archive "$candidate" "$name"
    done
    if [ "$keep_roc" -eq 1 ]; then
      stage_payload "$source/Setup.mpq" "$DATA/Setup.mpq" "$STAGING/Setup.mpq"
    fi
  elif [ "$rc" -ne 2 ]; then
    fail "Could not read Setup.mpq from ${iso##*/}."
  fi
  [ "$recognized" -eq 1 ] || fail "No new Warcraft III data found in ${iso##*/}. Check that the correct disc was supplied."
  if [ "$keep_disc" -eq 0 ]; then
    CLEANUP_ISOS+=("$iso")
    CLEANUP_SIGNATURES+=("${SIGNATURES[index]}")
  else
    echo "Move retained ${iso##*/} out of gamefiles/ to avoid repeating the import."
  fi
  rm -rf -- "$source"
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
  if [ -e "$DATA/$name" ] || [ -L "$DATA/$name" ]; then
    cmp -s -- "$candidate" "$DATA/$name" || fail "$name changed during import; the ISO files were kept."
  else
    mv -n -- "$candidate" "$DATA/$name" || fail "Could not install $name."
    [ ! -e "$candidate" ] || cmp -s -- "$candidate" "$DATA/$name" || fail "$name changed during import; the ISO files were kept."
  fi
done

mkdir -p "$DATA/Movies" || fail "Could not create the Movies folder."
for candidate in "$STAGING"/movies/*; do
  [ -f "$candidate" ] || continue
  movie_name=${candidate##*/}
  if [ -e "$DATA/Movies/$movie_name" ] || [ -L "$DATA/Movies/$movie_name" ]; then
    cmp -s -- "$candidate" "$DATA/Movies/$movie_name" || fail "$movie_name changed during import; the ISO files were kept."
  else
    mv -n -- "$candidate" "$DATA/Movies/$movie_name" || fail "Could not install movie $movie_name."
    [ ! -e "$candidate" ] || cmp -s -- "$candidate" "$DATA/Movies/$movie_name" || fail "$movie_name changed during import; the ISO files were kept."
  fi
done

[ -s "$DATA/War3.mpq" ] && "$SETUPREADER" verify "$DATA/War3.mpq" || fail "War3.mpq did not install correctly. The ISO files were kept."
for name in "${ARCHIVES[@]}" Setup.mpq; do
  if [ -e "$DATA/$name" ] && { [ ! -s "$DATA/$name" ] || ! "$SETUPREADER" verify "$DATA/$name"; }; then
    fail "$name did not install correctly. The ISO files were kept."
  fi
done
if [ "${#CLEANUP_ISOS[@]}" -gt 0 ]; then
  if manifest=$(installed_manifest) && [ -n "$manifest" ]; then
    { printf '%s\n' "${CLEANUP_SIGNATURES[@]}"; printf '%s\n' "$manifest"; } > "$MARKER.part" || fail "Could not record the verified import."
    mv -f -- "$MARKER.part" "$MARKER" || fail "Could not record the verified import."
  else
    echo "Retaining ISO files: could not establish SHA256 identity of installed data."
    CLEANUP_ISOS=()
    CLEANUP_SIGNATURES=()
  fi
fi
if [ "${#CLEANUP_ISOS[@]}" -eq 0 ]; then
  rm -f -- "$MARKER" || fail "Could not remove the old cleanup marker."
fi
rm -rf -- "$STAGING"
confirm_import
echo "Warcraft III import complete; cleaning up verified ISO copies."
cleanup_isos
echo "Warcraft III import finished."
