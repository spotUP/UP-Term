"""--a500 is remembered: a later command with no --a500 on the same rig keeps the 68000 handler (start.args record)."""
import json, pathlib, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools/rig"))

import rig


class A500Remembered(unittest.TestCase):
    def test_record_decides_for_later_commands(self):
        with tempfile.TemporaryDirectory() as d:
            f = pathlib.Path(d) / "start.args"
            f.write_text(json.dumps(["--a500", "--purpose", "x"]))
            self.assertTrue(rig.recorded_a500(["rig.py", "install"], f))
            self.assertTrue(rig.recorded_a500(["rig.py", "start", "--a500"], f))
            self.assertFalse(rig.recorded_a500(["rig.py", "start"], f))   # a start takes its own argv
            f.write_text(json.dumps(["--max"]))
            self.assertFalse(rig.recorded_a500(["rig.py", "install"], f))
            self.assertFalse(rig.recorded_a500(["rig.py", "install"], pathlib.Path(d) / "none"))


if __name__ == "__main__":
    unittest.main()
