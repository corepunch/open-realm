"""Synthetic checks for the SC2 ISO/CASC launcher ownership and staging."""
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = ROOT / "tools/run_sc2_iso.sh"


class SC2LauncherTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.source = self.root / "retail"
        self.make_storage(self.source)
        self.trace = self.root / "binary.args"
        self.make_trace = self.root / "make.args"
        self.hdi_log = self.root / "hdi.log"
        self.default_binary = self.root / "bin/opensc2"
        self.casc_binary = self.root / "bin/opensc2-casc"
        self.default_binary.parent.mkdir()
        self.write_executable(self.default_binary, "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$SC2_LAUNCH_TRACE\"\nexit \"${SC2_EXIT_CODE:-0}\"\n")
        self.write_executable(self.casc_binary, "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$SC2_LAUNCH_TRACE\"\nstage=$2\ntest -f \"$stage/.build.info\" || exit 31\ntest -f \"$stage/SC2Data/config/config\" || exit 32\ntest -w \"$stage/.build.info\" || exit 36\ntest -w \"$stage/SC2Data/config/config\" || exit 37\ntest -L \"$stage/SC2Data/data\" || exit 33\ntest -L \"$stage/SC2Data/indices\" || exit 34\ntest -L \"$stage/SC2Data/ecache\" || exit 35\nexit \"${SC2_EXIT_CODE:-0}\"\n")
        self.make_cmd = self.root / "make"
        self.write_executable(self.make_cmd, "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$SC2_MAKE_TRACE\"\n")
        self.hdiutil = self.root / "hdiutil"
        self.write_executable(self.hdiutil, """#!/bin/sh
case "$1" in
info) cat "$SC2_HDIUTIL_INFO" ;;
attach)
    while [ "$#" -gt 0 ]; do
        if [ "$1" = -mountpoint ]; then mount=$2; shift 2; else shift; fi
    done
    cp -R "$SC2_TEST_SOURCE/." "$mount/"
    printf 'attach %s\\n' "$mount" >> "$SC2_HDIUTIL_LOG"
    ;;
detach)
    printf 'detach %s\\n' "$2" >> "$SC2_HDIUTIL_LOG"
    rm -rf "$2"
    ;;
esac
""")
        self.uname = self.root / "uname"
        self.write_executable(self.uname, "#!/bin/sh\necho Darwin\n")
        self.env = dict(os.environ, SC2_LAUNCH_TRACE=str(self.trace),
                        SC2_MAKE_TRACE=str(self.make_trace), SC2_MAKE=str(self.make_cmd),
                        SC2_CASC_BINARY=str(self.casc_binary), SC2_HDIUTIL=str(self.hdiutil),
                        SC2_TEST_SOURCE=str(self.source), SC2_HDIUTIL_LOG=str(self.hdi_log),
                        PATH=str(self.root) + os.pathsep + os.environ["PATH"])

    def tearDown(self):
        self.tmp.cleanup()

    @staticmethod
    def write_executable(path, content):
        path.write_text(content)
        path.chmod(0o755)

    @staticmethod
    def make_storage(root):
        (root / "SC2Data/config").mkdir(parents=True)
        (root / "SC2Data/data").mkdir()
        (root / "SC2Data/indices").mkdir()
        (root / "SC2Data/ecache").mkdir()
        (root / ".build.info").write_text("build metadata\n")
        (root / "SC2Data/config/config").write_text("configuration\n")
        (root / "SC2Data/data/data.000").write_bytes(b"data")
        (root / "SC2Data/indices/index").write_bytes(b"index")
        (root / "SC2Data/ecache/cache").write_bytes(b"cache")

    def run_launcher(self, data, *args, env=None):
        return subprocess.run(["/bin/sh", str(LAUNCHER), str(self.default_binary), str(data), *args],
                              env=env or self.env, text=True, capture_output=True)

    def info_file(self, images):
        path = self.root / "hdi-info.plist"
        path.write_bytes(plistlib.dumps({"images": images}))
        self.env["SC2_HDIUTIL_INFO"] = str(path)

    def test_casc_directory_stages_metadata_and_builds_casc_binary(self):
        (self.source / ".build.info").chmod(0o444)
        (self.source / "SC2Data/config").chmod(0o555)
        (self.source / "SC2Data/config/config").chmod(0o444)
        result = self.run_launcher(self.source, "+map", "Maps/Test.SC2Map")
        self.assertEqual(result.returncode, 0, result.stderr)
        args = self.trace.read_text().splitlines()
        self.assertEqual(args[0], "-data")
        self.assertIn("openwarcraft3-sc2-casc.", args[1])
        self.assertEqual(args[2:], ["+map", "Maps/Test.SC2Map"])
        self.assertFalse(Path(args[1]).exists())
        self.assertEqual(self.make_trace.read_text().splitlines()[-1], "opensc2-casc")

    def test_demo_iso_uses_nested_mpq_data_root_and_default_binary(self):
        image = self.root / "StarCraft2-demo.iso"
        image.touch()
        iso_root = self.root / "demo-iso"
        game_root = iso_root / "StarCraft II"
        (game_root / "Mods/Core.SC2Mod").mkdir(parents=True)
        (game_root / "Mods/Core.SC2Mod/Base.SC2Data").mkdir()
        self.env["SC2_TEST_SOURCE"] = str(iso_root)
        self.info_file([])

        result = self.run_launcher(image, "+map", "Maps/Demo.SC2Map")
        self.assertEqual(result.returncode, 0, result.stderr)
        args = self.trace.read_text().splitlines()
        self.assertEqual(args[0], "-data")
        mount = self.hdi_log.read_text().splitlines()[0].split(" ", 1)[1]
        self.assertEqual(os.path.normpath(args[1]), os.path.normpath(str(Path(mount) / "StarCraft II")))
        self.assertEqual(args[2:], ["+map", "Maps/Demo.SC2Map"])
        self.assertFalse(self.make_trace.exists())
        events = self.hdi_log.read_text().splitlines()
        self.assertEqual(len(events), 2)
        self.assertTrue(events[1].startswith("detach "))

    def test_demo_directory_keeps_default_binary_without_build(self):
        demo = self.root / "demo"
        demo.mkdir()
        result = self.run_launcher(demo, "+map", "demo.SC2Map")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.trace.read_text().splitlines(), ["-data", str(demo), "+map", "demo.SC2Map"])
        self.assertFalse(self.make_trace.exists())

    def test_casc_binary_exit_status_is_preserved(self):
        env = dict(self.env, SC2_EXIT_CODE="23")
        result = self.run_launcher(self.source, env=env)
        self.assertEqual(result.returncode, 23, result.stderr)
        args = self.trace.read_text().splitlines()
        self.assertFalse(Path(args[1]).exists())

    def test_reuses_matching_mount_without_detaching_it(self):
        image = self.root / "StarCraft2.iso"
        image.touch()
        mount = self.root / "already-mounted"
        self.make_storage(mount)
        self.info_file([{"image-path": str(image), "system-entities": [{"mount-point": str(mount)}]}])
        result = self.run_launcher(image, "+set", "x")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(mount.exists())
        self.assertFalse(self.hdi_log.exists())
        self.assertFalse(Path(self.trace.read_text().splitlines()[1]).exists())

    def test_fresh_iso_mount_is_detached_after_launch(self):
        image = self.root / "StarCraft2.iso"
        image.touch()
        self.info_file([])
        result = self.run_launcher(image)
        self.assertEqual(result.returncode, 0, result.stderr)
        events = self.hdi_log.read_text().splitlines()
        self.assertEqual(len(events), 2)
        self.assertTrue(events[0].startswith("attach "))
        self.assertTrue(events[1].startswith("detach "))


if __name__ == "__main__":
    unittest.main()
