#!/usr/bin/env python3
"""`rig.py reboot` keeps DH0: (RIG-REBOOT, MASTER-BUILD-NOREBOOT 2026-10-27): it stops the rig and starts it again with
--keep-sys, and that start boots the sys.hdf the last run left instead of a new clone of the master, so an install's
writes survive. Drives rig.main; the emulator, wasabid and xdftool are replaced by sentinels."""
import contextlib, io, json, pathlib, subprocess, sys, tempfile, unittest
from unittest import mock
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/rig"))
import rig


class RigReboot(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        (self.tmp / "sys.hdf").write_bytes(b"installed")
        self.calls = []
        st = contextlib.ExitStack()
        self.addCleanup(st.close)
        p = lambda name, new: st.enter_context(mock.patch.object(rig, name, new))
        p("RIG", self.tmp)
        p("START_ARGS", self.tmp / "start.args")
        p("OWNER_FILE", self.tmp / "owner.json")   # the real build/rigN files stay untouched
        st.enter_context(mock.patch.object(rig.paths, "EMU_FILE", self.tmp / "emu"))
        p("session_pid", lambda: None)   # walks the real ps tree
        p("stop", lambda emu=None: self.calls.append("stop"))   # reboot passes the running emulator (2026-11-09)
        p("fresh_sys_hdf", lambda: self.calls.append("clone"))
        for name in ("sys_hdf_screenmode", "sys_hdf_keymap", "sys_hdf_monitors", "sys_hdf_no_wasabid", "sys_hdf_shadows_block", "sys_hdf_no_dopus",
                     "sys_hdf_dopus", "sys_hdf_kit", "sys_hdf_no_old_wm", "sys_hdf_cpu_lib", "sys_hdf_upterm_bin"):
            p(name, lambda image, _n=name: self.calls.append(_n))
        p("sys_hdf_edit_file", lambda *a, **k: None)   # xdftool read/write of S:Startup-Sequence (loadresource, skip blocks)
        p("mine", lambda: [])
        p("gc", lambda: [])   # the start sweep reads the real build/ folders
        p("refuse_port_clash", lambda port=None: None)   # lsof sees the real machine
        p("setup_config_only", lambda: None)
        p("status", lambda quiet=False: True)
        p("go_assigns_done", lambda text: True)   # the boot.log of a real go (RIG-START-ASSIGN-RACE)
        p("boot_assigns_missing", lambda: [])
        p("guard_shell_startup", lambda: None)
        p("retry_wb_reset", lambda: None)
        for name in ("guard_upterm_assign", "require_upterm_current", "boot_device_check"):   # wasabi probes of a live Amiga
            p(name, lambda *a, **k: None)
        p("coreaudio_answers", lambda: True)   # system_profiler on the real host
        st.enter_context(mock.patch.object(rig.rigwasabi, "warn_guru", lambda *a, **k: []))   # would start a wasabi client on a live rig
        st.enter_context(mock.patch.object(rig.paths, "cap_fsuae_log", lambda **k: None))
        st.enter_context(mock.patch.object(rig.subprocess, "Popen", lambda *a, **k: None))
        def sleep(s):   # start deletes boot/boot.console before the boot; BOOTX:bootcap writes its marker line (the up gate)
            (self.tmp / "boot").mkdir(exist_ok=True)
            (self.tmp / "boot/boot.console").write_text(rig.BOOT_CONSOLE_MARKER + "\n")
        st.enter_context(mock.patch.object(rig.time, "sleep", sleep))
        st.enter_context(contextlib.redirect_stdout(io.StringIO()))

    def boot(self, keep, argv):
        with mock.patch.object(rig, "KEEP_SYS", keep), mock.patch.object(rig.sys, "argv", argv), \
             mock.patch.object(rig.subprocess, "run", lambda *a, **k: subprocess.CompletedProcess(a, 0)):
            rig.start()

    def test_reboot_stops_then_starts_with_keep_sys_and_the_last_flags(self):
        (self.tmp / "start.args").write_text(json.dumps(["--max", "--purpose", "s: t"]))
        ran = []
        with mock.patch.object(rig.subprocess, "run", lambda cmd, **k: ran.append(cmd)), \
             mock.patch.object(rig.sys, "argv", ["rig.py", "reboot"]):
            self.assertEqual(rig.main(["rig.py", "reboot"]), 0)
        self.assertEqual(self.calls, ["stop"])
        self.assertEqual(ran[0][2:], ["start", "--keep-sys", "--max", "--purpose", "s: t"])

    def test_reboot_with_a_purpose_keeps_the_machine_and_os(self):
        """RIG-REBOOT-ARGS (rig 95 and rig 94, 2026-11-08): `rig.py reboot --purpose x` started the rig with only the
        purpose, so --os 32 and --max were lost and the rig came back as the default 3.1 machine."""
        (self.tmp / "start.args").write_text(json.dumps(["--max", "--os", "32", "--purpose", "old"]))
        ran = []
        argv = ["rig.py", "reboot", "--purpose", "new task"]
        with mock.patch.object(rig.subprocess, "run", lambda cmd, **k: ran.append(cmd)), mock.patch.object(rig.sys, "argv", argv):
            self.assertEqual(rig.main(argv), 0)
        self.assertEqual(ran[0][2:], ["start", "--keep-sys", "--max", "--os", "32", "--purpose", "new task"])

    def test_a_given_flag_replaces_only_its_group(self):
        merge = rig.paths.merge_start_args
        self.assertEqual(merge(["--max", "--os", "32", "--purpose", "p"], ["--a1200"]), ["--os", "32", "--purpose", "p", "--a1200"])
        self.assertEqual(merge(["--a1200", "--os32", "--ram", "64"], ["--os", "47"]), ["--a1200", "--ram", "64", "--os", "47"])
        self.assertEqual(merge(["--max", "--keep-060lib=a,b"], ["--keep-060lib=c"]), ["--max", "--keep-060lib=c"])
        self.assertEqual(merge(["--max"], []), ["--max"])

    def test_keep_sys_start_boots_the_disk_the_last_run_left(self):
        self.boot(True, ["rig.py", "start", "--keep-sys", "--max"])
        self.assertNotIn("clone", self.calls)
        self.assertEqual(self.calls, ["sys_hdf_no_wasabid", "sys_hdf_upterm_bin", "sys_hdf_shadows_block"])   # wasabid, UP-Term:bin and shadow blocks go again
        self.assertEqual((self.tmp / "sys.hdf").read_bytes(), b"installed")
        self.assertEqual(json.loads((self.tmp / "start.args").read_text()), ["--max"])   # a later reboot or aga clones again

    def test_plain_start_still_clones(self):
        self.boot(False, ["rig.py", "start", "--max"])
        self.assertEqual(self.calls[0], "clone")

    def test_keep_sys_without_a_disk_clones(self):
        (self.tmp / "sys.hdf").unlink()
        self.boot(True, ["rig.py", "start", "--keep-sys"])
        self.assertEqual(self.calls[0], "clone")


class CoreAudioProbe(unittest.TestCase):
    """A wedged coreaudiod boots FS-UAE with dummy audio; the probe is one stubbable function (RIG-TEST-PROBE-NONE)."""
    def test_a_coreaudio_that_never_answers_boots_with_dummy_audio(self):
        def hang(*a, **k):
            raise subprocess.TimeoutExpired(a[0], k["timeout"])
        with mock.patch.object(rig.subprocess, "run", hang), contextlib.redirect_stdout(io.StringIO()):
            self.assertIn("--audio_driver=dummy", rig.fsuae_argv())
        with mock.patch.object(rig.subprocess, "run", lambda *a, **k: subprocess.CompletedProcess(a, 0)):
            self.assertNotIn("--audio_driver=dummy", rig.fsuae_argv())


if __name__ == "__main__":
    unittest.main()
