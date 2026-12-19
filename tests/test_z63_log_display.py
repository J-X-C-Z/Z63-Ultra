import os, sys, subprocess, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'host'))
import build_z63_card_port as port


class LogDisplay(unittest.TestCase):
    def test_display(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'display.exe'
            subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Iinclude',
                            '-Isrc/platform/z63_c201', 'tests/z63_log_display_fixture.c',
                            'src/platform/z63_c201/item51.c', '-o', exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    @unittest.skipUnless(os.getenv('EG'), 'set EG to stock C2.01 eg.bi')
    def test_preimages(self):
        image = bytearray(Path(os.environ['EG']).read_bytes())
        port.record_routes(image)
        self.assertEqual(len(port.LOG_DISPLAY_ROUTES), 9)
        for site, _, _, _ in port.LOG_DISPLAY_ROUTES:
            with self.subTest(site=hex(site)):
                image[site-port.BASE] ^= 1
                with self.assertRaisesRegex(ValueError, hex(site)):
                    port.record_routes(image)
                image[site-port.BASE] ^= 1
