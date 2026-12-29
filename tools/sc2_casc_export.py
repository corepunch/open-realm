#!/usr/bin/env python3
"""Export retail SC2 catalog XML layers from a staged CASC root to MPQ files."""
from __future__ import annotations

import argparse
import pathlib
import subprocess
import tempfile

ROOTS = [
    ('Mods/Core.SC2Mod/Base.SC2Data', 'mods\\core.sc2mod\\base.sc2data'),
    ('Mods/Liberty.SC2Mod/Base.SC2Data', 'mods\\liberty.sc2mod\\base.sc2data'),
    ('Mods/LibertyMulti.SC2Mod/Base.SC2Data', 'mods\\libertymulti.sc2mod\\base.sc2data'),
    ('Campaigns/LibertyStory.SC2Campaign/Base.SC2Data', 'campaigns\\libertystory.sc2campaign\\base.sc2data'),
    ('Campaigns/Liberty.SC2Campaign/Base.SC2Data', 'campaigns\\liberty.sc2campaign\\base.sc2data'),
]
EXPANSION_ROOTS = [
    ('Mods/Swarm.SC2Mod/Base.SC2Data', 'mods\\swarm.sc2mod\\base.sc2data'),
    ('Mods/SwarmMulti.SC2Mod/Base.SC2Data', 'mods\\swarmmulti.sc2mod\\base.sc2data'),
    ('Campaigns/SwarmStory.SC2Campaign/Base.SC2Data', 'campaigns\\swarmstory.sc2campaign\\base.sc2data'),
    ('Campaigns/SwarmStoryUtil.SC2Mod/Base.SC2Data', 'campaigns\\swarmstoryutil.sc2mod\\base.sc2data'),
    ('Campaigns/Swarm.SC2Campaign/Base.SC2Data', 'campaigns\\swarm.sc2campaign\\base.sc2data'),
    ('Mods/Void.SC2Mod/Base.SC2Data', 'mods\\void.sc2mod\\base.sc2data'),
    ('Mods/VoidMulti.SC2Mod/Base.SC2Data', 'mods\\voidmulti.sc2mod\\base.sc2data'),
    ('Mods/BalanceMulti.SC2Mod/Base.SC2Data', 'mods\\balancemulti.sc2mod\\base.sc2data'),
    ('Campaigns/VoidStory.SC2Campaign/Base.SC2Data', 'campaigns\\voidstory.sc2campaign\\base.sc2data'),
    ('Campaigns/Void.SC2Campaign/Base.SC2Data', 'campaigns\\void.sc2campaign\\base.sc2data'),
    ('Mods/VoidPrologue.SC2Mod/Base.SC2Data', 'mods\\voidprologue.sc2mod\\base.sc2data'),
    ('Mods/NovaStoryAssets.SC2Mod/Base.SC2Data', 'mods\\novastoryassets.sc2mod\\base.sc2data'),
]


def run(command: list[str]) -> None:
    subprocess.run(command, check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', required=True, type=pathlib.Path, help='staged retail CASC storage root')
    parser.add_argument('--out', required=True, type=pathlib.Path, help='new output directory; must not exist')
    parser.add_argument('--casc-tool', required=True, type=pathlib.Path, help='tools/sc2_casc_tool build')
    parser.add_argument('--mpqtool', default=pathlib.Path('build/bin/mpqtool'), type=pathlib.Path)
    parser.add_argument('--include-expansion-profiles', action='store_true',
                        help='also export separate Swarm, Void, and Nova Base.SC2Data layers')
    args = parser.parse_args()
    root = args.root.resolve()
    out = args.out.resolve()
    if out.exists():
        parser.error(f'output exists; choose a fresh path: {out}')
    if not root.is_dir():
        parser.error(f'CASC root is not a directory: {root}')
    out.mkdir(parents=True)

    with tempfile.TemporaryDirectory(prefix='sc2-casc-catalog-') as scratch:
        scratch_path = pathlib.Path(scratch)
        roots = ROOTS + (EXPANSION_ROOTS if args.include_expansion_profiles else [])
        for archive_path, virtual_prefix in roots:
            extracted = scratch_path / pathlib.Path(archive_path)
            extracted.mkdir(parents=True)
            run([str(args.casc_tool.resolve()), str(root), 'export', virtual_prefix, str(extracted)])
            archive = out / 'StarCraft2' / pathlib.Path(archive_path)
            archive.parent.mkdir(parents=True, exist_ok=True)
            pairs: list[str] = []
            for source in sorted((extracted / 'GameData').glob('*.xml')):
                pairs.extend((str(source), f'GameData/{source.name}'))
            if not pairs:
                parser.error(f'no GameData XMLs exported for required layer {archive_path}')
            run([str(args.mpqtool.resolve()), '-mpq', str(archive), 'pack', *pairs])
            print(f'{archive_path}: {len(pairs) // 2} catalog XML files')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
