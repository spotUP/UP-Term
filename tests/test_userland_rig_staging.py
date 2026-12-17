"""userland_rig stages what the cases need and owns the UP-Term: assign.

2026-10-23: the help cases of a port pipe into sed, but a fresh rig had no sed
in VTC:userland/bin (exit 127); binaries() now adds every sysroot program a
case command names. The same day rig 5's UP-Term: pointed at an old install,
so kit_assigns() now always points it at the staged VTC:userland.
"""
import pathlib, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools/rig"))

import userland_rig as m


class Staging(unittest.TestCase):
    def test_case_tools_are_staged(self):
        saved = (m.PORTS, m.SYSBIN)
        with tempfile.TemporaryDirectory() as d:
            root = pathlib.Path(d)
            (root / "pkgs/p/check").mkdir(parents=True)
            (root / "pkgs/p/check/cases").write_text("help\tp --help | sed -n 1p\n")
            (root / "pkgs/p/recipe.mk").write_text("p_BINS := bin/p\n")
            (root / "sys/bin").mkdir(parents=True)
            for b in ("p", "sed", "grep"):
                (root / "sys/bin" / b).write_bytes(b"\0")
            try:
                m.PORTS, m.SYSBIN = root, root / "sys"
                names = [b.name for b in m.binaries("p")]
            finally:
                m.PORTS, m.SYSBIN = saved
        self.assertEqual(names, ["p", "sed"])

    def test_up_term_assign_always_set(self):
        cmds = []
        saved = m.run
        try:
            m.run = lambda c, t=60: cmds.append(c) or (0, "")
            m.kit_assigns()
        finally:
            m.run = saved
        self.assertIn("Assign UP-Term: VTC:userland", cmds)


if __name__ == "__main__":
    unittest.main()
