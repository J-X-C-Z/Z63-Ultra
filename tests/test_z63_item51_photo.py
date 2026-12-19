"""Host regressions for Item 51 photo tools menu and state routing."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))
import z63_item51_preimages as preimages  # noqa: E402


class Item51PhotoTests(unittest.TestCase):
    def test_photo_preimage_flags_and_menu_structure(self):
        audit = preimages.audit_ranges()
        deferred = {row["name"]: row for row in audit["windows_deferred"]}
        for name in ("photo.page43", "photo.page44", "photo.page45"):
            self.assertIn(name, deferred)
            self.assertEqual(deferred[name]["flags"], 3)
        mapped = {name: (addr, size) for name, addr, size, _digest in preimages.WINDOWS}
        self.assertEqual(mapped["photo.desc43"], (0xA028D8560, 0x40))
        self.assertEqual(mapped["photo.handlers44.all"], (0x43F0AB20, 0xB40))
        self.assertEqual(mapped["photo.setting_get"], (0x403FFCD0, 0x10))
        self.assertEqual(mapped["photo.ui_enter"], (0x406087A0, 0x90))
        self.assertEqual(preimages.window_flags(0xA028D8560, 0x40), 0)
        self.assertEqual(preimages.window_flags(0x43F0AB20, 0xB40), 0)
        self.assertEqual(preimages.window_flags(0x452F0B70, 0x60), 3)

    def test_photo_tools_state_and_menu_fixture(self):
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "Clang or GCC is required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        for name, defines in (("default", ()), ("routeb", ("-DFX_Z63_ROUTE_B_PRODUCTION=1",))):
            with tempfile.TemporaryDirectory(prefix="z63-item51-photo-", dir=build) as temporary:
                binary = Path(temporary) / "fixture.exe"
                command = [
                    compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wconversion",
                    "-Wshadow", *defines, "-I", "include", "-I", "src", "-I",
                    "src/platform/z63_c201", "-I", "core/extension_gate", "-I",
                    "adapters/fenestra",
                    "src/platform/z63_c201/item51.c",
                    "src/platform/z63_c201/photo_roi.c",
                    "src/platform/z63_c201/photo_tools.c",
                    "src/platform/z63_c201/photo_menu.c",
                    "src/memory.c",
                    "tests/z63_item51_photo_fixture.c",
                    "-o", str(binary),
                ]
                built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=120)
                self.assertEqual(built.returncode, 0, name + "\n" + built.stdout + built.stderr)
                run = subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, name + "\n" + run.stdout + run.stderr)

    def test_routeb_gate_default_and_verified_sites(self):
        header = (ROOT / "src/platform/z63_c201/photo_tools.h").read_text(encoding="utf-8")
        self.assertIn("#define FX_Z63_ROUTE_B_PRODUCTION 0", header)
        self.assertIn("fx_z63_photo_tools_routeb_preimage_ok", header)
        import build_z63_card_port as portbuild  # noqa: E402
        self.assertEqual([x[0] for x in portbuild.ROUTE_B_SITES],
                         [0x40E8F278, 0x40E8F764, 0x40E7A570, 0x40FDD540])
        self.assertIn("src/platform/z63_c201/photo_routeb_routes.S",
                      (ROOT / "host/build_z63_card_port.py").read_text(encoding="utf-8"))
        original = os.environ.get("FENESTRA_Z63_ORIGINAL") or os.environ.get("Z63_STOCK_EG_201")
        if not original:
            self.skipTest("set FENESTRA_Z63_ORIGINAL or Z63_STOCK_EG_201 to verify Route B sites")
        fw = Path(original).read_bytes()
        routes = portbuild.routeb_routes(fw)
        self.assertEqual(len(routes), 4)
        self.assertEqual({r[0] for r in routes},
                         {0x40E8F278, 0x40E8F764, 0x40E7A570, 0x40FDD540})
        self.assertTrue(all(r[2] == 1 for r in routes))
        # Shared getters/constructors and S+0x390/C+0x26C are never route sites.
        forbidden = {0x4105FB64, 0x4105F830, 0x410565B0, 0x410568FC}
        self.assertFalse(forbidden & {r[0] for r in routes})
        old = os.environ.pop("FENESTRA_Z63_ROUTE_B", None)
        try:
            self.assertFalse(portbuild.routeb_enabled())
        finally:
            if old is not None:
                os.environ["FENESTRA_Z63_ROUTE_B"] = old

    @unittest.skipUnless(os.environ.get("FENESTRA_Z63_ORIGINAL") or os.environ.get("Z63_STOCK_EG_201"),
                         "set FENESTRA_Z63_ORIGINAL or Z63_STOCK_EG_201 to a C2.01 EG image")
    def test_original_image_photo_preimages(self):
        original = os.environ.get("FENESTRA_Z63_ORIGINAL") or os.environ["Z63_STOCK_EG_201"]
        report = ROOT / "build" / "item51-preimages.json"
        report.parent.mkdir(exist_ok=True)
        result = subprocess.run([
            sys.executable, "tests/verify_item51_preimages.py",
            "--original", original, "--json", str(report),
        ], cwd=ROOT, capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('"passed": true', report.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
