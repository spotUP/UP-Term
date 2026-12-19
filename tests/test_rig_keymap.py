"""RIG-KEYMAP-SWEDISH: a rig boots with the Amiga keymap of the Mac's active keyboard layout (rig.amiga_keymap),
written as ENVARC:Sys/input.prefs (rig.input_prefs_bytes) in the layout keymap_rig.active_keymap reads back."""
import contextlib, io, pathlib, struct, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools/rig"))

import rig


class RigKeymap(unittest.TestCase):
    def test_mac_layouts_map_to_amiga_keymaps(self):
        self.assertEqual(rig.amiga_keymap("com.apple.keylayout.Swedish-Pro"), "s")
        self.assertEqual(rig.amiga_keymap("com.apple.keylayout.US"), "usa")
        self.assertEqual(rig.amiga_keymap("com.apple.keylayout.German"), "d")
        self.assertEqual(rig.amiga_keymap("com.apple.keylayout.British"), "gb")

    def test_unknown_layout_falls_back_to_usa_with_a_warning(self):
        for layout in ("com.apple.keylayout.Dvorak", "", "com.apple.inputmethod.Kotoeri"):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(rig.amiga_keymap(layout), "usa")
            self.assertIn("[WARN]", out.getvalue())

    def test_input_prefs_is_the_iff_the_master_image_holds(self):
        data = rig.input_prefs_bytes("s")
        self.assertEqual(data[:4] + data[8:12], b"FORMPREF")
        self.assertEqual(struct.unpack(">I", data[4:8])[0], len(data) - 8)
        at = data.find(b"INPT")
        self.assertEqual(struct.unpack(">I", data[at + 4:at + 8])[0], 44)   # sizeof(struct InputPrefs)
        self.assertEqual(len(data), 78)                                     # the master sys.hdf's input.prefs size
        # keymap_rig.active_keymap's reading of the name
        self.assertEqual(data[at + 8:at + 24].split(b"\0", 1)[0], b"s")
        self.assertEqual(struct.unpack(">H", data[at + 24:at + 26])[0], 1)  # pointer ticks

    def os_tree(self, files):
        """The tree after os_tree_keymap on a Swedish Mac, as {path: bytes}, and what was printed."""
        with tempfile.TemporaryDirectory() as d:
            tree = pathlib.Path(d)
            for name in files:
                (tree / name).parent.mkdir(parents=True, exist_ok=True)
                (tree / name).write_bytes(name.encode())
            saved, out = rig.mac_layout_id, io.StringIO()
            rig.mac_layout_id = lambda: "com.apple.keylayout.Swedish"
            try:
                with contextlib.redirect_stdout(out):
                    rig.os_tree_keymap(tree)
            finally:
                rig.mac_layout_id = saved
            return {str(f.relative_to(tree)): f.read_bytes() for f in tree.rglob("*") if f.is_file()}, out.getvalue()

    PREFS = "Prefs/Env-Archive/Sys/input.prefs"

    def test_os_tree_gets_the_prefs_file(self):
        tree, _ = self.os_tree(["Devs/Keymaps/s"])
        self.assertEqual(tree[self.PREFS], rig.input_prefs_bytes("s"))

    def test_a_keymap_in_storage_is_copied_to_devs(self):
        tree, _ = self.os_tree(["Storage/Keymaps/s", "Storage/Keymaps/s.info"])
        self.assertEqual(tree["Devs/Keymaps/s"], b"Storage/Keymaps/s")
        self.assertEqual(tree["Devs/Keymaps/s.info"], b"Storage/Keymaps/s.info")
        self.assertEqual(tree[self.PREFS], rig.input_prefs_bytes("s"))

    def test_a_tree_without_the_keymap_boots_with_usa(self):
        tree, out = self.os_tree(["Devs/Keymaps/d"])
        self.assertIn("[WARN]", out)
        self.assertEqual(tree[self.PREFS], rig.input_prefs_bytes("usa"))


if __name__ == "__main__":
    unittest.main()
