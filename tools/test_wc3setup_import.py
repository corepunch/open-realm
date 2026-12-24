#!/usr/bin/env python3
"""Synthetic import regression fixtures (user-run, no retail data required).

Run the regression suite (also part of `make test`) with:
    python3 tools/test_wc3setup_import.py build/bin/isoextract build/bin/wc3setup
"""
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

FREE = 0xFFFFFFFF
EXISTS = 0x80000000
CRYPT = [0] * 0x500
seed = 0x100001
for i in range(0x100):
    for j in range(i, 0x500, 0x100):
        seed = (seed * 125 + 3) % 0x2AAAAB
        upper = (seed & 0xFFFF) << 16
        seed = (seed * 125 + 3) % 0x2AAAAB
        CRYPT[j] = upper | (seed & 0xFFFF)


def mpq_hash(name, kind):
    a, b = 0x7FED7FED, 0xEEEEEEEE
    for c in name.replace('/', '\\').upper().encode('ascii'):
        a = (CRYPT[kind * 256 + c] ^ ((a + b) & FREE)) & FREE
        b = (c + a + b + (b << 5) + 3) & FREE
    return a


def encrypt(data, key):
    # MPQ table encryption uses the *plaintext* to update the running seed.
    out = bytearray()
    seed = 0xEEEEEEEE
    for (plain,) in struct.iter_unpack('<I', data):
        seed = (seed + CRYPT[0x400 + (key & 255)]) & FREE
        out += struct.pack('<I', plain ^ ((key + seed) & FREE))
        key = (((~key << 21) + 0x11111111) | (key >> 11)) & FREE
        seed = (plain + seed + (seed << 5) + 3) & FREE
    return bytes(out)


def mpq(files):
    """Build small, valid, uncompressed classic MPQ with no (listfile)."""
    n_hashes = 1
    while n_hashes < max(8, len(files) * 2):
        n_hashes *= 2
    hashes = [(0, 0, 0, FREE) for _ in range(n_hashes)]
    blocks = []
    payloads = bytearray()
    for name, body in files:
        offset = 32 + len(payloads)
        payloads.extend(body)
        blocks.append((offset, len(body), len(body), EXISTS))
        slot = mpq_hash(name, 0) & (n_hashes - 1)
        while hashes[slot][3] != FREE:
            slot = (slot + 1) & (n_hashes - 1)
        hashes[slot] = (mpq_hash(name, 1), mpq_hash(name, 2), 0, len(blocks) - 1)
    hash_pos = 32 + len(payloads)
    block_pos = hash_pos + n_hashes * 16
    archive_size = block_pos + len(blocks) * 16
    header = struct.pack('<4sIIHHIIII', b'MPQ\x1a', 32, archive_size, 0, 0,
                         hash_pos, block_pos, n_hashes, len(blocks))
    hash_table = b''.join(struct.pack('<IIII', *v) for v in hashes)
    block_table = b''.join(struct.pack('<IIII', *v) for v in blocks)
    return (header + payloads + encrypt(hash_table, 0xC3AF3770)
            + encrypt(block_table, 0xEC83B3A3))


def iso_record(extent, size, name, is_dir=False):
    rec = bytearray(33 + len(name) + (len(name) % 2 == 0))
    rec[0] = len(rec)
    rec[2:10] = struct.pack('<I', extent) + struct.pack('>I', extent)
    rec[10:18] = struct.pack('<I', size) + struct.pack('>I', size)
    rec[25] = 2 if is_dir else 0
    rec[28:32] = struct.pack('<H', 1) + struct.pack('>H', 1)
    rec[32] = len(name)
    rec[33:33 + len(name)] = name
    return rec


def iso_with_nested_setup(payload, movie=None, member=b'SETUP.MPQ'):
    sectors = [bytearray(2048) for _ in range(24 + (len(payload) + 2047) // 2048)]
    pvd = sectors[16]
    pvd[0] = 1
    pvd[1:6] = b'CD001'
    pvd[6] = 1
    pvd[156:190] = iso_record(18, 2048, b'\x00', True)
    sectors[17][0] = 255
    sectors[17][1:6] = b'CD001'
    sectors[17][6] = 1
    root = (iso_record(18, 2048, b'\x00', True)
            + iso_record(18, 2048, b'\x01', True)
            + iso_record(19, 2048, b'DATA', True))
    setup_extent = 20
    if movie:
        root += iso_record(20, 2048, b'MOVIES', True)
        setup_extent = 21
        movie_extent = setup_extent + (len(payload) + 2047) // 2048
        sectors.extend(bytearray(2048) for _ in range((len(movie[1]) + 2047) // 2048))
    sectors[18][:len(root)] = root
    directory = (iso_record(19, 2048, b'\x00', True)
                 + iso_record(18, 2048, b'\x01', True)
                 + iso_record(setup_extent, len(payload), member + b';1'))
    sectors[19][:len(directory)] = directory
    if movie:
        movies = (iso_record(20, 2048, b'\x00', True)
                  + iso_record(18, 2048, b'\x01', True)
                  + iso_record(movie_extent, len(movie[1]), movie[0].upper().encode('ascii') + b';1'))
        sectors[20][:len(movies)] = movies
    image = bytearray(b''.join(sectors))
    setup_start = setup_extent * 2048
    image[setup_start:setup_start + len(payload)] = payload
    if movie:
        movie_start = movie_extent * 2048
        image[movie_start:movie_start + len(movie[1])] = movie[1]
    return bytes(image)


class TestImporter(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.iso_tool = str(pathlib.Path(sys.argv[1]).resolve())
        cls.setup_tool = str(pathlib.Path(sys.argv[2]).resolve())

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = pathlib.Path(self.temp.name)

    def invoke(self, tool, *args):
        return subprocess.run([tool, *map(str, args)], stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, text=True)

    @staticmethod
    def expansion():
        return mpq([
            ('Melee_V0\\Units\\UnitBalance.slk', b'x'),
            ('Custom_V0\\Units\\UnitBalance.slk', b'y'),
            ('Custom_V1\\Units\\UnitBalance.slk', b'z'),
        ])

    def test_iso_targeted_recursive_member_and_missing_member(self):
        data = mpq([('SetupDat\\maps.lst', b'dummy')])
        image = self.root / 'disc.iso'
        image.write_bytes(iso_with_nested_setup(data))
        output = self.root / 'stage' / 'Setup.mpq'
        proc = self.invoke(self.iso_tool, 'extract-file', image, 'setup.mpq', output)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(output.read_bytes(), data)
        proc = self.invoke(self.iso_tool, 'extract-file', image, 'War3x.mpq', output)
        self.assertEqual(proc.returncode, 2, proc.stderr)

    def test_iso_extracts_movies_directory_without_copying_other_disc_files(self):
        setup = mpq([('SetupDat\\maps.lst', b'dummy')])
        movie_bytes = b'RIFF classic movie payload'
        image = self.root / 'roc.iso'
        image.write_bytes(iso_with_nested_setup(setup, ('HumanEd.mpq', movie_bytes)))
        output = self.root / 'gamefiles' / 'Movies'
        proc = self.invoke(self.iso_tool, 'extract-dir', image, 'Movies', output)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual((output / 'HUMANED.MPQ').read_bytes(), movie_bytes)
        self.assertFalse((output / 'War3.mpq').exists())

        proc = self.invoke(self.iso_tool, 'extract-dir', image, 'Trailers', self.root / 'trailers')
        self.assertEqual(proc.returncode, 2, proc.stderr)

    def test_portmaster_reimport_restores_movies_with_existing_archives(self):
        data = self.root / 'gamefiles' / 'warcraft-3'
        data.mkdir(parents=True)
        installed = mpq([('installed.txt', b'preserve this archive')])
        (data / 'War3.mpq').write_bytes(installed)
        (data / 'War3x.mpq').write_bytes(installed)
        (data / '.portmaster-iso-import-v2').write_text('stale marker\n')
        setup = mpq([('War3x.mpq', self.expansion())])
        movie = b'RIFF classic movie payload'
        iso = data.parent / 'expansion.iso'
        iso.write_bytes(iso_with_nested_setup(setup, ('IntroX.mpq', movie)))
        package = self.root / 'package'
        tools = package / 'tools'
        tools.mkdir(parents=True)
        (tools / 'isoextract.test').symlink_to(self.iso_tool)
        (tools / 'wc3setup.test').symlink_to(self.setup_tool)
        (package / 'gamefiles').symlink_to(data.parent)
        patchscript = pathlib.Path(__file__).resolve().parents[1] / 'dist-scripts/portmaster/patchscript.sh'
        installed_script = tools / 'patchscript.sh'
        installed_script.write_text(patchscript.read_text())
        proc = subprocess.run(['bash', str(installed_script)], env={
            **__import__('os').environ, 'DEVICE_ARCH': 'test'
        }, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), movie)
        self.assertEqual((data / 'War3x.mpq').read_bytes(), installed)
        # The source contains a different valid embedded War3x, so restore
        # the missing movie but retain the disc rather than discard its data.
        self.assertTrue(iso.exists())

    def launcher_fixture(self):
        # Exercise the shipped launcher via a minimal PortMaster API stub.
        # Never route a test into a real handheld installation.
        if any(pathlib.Path(path).is_dir() for path in (
                '/opt/system/Tools/PortMaster', '/opt/tools/PortMaster')):
            self.skipTest('real PortMaster takes precedence over isolated XDG fixture')
        package = self.root / 'ports' / 'openrealmwc3'
        data = package / 'gamefiles' / 'warcraft-3'
        data.mkdir(parents=True)
        tools = package / 'tools'
        tools.mkdir()
        for name, tool in (('isoextract.test', self.iso_tool),
                           ('wc3setup.test', self.setup_tool)):
            shutil.copy2(tool, tools / name)
        scripts = pathlib.Path(__file__).resolve().parents[1] / 'dist-scripts/portmaster'
        shutil.copy2(scripts / 'patchscript.sh', tools / 'patchscript.sh')
        control = self.root / 'xdg' / 'PortMaster'
        (control / 'utils').mkdir(parents=True)
        (control / 'control.txt').write_text(
            'directory="${TEST_ROOT#/}"\nDEVICE_ARCH=test\nESUDO=env\nGPTOKEYB2=:\n'
            'get_controls() { :; }\npm_show_error() { echo "$*"; }\n'
            'pm_platform_helper() { :; }\npm_finish() { :; }\n')
        # Real patcher.txt sources its UI, executes the patch, then runs
        # pm_gptokeyb_finish. Its last status is NOT the import status.
        (control / 'utils' / 'patcher.txt').write_text(
            'echo patcher >> "$TEST_ROOT/events"\n'
            'bash "$PATCHER_FILE"\ncd "$controlfolder"\nreturn 0\n')
        engine = package / 'openwarcraft3.test'
        engine.write_text('#!/bin/bash\necho engine >> "$TEST_ROOT/events"\n')
        engine.chmod(0o755)
        env = dict(os.environ, XDG_DATA_HOME=str(control.parent),
                   TEST_ROOT=str(self.root))
        return scripts / 'openrealmwc3.sh', data, env

    def launch_fixture(self, launcher, env):
        return subprocess.run(['bash', str(launcher)], env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              text=True, timeout=30)

    def launch_events(self):
        events = self.root / 'events'
        return events.read_text().splitlines() if events.exists() else []

    def test_launcher_expands_installed_base(self):
        launcher, data, env = self.launcher_fixture()
        installed = mpq([('installed.txt', b'preserve this archive')])
        (data / 'War3.mpq').write_bytes(installed)
        expansion = self.expansion()
        iso = data.parent / 'Frozen Throne.ISO'
        iso.write_bytes(iso_with_nested_setup(mpq([('War3x.mpq', expansion)])))
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual((data / 'War3.mpq').read_bytes(), installed)
        self.assertEqual((data / 'War3x.mpq').read_bytes(), expansion)
        self.assertFalse(iso.exists())

    def test_launcher_reimports_movie_after_successful_cleanup(self):
        launcher, data, env = self.launcher_fixture()
        installed = mpq([('installed.txt', b'preserve this archive')])
        (data / 'War3.mpq').write_bytes(installed)
        (data / 'War3x.mpq').write_bytes(self.expansion())
        movie = b'RIFF synthetic classic movie payload'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]),
                                          ('IntroX.mpq', movie))
        iso = data.parent / 'expansion.iso'
        for _ in range(2):
            iso.write_bytes(iso_bytes)
            # Same path, size AND mtime: an actual restored ISO backup.
            os.utime(iso, (1700000000, 1700000000))
            proc = self.launch_fixture(launcher, env)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertEqual((data / 'War3.mpq').read_bytes(), installed)
            self.assertEqual((data / 'War3x.mpq').read_bytes(), self.expansion())
            self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), movie)
            self.assertFalse(iso.exists())
            (data / 'Movies' / 'INTROX.MPQ').unlink()
        self.assertEqual(self.launch_events(), ['patcher', 'engine'] * 2)

    def test_launcher_reimports_verified_loose_mpq_disc(self):
        launcher, data, env = self.launcher_fixture()
        installed = mpq([('installed.txt', b'preserve this archive')])
        (data / 'War3.mpq').write_bytes(installed)
        (data / 'War3x.mpq').write_bytes(self.expansion())
        movie = b'RIFF synthetic loose-disc movie payload'
        iso = data.parent / 'expansion.iso'
        iso.write_bytes(iso_with_nested_setup(self.expansion(), ('IntroX.mpq', movie),
                                              member=b'WAR3X.MPQ'))
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual((data / 'War3x.mpq').read_bytes(), self.expansion())
        self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), movie)
        self.assertFalse(iso.exists())

    def test_launcher_finishes_verified_interrupted_cleanup(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        iso = data.parent / 'expansion.iso'
        iso.write_bytes(iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())])))
        # Emulate an interrupted deletion without faking verification or
        # manufacturing a success marker. Real patchscript generates it.
        marker = data / '.portmaster-iso-import-v3'
        first = self.launch_fixture(launcher, self.keep_iso_for_retry(env, iso))
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertTrue(iso.exists())
        self.assertTrue(marker.exists())
        self.assertEqual((data / 'War3x.mpq').read_bytes(), self.expansion())
        # A previous success marker is not authority to delete the disc if
        # an installed archive was damaged since the successful import.
        original_iso = iso.read_bytes()
        (data / 'War3x.mpq').write_bytes(b'corrupt archive after interrupted cleanup')
        second = self.launch_fixture(launcher, env)
        self.assertNotEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertEqual(iso.read_bytes(), original_iso)
        self.assertTrue(marker.exists())
        self.assertEqual(self.launch_events(), ['patcher', 'engine', 'patcher'])
        (data / 'War3x.mpq').write_bytes(self.expansion())
        third = self.launch_fixture(launcher, env)
        self.assertEqual(third.returncode, 0, third.stdout + third.stderr)
        self.assertIn('data was already imported', third.stdout + third.stderr)
        self.assertFalse(iso.exists())
        self.assertFalse(marker.exists())
        self.assertEqual(self.launch_events(), ['patcher', 'engine', 'patcher', 'patcher', 'engine'])

    def test_launcher_failed_verification_preserves_disc_and_does_not_launch(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(b'corrupt, nonempty archive')
        iso = data.parent / 'expansion.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]))
        iso.write_bytes(iso_bytes)
        proc = self.launch_fixture(launcher, env)
        self.assertNotEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher'])
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertFalse((data / '.portmaster-iso-import-v3').exists())

    def test_launcher_cancelled_patcher_never_launches(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        iso = data.parent / 'expansion.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]))
        iso.write_bytes(iso_bytes)
        patcher = pathlib.Path(env['XDG_DATA_HOME']) / 'PortMaster' / 'utils' / 'patcher.txt'
        patcher.write_text('echo patcher >> "$TEST_ROOT/events"\nreturn 0\n')
        proc = self.launch_fixture(launcher, env)
        self.assertNotEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher'])
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertFalse(list(data.glob('.portmaster-iso-result.*')))

    def test_launcher_refuses_unverified_duplicate_archive(self):
        launcher, data, env = self.launcher_fixture()
        installed = mpq([('installed.txt', b'base')])
        (data / 'War3.mpq').write_bytes(installed)
        (data / 'War3x.mpq').write_bytes(installed)
        iso = data.parent / 'wrong-disc.iso'
        iso_bytes = iso_with_nested_setup(b'not an MPQ', member=b'WAR3X.MPQ')
        iso.write_bytes(iso_bytes)
        proc = self.launch_fixture(launcher, env)
        self.assertNotEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher'])
        self.assertEqual((data / 'War3.mpq').read_bytes(), installed)
        self.assertEqual((data / 'War3x.mpq').read_bytes(), installed)
        self.assertEqual(iso.read_bytes(), iso_bytes)

    def test_launcher_retains_distinct_loose_archive(self):
        launcher, data, env = self.launcher_fixture()
        base = mpq([('installed.txt', b'base')])
        current = mpq([('installed.txt', b'different expansion')])
        (data / 'War3.mpq').write_bytes(base)
        (data / 'War3x.mpq').write_bytes(current)
        iso = data.parent / 'distinct-expansion.iso'
        iso_bytes = iso_with_nested_setup(self.expansion(), member=b'WAR3X.MPQ')
        iso.write_bytes(iso_bytes)
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual((data / 'War3x.mpq').read_bytes(), current)
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertIn('Retaining', proc.stdout + proc.stderr)

    def test_launcher_retains_distinct_embedded_base_and_installs_expansion(self):
        launcher, data, env = self.launcher_fixture()
        base = mpq([('installed.txt', b'original installed base')])
        other = mpq([('installed.txt', b'distinct disc base')])
        (data / 'War3.mpq').write_bytes(base)
        iso = data.parent / 'expansion-with-base.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3.mpq', other),
                                              ('War3x.mpq', self.expansion())]))
        iso.write_bytes(iso_bytes)
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual((data / 'War3.mpq').read_bytes(), base)
        self.assertEqual((data / 'War3x.mpq').read_bytes(), self.expansion())
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertIn('Retaining', proc.stdout + proc.stderr)

    def test_launcher_retains_distinct_movie(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        (data / 'War3x.mpq').write_bytes(self.expansion())
        (data / 'Movies').mkdir()
        movie = data / 'Movies' / 'INTROX.MPQ'
        movie.write_bytes(b'RIFF existing movie')
        iso = data.parent / 'movie.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]),
                                          ('IntroX.mpq', b'RIFF distinct movie'))
        iso.write_bytes(iso_bytes)
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual(movie.read_bytes(), b'RIFF existing movie')
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertIn('Retaining', proc.stdout + proc.stderr)

    def keep_iso_for_retry(self, env, iso):
        commands = self.root / 'commands'
        commands.mkdir()
        rm = commands / 'rm'
        rm.write_text('#!/bin/bash\nif [ "$#" -eq 2 ] && [ "$1" = -- ] && '
                      '[ "$2" = "$KEEP_ISO" ]; then exit 1; fi\nexec /bin/rm "$@"\n')
        rm.chmod(0o755)
        return dict(env, PATH=str(commands) + ':' + env['PATH'], KEEP_ISO=str(iso))

    def test_launcher_does_not_delete_changed_iso_with_same_size_and_mtime(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        setup = mpq([('War3x.mpq', self.expansion())])
        iso = data.parent / 'expansion.iso'
        original = iso_with_nested_setup(setup, ('IntroX.mpq', b'RIFF old movie'))
        changed = iso_with_nested_setup(setup, ('IntroX.mpq', b'RIFF new movie'))
        self.assertNotEqual(original, changed)
        self.assertEqual(len(original), len(changed))
        iso.write_bytes(original)
        os.utime(iso, (1700000000, 1700000000))
        first = self.launch_fixture(launcher, self.keep_iso_for_retry(env, iso))
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertTrue(iso.exists())
        self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), b'RIFF old movie')
        iso.write_bytes(changed)
        os.utime(iso, (1700000000, 1700000000))
        second = self.launch_fixture(launcher, env)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertNotIn('data was already imported', second.stdout + second.stderr)
        self.assertEqual(iso.read_bytes(), changed)
        self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), b'RIFF old movie')
        self.assertEqual(self.launch_events(), ['patcher', 'engine'] * 2)

    def test_launcher_does_not_delete_pending_iso_after_valid_archive_replacement(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        iso = data.parent / 'expansion.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]))
        iso.write_bytes(iso_bytes)
        first = self.launch_fixture(launcher, self.keep_iso_for_retry(env, iso))
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertTrue(iso.exists())
        different = mpq([('installed.txt', b'valid but distinct archive')])
        (data / 'War3x.mpq').write_bytes(different)
        second = self.launch_fixture(launcher, env)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertNotIn('data was already imported', second.stdout + second.stderr)
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertEqual((data / 'War3x.mpq').read_bytes(), different)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'] * 2)

    def test_launcher_retains_disc_without_available_hash(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        iso = data.parent / 'expansion.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]))
        iso.write_bytes(iso_bytes)
        commands = self.root / 'commands'
        commands.mkdir()
        for name in ('sha256sum', 'shasum'):
            tool = commands / name
            tool.write_text('#!/bin/bash\nexit 1\n')
            tool.chmod(0o755)
        proc = self.launch_fixture(launcher, dict(env, PATH=str(commands) + ':' + env['PATH']))
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual((data / 'War3x.mpq').read_bytes(), self.expansion())
        self.assertEqual(iso.read_bytes(), iso_bytes)
        self.assertFalse((data / '.portmaster-iso-import-v3').exists())

    def test_launcher_cleans_only_content_matching_discs_in_mixed_import(self):
        launcher, data, env = self.launcher_fixture()
        base = mpq([('installed.txt', b'base')])
        (data / 'War3.mpq').write_bytes(base)
        (data / 'War3x.mpq').write_bytes(self.expansion())
        exact = data.parent / 'a-exact.iso'
        exact_bytes = iso_with_nested_setup(self.expansion(), member=b'WAR3X.MPQ')
        exact.write_bytes(exact_bytes)
        different = data.parent / 'b-different.iso'
        other = mpq([('installed.txt', b'different base')])
        different_bytes = iso_with_nested_setup(other, member=b'WAR3.MPQ')
        different.write_bytes(different_bytes)
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertFalse(exact.exists())
        self.assertEqual(different.read_bytes(), different_bytes)
        self.assertEqual((data / 'War3.mpq').read_bytes(), base)
        self.assertFalse((data / '.portmaster-iso-import-v3').exists())

    def test_launcher_legacy_marker_never_authorizes_cleanup(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        (data / 'War3x.mpq').write_bytes(self.expansion())
        iso = data.parent / 'expansion.iso'
        iso_bytes = iso_with_nested_setup(mpq([('War3x.mpq', self.expansion())]),
                                          ('IntroX.mpq', b'RIFF restored movie'))
        iso.write_bytes(iso_bytes)
        os.utime(iso, (1700000000, 1700000000))
        (data / '.portmaster-iso-import-v2').write_text(
            f'{iso}:{len(iso_bytes)}:1700000000\n')
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertNotIn('data was already imported', proc.stdout + proc.stderr)
        self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), b'RIFF restored movie')
        self.assertFalse(iso.exists())

    def test_launcher_retains_iso_changed_while_native_import_runs(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        setup = mpq([('War3x.mpq', self.expansion())])
        iso = data.parent / 'expansion.iso'
        original = iso_with_nested_setup(setup, ('IntroX.mpq', b'RIFF old movie'))
        changed = iso_with_nested_setup(setup, ('IntroX.mpq', b'RIFF new movie'))
        self.assertEqual(len(original), len(changed))
        iso.write_bytes(original)
        replacement = self.root / 'replacement.bin'
        replacement.write_bytes(changed)
        # Execute the real ISO extractor on every request. Only after its
        # final successful Setup extraction, simulate an external replacement
        # of the user's disc before the subsequent cleanup decision.
        tool = data.parent.parent / 'tools' / 'isoextract.test'
        real = tool.with_name('isoextract-real.test')
        tool.rename(real)
        tool.write_text('#!/bin/bash\n"$(dirname "$0")/isoextract-real.test" "$@"\n'
                        'rc=$?\nif [ "$rc" -eq 0 ] && [ "$1" = extract-file ] && '
                        '[ "$3" = Setup.mpq ]; then cp -- "$CHANGED_ISO" "$2" || exit 1; fi\n'
                        'exit "$rc"\n')
        tool.chmod(0o755)
        proc = self.launch_fixture(launcher, dict(env, CHANGED_ISO=str(replacement)))
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['patcher', 'engine'])
        self.assertEqual(iso.read_bytes(), changed)
        self.assertEqual((data / 'War3x.mpq').read_bytes(), self.expansion())
        self.assertEqual((data / 'Movies' / 'INTROX.MPQ').read_bytes(), b'RIFF old movie')
        self.assertIn('disc content changed', proc.stdout + proc.stderr)

    def test_launcher_without_iso_keeps_regular_launch(self):
        launcher, data, env = self.launcher_fixture()
        (data / 'War3.mpq').write_bytes(mpq([('installed.txt', b'base')]))
        proc = self.launch_fixture(launcher, env)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), ['engine'])

    def test_launcher_without_iso_reports_missing_base(self):
        launcher, data, env = self.launcher_fixture()
        proc = self.launch_fixture(launcher, env)
        self.assertNotEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn('Game files missing', proc.stdout + proc.stderr)
        self.assertEqual(self.launch_events(), [])

    def test_iso_cyclic_directory_tree_is_bounded(self):
        image_data = bytearray(iso_with_nested_setup(b'payload'))
        # The DATA directory points back to the root directory extent.
        data_record = 18 * 2048 + 68
        image_data[data_record + 2:data_record + 6] = struct.pack('<I', 18)
        image = self.root / 'cycle.iso'
        image.write_bytes(image_data)
        proc = self.invoke(self.iso_tool, 'extract', image, self.root / 'out')
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn('directory tree exceeds traversal limits', proc.stderr)
        proc = self.invoke(self.iso_tool, 'extract-file', image, 'missing.mpq', self.root / 'missing')
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn('invalid directory tree', proc.stderr)

    def test_iso_out_of_range_file_does_not_truncate_output(self):
        image_data = bytearray(iso_with_nested_setup(b'payload'))
        setup_record = 19 * 2048 + 68
        image_data[setup_record + 2:setup_record + 6] = struct.pack('<I', 100)
        image = self.root / 'bad-extent.iso'
        image.write_bytes(image_data)
        output = self.root / 'existing.mpq'
        output.write_bytes(b'preserve existing data')
        proc = self.invoke(self.iso_tool, 'extract-file', image, 'setup.mpq', output)
        self.assertNotEqual(proc.returncode, 0)
        self.assertEqual(output.read_bytes(), b'preserve existing data')

    def test_anonymous_archive_and_map_detection(self):
        embedded = self.expansion()
        installer = mpq([
            ('File00000155.w3x', embedded),
            ('SetupDat\\maps.lst', b'dummy'),
        ])
        setup = self.root / 'Setup.mpq'
        setup.write_bytes(installer)
        self.assertEqual(self.invoke(self.setup_tool, 'maps', setup).returncode, 0)
        out = self.root / 'archives'
        proc = self.invoke(self.setup_tool, 'extract', setup, out)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual((out / 'War3x.mpq').read_bytes(), embedded)
        self.assertEqual(self.invoke(self.setup_tool, 'verify', out / 'War3x.mpq').returncode, 0)

    def test_duplicate_anonymous_identity_is_not_guessed(self):
        embedded = self.expansion()
        setup = self.root / 'Setup.mpq'
        setup.write_bytes(mpq([('a.bin', embedded), ('b.bin', embedded)]))
        out = self.root / 'out'
        proc = self.invoke(self.setup_tool, 'extract', setup, out)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertFalse((out / 'War3x.mpq').exists())

    def test_explicitly_named_member(self):
        embedded = self.expansion()
        setup = self.root / 'Setup.mpq'
        setup.write_bytes(mpq([('War3x.mpq', embedded)]))
        out = self.root / 'out'
        proc = self.invoke(self.setup_tool, 'extract', setup, out)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual((out / 'War3x.mpq').read_bytes(), embedded)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit('Usage: python3 tools/test_wc3setup_import.py <isoextract> <wc3setup>')
    unittest.main(argv=[sys.argv[0]])
