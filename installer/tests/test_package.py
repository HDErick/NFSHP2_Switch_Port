"""Exercise the real Pages packager with legacy and native release metadata."""
from pathlib import Path
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PACKAGER = ROOT / "installer/package.py"


def nro(title):
    header = bytearray(0x80)
    header[0x10:0x14] = b"NRO0"
    struct.pack_into("<I", header, 0x18, len(header))
    nacp = bytearray(0x4000)
    title_bytes = title.encode("utf-8")
    nacp[:len(title_bytes)] = title_bytes
    nacp[0x200:0x207] = b"HDErick"
    nacp[0x3060:0x3063] = b"2.0"
    assets = struct.pack("<4sI6Q", b"ASET", 0, 0, 0, 0x38, len(nacp), 0, 0)
    return bytes(header + assets + nacp)


class PackageTests(unittest.TestCase):
    def package(self, switch, switch2):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        directory = Path(temporary.name)
        source = directory / "nros"
        source.mkdir()
        for name, data in [("NFSHP2-Switch.nro", switch), ("NFSHP2-Switch2.nro", switch2)]:
            (source / name).write_bytes(data)
        output = directory / "site"
        result = subprocess.run(
            [sys.executable, str(PACKAGER), str(source), str(output), "v2.0"],
            capture_output=True, text=True,
        )
        return result, output

    def test_legacy_and_native_releases_package_both_consoles(self):
        for switch_title, switch2_title in [
            ("Need for Speed: Hot Pursuit 2", "Need for Speed: Hot Pursuit 2 - Switch 2"),
            ("Need for Speed: Hot Pursuit 2 - Deko3D test", "Need for Speed: Hot Pursuit 2 - Drako3D test"),
        ]:
            with self.subTest(title=switch2_title):
                switch, switch2 = nro(switch_title), nro(switch2_title)
                result, output = self.package(switch, switch2)
                self.assertEqual(result.returncode, 0, result.stderr)
                manifest = json.loads((output / "release/manifest.json").read_text())
                self.assertEqual(manifest["version"], "v2.0")
                self.assertEqual(set(manifest["builds"]), {"NFSHP2-Switch.nro", "NFSHP2-Switch2.nro"})
                for name, data in [("NFSHP2-Switch.nro", switch), ("NFSHP2-Switch2.nro", switch2)]:
                    self.assertEqual((output / "release" / name).read_bytes(), data)
                    self.assertEqual(manifest["builds"][name], {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
                self.assertTrue((output / "index.html").is_file())

    def test_native_assets_for_the_wrong_console_are_rejected(self):
        switch, switch2 = nro("Hot Pursuit 2 - Deko3D test"), nro("Hot Pursuit 2 - Drako3D test")
        for first, second, rejected in [(switch2, switch2, "NFSHP2-Switch.nro"), (switch, switch, "NFSHP2-Switch2.nro")]:
            with self.subTest(filename=rejected):
                result, output = self.package(first, second)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Wrong console metadata: " + rejected, result.stderr)
                self.assertFalse((output / "release/manifest.json").exists())

    def test_wrong_author_and_invalid_nro_are_rejected(self):
        switch, switch2 = nro("Hot Pursuit 2"), nro("Hot Pursuit 2 - Switch 2")
        wrong_author = bytearray(switch2)
        wrong_author[0x80 + 0x38 + 0x200] = ord("X")
        for data, error in [(bytes(wrong_author), "Unexpected NRO author"), (bytes(128), "Invalid release asset")]:
            with self.subTest(error=error):
                result, output = self.package(switch, data)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(error, result.stderr)
                self.assertFalse((output / "release/manifest.json").exists())


if __name__ == "__main__":
    unittest.main()
