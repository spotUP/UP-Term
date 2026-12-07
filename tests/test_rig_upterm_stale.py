"""rig.stale_names: the files of build/amiga the rig's UP-Term:bin holds in another version (not the ones it lacks)."""
import pathlib, sys, tempfile, unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "tools/rig"))
import rig


class StaleNames(unittest.TestCase):
    def test_differs_listed_missing_and_equal_not(self):
        d = pathlib.Path(tempfile.mkdtemp())
        for n, b in (("a", b"1"), ("b", b"2"), ("c", b"3")):
            (d / n).write_bytes(b)
        held = {"a": b"1", "b": b"old"}
        self.assertEqual(rig.stale_names(d, held.get), ["b"])

    def test_expect_wins_over_a_build_landed_mid_boot(self):
        # RIG-START-BUILD-RACE: the drawer holds what sys_hdf_upterm_bin put; a rebuild after it is not a stale drawer
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "patina-flat").write_bytes(b"rebuilt")
        (d / "other").write_bytes(b"new")
        drawer = {"patina-flat": b"booted", "other": b"old"}
        self.assertEqual(rig.stale_names(d, drawer.get, {"patina-flat": b"booted"}), ["other"])
        self.assertEqual(rig.stale_names(d, drawer.get), ["other", "patina-flat"])


if __name__ == "__main__":
    unittest.main()
