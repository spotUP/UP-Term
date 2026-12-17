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

    def test_os_tree_gets_the_prefs_file(self):
        with tempfile.TemporaryDirectory() as d:
            tree = pathlib.Path(d)
            (tree / "Devs/Keymaps").mkdir(parents=True)
            (tree / "Devs/Keymaps/s").write_bytes(b"")
            saved = rig.mac_layout_id
            rig.mac_layout_id = lambda: "com.apple.keylayout.Swedish"
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    rig.os_tree_keymap(tree)
            finally:
                rig.mac_layout_id = saved
            self.assertEqual((tree / "Prefs/Env-Archive/Sys/input.prefs").read_bytes(), rig.input_prefs_bytes("s"))


if __name__ == "__main__":
    unittest.main()
