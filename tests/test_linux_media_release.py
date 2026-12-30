#!/usr/bin/env python3
"""Linux media packaging regressions; no FFmpeg or Linux host required."""

import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("linux_media", ROOT / "dist-scripts/linux/bundle_media.py")
media = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(media)


class LinuxMediaReleaseTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.library = self.root / "Téléchargements/Games WIP/system"
        self.library.mkdir(parents=True)
        self.binary = self.root / "openwarcraft3"
        self.binary.write_bytes(b"executable fixture")
        self.destination = self.root / "release/lib"
        self.docs = self.root / "doc"
        self.commands = []

    def library_file(self, name):
        path = self.library / name
        path.write_bytes(name.encode())
        package = "fixture-" + name.split(".")[0]
        notice = self.docs / package / "copyright"
        notice.parent.mkdir(parents=True, exist_ok=True)
        notice.write_text(package + " license")
        return path

    def run_tool(self, command, **kwargs):
        self.commands.append(command)
        if command[0] == "ldd":
            paths = self.roots if command[1:] == [str(self.binary)] else self.closure
            output = "".join(f"{p.name} => {p} (0x1234)\n" for p in paths)
        elif command[0] == "dpkg-query":
            if Path(command[-1]).name.startswith("libbz2"):
                return subprocess.CompletedProcess(command, 1, "", "no path found")
            output = "fixture-" + Path(command[-1]).name.split(".")[0] + ":amd64: " + command[-1]
        else:
            output = ""
        return subprocess.CompletedProcess(command, 0, output, "")

    def test_bundles_media_closure_with_local_rpaths_and_licenses(self):
        self.roots = [self.library_file(name + ".so.60") for name in media.REQUIRED]
        codec = self.library_file("libcodec-support.so.1")
        va = self.library_file("libva.so.2")
        bzip = self.library / "libbz2.so.1.0"
        bzip.write_bytes(b"unregistered runtime fixture")
        libc = self.library_file("libc.so.6")
        driver = self.library_file("libdrm.so.2")
        cpp = self.library_file("libstdc++.so.6")
        self.closure = self.roots + [codec, va, bzip, libc, driver, cpp]
        with patch.object(media, "DOC_ROOT", self.docs), patch.object(media.subprocess, "run", self.run_tool):
            media.bundle(self.binary, self.destination)
        for path in self.roots + [codec, bzip]:
            self.assertEqual((self.destination / path.name).read_bytes(), path.read_bytes())
            self.assertIn(["patchelf", "--set-rpath", "$ORIGIN", str(self.destination / path.name)], self.commands)
        self.assertFalse((self.destination / libc.name).exists())
        self.assertFalse((self.destination / driver.name).exists())
        self.assertFalse((self.destination / va.name).exists())
        self.assertFalse((self.destination / cpp.name).exists())
        self.assertEqual(len(list((self.destination.parent / "licenses/ffmpeg").glob("*/copyright"))), 6)

    def test_disabled_decoder_fails_before_packaging(self):
        self.roots = []
        with patch.object(media.subprocess, "run", self.run_tool):
            with self.assertRaisesRegex(RuntimeError, "FFMPEG=1"):
                media.bundle(self.binary, self.destination)
        self.assertFalse(self.destination.exists())

    def test_unresolved_runtime_fails_before_packaging(self):
        result = subprocess.CompletedProcess([], 0, "libavcodec.so.60 => not found\n", "")
        with patch.object(media.subprocess, "run", return_value=result):
            with self.assertRaisesRegex(RuntimeError, "not found"):
                media.bundle(self.binary, self.destination)
        self.assertFalse(self.destination.exists())

    def test_linux_release_enables_music_decoder(self):
        workflow = (ROOT / ".github/workflows/release.yml").read_text()
        linux = workflow.split("- name: Build (Linux)\n", 1)[1].split("- name:", 1)[0]
        self.assertIn("FFMPEG=1", linux)

    def test_portmaster_build_uses_minimal_ubuntu_ffmpeg_source(self):
        dockerfile = (ROOT / "dist-scripts/portmaster/Dockerfile").read_text()
        self.assertIn("apt-get source ffmpeg", dockerfile)
        self.assertIn("--disable-autodetect", dockerfile)
        self.assertIn("--disable-everything", dockerfile)
        self.assertIn("--enable-demuxer=avi,mp3", dockerfile)
        self.assertIn("--enable-decoder=mpeg4,mp3,mp3float", dockerfile)
        self.assertIn('"${PKG_DIR}/ffmpeg.aarch64"', dockerfile)
        self.assertNotIn('bundle_media.py', dockerfile)
        self.assertIn('readelf -d "${FFMPEG_PREFIX}/lib/${lib}.so"', dockerfile)
        self.assertIn('cp -L "${FFMPEG_PREFIX}/lib/${soname}"', dockerfile)
        self.assertIn('"${PKG_DIR}/ffmpeg.aarch64/${soname}"', dockerfile)
        self.assertNotIn('"${PKG_DIR}/ffmpeg.aarch64/${lib}.so"', dockerfile)
        self.assertIn('"${PKG_DIR}/licenses/LICENSE-ffmpeg-lgpl-2.1.txt"', dockerfile)
        self.assertIn('"${PKG_DIR}/screenshot.png"', dockerfile)
        self.assertNotIn('"${PKG_DIR}/licenses/ffmpeg/"', dockerfile)
        self.assertNotIn("libavformat-dev", dockerfile)
        self.assertNotIn("--enable-vaapi", dockerfile)

        gameinfo = (ROOT / "dist-scripts/portmaster/gameinfo.xml").read_text()
        self.assertIn("<path>./openrealmwc3.sh</path>", gameinfo)
        self.assertIn("<image>./openrealmwc3/screenshot.png</image>", gameinfo)
        port_json = json.loads((ROOT / "dist-scripts/portmaster/port.json").read_text())
        self.assertEqual(port_json["name"], "openrealmwc3.zip")
        self.assertEqual(port_json["items"], ["openrealmwc3.sh", "openrealmwc3"])
        self.assertEqual(port_json["items_opt"], [])
        self.assertIsNone(port_json["attr"]["image"])
        self.assertLess((ROOT / "dist-scripts/portmaster/screenshot.png").stat().st_size, 100 * 1024)

        launcher = (ROOT / "dist-scripts/portmaster/openrealmwc3.sh").read_text()
        self.assertIn('"$GAMEDIR/libs.${DEVICE_ARCH}:$GAMEDIR/ffmpeg.${DEVICE_ARCH}:$LD_LIBRARY_PATH"', launcher)

    def test_portmaster_eos_build_is_opt_in_and_packages_only_runtime(self):
        build = (ROOT / "dist-scripts/portmaster/build.sh").read_text()
        dockerfile = (ROOT / "dist-scripts/portmaster/Dockerfile").read_text()
        self.assertIn('PORTMASTER_EOS="${PORTMASTER_EOS:-0}"', build)
        self.assertIn('--build-arg "PORTMASTER_EOS=${PORTMASTER_EOS}"', build)
        self.assertIn('libEOSSDK-LinuxArm64-Shipping.so', build)
        self.assertIn('ARG PORTMASTER_EOS=0', dockerfile)
        self.assertIn('EOS_ARGS="EOS=${PORTMASTER_EOS}"', dockerfile)
        self.assertIn('EOS_CONFIG_FILE=/src/.portmaster-eos-context/eos.cfg', dockerfile)
        self.assertIn('ThirdPartySoftwareNotice.txt', dockerfile)
        self.assertIn('COPY --from=builder /src/release/openrealmwc3.zip', dockerfile)

        eos_release = (ROOT / "dist-scripts/eos/prepare_release.py").read_text()
        self.assertIn('"LinuxArm64": "libEOSSDK-LinuxArm64-Shipping.so"', eos_release)

    def test_portmaster_import_stages_loose_movie_payloads(self):
        patchscript = (ROOT / "dist-scripts/portmaster/patchscript.sh").read_text()
        self.assertIn('extract-dir "$iso" Movies "$source/movies"', patchscript)
        self.assertIn('"$DATA/Movies/$movie_name"', patchscript)
        self.assertIn('.portmaster-iso-import-v3', patchscript)
        self.assertNotIn('MARKER="$DATA/.portmaster-iso-import-v2"', patchscript)
        self.assertIn('sha256sum < "$1"', patchscript)
        self.assertIn('installed_manifest', patchscript)
        self.assertIn('CLEANUP_SIGNATURES', patchscript)

    def test_missing_copyright_notice_fails_before_packaging(self):
        self.roots = [self.library_file(name + ".so.60") for name in media.REQUIRED]
        self.closure = self.roots
        for notice in self.docs.glob("*/copyright"):
            notice.unlink()
        with patch.object(media, "DOC_ROOT", self.docs), patch.object(media.subprocess, "run", self.run_tool):
            with self.assertRaisesRegex(RuntimeError, "Missing copyright"):
                media.bundle(self.binary, self.destination)
        self.assertFalse(self.destination.exists())


if __name__ == "__main__":
    unittest.main()
