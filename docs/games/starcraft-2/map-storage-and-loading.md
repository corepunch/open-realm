# Map Storage And Loading

## Archive Shape

StarCraft II maps are stored as MPQ archives. The public MPQ documentation by Ladislav Zezula is the best base reference for the archive container. It notes that MPQ user data is optional and commonly appears in StarCraft II custom maps.

Relevant StarCraft II extensions:

- `.SC2Map`: map archive.
- `.SC2Mod`: mod archive, used as a dependency/data package.
- `.SC2Archive`: asset/archive package.
- `.s2ma`: Battle.net/cache-style map archive name often seen for downloaded maps.
- `.SC2Components`: unarchived component-folder form saved by the Galaxy Editor.

SC2Mapster's component-folder guide describes `.SC2Map` and `.SC2Components` as archived versus unarchived forms of the same project. In practice, `.SC2Components` is the easiest format to inspect because files can be read directly without an MPQ tool.

## Component Folders

The Galaxy Editor can save maps as component folders:

1. Open a project in `SC2Edit`.
2. Use `File -> Save As`.
3. Choose `StarCraft II Component Folders (.SC2Components)`.

The editor still uses a `.SC2Map`-looking project name in some UI paths, but the output is a directory tree. Publishing to Battle.net requires an archived map/mod, so component-folder work usually ends by saving or packing the project back into `.SC2Map`/`.SC2Mod`.

## Runtime Data Overlay

Community modding notes describe StarCraft II XML loading as a layered process:

1. Base game XML is loaded from core archives such as `base.SC2Assets` or `patch.SC2Assets`.
2. Dependency mod archives are loaded.
3. Map-local XML is loaded.
4. Matching ordinary XML attributes are updated.
5. Array-like XML attributes are appended, which can surprise tools that expect replacement behavior.

The exact dependency resolver is client/editor owned, but parser work should expect map-local XML to override or extend catalog data rather than stand alone.

## Game Data Layout

The plain-text data layer commonly appears under:

- `Base.SC2Data/GameData/`
- locale folders such as `enUS.SC2Data/`
- `GameData.xml`, which can list catalog paths.
- `GameStrings.txt`, often used for localized map names/descriptions and other user-facing text.

SC2Mapster editor guides describe moving data-space files into `Base.SC2Data/GameData` and adding catalog paths to `GameData.xml`. They also note that display text is stored separately by locale, so tooling should not assume `enUS` is the only possible language folder.

## Downloaded Maps And Replays

`sc2reader` can load maps directly and can download/load the map associated with a replay. Its public docs say map parsing can extract minimap/icon images, localized name/author/description/website, map dimensions, camera bounds, tileset, player slot data, and team alliance/enemy data.

This is useful as a sanity check for future local parser work: if an OpenWarcraft3 parser extracts those same fields from the same `.SC2Map`, it is probably reading the archive and `MapInfo`/localization data correctly.

## Practical Takeaways

- Treat `.SC2Map` as an MPQ first, not as a bespoke monolithic binary.
- Keep archive-container parsing separate from map-file parsing.
- Support directory-backed `.SC2Components` early; it makes fixtures and debugging easier.
- Expect a mix of binary terrain files, XML catalogs, text localization files, and image assets.
- Keep dependency and catalog loading explicit. A map's XML may be meaningful only after base/mod catalogs have been loaded.


## Retail CASC storage and launch

Retail SC2 media uses a CASC storage, not a set of `Base.SC2Data` MPQ
containers. The supplied retail ISO was a 26G `STARCRAFTII` ISO with
`SC2Data/data/data.000` through `data.024`, hex `.idx` files, a separate
`SC2Data/indices` directory and `.build.info` at the ISO root. Keep that layout
separate from the older demo MPQs. Retail CASC access uses the explicit
`opensc2-casc` backend linked to CascLib; the MPQ backend remains for MPQ maps
and archive data.

For local read-only inspection or launch on macOS, mount the ISO read-only and
stage the small metadata paths CascLib probes with read/write open flags. Keep the
large data and index trees on the mounted volume:

```sh
export SC2_AUDIT_DIR="$(mktemp -d "${TMPDIR:-/tmp}/sc2-retail-audit.XXXXXX")"
export SC2_ISO='/path/to/StarCraft2.iso'
export SC2_MOUNT="$SC2_AUDIT_DIR/mount"
export SC2_STAGE="$SC2_AUDIT_DIR/storage"
mkdir -p "$SC2_MOUNT" "$SC2_STAGE/SC2Data"
hdiutil attach -readonly -nobrowse -mountpoint "$SC2_MOUNT" "$SC2_ISO"
cp "$SC2_MOUNT/.build.info" "$SC2_STAGE/.build.info"
cp -R "$SC2_MOUNT/SC2Data/config" "$SC2_STAGE/SC2Data/config"
ln -s "$SC2_MOUNT/SC2Data/data" "$SC2_STAGE/SC2Data/data"
ln -s "$SC2_MOUNT/SC2Data/indices" "$SC2_STAGE/SC2Data/indices"
ln -s "$SC2_MOUNT/SC2Data/ecache" "$SC2_STAGE/SC2Data/ecache"
```

The metadata copies live in the private staging directory; no writes go to the
ISO. Upstream CascLib `FileStream_OpenFile(..., 0)` requests read/write access
on macOS, so probing the original `.build.info` and config files on a read-only
CD image fails. Copying these small files lets CascLib read the full local
storage and index the large data segments through the read-only links.
`make run-sc2` accepts either an ISO or a CASC storage directory. For an ISO it
reuses an existing mount of that same image when available, otherwise mounts it
read-only, stages the small metadata files, links the large trees, then removes
its temporary stage on exit. For example:

```sh
make run-sc2 SC2_DATA=/Volumes/GAMES_128/StarCraft2.iso
```

The runtime dependency paths default to
`build/sc2-retail-casc-audit-tool/CascLib` and
`build/sc2-retail-casc-audit-tool/CascLib-build`. Override them with
`CASCLIB_SRC` and `CASCLIB_BUILD` when the pinned CascLib checkout or build is
stored elsewhere. The checkout must be at the pinned revision shown below;
`make run-sc2` builds `opensc2-casc` against that static library.

`tools/sc2_casc_tool.cpp` provides read-only `ls` and `cat` access, plus bounded
`export-mask` and `export-list` extraction from a staged CASC root. Build CascLib locally from the pinned upstream revision
`52f2edcfad3bf8ba5d88154ae6a1b79348fbe779` (no global install is needed), then
build the tool against its static library:

```sh
export CASCLIB_SRC="${CASCLIB_SRC:-build/sc2-retail-casc-audit-tool/CascLib}"
export CASCLIB_BUILD="${CASCLIB_BUILD:-build/sc2-retail-casc-audit-tool/CascLib-build}"
git clone https://github.com/ladislav-zezula/CascLib.git "$CASCLIB_SRC"
git -C "$CASCLIB_SRC" checkout 52f2edcfad3bf8ba5d88154ae6a1b79348fbe779
cmake -S "$CASCLIB_SRC" -B "$CASCLIB_BUILD" -DCASC_BUILD_STATIC_LIB=ON -DCASC_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build "$CASCLIB_BUILD"
clang++ -std=c++17 -O2 -I "$CASCLIB_SRC/src" -DCASCLIB_NO_AUTO_LINK_LIBRARY -DCASCLIB_NODEBUG \
  tools/sc2_casc_tool.cpp "$CASCLIB_BUILD/libcasc.a" -lz -o "$SC2_AUDIT_DIR/sc2_casc_tool"
"$SC2_AUDIT_DIR/sc2_casc_tool" "$SC2_STAGE" ls 'mods\liberty.sc2mod\base.sc2data\gamedata\*.xml'
"$SC2_AUDIT_DIR/sc2_casc_tool" "$SC2_STAGE" cat 'mods\liberty.sc2mod\base.sc2data\gamedata\unitdata.xml' > "$SC2_AUDIT_DIR/UnitData.xml"
"$SC2_AUDIT_DIR/sc2_casc_tool" "$SC2_STAGE" export-mask '*.galaxy' "$SC2_AUDIT_DIR/galaxy"
python3 tools/sc2_galaxy_map_audit.py \
  --maps-root "$SC2_AUDIT_DIR/galaxy" --galaxy-root "$SC2_AUDIT_DIR/galaxy" \
  --output "$SC2_AUDIT_DIR/galaxy-map-coverage.json"
python3 tools/sc2_casc_export.py --root "$SC2_STAGE" \
  --out "$SC2_AUDIT_DIR/catalog-data" \
  --casc-tool "$SC2_AUDIT_DIR/sc2_casc_tool" --mpqtool build/bin/mpqtool
python3 tools/sc2_casc_export.py --root "$SC2_STAGE" \
  --out "$SC2_AUDIT_DIR/all-profile-catalog-data" \
  --casc-tool "$SC2_AUDIT_DIR/sc2_casc_tool" --mpqtool build/bin/mpqtool \
  --include-expansion-profiles
build/bin/sc2map -data "$SC2_AUDIT_DIR/catalog-data/StarCraft2" \
  games/starcraft-2/share/Maps/TerranTest.SC2Components
```

Use the lowercase virtual paths returned by `ls`, including their backslash
separators; they are paths inside the CASC storage, not paths on the host
filesystem. `cat` writes bytes to standard output, so redirect extracted audit
inputs into a private temporary directory. CascLib can also read M3 model paths
from the same staged root. `export-list` accepts one `Assets\...m3` path per line, reads each file from the Liberty Base.SC2Assets CASC prefix, and tries the matching `.m3x` when the `.m3` is absent. It preserves the `Assets/` VFS path and returns nonzero for missing models or failed reads. The catalog exporter packages the five Base.SC2Data GameData
XML layers used by the engine's default Liberty profile. Use `--include-expansion-profiles` to add separate Swarm, Void, NovaStoryAssets, VoidPrologue, SwarmStoryUtil, and campaign-package Base.SC2Data layers for catalog audits; this does not change the engine's selected default profile. It does not export map archives or M3 assets. The output path must be new, and the script fails on
missing layers or file read/write errors. After the audit, unmount only the ISO
mounted for this work with `hdiutil detach "$SC2_MOUNT"`. When you no longer
need its audit inputs or the local CascLib build, remove only the unique
staging directory created above with `rm -rf -- "$SC2_AUDIT_DIR"`.

### Offline menu source findings

Core's `UI/Layout/Glue/ScreenBackgroundSC2.SC2Layout` selects
`Cutscenes/MainMenuSpace.SC2Cutscene` for the Planets scene. Its active
camera belongs to the `MainMenuSpace` actor. The model inherits its file
from the `UIGlue` parent in Core's `GameData/ModelData.xml`. Substituting
the actor ID into both `##id##` tokens selects Liberty's
`Assets\UI\Glues\MainMenuSpace\MainMenuSpace.m3`. This model contains the
Hyperion flyby and an embedded camera. The separate low-detail model omits
the ship. The [retail menu](readme.md#retail) reads the active light from
the same cutscene. The `GlueBackground` entry in `GameData/LightData.xml`
supplies the ambient color and the Key, Fill and Back lights. The key's
specular color and multipliers control the highlights on the ring material.
The camera, model and billboard emission rates share the looping `Stand`
timeline. The renderer evaluates the point billboards attached to the
Hyperion’s engine bones from the model’s v12 `PAR_` records. The v7 `LITE`
point lights illuminate the opaque hull using their animated intensity and
attenuation distances. They share the eight-light budget with the scene.
The additional `GLstand` tracks, spotlights, ribbons and area emitters remain
unsupported.

The rings use the first mesh UV set, a quarter-turn from the `LAYR` record
and a separately animated highlight layer. The shadow has its own mask
and material priority. The Hyperion uses different mesh UV sets for the
hull, engine mask and emission. For record fields and source identifiers
see the [M3 structure definitions](https://github.com/SC2Mapster/m3addon/blob/master/structures.xml)
and [layer source definitions](https://github.com/SC2Mapster/m3addon/blob/master/shared.py).
The local login layout references the installation’s standard button
border and text glow textures. Label halos use the resolved font style’s
`Glow` flag and `glowcolor` value.

The archive adapter and engine exchange `sfileFindData_t` records. Their
filename field has a fixed capacity because CascLib and the engine define
`MAX_PATH` differently on macOS.

### Retail model overlay

To reproduce the broad retail model overlay, first run
`make test-sc2-retail-unit-audit SC2_ROSTER_DATA=/path/to/retail-data`; it writes
the 203 resolved model paths to `build/tests/sc2-retail-model-paths.txt`. Export
those exact paths into a new output directory:

```sh
"$SC2_AUDIT_DIR/sc2_casc_tool" "$SC2_STAGE" export-list \
  build/tests/sc2-retail-model-paths.txt "$SC2_AUDIT_DIR/model-overlay"
```

The command reports the three unavailable M3 paths and exits nonzero while
retaining successfully exported files. The seven valid models without SEQS
remain valid inputs; they simply have no animation sequences. The focused
three-map model check also needs the neutral VespeneGeyser model, which is not
in the broad Unit/Hero manifest, so use the separate roster model overlay that
includes that resource when running `test-sc2-roster-models`.

## Retail producer and requirement audit

`tools/sc2_tech_tree_audit.py` reads the exported GameData catalogs and writes
producer/action rows, building rows, profile metadata, and a standalone HTML
viewer. It records Build, Train, WarpTrain, Morph, and Research actions, button
state, and the complete Use/Show requirement trees. Use and Show references are
also listed separately so the viewer can show which full conditions mention a
selected ID. A member of an AND/OR tree is not presented as sufficient by
itself. The report is catalog analysis; it does not claim that a command works
in the engine.

After running the `--include-expansion-profiles` catalog export above, use a
new output directory for each run:

```sh
python3 -B tools/sc2_tech_tree_audit.py \
  -data "$SC2_AUDIT_DIR/catalog-data/StarCraft2" \
  --mpqtool build/bin/mpqtool \
  --source-version '5.0.17.98310' \
  --liberty-only \
  --out-dir "$SC2_AUDIT_DIR/tech-tree-report"
```

Open `index.html` from that directory. The CSVs preserve one row per catalog
command; `producer-actions.csv` includes JSON-encoded complete requirement
trees and inverse references. `buildings.csv` contains the Liberty 5-layer
building roster, and `liberty-engine-building-roster.txt` is the stable input
for the optional engine building audit. `profiles.json` records exact roots
and profile notes. Liberty 5-layer uses the engine's configured five-root
order. Swarm and Void are separate exploratory layer sets; their selected
order is documented as analysis order only because this audit has not verified
their runtime dependency sequence against `DocumentInfo`. Do not read those
sets as runtime stacks or combine their rows with Liberty results. `--liberty-only`
omits these exploratory profiles and writes only Liberty MP and the configured
Liberty five-layer profile. Source version is an explicit label; if
`--source-version` is omitted, the report says the source version was not
provided instead of inferring one from catalog contents.

The audit resolves catalog references and common producer ability classes.
It does not infer a production relationship from an ability that has no
resolved output, a removed/absent button, or an unresolved requirement node.
Requirement nodes outside its understood node set remain marked
`UNINTERPRETED`; references that fail resolution remain `UNRESOLVED`. Upgrade
command-button requirements and indexed array overlays are parsed explicitly,
but no claim is made for behavior that requires runtime scenario logic.
