## Notes

OpenRealm is an open-source, Quake 2-style engine written in C that reimplements
the Warcraft III engine. It is not affiliated with or endorsed by Blizzard
Entertainment.

You must own Warcraft III and provide its game data. Copy original Reign of
Chaos ISO files and, optionally, the Frozen Throne ISO directly into
`ports/openrealmwc3/gamefiles/`. Launch the port to import them. Importing
takes several minutes and needs temporary free storage. The importer deletes
an ISO only after successful extraction and verification, and only if every
recognized archive/movie is installed or already identical. Discs containing
different copies of preserved existing data are retained and logged; keep
backups if you want to retain them.

Alternatively, place legally owned extracted 1.29 game data in
`ports/openrealmwc3/gamefiles/warcraft-3/`. This folder should contain
`War3.mpq`, `War3x.mpq`, `War3Local.mpq`, `War3xLocal.mpq`, and the
`Maps`, `CustomMapData`, and `Movies` folders.

Import diagnostics are written to `ports/openrealmwc3/patchlog.txt`; launch
diagnostics are in `log.txt`.

Thanks to Blizzard for Warcraft III, to the PortMaster team for bringing games
to handhelds, to CorePunch for starting the OpenRealm project and to everyone
contributing to and testing the PortMaster build.

Thanks to my wife for giving me time to contribute so much work to the OpenRealm
project.

Thanks to early testers of the portmaster version: Ganimoth, ddrsoul and DeadTed.

[OpenRealm source and project information](https://github.com/corepunch/open-realm)

## Controls

| Button | Action |
|--|--|
| Left stick | Pan the camera; hold **LB** to pan 5× faster. |
| **B**, tap | Select a unit or click the focused UI button; select a spell target while targeting. |
| **B**, hold | Paint-select units inside the white circle. Hold **RT** with A to add or **LT** with A to remove units. |
| **Y** | Contextual right-click: move, interact, attack, or issue the contextual order. In the radial menu, toggle autocast. |
| **A** | Cancel the current order or mode, or cancel the radial menu. |
| **X**, tap | Open the command radial. |
| **X**, hold | Confirm the focused radial command when released. |
| Left stick, radial open | Move the radial selection; press **B** to confirm or **A** to cancel. |
| **RT**, radial open | Show the next command or inventory page. |
| **RB**, tap | Select visible on-screen units that are not gathering resources. |
| **RB**, double-tap | Select all visible units on screen, including gatherers. |
| Right stick up/down | Zoom the camera in/out. |
| Right-stick click | Reset zoom to the game's default. |
| **LT** / **RT**, tap | Cycle backward/forward through selected-unit subgroups. |
| **LT + RT** | Keep only the focused subgroup selected. |
| **LB**, tap | Enter portrait navigation; use D-pad to choose a unit or friendly spell target. Tap **LB** again to leave. |
| D-pad up | Set rally points for producing buildings at the cursor. |
| D-pad left | Cycle through town halls. |
| D-pad down | Cycle through nearby groups of attacking units. |
| D-pad right | Jump to the latest alert location. |
| **RT + D-pad**, tap | Recall control group 1–4. |
| **RT + D-pad**, hold | Assign the selection to control group 1–4. |
| **Start + D-pad up/down** | Quick save / quick load. |
| **Select** | Escape/cancel; also skips many cinematics. |
| **Start** | Open the in-game main menu. |
| **LB + X**| Repeat last cast / repeat last building placement |
| **LB + Y** | Attack current cursor position |

The left stick pans the world under the centered cursor. In modal menus it
moves the pointer instead. Selection follows the game's ownership, visibility,
and selection-limit rules.

When the hover menu is open if there are more commands or hero items you can press RT to go to the next page and LT to go to previous.

Configuration and save data are stored in the port's `conf/` directory. Use
the in-game quick save/load controls or save menu.

Cheats
| **Start + Y** | Open/close console |
| **Start + B** | Cycle through cheats while console open |
| **Start + Hold B** | Apply cheat while console open and cheat selected|

## Compile

Build the aarch64 PortMaster package from the repository root. The script uses
Docker Buildx when Docker is installed, and falls back to Podman when Docker is
not installed. On x86 hosts, enable ARM64 emulation with the matching engine:

```sh
docker run --privileged --rm tonistiigi/binfmt --install arm64
dist-scripts/portmaster/build.sh
```

For Podman, use `podman run --privileged --rm tonistiigi/binfmt --install
arm64` instead.

The build uses Ubuntu 22.04, SDL2, GLES3, and bundled FFmpeg libraries. The
original Warcraft III game data is not included.

Internet play is an optional build feature and is disabled by default. To
prepare the pinned EOS C SDK `1.19.2.1-CL58105819` for Linux ARM64 and a
private `eos.cfg`, set the five `OPENREALM_EOS_*` product credential variables
in a trusted shell and run:

```sh
python3 dist-scripts/eos/prepare_release.py \
  --platform LinuxArm64 \
  --archive /path/to/the/official/EOS-SDK.zip \
  --output data/eos-portmaster
PORTMASTER_EOS_SDK_ROOT=data/eos-portmaster/SDK \
PORTMASTER_EOS_CONFIG_FILE=data/eos-portmaster/eos.cfg \
PORTMASTER_EOS=1 dist-scripts/portmaster/build.sh
```

The default SDK paths are `data/eos/SDK` and `data/eos/eos.cfg`; the example
uses a separate output directory and overrides them.
The SDK must include `Bin/libEOSSDK-LinuxArm64-Shipping.so` and
`ThirdPartyNotices/ThirdPartySoftwareNotice.txt`. The enabled package contains
the EOS runtime and player configuration, so keep the configuration private
and distribute the package only under the EOS Developer Agreement terms.

## About

- **Game:** Warcraft III: Reign of Chaos and The Frozen Throne
- **Original developer and publisher:** Blizzard Entertainment
- **OpenRealm WC3:** CorePunch and Sookyboo and other OpenRealm contributors.
- **Port / compatibility project:** [OpenRealm](https://github.com/corepunch/open-realm)
- **Project license:** MIT; see `licenses/open-realm-LICENSE.txt`
- **Game data:** Not included; provide data from a copy you legally own
