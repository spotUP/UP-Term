#!/usr/bin/env python3
"""rig.sys_hdf_kit on a small temp image (no emulator, RIG-KIT-DERIVE): a clone holding older copies ends up equal to
the DERIVED set (kitset.derive: install.dos Copy lines, the userland, the staged libraries), including C:Reboot, a file
with no hand-written row before; a dirty IXNET_LIB refuses the start; start() must call it (source check)."""
import hashlib, pathlib, shutil, subprocess, sys, tempfile, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/rig"))
import rig, paths

XDF = shutil.which("xdftool")
INSTALL = "Copy vsh C:vsh CLONE\nCopy Reboot C:Reboot CLONE\nCopy up-console.device DEVS:up-console.device CLONE\n" \
          "Copy vtcon-handler L: CLONE\nCopy sz rz UP-Term:bin CLONE\n"

def md5(b):
    return hashlib.md5(b).hexdigest()

@unittest.skipUnless(XDF, "needs xdftool (pip install amitools)")
class SysHdfKit(unittest.TestCase):
    def setUp(self):
        self.d = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.d)
        self.dirty = self.d / "dirty"
        self.dirty.write_bytes(b"x" * 50 + b"AmiTCP:libs/usergroup.library\0" + b"y" * 50)
        self.old = self.d / "old"
        self.old.write_bytes(b"old" * 40)
        (self.d / "build/amiga").mkdir(parents=True)
        (self.d / "dist").mkdir()
        (self.d / "dist/install.dos").write_text(INSTALL)
        (self.d / "userland").mkdir()
        amis = self.d / "vendor/amissl-5.27/AmiSSL/Libs/AmigaOS3"
        for sub in ("AmiSSL/68020-40", "AmiSSL/68060"):
            (amis / sub).mkdir(parents=True)
        files = ["build/amiga/" + n for n in ("vsh", "Reboot", "up-console.device", "vtcon-handler", "sz", "rz")] + \
            ["ixnet", "ixemul", "ixemul-soft", "vendor/amissl-5.27/AmiSSL/Libs/AmigaOS3/amisslmaster.library",
             "vendor/amissl-5.27/AmiSSL/Libs/AmigaOS3/AmiSSL/68020-40/amissl_v362.library",
             "vendor/amissl-5.27/AmiSSL/Libs/AmigaOS3/AmiSSL/68060/amissl_v362.library"]
        for rel in files:
            (self.d / rel).write_bytes(("new " + rel).encode() * 5)
        self.img = self.d / "t.adf"
        old_at = ("Libs/ixemul.library", "Devs/up-console.device", "C/vsh", "AmiSSL/Libs/amisslmaster.library",
                  "AmiSSL/Libs/AmiSSL/amissl_v362.library")
        args = ["create", "+", "format", "T"]
        for dr in ("Libs", "Devs", "C", "AmiSSL", "AmiSSL/Libs", "AmiSSL/Libs/AmiSSL"):
            args += ["+", "makedir", dr]
        args += ["+", "write", str(self.dirty), "Libs/ixnet.library"]
        for dst in old_at:
            args += ["+", "write", str(self.old), dst]
        subprocess.run([XDF, str(self.img), *args], check=True, capture_output=True)   # no L/, no C/Reboot: the image lacks them
        keys = ("IXNET_LIB", "IXEMUL_LIB", "IXEMUL_LIB_SOFT", "VENDOR")
        self.save = ({k: getattr(paths, k) for k in keys}, rig.RIG, rig.ROOT, rig.USERLAND_SRC, rig.M060, rig.NOFPU)
        paths.IXNET_LIB, paths.IXEMUL_LIB, paths.IXEMUL_LIB_SOFT = self.d / "ixnet", self.d / "ixemul", self.d / "ixemul-soft"
        paths.VENDOR = self.d / "vendor"
        rig.RIG = rig.ROOT = self.d
        rig.USERLAND_SRC = self.d / "userland"
        rig.M060, rig.NOFPU = True, False
        def restore():
            for k, v in self.save[0].items():
                setattr(paths, k, v)
            rig.RIG, rig.ROOT, rig.USERLAND_SRC, rig.M060, rig.NOFPU = self.save[1:]
        self.addCleanup(restore)

    def read(self, dst):
        out = self.d / "read"
        subprocess.run([XDF, str(self.img), "read", dst, str(out)], check=True, capture_output=True)
        return out.read_bytes()

    def test_dirty_clone_ends_equal_to_the_derived_set(self):
        rig.sys_hdf_kit(self.img)
        on_disk = [e for e in rig.kit_entries(rig.NOFPU, rig.M060) if e.clone]
        got = {e.dest for e in on_disk}
        for want in ("C:Reboot", "C:vsh", "L:vtcon-handler", "DEVS:up-console.device", "Libs/ixnet.library",
                     "Libs/ixemul.library", "AmiSSL/Libs/amisslmaster.library", "AmiSSL/Libs/AmiSSL/amissl_v362.library"):
            self.assertIn(want, got)
        self.assertNotIn("UP-Term:bin/sz", got)   # not on the system disk: the boot shadows it
        self.assertIn("UP-Term:bin/sz", {x[1] for x in rig.KIT_SHADOWS} | {e.dest for e in rig.kit_entries()})
        for e in on_disk:
            self.assertEqual(md5(self.read(e.clone)), md5(e.src.read_bytes()), e.clone)

    def test_cpu_picks_the_staged_build(self):
        rig.M060, rig.NOFPU = False, True
        rig.sys_hdf_kit(self.img)
        self.assertEqual(self.read("Libs/ixemul.library"), (self.d / "ixemul-soft").read_bytes())
        self.assertEqual(self.read("AmiSSL/Libs/AmiSSL/amissl_v362.library"),
                         (self.d / "vendor/amissl-5.27/AmiSSL/Libs/AmigaOS3/AmiSSL/68020-40/amissl_v362.library").read_bytes())

    def test_dirty_source_refuses(self):
        paths.IXNET_LIB = self.dirty
        with self.assertRaises(SystemExit):
            rig.sys_hdf_kit(self.img)

    def test_source_rebuilt_mid_start_still_passes(self):
        """RIG-START-MAKE-RACE: a make rewrites build/amiga/vtcon-handler between the write into the clone and the
        read-back; the start installs and checks one snapshot, so it must not fail."""
        src = self.d / "build/amiga/vtcon-handler"
        real = subprocess.run
        def racing(cmd, *a, **k):
            r = real(cmd, *a, **k)
            if "write" in cmd and "L/vtcon-handler" in cmd:   # the batched write (xdf_put)
                src.write_bytes(b"rebuilt by make" * 9)
            return r
        rig.subprocess.run = racing
        self.addCleanup(setattr, rig.subprocess, "run", real)
        rig.sys_hdf_kit(self.img)
        self.assertNotEqual(src.read_bytes(), self.read("L/vtcon-handler"))   # the clone holds the snapshot, not the rebuild

    def test_start_calls_it(self):
        self.assertIn('sys_hdf_kit(RIG / "sys.hdf")', (ROOT / "tools/rig/rig.py").read_text())

RDB = shutil.which("rdbtool")
USER_STARTUP = (';BEGIN UP-Term assign\nIf EXISTS "Rushhours:Tools/UP-Term"\n  Assign UP-Term: "Rushhours:Tools/UP-Term"\n'
                'EndIf\n;END UP-Term assign\n;BEGIN UP-Term Patina\nRun >NIL: UP-Term:bin/Patina\n;END UP-Term Patina\n')

@unittest.skipUnless(XDF and RDB, "needs xdftool and rdbtool (pip install amitools)")
class SysHdfKitUpTerm(SysHdfKit):
    """RIG-WARM-SRV-RACE: the master image's UP-Term:bin (DH1 'Rushhours', named by the kit's User-Startup assign)
    held older Patina programs; a fresh clone started them while the boot's shadow Copy wrote the new ones over
    them, and the warm servers never came up. The clone must hold the build's UP-Term: files before it boots."""
    def setUp(self):
        super().setUp()
        self.img = self.d / "t.hdf"
        us = self.d / "us"
        us.write_text(USER_STARTUP)
        subprocess.run([RDB, str(self.img), "create", "size=4Mi", "+", "init", "+", "add", "size=50%", "name=DH0",
                        "+", "add", "size=50%", "name=DH1"], check=True, capture_output=True)
        subprocess.run([XDF, str(self.img), "open", "part=DH0", "+", "format", "Sys", "+", "makedir", "S",
                        "+", "write", str(us), "S/User-Startup"], check=True, capture_output=True)
        subprocess.run([XDF, str(self.img), "open", "part=DH1", "+", "format", "Rushhours", "+", "makedir", "Tools",
                        "+", "makedir", "Tools/UP-Term", "+", "makedir", "Tools/UP-Term/bin",
                        "+", "write", str(self.old), "Tools/UP-Term/bin/sz"], check=True, capture_output=True)

    def read_part(self, part, dst):
        out = self.d / "read"
        out.unlink(missing_ok=True)
        subprocess.run([XDF, str(self.img), "open", "part=" + part, "+", "read", dst, str(out)], check=True, capture_output=True)
        return out.read_bytes()

    def test_fresh_clone_boots_current_upterm_bin_not_the_masters(self):
        self.assertEqual(rig.clone_upterm_place(self.img), ("DH1", "Tools/UP-Term"))
        rig.sys_hdf_kit(self.img)
        for n in ("sz", "rz"):   # sz: stale on the master, replaced; rz: missing, written
            self.assertEqual(md5(self.read_part("DH1", "Tools/UP-Term/bin/" + n)),
                             md5((self.d / "build/amiga" / n).read_bytes()), n)

    def test_old_window_manager_leaves_the_fresh_clone(self):
        """2026-12-20: the master's Patina started the new patina-gui and patina-menu and could not end them."""
        subprocess.run([XDF, str(self.img), "open", "part=DH1", "+", "write", str(self.old), "Tools/UP-Term/bin/Patina"],
                       check=True, capture_output=True)
        subprocess.run([XDF, str(self.img), "open", "part=DH0", "+", "makedir", "WBStartup",
                        "+", "write", str(self.old), "WBStartup/Patina.info",
                        "+", "write", str(self.old), "WBStartup/patina-index.info"], check=True, capture_output=True)
        for _ in range(2):   # the second run finds nothing to remove
            rig.sys_hdf_no_old_wm(self.img)
            for part, gone, stays in (("DH1", "Tools/UP-Term/bin/Patina", "Tools/UP-Term/bin/sz"),
                                      ("DH0", "WBStartup/Patina.info", "WBStartup/patina-index.info")):
                with self.assertRaises(subprocess.CalledProcessError):
                    self.read_part(part, gone)
                self.assertEqual(self.read_part(part, stays), self.old.read_bytes())

    def test_dirty_clone_ends_equal_to_the_derived_set(self):
        pass   # the base class's ADF case; this class only adds the UP-Term: partition


if __name__ == "__main__":
    unittest.main()
