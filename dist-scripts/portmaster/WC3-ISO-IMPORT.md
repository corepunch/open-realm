# Original Warcraft III ISO import (PortMaster)

Place your original **Reign of Chaos** and, optionally, **The Frozen Throne**
`.iso` images directly in `openrealmwc3/gamefiles/` and launch OpenRealm
from PortMaster. `.ISO` is also accepted; names can contain spaces. Do **not**
create an `isos/` subdirectory.

The first launch may take time and needs free space for a temporary
`Setup.mpq` and the recovered game archives. Both discs can be imported
in one launch. Do not remove or rename an ISO during installation.
Existing extracted MPQs in `gamefiles/warcraft-3/` continue to work without
ISOs. With an ISO present, the launcher always runs the importer, including
when Reign of Chaos is already installed. This supports a later Frozen Throne
upgrade and movie re-import without replacing the installed archives.

The native importer copies the loose `Movies/` directory from the discs (the
classic movie payloads use `.mpq` filenames but are AVI media, not MPQ archives),
copies explicitly named game MPQs, then opens `Setup.mpq` if present. It recovers
named embedded game archives, including compressed entries supported by
OpenRealm's MPQ reader. For **anonymous**
embedded archives, it accepts only unencrypted, uncompressed, complete MPQs
that match multiple known paths inside the archive; it never guesses based on
file sizes or block order. Other installer contents are not extracted.

When an RoC installer includes `SetupDat/maps.lst` or
`SetupDat/Scenario.lst`, its `Setup.mpq` is kept for OpenRealm's in-game
map browser. The TFT `Setup.mpq` remains temporary. The game archives and movies
are installed in `gamefiles/warcraft-3/`, with movies under `Movies/` so
campaign playback can resolve them as loose files.

**An ISO is deleted automatically only after its recognized game archives and
movies are recovered or already present byte-for-byte, and the installed
archives verify.** Existing game files are never replaced. If a disc contains
a different copy of an installed or already staged archive or movie, the
importer still installs compatible new data (such as Frozen Throne) but retains
that ISO. The log identifies the conflicting file; move the retained disc out
of `gamefiles/` to avoid repeating the import. Keep your own backups.

If extraction, archive verification or installation fails, all ISOs are kept
and the launcher does not start the game. If deletion fails or SHA256 cannot
be computed, the disc is also kept; the verified game can still launch. The
pending-cleanup marker records SHA256 identities of each eligible disc and the
installed game archives/movies. A subsequent launch can finish cleanup only
if those exact bytes still match. Older size/mtime-only markers are ignored.

If you imported with an older launcher, copy your original ISOs back into
`gamefiles/` and relaunch to import the campaign movies.

If identification fails, see `openrealmwc3/log.txt`. An unrecognised retail
edition may need a newer fingerprint or separately supplied **legally owned**
installed-game MPQs. Neither the initial importer nor its synthetic tests
prove support for every original retail ISO layout. The original Blizzard
installer is never executed and no CD-key validation or DRM bypass is added.

Troubleshooting: Check `openrealmwc3/log.txt` after a failed import.
The installer never replaces existing game archives. To retry importing a
previously successful ISO, restore the ISO in `gamefiles/`. Remove a remaining
`gamefiles/warcraft-3/.portmaster-iso-import-v3` marker if you need to force a
full re-import after an interrupted cleanup.

### Developer checks (run on your machine)

After building `build/bin/isoextract` and `build/bin/wc3setup`, run the
synthetic fixtures with:

```sh
python3 tools/test_wc3setup_import.py build/bin/isoextract build/bin/wc3setup
```

These fixtures check recursive ISO extraction, missing members, map manifest
recognition, named and anonymous nested MPQ recovery, duplicate rejection,
and the shipped launcher with an already installed base, a later expansion,
repeat movie import, interrupted deletion, failed verification, different
valid duplicate archives/movies, altered same-size/timestamp ISO, changed
installed data, missing hash tools, mixed eligible/retained discs, a disc
changed during native extraction, and ordinary no-ISO launch. The launcher
fixtures exercise actual importer binaries with the PortMaster UI and game
executable stubbed. Then use the actual RoC and TFT discs on a PortMaster
device and verify that campaign/maps load. No retail disc content is bundled in the package or tests.
