#!/usr/bin/env python3
"""The ZIP a bug report is sent as (runner/cyc/cyc_bug_pack.cpp).

    python3 tests/bug_report/test_bug_pack.py [--cxx c++]
"""
import argparse, os, subprocess, sys, tempfile, unittest, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CYC = HERE.parents[1] / "runner" / "cyc"
CXX = "c++"
PROBE = None
HOME = "/home/jörg"


def build(folder):
    out = Path(folder) / "pack_probe"
    subprocess.run([CXX, "-std=c++17", "-Wall", "-Wextra", f"-I{CYC}", str(HERE / "pack_probe.cpp"),
                    str(CYC / "cyc_bug_pack.cpp"), "-lz", "-o", str(out)], check=True)
    return out


class Pack(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name) / "20261230-ボム"
        self.zip = self.dir / "upload.tmp"

    def tearDown(self):
        self.tmp.cleanup()

    def report(self, files):
        for name, data in files.items():
            p = self.dir / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data if isinstance(data, bytes) else data.encode())

    def pack(self, home=HOME, most=60 << 20, ok=True):
        r = subprocess.run([str(PROBE), str(self.dir), str(self.zip), home, str(most)], capture_output=True, text=True)
        self.assertEqual(r.returncode == 0, ok, r.stdout)
        if not ok:
            self.assertFalse(self.zip.exists())
            return r.stdout.strip()
        with zipfile.ZipFile(self.zip) as z:
            self.assertIsNone(z.testzip())
            self.order = z.namelist()
            return {n: z.read(n) for n in self.order}

    def test_the_files_and_no_others(self):
        noise = os.urandom(70000)
        self.report({"report.txt": "It broke\n", "screenshot.png": noise, "now.cycstate": b"\0" * 900000, "config.ini": "[Audio]\n",
                     "states/frame-00000600.cycstate": b"old", "states/frame-00001200.cycstate": b"new",
                     "not-sent": "x", "saves/game.sav": "x"})
        got = self.pack()
        self.assertEqual(self.order, ["report.txt", "screenshot.png", "now.cycstate", "config.ini",
                                      "states/frame-00001200.cycstate", "states/frame-00000600.cycstate"])
        self.assertEqual(got["screenshot.png"], noise)
        self.assertEqual(got["now.cycstate"], b"\0" * 900000)
        self.assertLess(self.zip.stat().st_size, 80000)

    def test_the_same_bytes_every_time(self):
        self.report({"report.txt": "a\n", "states/b": b"1", "states/a": b"2"})
        self.pack()
        first = self.zip.read_bytes()
        os.utime(self.dir / "report.txt", (1, 1))
        self.pack()
        self.assertEqual(self.zip.read_bytes(), first)

    def test_no_name_in_texts_and_headers(self):
        rows = b"\nBEGIN\nF 1 /home/j\xc3\xb6rg/ stays: the rows are not text\n"
        self.report({
            "report.txt": "Folder: /home/jörg/Games/remix/\nExecutable: /home/jörg\nOther: /home/jörgen/x /run/media/jörg/card/x\nBy jörg\n",
            "config.ini": "[Netplay]\nPlayerName = Jorgo\nShader = \"/home/jörg/a.glsl\"\nBios = \n",
            "replays/r-000001.cycreplay": b"CYCREPLAY 2\nSESSION /home/j\xc3\xb6rg/d/r\nOPTION --mm-rom-dir /home/j\xc3\xb6rg/roms" + rows,
            "replays/r-000001.cycreplay.config.ini": "PlayerName = Jorgo\nA = 1",
            "replays/r-000001.cycreplay.mods.toml": 'root = "/home/jörg/mods"\n',
            "replays/r-000001.cycreplay.state": "/home/jörg/ in a state"})
        got = self.pack()
        self.assertEqual(got["report.txt"].decode(), "Folder: ~/Games/remix/\nExecutable: ~\nOther: /home/jörgen/x /run/media/user/card/x\nBy jörg\n")
        self.assertEqual(got["config.ini"].decode(), "[Netplay]\nShader = \"~/a.glsl\"\nBios = \n")
        self.assertEqual(got["replays/r-000001.cycreplay"], b"CYCREPLAY 2\nSESSION ~/d/r\nOPTION --mm-rom-dir ~/roms" + rows)
        self.assertEqual(got["replays/r-000001.cycreplay.config.ini"], b"A = 1")
        self.assertEqual(got["replays/r-000001.cycreplay.mods.toml"], b'root = "~/mods"\n')

    def test_a_windows_home(self):
        self.report({"report.txt": 'Folder: C:\\Users\\Jo Doe\\Games\nQuoted: "C:\\\\Users\\\\Jo Doe\\\\x"\nD:\\Jo Doe\\y\n'})
        got = self.pack(home="C:\\Users\\Jo Doe")
        self.assertEqual(got["report.txt"].decode(), 'Folder: ~\\Games\nQuoted: "~\\\\x"\nD:\\user\\y\n')

    def test_no_home(self):
        for home in ("", "/"):
            self.report({"report.txt": "/a/b\n"})
            self.assertEqual(self.pack(home=home)["report.txt"], b"/a/b\n")

    def test_the_newest_that_fit(self):
        self.report({"report.txt": "a\n", **{f"replays/r-{i:06}.cycreplay{s}": os.urandom(10000) for i in range(1, 9) for s in ("", ".state")}})
        self.pack(most=50000)
        self.assertEqual(self.order, ["report.txt", "replays/r-000008.cycreplay", "replays/r-000008.cycreplay.state",
                                      "replays/r-000007.cycreplay", "replays/r-000007.cycreplay.state"])
        self.assertLessEqual(self.zip.stat().st_size, 50000)

    def test_what_cannot_be_packed(self):
        self.report({"screenshot.png": "x"})
        self.assertIn("report.txt", self.pack(ok=False))
        self.report({"report.txt": os.urandom(5000)})
        self.assertEqual(self.pack(most=3000, ok=False), "the report is too large")


if __name__ == "__main__":
    a = argparse.ArgumentParser()
    a.add_argument("--cxx", default=CXX)
    opts, rest = a.parse_known_args()
    CXX = opts.cxx
    with tempfile.TemporaryDirectory() as t:
        PROBE = build(t)
        unittest.main(argv=[sys.argv[0], *rest])
