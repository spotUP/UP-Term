#!/usr/bin/env python3
"""ami.py shot --square: the scaled copy doubles hires rows (640x256 -> 640x512), leaves lores and tall
screens alone, and the raw shot is written first and untouched."""
import pathlib, struct, sys, tempfile, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/rig"))
import ami


def header(path):
    d = pathlib.Path(path).read_bytes()
    return struct.unpack('>II', d[16:24])


class ShotSquare(unittest.TestCase):
    def test_square_rows(self):
        rows = [bytes([i]) * 6 for i in range(2)]
        self.assertEqual(ami.square_rows(640, 2, rows), (640, 4, [rows[0], rows[0], rows[1], rows[1]]))
        self.assertEqual(ami.square_rows(320, 2, rows)[1], 2)
        self.assertEqual(ami.square_rows(640, 480, rows)[1], 480)

    def test_cli_writes_both(self):
        w, h = 640, 256
        rows = [bytes(w * 3)] * h
        d = tempfile.mkdtemp()
        out = d + '/s.png'
        saved = ami.grab
        ami.grab = lambda box=None: (w, h, rows)
        try:
            ami.main(['shot', out, '--square'])
        finally:
            ami.grab = saved
        self.assertEqual(header(out), (640, 256))
        self.assertEqual(header(d + '/s.square.png'), (640, 512))
        for f in pathlib.Path(d).iterdir():
            f.unlink()
        pathlib.Path(d).rmdir()


if __name__ == '__main__':
    unittest.main()
