#!/usr/bin/env python3
"""The vtcon test rig: FS-UAE, A1200 (68060 at full speed by default, 68020 with --a1200; KS 3.1 40.068), driven
through wasabid (TCP 1234, tools/rig/ami.py). UPTERM_RIG=2 selects a second,
independent rig: build/rig2, wasabid on 1235 (tools/rig/README.md).

  rig.py setup    copy the system disk once, write the config and boot drawer
  rig.py start    boot it in the background; the default machine is the 68060 + FPU at the host's speed
                  with 1 GB Zorro III RAM (what --max was); --a1200: the stock 68020 at real speed
                  (timing runs only; --stock, --exact and --fast also keep the 020);
                  --060: a 68060 + FPU at the host's speed, 128 MB Z3 (W41);
                  --sound: Paula at volume 100; without it the rig is silent (a rig-mute flag file wins);
                  --no-clipboard: FS-UAE clipboard sharing off (the Mac clipboard stays out of the guest);
                  --nofpu: the same machine without an FPU: the default 060 becomes a 68LC060, --a1200 a
                  68020 with no fpu key (what the soft-float ixemul.library is for; --mmu is ignored);
                  --a500: a 68000 A500 at 7 MHz, cycle-exact, 8 MB Zorro II fast (68000 speed, W7);
                  --ks13: that A500 on Kickstart 1.3 booting the Workbench 1.3 floppy in DF0: (Super Type M2): no
                  3.x image, no wasabid; `ami.py exec` goes through the BOOTX: mailbox (start_ks13);
                  --fast: the CPU at the host's speed; --os32: AmigaOS 3.2 -- the 3.2.3 ROM
                  and the owner's 3.2 install as DH0:, ledger T3;
                  --openmui <dir>: <dir>/Libs/* (muimaster.library, MUI|mui/*, OpenMUI/*; <dir> may be the folder
                  OpenMUI-*.lha unpacks to) go into this rig's LIBS: (VTC:ixp6) before the first boot, so
                  patina-gui/patina-menu open OpenMUI, not MUI 3.8; Prefs/OpenMUI goes to SYS:Prefs; exits non-zero
                  when <dir> has no Libs/muimaster.library; --openmui-extras <dir>: the OpenMUI-Extras folder
                  (Libs/*, Themes into ENVARC:OpenMUI/Themes[/Old], ENVARC:UP-MCC and ENV:UP-MCC);
                  --ro: DH0: read-only, stalls on writes;
                  --kick <file>: another Kickstart ROM for this boot;
                  --serial <path>: the serial port to that path, not serial.log;
                  --no-060lib: the 060 machine without 68060.library, mmu.library, 680x0.library in Libs: (reset-loop hunt, s40);
                  --no-dopus: Workbench without Directory Opus (no DOPUS.1; the clone gets the stock
                  C/LoadWB and no Libs/workbench.library, the ROM's runs);
                  --idle-minutes <N>: stop the rig after N minutes with no command (default 15, 0 = off, rig 1 never);
                  --allow-stale-base "<reason>": start although this checkout's HEAD lacks origin/main
                  env RIG_NO_BUILD=1: push build/amiga as it is, no stale check or rebuild (release staging)
                  (RIG-STALE-BASE-GUARD; the reason is required and printed);
                  --purpose "<who: what>": the window title says which session runs the
                  rig and for what, e.g. "Winner session: menu terminal check")
                  --overscan: AGA rigs show the whole overscan picture (zoom = full), not the cropped 640x512 area;
                  --os <30|31|314|32|321|322|35|39>: boot the owner's clean installed
                  Workbench of that version (paths.OS_IMAGES; own copy per rig,
                  --fresh copies it anew; the Kickstart goes with it)
                  --screen <aga4|aga8|aga|aga256|aga256lace|rtg>: the Workbench screen mode from this start's first boot (as `rig.py aga8|aga|aga256|rtg`
                  without their reboot of a running rig; kept for later starts; rtg refused with --a500)
  rig.py aga8     Workbench on native AGA (PAL hires, 8 colours) from next boot
  rig.py aga      Workbench on native AGA (PAL hires, 16 colours) from next boot
  rig.py rtg      Workbench back on the graphics card from next boot
  (The screen mode is the Workbench's ScreenMode prefs, not the config: the
  owner's way, 2026-09-29. aga/rtg need the rig up and reboot it.)
  rig.py hold     [--hours N] [--release] [--foreground]: keep a running rig up for an eye check -- a detached process holds
                  paths.long_run() for N hours (default 4) so the watchdog below never stops it; ends on time, on
                  `rig.py stop`, on `hold --release` or when the rig stops; `rig.py status` shows it (hold.pid in the rig folder)
  rig.py watchdog the idle watchdog `start` launches (--idle-minutes N, default 15, 0 = off): stops the rig after N
                  minutes with no ami/typewin/wasabi command (paths.LAST_COMMAND); never while a long run holds
                  paths.LONG_RUN (ami.py long, install) or within 5 s of a command; never rig 1
                  also cold-restarts (stop + start --keep-sys) a rig whose FS-UAE log gains 10+ "CPU reset"
                  lines in a minute: the 060 post-Guru Kickstart reset loop (RIG-RESET-LOOP)
  rig.py stop [--keep] [--force]   kill THIS rig only (matched by its config path, at kill time), then, for rig N > 1, remove its
                  build/rig<N> folder (as `clear`, files written on the rig saved first as for `gc`; never rig 1; not while the
                  emulator still runs). --keep leaves the folder: a script
                  that stops and starts again mid-run passes it, the folder holds its resumable verdict files
                  A rig whose owner.json names another --purpose and a live owner session is refused
                  ("[ERROR] rig N owned by <purpose>", rc 1) unless --force; `start` on such a running rig is refused the same way
  rig.py gc       sweep: remove every build/rig<N> (N > 1, not this rig's) with no emulator on it, no start.lock held and no command
                  for 2 hours, and every leftover build/rig*.del. A rig with a file build/rig<N>/keep stays. Each removal is printed and appended to build/rig-gc.log.
                  Before removing, it copies every file written on the rig (in the drive folders vtc, boot, work, os32,
                  os-<name>: missing from or different to the clone source, rig 1's VTC: or the OS32 tree; drives without
                  one: newer than the drive) to build/rig-saved/<N>/<date-time>/; a failed save keeps the folder ([ERROR]).
                  Files in the DH0: image sys.hdf that are new or differ in content from the master image (UPTERM_SYSTEM_HDF)
                  go to sys/ in the same folder (xdftool unpack, about 4 s; the master's digests are cached in
                  build/rig-saved/sys-master.json). `clear` and `stop` run the same save before they remove a folder.
                  `start` runs the same sweep first
  rig.py reboot   stop and start again with DH0: as the last run left it (a start clones it anew):
                  an install's writes survive. The last start's flags, with any given ones on top (a given
                  --purpose keeps --max / --os 32; a given machine or --os flag replaces only its own group)
  rig.py install  copy build/amiga/vtcon-handler to the VTC: drawer; the boot then puts
                  these builds over the copies a kit installed in SYS: (KIT_SHADOWS;
                  reboot the rig after install). The kit's own files are kept in
                  VTC:kit-orig and come back with `rig.py kit-restore` + a reboot.
  rig.py dopus [--own-screen]   install Directory Opus 5.104 once into this rig's host VTC: drawer (the archive's own Installer,
                  "Instead of Workbench") and record its S:User-Startup block + stamp there; every later
                  clone start then boots 5.104 as the Workbench (default; --no-dopus skips it, no stamp: [WARN], 5.82);
                  --own-screen also writes the saved environment that puts DOpus on its own 1344x1080 screen (DOPUS.1)
  rig.py clear    remove this rig's build/rig<N> folder (rig 1 only with --rig1); refused while its fs-uae runs (stop it first); retried, [ERROR] if it stays
  rig.py status   is it up (wasabid ping)
  rig.py upterm-sync [--check]   programs in the rig's real UP-Term:bin vs build/amiga: --check prints [WARN] N stale or [OK]; else puts the build copies and reads back (start runs the check)
  rig.py start --mmu   the 68060 with an MMU (slower, no JIT), for MuForce
  rig.py start --no-jit   the same machine with the JIT compiler off and no MMU added (JIT bug or guest bug?)
  rig.py muforce on|off|log   MuForce crash reports on the rig (tools/rig/muforce.py)
  rig.py start --debugger   FS-UAE's console debugger (console_debugger = 1) on a FIFO: stdout/stderr in
                  build/rig<N>/debugger.log, input from build/rig<N>/debugger.in
  rig.py dbg "<line>"   one debugger line to that FIFO, e.g. "w 0 <addr> 4 W" (memwatch on writes), "g"
  rig.py softreset  SIGUSR2 to this rig's fs-uae: soft reset, works when the Amiga is hung (needs the patched build, see tools/rig/fsuae-debug.patch)
  rig.py dbgbreak   SIGUSR1 to this rig's fs-uae: enter the console debugger (needs a debug build, UPTERM_FSUAE=<binary>)
  rig.py wasabi on|off|snoop|debug|guru|ps   call trace, debug output, Guru, tasks (tools/rig/wasabi.py)

Kept output (reports, screenshots, verdicts) lives in build/rig-reports/rig<N>/ (paths.REPORTS), not here: stop deletes this folder.
Layout under build/rig/ (gitignored): sys.hdf (DH0:), boot/ (BOOTX:, boots
first: assigns, mounts XCON:, starts wasabid), vtc/ (VTC:, the binaries
under test), shots/.
"""
import contextlib, fcntl, filecmp, hashlib, io, json, os, pathlib, re, shutil, signal, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import a1200_drift
import paths
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import libguard
import kitset
import kitstamp
import user_startup
import wasabi as rigwasabi
import amiberry
import emuwin

ROOT = pathlib.Path(__file__).resolve().parents[2]
RIG = paths.RIG      # build/rig, or build/rig2 with UPTERM_RIG=2
AMIBERRY = paths.EMU == "amiberry"
CFG = RIG / ("vtcon-rig.uae" if AMIBERRY else "vtcon-rig.fs-uae")
# what the running emulator's command line carries: the config path, or for Amiberry the win/ drawer of title links
def emu_key(emu):
    """What `emu`'s command line carries (one rule for EMU_KEY and for stopping the emulator a rig is running)."""
    return str(RIG / "win") + "/" if emu == "amiberry" else str(RIG / "vtcon-rig.fs-uae")

EMU_KEY = emu_key(paths.EMU)
DBG_IN = RIG / "debugger.in"
DBG_LOG = RIG / "debugger.log"
# the last start's arguments (the machine: --a1200, --060, --kick ...). A reboot from another command
# (`rig.py aga`/`aga256`/`rtg`) boots with them, so the rig comes back as the same machine: the config is
# rewritten from the arguments on every start, and `rig.py aga` alone once turned an --a1200 rig into the
# default 060 + 1 GB machine, so a 68020 timing run measured the 060 (2026-10-19).
START_ARGS = RIG / "start.args"
OWNER_FILE = RIG / "owner.json"   # who started this rig: {"root": checkout that ran start, "purpose": --purpose text}
# the owner's system disk (2026-10-03: the rig's copy was taken from it;
# the old source sat in a session scratchpad that is gone). Only read: the
# rig works on its own copy, build/rig/sys.hdf.
SRC_HDF = paths.SYSTEM_HDF        # UPTERM_SYSTEM_HDF
# wasabid: the pinned build in build/wasabi (`make wasabi`), copied to boot/wasabid on every start; the port per
# rig and the rig key come from paths.py (wasabi_port, WASABI_KEY)
# The default ROM is the A1200 3.1, rev 40.68 (FS-UAE log: "KS ROM v3.1 (A1200) rev 40.68", 2026-10-29); --a500
# boots paths.ROM_A500 instead, as the A1200 ROM needs a 68020. --kick <file> boots another ROM
# (DP6 of the console.device plan); the config is rewritten on every start,
# so the next start without --kick is back on this one.
KICK = paths.KICKSTART
# the serial port: a file for traces (default), or --serial <path> (a host
# pty a test drives: tools/rig/getty_rig.py)
SERIAL = RIG / "serial.log"
if "--serial" in sys.argv:
    SERIAL = sys.argv[sys.argv.index("--serial") + 1]
# --os32: AmigaOS 3.2 (ledger T3; the owner's Replay runs 3.2): the 3.2.3
# Kickstart and the owner's installed 3.2 tree (a host drawer, its .uaem
# files carry the protection bits), copied once to build/rig/os32 -- the
# owner's tree is only read. Same boot drawer, VTC: and wasabid.
OS32 = "--os32" in sys.argv
OS32_SRC = paths.OS32_TREE        # UPTERM_OS32_TREE
OS32_KICK = paths.OS32_ROM        # UPTERM_OS32_ROM
if OS32:
    KICK = OS32_KICK
# --os <name>: boot a clean installed Workbench instead of sys.hdf or the 3.2
# tree (owner 2026-10-10: every rig boots a clean installed OS image). The
# owner's image (paths.OS_IMAGES, only read) is unpacked to the host directory <rig>/os-<name>/ (FS-UAE's hard drive),
# the rig's own copy; --fresh copies it anew (a clean system for this run).
# The system boots as a user's does: the rig's two hooks are lines appended
# to the copy's S:User-Startup (the originals are never written):
# VTC: assigned, BOOTX:go run. BOOTX: and VTCX: are data drives and do not
# boot (the image's priority is the higher). Names: 30 31 314 32 321 322 35 39.
OS_NAMES = {"30": "3.0", "31": "3.1", "314": "3.1.4", "32": "3.2", "321": "3.2.1", "322": "3.2.2",
            "35": "3.5", "39": "3.9"}
OS = sys.argv[sys.argv.index("--os") + 1] if "--os" in sys.argv else None
# --purpose "<who: what>": the session and task the rig serves, shown in the window title (title_line).
PURPOSE = " ".join(sys.argv[sys.argv.index("--purpose") + 1].split()) if "--purpose" in sys.argv[:-1] else None
if OS is not None and OS not in OS_NAMES:
    sys.exit("rig: --os %s: one of %s" % (OS, " ".join(OS_NAMES)))
# --screen <aga|aga256|rtg>: the Workbench screen mode of this start's first boot, as `rig.py aga|aga256|rtg` would set
# it, but with no reboot of a running rig (ST2 2026-11-27: Super Type's rigtest switched to AGA mid-test with `rig.py aga`
# and the reboot froze rig 30). It is written to RIG/screenmode.name before the clone, so later reboots keep it too.
# Without it a start keeps the last choice. --a500 has no graphics card: rtg is refused there.
SCREEN = sys.argv[sys.argv.index("--screen") + 1] if "--screen" in sys.argv[:-1] else None
if SCREEN is not None and SCREEN not in ("aga4", "aga8", "aga", "aga256", "aga256lace", "rtg"):
    sys.exit("rig: --screen %s: one of aga4 aga8 aga aga256 aga256lace rtg" % SCREEN)
if SCREEN == "rtg" and "--a500" in sys.argv:
    sys.exit("rig: --screen rtg: the --a500 machine has no graphics card")
FRESH = "--fresh" in sys.argv
# --keep-sys (internal, from `rig.py reboot`): this start boots the sys.hdf the last run left, no new clone
KEEP_SYS = "--keep-sys" in sys.argv
if OS in ("32", "321", "322"):
    KICK = OS32_KICK
elif OS == "314":
    KICK = paths.ROM314
if "--kick" in sys.argv:
    KICK = pathlib.Path(sys.argv[sys.argv.index("--kick") + 1]).expanduser()

# boot.log is truncated here, once per boot, before any writer: go runs beside the Startup-Sequence and the
# early shadows block in S:User-Startup can write first, so go only appends (a truncating go wiped those lines).
STARTUP = """DH0:C/Assign >NIL: SYS: DH0:
DH0:C/Assign >NIL: C: DH0:C
DH0:C/Assign >NIL: S: DH0:S
If EXISTS DH0:L
  DH0:C/Assign >NIL: L: DH0:L
EndIf
DH0:C/Assign >NIL: LIBS: DH0:Libs
DH0:C/Assign >NIL: DEVS: DH0:Devs
DH0:C/Assign >NIL: FONTS: DH0:Fonts
DH0:C/Assign >NIL: VTC: VTCX:
Echo >BOOTX:boot.log "boot started"
If EXISTS BOOTX:assigns.done
  C:Delete >NIL: BOOTX:assigns.done QUIET
EndIf
If EXISTS BOOTX:shadows.done
  C:Delete >NIL: BOOTX:shadows.done QUIET
EndIf
C:Run >NIL: C:Execute BOOTX:go
BOOTX:bootcap BOOTX:boot.console C:Execute DH0:S/Startup-Sequence
EndCLI >NIL:
"""
# BOOT-CONSOLE-CAPTURE: the Startup-Sequence runs in a CLI whose standard output is BOOTX:boot.console (bootcap,
# tools/rig/bootcap.c). `C:Execute DH0:S/Startup-Sequence >BOOTX:boot.console` left the file 0 bytes: Execute only puts
# the script in front of the calling shell's input and returns, the shell closes the redirect then and runs the
# script's lines with its own output. `Run >file` redirects Run alone (the file held "[CLI 3]", the child printed into
# a console window that raised IPrefs' screen-reset request; rig 150, 2026-11-05). bootcap writes "boot console open"
# first (BOOT_CONSOLE_MARKER), so a clean boot's file is not empty and start can tell capture from no capture.
# RIG-IPREFS-SYSREQ: the Startup-Sequence's own EndCLI now ends bootcap's child CLI only, so the boot shell
# (Process 1) needs its own EndCLI after bootcap returns; without it Process 1 stays alive, opens an "AmigaDOS"
# window, and that window holds IPrefs' reset-the-Workbench-screen request up (rig 146, vtcon-c1, 2026-11-05).
# LIBS: as the rig runs: the patched ixemul first, then the system's (with
# Classes and MUI), ncurses and AmiSSL's drawer. The boot script uses it, and
# install_rig.py puts it back after testing Install/Uninstall against the
# stock library. AmiSSL: S:User-Startup adds AmiSSL:Libs before go runs, and
# go's first line here assigns LIBS: anew, so without the last line
# amisslmaster.library was not found and every https request failed
# (amiga-pi: "Connection error.", 2026-10-13; tools/test_rig_libs.py). By its
# volume, not AmiSSL:, which a rig image without AmiSSL would ask for.
# The system disk's AmiSSL drawer holds amisslmaster.library but its AmiSSL/
# only as the kit's per-CPU subdrawers (68020-40/, 68060/), so the master found
# no LIBS:AmiSSL/amissl_v362.library: "Couldn't open AmiSSL!" and curl's rc 20
# (upkg_browse_rig step 0, 2026-10-21). VTC:amissl/AmiSSL holds the one library
# for the CPU this boot emulates, flat, as Install-AmiSSL lays it out
# (stage_amissl). The rig image has no AmiTCP and no usergroup.library: the
# kit's curl is the upterm-ports build on ixemul sockets (owner, 2026-10-27).
# VTC:ixp6 first makes Lock("LIBS:<system library>") fail (first directory only): loadresource_from_sys.
RIG_LIBS = ["Assign >NIL: LIBS: VTC:ixp6 DH0:Libs",
            "Assign >NIL: LIBS: DH0:Classes ADD",
            "Assign >NIL: LIBS: DH0:MUI/Libs ADD",
            "Assign >NIL: LIBS: VTC:pkgs/ncurses-5.5-1-p-bin-m68k/ixlibrary/sys/libs ADD",
            "Assign >NIL: LIBS: DH0:AmiSSL/Libs ADD",
            "Assign >NIL: LIBS: VTC:amissl ADD",
            "Assign >NIL: AmiSSL: DH0:AmiSSL"]   # AmiSSL:Certs for TLS peers (a fresh rig has no AmiSSL: after go; makerelease packer, 2026-11-24)
# BOOTX:s/startup-sequence makes the RIG_LIBS assigns itself, after VTC: and before the Startup-Sequence starts, when
# nothing else runs, so LIBS: is the same for every boot command; go and shadows-up see RIG_LIBS_DONE and skip theirs.
# (It was added against "'LIBS:diskfont.library' - object not found" on rig 29, taken for a race with go's assigns; the
# cause was Lock() on a multi-directory assign, loadresource_from_sys.)
# FailAt 21: an Assign to a package dir the rig lacks returns 20 and must not abort the boot script.
STARTUP = STARTUP.replace('Echo >BOOTX:boot.log "boot started"\n', 'Echo >BOOTX:boot.log "boot started"\n'
    "FailAt 21\nIf EXISTS VTC:ixp6/ixemul.library\n" + "".join("  DH0:C/" + l + "\n" for l in RIG_LIBS) +
    '  Echo >RAM:rig-libs-done "done"\n  Echo >>BOOTX:boot.log "LIBS: assigned in the boot script"\nEndIf\nFailAt 10\n', 1)

# The rig's lines in the system disk's S:Shell-Startup (go adds them once).
# The bare "Path >NIL: VTC:gg/bin ADD" an earlier go wrote raised "Please
# insert volume VTC" in every Shell that started before VTC: was assigned
# (go assigned it after its Wait 15), or on a boot without the rig; that
# requester kept Intuition from resetting the Workbench screen ("attempting
# to reset the Workbench screen") when Install CONSOLE DEVICE ran, and
# wasabid stopped answering until both were closed (2026-10-07).
# Assign EXISTS never asks for a volume.
# The drawer is tested too (SHELL-PATH-RC10, 2026-11-03): a rig whose VTC: has no gg/bin (a rig 91 build
# without the gg tree) still ran the Path line and every new Shell printed "Path failed returncode 10".
SHELL_STARTUP_PATH = ["Assign >NIL: VTC: EXISTS", "If NOT WARN",
                      "  If EXISTS VTC:gg/bin", "    Path >NIL: VTC:gg/bin ADD", "  EndIf", "EndIf"]
# The earlier forms of that block, which guard_shell_startup rewrites to SHELL_STARTUP_PATH.
OLD_SHELL_PATH_BLOCKS = [["Assign >NIL: VTC: EXISTS", "If NOT WARN", "  Path >NIL: VTC:gg/bin ADD", "EndIf"],
                         ["Path >NIL: VTC:gg/bin ADD"]]

# The kit's install copies the programs this repo builds into SYS: (L:, C:, DEVS:,
# UP-Term:bin), and what the system runs is those copies: XCON: is mounted from
# DEVS:DOSDrivers/XCON, Handler = L:vtcon-handler, and C: comes before the
# shell's path to VTC:. A `rig.py install` that writes only VTC: left a rig with
# a kit running the OLD handler (W-R1, 2026-10-13: three rig checks tested it).
# So the boot, before any of them is first used, puts the VTC: build over every
# copy the system already holds, and the C: commands the kit installs even where no kit put
# one (W-R4: plain `UPDemo` must run the build on every rig), after keeping the
# kit's own once in VTC:kit-orig. `kit-restore` makes the boot put those back.
USERLAND_SRC = ROOT / "build/dist/up-term/Files/userland/bin"
USERLAND_STAGE = "kit-userland"


def userland_names():
    if not USERLAND_SRC.is_dir():
        return []
    return sorted(f.name for f in USERLAND_SRC.iterdir()
                  if f.is_file() and re.fullmatch(r"[A-Za-z0-9._+-]+", f.name))

_WARNED_MISSING = set()

def userland_present():
    """userland_names() whose USERLAND_SRC file exists now. A name can vanish between the listing and the read (a rebuild
    of build/dist replaces the tree): refresh and build_drift then skip it and print one [WARN] line naming the missing
    files, instead of dying in read_bytes (RIG-REFRESH-CTAGS: FileNotFoundError .../userland/bin/ctags)."""
    names = userland_names()
    missing = [n for n in names if not (USERLAND_SRC / n).is_file()]
    new = sorted(set(missing) - _WARNED_MISSING)
    if new:
        _WARNED_MISSING.update(new)
        print("[WARN] rig %d: dist file(s) missing, skipped by the refresh: %s"
              % (paths.RIG_N, ", ".join(str(USERLAND_SRC / n) for n in new)))
    return [n for n in names if n not in missing]


def kit_entries(nofpu=False, m060=False):
    """kitset.derive for this tree and CPU: every file the kit installs, from install.dos, the userland and the staged
    libraries (the CPU only picks the staged ixemul and AmiSSL builds; the boot's shadow rows do not depend on it)."""
    return kitset.derive(ROOT, USERLAND_SRC, USERLAND_STAGE, paths.VENDOR,
                         paths.IXEMUL_LIB_SOFT if nofpu else paths.IXEMUL_LIB, paths.IXNET_LIB, m060,
                         libguard.require_clean_ixnet, paths.UPTERM_ROOT)


# (VTC: name, SYS: place, backup name), one row per derived file the boot shadows (kitset): nothing hand-listed,
# so a file install.dos gains (C:Reboot, C:UPTerm, C:uptelnet, UP-Term:bin/hl mdv ps rz sz top sh) is shadowed at once.
# The keymap rows are spelled by path, never ENVARC:/ENV: (kitset.SPELL).
def __getattr__(name):
    """KIT_SHADOWS, derived on first use: kitset.derive reads build/amiga, which a fresh worktree lacks at import."""
    if name == "SHADOWS_UP_SCRIPT":
        globals()[name] = _SHADOWS_UP_TEMPLATE % {
            "shadows": ind(kit_shadow_lines(False), 1), "shadows_up": ind(kit_shadow_lines(True), 1),
            "kit_stamp": ind(KIT_STAMP_BOOT, 1), "libs": "\n".join("      C:" + l for l in RIG_LIBS), "libs_done": RIG_LIBS_DONE}
        return globals()[name]
    if name == "KIT_SHADOWS":
        globals()[name] = [(e.vtc, e.dest, e.bak) for e in kit_entries() if e.shadow and not (A500 and e.dest in A500_NO_ADDONS)]
        return globals()[name]
    raise AttributeError(name)


def kit_shadows():
    return globals().get("KIT_SHADOWS") or __getattr__("KIT_SHADOWS")

def kit_shadow_src(name):
    """The host file the VTC: copy of a KIT_SHADOWS name comes from: dist/ for the files the kit
    copies from dist/ (a1200_drift.DIST_SOURCES), build/amiga for the programs, the dist userland for the
    kit-userland/ rows (upkg among them: the dist userland is the ports build the kit packs)."""
    if name.startswith(USERLAND_STAGE + "/"):
        return USERLAND_SRC / name.split("/", 1)[1]
    if kitset.addon_src(ROOT, name, paths.UPTERM_ROOT):    # C:Claude, C:amiga-pi come from their own build (kitset.ADDONS)
        return kitset.addon_src(ROOT, name, paths.UPTERM_ROOT)
    if A500 and name == "vtcon-handler":                    # the 68000 build, as in program_pairs
        return built_handler()
    return (ROOT / "dist" if name in a1200_drift.DIST_SOURCES else build_amiga()) / name


def q(path):
    """path as an AmigaDOS argument: quoted when it holds a space."""
    return '"%s"' % path if " " in path else path


def kit_guard(dest, body):
    """body only if dest exists. UP-Term: is asked with Assign EXISTS first: EXISTS on an
    assign that is not there (a rig with no kit) puts up a "insert volume" requester."""
    pre, post = [], []
    if dest.startswith("UP-Term:"):
        pre, post = ["C:Assign >NIL: UP-Term: EXISTS", "If NOT WARN"], ["EndIf"]
    return pre + ["If EXISTS %s" % q(dest)] + ["  " + l for l in body] + ["EndIf"] + post


def ind(text, n):
    return "\n".join("  " * n + l for l in text.splitlines())


def kit_shadow_lines(upterm):
    """The boot lines of KIT_SHADOWS: shadow, or restore when VTC:kit-restore exists. UP-Term:
    is the kit's assign from its User-Startup block, which has run only after go's Wait:
    upterm=True gives the UP-Term: places, False all the others."""
    shadows = [x for x in kit_shadows() if x[1].startswith("UP-Term:") == upterm]
    out = ["If NOT EXISTS VTC:kit-orig", "  C:MakeDir >NIL: VTC:kit-orig", "EndIf",
           "If EXISTS VTC:kit-restore"]
    for _, dest, bak in shadows:
        out += kit_guard(dest, ["If EXISTS VTC:kit-orig/%s" % bak, "  Copy >NIL: VTC:kit-orig/%s %s CLONE" % (bak, q(dest)), "EndIf"])
    # the kit's own files are back: the next shadowing boot runs the full pass (kitstamp)
    out.append("  C:Delete >NIL: VTC:%s QUIET" % kitstamp.STAMP)
    out.append("Else")
    body = []
    for src, dest, bak in shadows:
        copy = ["If EXISTS VTC:%s" % src]
        if dest.startswith("C:"):
            # a C: command the kit installs: on a rig with no kit it is put there too (W-R4)
            copy += ["  If EXISTS %s" % q(dest), "    If NOT EXISTS VTC:kit-orig/%s" % bak,
                     "      Copy >NIL: %s VTC:kit-orig/%s CLONE" % (q(dest), bak), "    EndIf", "  EndIf"]
            copy += ["  Copy >NIL: VTC:%s %s CLONE" % (src, q(dest)), "EndIf"]
            body += copy
            continue
        body += kit_guard(dest, copy[:1] + ["  If NOT EXISTS VTC:kit-orig/%s" % bak,
                                "    Copy >NIL: %s VTC:kit-orig/%s CLONE" % (q(dest), bak),
                                "  EndIf",
                                "  Copy >NIL: VTC:%s %s CLONE" % (src, q(dest)), "EndIf"])
    # RIG-SLOW-BOOT: a full pass already put this kit on this DH0: (kitstamp; the host drops the stamp when either changed)
    out += ["  If EXISTS VTC:%s" % kitstamp.STAMP, '    Echo >>BOOTX:boot.log "kit shadows skipped"', "  Else"]
    out += ["    " + l for l in body]
    out += ["  EndIf", "EndIf"]
    return "\n".join(out)


# after both shadow passes: the stamp that lets the next boot skip them (kitstamp). No VTC:kit-hash (a host that
# never ran kitstamp.check): the Copy fails quietly and every boot shadows, as before.
KIT_STAMP_BOOT = """If NOT EXISTS VTC:kit-restore
  If NOT EXISTS VTC:%(stamp)s
    C:Copy >NIL: VTC:%(hash)s VTC:%(stamp)s
  EndIf
EndIf""" % {"stamp": kitstamp.STAMP, "hash": kitstamp.HASH}


# LEGW: since Leg W the kit starts patina-flat from a S:Startup-Sequence block (before IPrefs) and Patina and
# patina-index from SYS:WBStartup icons (after LoadWB), none from S:User-Startup. The rig's shadow block is anchored
# before the User-Startup ';BEGIN UP-Term Patina' block of a clone made from an older kit (KIT_PATINA_BLOCK); with a
# current kit there is none, the block goes to the end of S:User-Startup, which still runs before both WBStartup
# programs. patina-flat starts before User-Startup exists, so a boot never gives it the shadowed build: the rig
# restarts it itself (patina_gui_rig.flat_boot).
# RIG-BOOT-STALE-BIN: the kit's S:User-Startup block `Run >NIL: UP-Term:bin/Patina` starts Patina (and the programs it
# starts from UP-Term:bin at boot, patina-flat BOOT) before BOOTX:go, which runs beside the Startup-Sequence, has copied
# the build over them: every boot-started program ran the previous build. The UP-Term: shadow pass therefore also runs
# from a rig-only block in S:User-Startup directly before the kit's Patina block (BOOTX:shadows-up); it leaves
# SHADOWS_UP_DONE, and go then skips its own pass (a rig with no Patina block has no such block: go runs the pass).
# The kit stamp stays in go: it must follow both passes, and go runs the other pass.
SHADOWS_UP_BLOCK = user_startup.RIG_SHADOWS_BLOCK
# PATINA-MENU-IXEMUL-BOOT-RACE: the kit's Patina block starts patina-menu, which needs ixemul v48 from LIBS:; the
# RIG_LIBS assigns lived only in go (async beside the Startup-Sequence), so the menu opened a "needs ixemul v48"
# requester and stayed in it. The same early block therefore makes the RIG_LIBS assigns and leaves RIG_LIBS_DONE; go
# then skips them (a second Assign ADD would list each path twice).
RIG_LIBS_DONE = "RAM:rig-libs-done"
KIT_PATINA_BLOCK = ";BEGIN UP-Term Patina"
# RIG-BLACK-SCREEN: the boot CLI writes to BOOTX:boot.console (bootcap), so nothing opened a screen before LoadWB and
# the window stayed black for the whole pass. BOOT-ECHO-WINDOW-FAILS: CON: is vtcon-handler here, and it never opens a
# closed Workbench (handler/pubscr.c, BOOT-31-WB-DEADLOCK), so the Echo's window alone failed. patina-flat PENS opens the
# Workbench first (OpenWorkBench, after IPrefs: right mode), as the kit's Flat-Pens block does at this boot point;
# LoadWB itself must stay after the pass, it starts WBStartup's Patina. The shadow rows say bare `Copy`, which the
# shell finds on the resident list, so C:Copy is loaded once instead of once per row (~550 rows).
_SHADOWS_UP_TEMPLATE = """FailAt 21
C:Assign >NIL: UP-Term: EXISTS
If NOT WARN
  If EXISTS UP-Term:bin/patina-flat
    UP-Term:bin/patina-flat PENS
  EndIf
EndIf
C:Echo >"CON:0/0/480/30/UP-Term rig/CLOSE" "UP-Term rig: copying the build (shadows-up)"
If WARN
  Echo >>BOOTX:boot.log "screen open FAILED (before shadows)"
Else
  Echo >>BOOTX:boot.log "screen opened (before shadows)"
EndIf
C:Resident >NIL: C:Copy PURE
Echo >>BOOTX:boot.log "early UP-Term shadows started (before Patina)"
C:Assign >NIL: VTC: EXISTS
If NOT WARN
%(shadows)s
  Echo >>BOOTX:boot.log "kit shadows done"
%(shadows_up)s
  Echo >>BOOTX:boot.log "early UP-Term shadows done (before Patina)"
%(kit_stamp)s
  If NOT EXISTS %(libs_done)s
    If EXISTS VTC:ixp6/ixemul.library
%(libs)s
      Echo >%(libs_done)s "done"
      Echo >>BOOTX:boot.log "early LIBS: assigns done (before Patina)"
    EndIf
  EndIf
  ; the handler is a shadowed file (L:vtcon-handler): mounted only after the shadow pass.
  ; RIG-XCON-DOUBLE-MOUNT: an installed kit's DEVS:DOSDrivers/XCON is already mounted by the Startup-Sequence
  ; (its handler is loaded on first open, after this pass); a second Mount printed "device XCON: is already mounted"
  ; before the Workbench opened. Mount only when no DOSDrivers entry exists, and log a failed Mount.
  If EXISTS DEVS:DOSDrivers/XCON
    Echo >>BOOTX:boot.log "XCON mounted (DOSDrivers)"
  Else
    C:Mount >NIL: XCON: FROM BOOTX:Mountlist
    If WARN
      Echo >>BOOTX:boot.log "XCON mount FAILED"
    Else
      Echo >>BOOTX:boot.log "XCON mounted"
    EndIf
  EndIf
  Echo >>BOOTX:boot.log "UP-Term shadows done"
  Echo >BOOTX:shadows.done "done"
EndIf
C:Resident >NIL: Copy REMOVE
"""
SHADOWS_UP_BLOCK_TEXT = ";BEGIN %s\nExecute BOOTX:shadows-up\n;END %s\n" % (SHADOWS_UP_BLOCK, SHADOWS_UP_BLOCK)


def user_startup_with_shadows_block(data):
    """data (S:User-Startup bytes) with the rig's shadow block directly before the kit's ';BEGIN UP-Term Patina' block;
    an earlier copy of it is removed first. No Patina block: appended at the end (the pass is never in go, which runs
    beside the Startup-Sequence: RIG-GO-EARLY)."""
    data = user_startup.strip_upterm_blocks(data, SHADOWS_UP_BLOCK)
    at = data.find(KIT_PATINA_BLOCK.encode("latin-1"))
    if at < 0:
        if data and not data.endswith(b"\n"):
            data += b"\n"
        return data + SHADOWS_UP_BLOCK_TEXT.encode("latin-1")
    return data[:at] + SHADOWS_UP_BLOCK_TEXT.encode("latin-1") + data[at:]


# the boot's own UP-Term: assign (a kit's wins); install_rig.py runs it again when it has put the owner's add-ons back
UPTERM_ASSIGN = """C:Assign >NIL: UP-Term: EXISTS
If WARN
  C:Assign >NIL: UP-Term: VTC:%s
EndIf""" % paths.UPTERM_DRAWER

# RIG-NO-THEMES: the kit ships UP-Term:Patina/Themes and FONTS:JetBrainsMono.ttf; a rig whose kit is older or
# absent has neither (empty theme list, bitmap menu font). `install` stages both in VTC: (stage_patina_assets),
# the boot puts them where the kit would, only where they are missing.
PATINA_ASSETS_BOOT = """C:Assign >NIL: UP-Term: EXISTS
If NOT WARN
  If EXISTS VTC:patina-themes
    If NOT EXISTS UP-Term:Patina
      C:MakeDir >NIL: UP-Term:Patina
    EndIf
    If NOT EXISTS UP-Term:Patina/Themes
      C:MakeDir >NIL: UP-Term:Patina/Themes
    EndIf
    C:Copy >NIL: VTC:patina-themes/#? UP-Term:Patina/Themes CLONE
  EndIf
EndIf
If NOT EXISTS FONTS:JetBrainsMono.ttf
  If EXISTS VTC:fonts/JetBrainsMono.ttf
    C:Copy >NIL: VTC:fonts/JetBrainsMono.ttf FONTS: CLONE
  EndIf
EndIf"""

# The stack the boot gives wasabid (RIG-AGA-WASABID-STACK): Run inherits the boot shell's 4096 bytes otherwise.
WASABID_STACK = 262144

# KIT-WASABI-DOUBLE: the lines that start the rig's daemon, in go (fallback) and in BOOTX:wasabid-up (the early
# S:User-Startup block). wasabid refuses a second non-trial instance ("already running", RETURN_WARN), so whichever runs
# second is harmless; the early block makes the rig's daemon the one that wins the race against the kit's C:wasabid.
WASABID_START = """C:SetEnv wasabi.key %(key)s
; wasabid needs a real stack: Run gives it the boot shell's 4096 bytes, and on an AGA
; boot it stopped answering for good (RIG-AGA-WASABID-STACK, 2026-11-02)
C:Stack %(wasabid_stack)d
C:Run >NIL: <NIL: BOOTX:wasabid %(port)d name rig%(rign)d""" % {"port": paths.WASABI_PORT, "key": paths.WASABI_KEY, "rign": paths.RIG_N, "wasabid_stack": WASABID_STACK}
WASABID_UP_SCRIPT = """FailAt 21
Echo >>BOOTX:boot.log "early wasabid start (before the kit blocks)"
%s
""" % WASABID_START
WASABID_UP_BLOCK = user_startup.RIG_WASABID_BLOCK
WASABID_UP_BLOCK_TEXT = ";BEGIN %s\nExecute BOOTX:wasabid-up\n;END %s\n" % (WASABID_UP_BLOCK, WASABID_UP_BLOCK)
KIT_BLOCK = ";BEGIN UP-Term"

# RIG-SOLIDWIN (owner 2026-11-03: "solid windows works ... now keep it in the rigs"): every rig moves windows opaque, as
# an installed kit does. The kit's Install starts C:SolidWin from its ';BEGIN UP-Term SolidWin' block and writes that
# block only when S:User-Startup does not spell "C:SolidWin"; the rig's block runs this script instead (it never spells
# the name), and the script starts SolidWin only while no such line is there, so an installed kit's block wins and
# SolidWin never runs twice. C:SolidWin is in the clone (a1200_drift.DIST_SOURCES); an --os tree has only the VTC: copy.
SOLIDWIN_UP_SCRIPT = """FailAt 21
C:Search >NIL: S:User-Startup "C:SolidWin"
If WARN
  Echo >>BOOTX:boot.log "rig SolidWin start (no kit SolidWin line)"
  If EXISTS C:SolidWin
    C:Run >NIL: <NIL: C:SolidWin
  Else
    If EXISTS VTC:solidwin/SolidWin
      C:Run >NIL: <NIL: VTC:solidwin/SolidWin
    EndIf
  EndIf
EndIf
"""
SOLIDWIN_UP_BLOCK = user_startup.RIG_SOLIDWIN_BLOCK
SOLIDWIN_UP_BLOCK_TEXT = ";BEGIN %s\nExecute BOOTX:solidwin-up\n;END %s\n" % (SOLIDWIN_UP_BLOCK, SOLIDWIN_UP_BLOCK)

# --openmui: what stage_openmui left in VTC:openmui goes where OpenMUI's installer puts it (Prefs, themes, UP-MCC themes)
OPENMUI_GO = """If EXISTS VTC:openmui
  C:MakeDir >NIL: ENVARC:OpenMUI ENVARC:OpenMUI/Themes ENVARC:OpenMUI/Themes/Old ENVARC:UP-MCC ENV:UP-MCC
  If EXISTS VTC:openmui/Prefs/OpenMUI
    If NOT EXISTS SYS:Prefs
      C:MakeDir >NIL: SYS:Prefs
    EndIf
    C:Copy >NIL: VTC:openmui/Prefs/#? SYS:Prefs CLONE
  EndIf
  If EXISTS VTC:openmui/Themes/OpenMUI
    C:Copy >NIL: VTC:openmui/Themes/OpenMUI/#? ENVARC:OpenMUI/Themes CLONE
  EndIf
  If EXISTS VTC:openmui/Themes/OpenMUI/Old
    C:Copy >NIL: VTC:openmui/Themes/OpenMUI/Old/#? ENVARC:OpenMUI/Themes/Old CLONE
  EndIf
  If EXISTS VTC:openmui/Themes/UP-MCC
    C:Copy >NIL: VTC:openmui/Themes/UP-MCC/#? ENVARC:UP-MCC CLONE
    C:Copy >NIL: VTC:openmui/Themes/UP-MCC/#? ENV:UP-MCC CLONE
  EndIf
  Echo >>BOOTX:boot.log "OpenMUI prefs and themes installed"
EndIf"""

GO = """FailAt 21
Echo >>BOOTX:boot.log "go started"
C:Wait 15
Echo >>BOOTX:boot.log "wait done"
; BOOTX:s/startup-sequence runs go beside DH0:S/Startup-Sequence, which makes
; ENV: (Assign ENV: RAM:ENV) only after SetPatch and its own Wait; go's SetEnv
; lines below would raise "Please insert volume ENV:" when it is late
; (RIG-ENV-RACE). Assign EXISTS never asks for a volume.
Lab envwait
C:Assign >NIL: ENV: EXISTS
If WARN
  C:Wait 1
  Skip envwait BACK
EndIf
Echo >>BOOTX:boot.log "env ok"
C:Assign >NIL: ETC: VTC:etc
; /tmp: the kit puts "Assign TMP: T:" in S:User-Startup; a rig with no kit has it from here
C:Assign >NIL: TMP: T:
If NOT EXISTS %(libs_done)s
  C:Assign >NIL: LIBS: VTC:pkgs/ncurses-5.5-1-p-bin-m68k/ixlibrary/sys/libs ADD
EndIf
; UP-Term as the owner uses it on the rig: the patched ixemul first in
; LIBS: (Classes and MUI stay), PTY: and IXPIPE:, and GG: for /gg/bin/sh
; (vsh), as the kit sets it up. VTC: is assigned in BOOTX:s/startup-sequence,
; before the system's Startup-Sequence runs anything.
If EXISTS %(libs_done)s
  Echo >>BOOTX:boot.log "LIBS: assigned before Patina"
Else
  If EXISTS VTC:ixp6/ixemul.library
%(libs)s
    Echo >%(libs_done)s "done"
  EndIf
EndIf
%(openmui_go)s
C:Assign >NIL: PTY: EXISTS DEVICES
If WARN
  C:Mount >NIL: PTY: FROM VTC:ptymount
EndIf
C:Assign >NIL: IXPIPE: EXISTS DEVICES
If WARN
  C:Mount >NIL: IXPIPE: FROM VTC:ixpipemount
EndIf
If EXISTS VTC:gg/bin/sh
  C:Assign >NIL: GG: VTC:gg
  ; the Unix commands (ls, dircolors, ...) on every Shell's command path,
  ; as the kit puts UP-Term:bin there. wasabid gives its commands a
  ; bare path (Current_directory, C:), so a Path here would not reach the
  ; windows: S:Shell-Startup runs in each new Shell. Added once, guarded
  ; (SHELL_STARTUP_PATH): the disk boots without the rig too.
  C:Search >NIL: S:Shell-Startup "VTC:gg/bin" QUIET
  If WARN
%(shellpath)s
  EndIf
EndIf
; UP-Term: for the rig with no kit installed (UT1): the glyph pages are read
; through UP-Term:unifont/ and UP-Term:emoji/ (render/unifont.h, emoji.h), and
; `install` puts them in VTC:Apps (a drawer, not the root of VTC:: dd_dir asks UP-Term: for a
; directory and a device root is not one). A kit's assign wins: its block in
; S:User-Startup either ran already (the assign exists) or runs later and
; replaces this one. ENVARC:up-term/Dir is no sign of a kit: an installer_rig
; run can leave it naming a drawer it deleted (rig 1, 2026-10-13).
%(upterm_assign)s
%(patina_assets)s
; no global TERM: a kit sets none either (vsh sets it in UP-Term windows, and a
; ROM CON: window with TERM=vtcon would be sent xterm sequences)
C:SetEnv TERMINFO /VTC/terminfo
C:SetEnv TERMCAP /etc/termcap
; the UP-Term icon beside Shell in SYS:System, as install.dos puts it there (its
; tool UP-Term:bin/vsh is in VTC:Apps, rig.py install); a kit's own icon stays.
; Only through an assign that exists: EXISTS on a missing UP-Term: puts up
; "Please insert volume UP-Term" and the boot waits there for ever.
C:Assign >NIL: UP-Term: EXISTS
If NOT WARN
  If EXISTS UP-Term:UP-Term.info
    If NOT EXISTS SYS:System/UP-Term.info
      C:Copy UP-Term:UP-Term UP-Term:UP-Term.info SYS:System CLONE
    EndIf
  EndIf
EndIf
; and the Prefs icon in SYS:Prefs, a plain program icon as install.dos puts it there
C:Assign >NIL: UP-Term: EXISTS
If NOT WARN
  If EXISTS UP-Term:UP-Term-Prefs.info
    If NOT EXISTS SYS:Prefs/UP-Term-Prefs.info
      If NOT EXISTS SYS:Prefs
        C:MakeDir >NIL: SYS:Prefs
      EndIf
      C:Copy UP-Term:UP-Term-Prefs UP-Term:UP-Term-Prefs.info SYS:Prefs CLONE
    EndIf
  EndIf
EndIf
Echo >>BOOTX:boot.log "assigns done"
Echo >BOOTX:assigns.done "done"
Run >NIL: SYS:System/RexxMast
%(wasabid_start)s
Echo >>BOOTX:boot.log "wasabid started"
""" % {"wasabid_start": WASABID_START, "upterm_assign": UPTERM_ASSIGN, "patina_assets": PATINA_ASSETS_BOOT, "libs": "\n".join("    C:" + l for l in RIG_LIBS), "libs_done": RIG_LIBS_DONE,
       "openmui_go": OPENMUI_GO, "shellpath": "\n".join('    Echo >>S:Shell-Startup "%s"' % l for l in SHELL_STARTUP_PATH)}
# boot.log in the host drawer BOOTX: tells from the Mac how far a boot got
# (the rig's screen is not visible from here).
MOUNTLIST = """XCON:
   Handler   = VTC:vtcon-handler
   Priority  = 5
   StackSize = 16000
   GlobVec   = -1
#
"""

RW = "--ro" not in sys.argv
# --exact: 68020 cycle-exact, no JIT. Emulated time then counts cycles,
# not host speed: the only way to benchmark on a loaded host (JIT timings
# swung 10x with the owner's other emulators, 2026-09-29).
FAST = "--fast" in sys.argv   # the CPU as fast as the host runs it (an accelerator's order of speed, not a model of one)
# --stock: creep's conbench machine, his config A1200-Stock-net (ledger S1,
# 2026-10-04): amiga_model A1200 at FS-UAE's default accuracy (the model's
# own CPU timing, not our overrides), 2 MB chip RAM, no fast RAM, no FPU, no
# graphics card, bsdsocket only. Our default rig has 8 MB fast + 64 MB Z3:
# CCON 1.2.7 ran 38.32 s on it in 77x20 and 86.46 s on his.
STOCK = "--stock" in sys.argv
# --060: the maxed-out machine next to the stock one (owner 2026-10-05: "max
# the amiga with 060 too a 020 is not good enough", ledger W41): a 68060 with
# its FPU, the CPU as fast as the host runs it, 128 MB Zorro III fast RAM.
# 68060-NOMMU: plain "68060" turns on MMU emulation, which is slow and rules
# out the JIT (owner 2026-10-05). FS-UAE executes the 060's unimplemented
# integer/FPU instructions itself
# (uae_cpu/fpu_no_unimplemented false), so no 68060.library is needed.
# --max: the --060 machine with as much Zorro III RAM as FS-UAE gives
# (owner 2026-10-07: "max it for the next run").
# The default machine is this one (owner 2026-10-13: every test rig runs as the 060 at full speed; a 68020 at
# real speed made an install take ages). --a1200 asks for the stock 68020 at real speed (timing runs);
# --stock, --exact and --fast are their own machines and keep the 020.
A1200 = any(f in sys.argv for f in ("--a1200", "--stock", "--exact", "--fast"))
# --a500: a 68000 at 7 MHz, cycle-exact, for the 68000 speed (vtcon plan W7, T1 pre-check 2): amiga_model A500
# (OCS, the model's 512 KB chip + 512 KB slow RAM) with 8 MB Zorro II fast RAM as an A590 or a sidecar gives it,
# no FPU, no graphics card, on paths.ROM_A500 (the A500/A600/A2000 3.1, 40.63) unless --kick names another ROM.
# A later command (`rig.py install`, `wasabi` ...) has no --a500 of its own: the rig's start.args record decides, so it
# does not refresh the 68020 handler into a running A500 rig (XCON-68000-HANDLER gap, 2026-12-06). A start uses its argv.
def recorded_a500(argv=None, start_file=None):
    argv = sys.argv if argv is None else argv
    if "--a500" in argv:
        return True
    if argv[1:2] == ["start"]:
        return False
    try:
        return "--a500" in json.loads(pathlib.Path(start_file or START_ARGS).read_text())
    except (OSError, ValueError):
        return False
A500 = recorded_a500()
# DOpus 5.104 (LoadDB, DirectoryOpus) needs a 68020: on the 68000 LoadDB raises alert #00068020 as C:LoadWB and no Workbench opens.
NO_DOPUS = "--no-dopus" in sys.argv or A500
if A500 and "--kick" not in sys.argv:
    KICK = paths.ROM_A500   # the A1200 ROM needs a 68020; FS-UAE stops at once on a 68000
# --ks13: the --a500 machine (same cycle-exact calibration) on paths.ROM_KS13, booting a copy of paths.ADF_WB13 (start_ks13)
KS13 = "--ks13" in sys.argv
A500 = A500 or KS13
if KS13 and "--kick" not in sys.argv:
    KICK = paths.ROM_KS13
# --overscan: AGA rigs show the whole overscan picture (FS-UAE zoom = full) instead of the cropped 640x512 area, so a
# program that fills the Overscan prefs area (Selecta Fill Screen, I566) can be seen edge to edge. Other rigs keep the crop.
# --openmui <dir>: stage <dir>/Libs/muimaster.library + Libs/mui/* into the rig's LIBS: before boot (stage_openmui)
OPENMUI = sys.argv[sys.argv.index("--openmui") + 1] if "--openmui" in sys.argv else ""
OPENMUI_EXTRAS = sys.argv[sys.argv.index("--openmui-extras") + 1] if "--openmui-extras" in sys.argv else ""
OVERSCAN = "--overscan" in sys.argv
MAX = "--max" in sys.argv or not (A1200 or A500)
M060 = "--060" in sys.argv or MAX
# --ram N: the 060 machines with about N MB of fast RAM (8 MB Zorro II + a Zorro III board) instead of the 1 GB
# --max gives, so a rig can stand in for a real accelerator card (owner 2026-10-29 for the Selecta rig 2: 256).
# A Zorro III board comes only in power-of-two sizes: 248 MB (N-8) left AmigaOS with no Zorro III RAM at all
# (Selecta rig 2, 2026-10-29), so the board is N-8 rounded up to the next power of two (256 -> 256 MB, 264 in total).
RAM_MB = int(sys.argv[sys.argv.index("--ram") + 1]) if "--ram" in sys.argv else 0
Z3_MB = 1 << (RAM_MB - 9).bit_length() if RAM_MB > 8 else 0
# --mmu: the 68060 with its MMU emulated (FS-UAE "68060", no JIT, slower): what MuForce needs
# (`rig.py muforce`). Only on the 060 machines; the next start without it is back on 68060-NOMMU.
# --nofpu: a machine with no FPU (the soft-float ixemul.library, (database "fpu") NOFPU). The 060 machines
# become the 68LC060 (FS-UAE's cpu key; the LC has no FPU and no MMU), the 020 machine drops its fpu key.
NOFPU = "--nofpu" in sys.argv
# --no-060lib: the 060 machine (FPU kept) booted with none of paths.libs060() in Libs: (RIG31-RESET-LOOP, s40: is the
# `crashme illegal` reset loop of the 3.1 060 rig the CPU or 68060.library?). The 68040.library stub stays.
NO060LIB = "--no-060lib" in sys.argv
# --keep-060lib=68060.library,mmu.library: with --no-060lib, these Libs: names are put back (which lib loops, s40)
KEEP060LIB = tuple(sys.argv[[a.startswith("--keep-060lib=") for a in sys.argv].index(True)].split("=", 1)[1].split(",")) \
    if any(a.startswith("--keep-060lib=") for a in sys.argv) else ()
MMU = "--mmu" in sys.argv and M060 and not NOFPU
# --no-jit: the plain machine with the JIT compiler off (FS-UAE jit_compiler = 0, Amiberry cachesize=0), no MMU added: tells a JIT bug from a guest bug
NOJIT = "--no-jit" in sys.argv
# I1145 startup bisect: --no-solidwin starts no SolidWin (the rig's solidwin-up only logs, the kit's SolidWin block is
# stripped from the clone); --no-patina-block strips what starts Patina from the clone (WBStartup icons, Startup-Sequence flat block, an older kit's User-Startup block)
NOSOLIDWIN = "--no-solidwin" in sys.argv
NOPATINABLOCK = "--no-patina-block" in sys.argv
DEBUGGER = "--debugger" in sys.argv   # FS-UAE's console debugger on a FIFO (debugger_lines, dbg)
EXACT = "--exact" in sys.argv  # read-only DH0: makes "write protected" requesters that stall the rig


def os32_hd_layout():
    """SYS:L as an installed 3.2 has it. The owner's tree has the Workbench3.2
    floppy's layout (S:Startup-Sequence is Startup-Sequence_LD 47.4): no
    SYS:L, so its "IF NOT EXISTS SYS:L / Assign L: Extras3.2:L DEFER" made
    L: a deferred assign to a disk that is never in a drive, and anything
    that touched L: (Install's Copy to L:, Uninstall's Delete of
    L:vtcon-handler, a DOSDriver's Handler = L:...) put up "insert volume
    Extras3.2" and stalled the rig (2026-10-07). A hard-disk install has
    SYS:L: Install3.2's Install script assigns L: to <target>/L and copies
    the Extras3.2 disk's L drawer there. This does the same, once, from the
    3.2 CD's Extras3.2.adf (amitools' xdftool)."""
    sysl = RIG / "os32/L"
    if sysl.exists():
        return
    adf = RIG / "os32/media/AmigaOS3.2CD/ADF/Extras3.2.adf"
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    if not adf.exists() or not os.path.exists(xdf):
        sys.exit("rig: SYS:L is missing and cannot be made (needs %s and xdftool: pip install amitools)" % adf)
    tmp = RIG / "os32-extras.tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    subprocess.run([xdf, str(adf), "unpack", str(tmp)], check=True, capture_output=True)
    shutil.copytree(tmp / "L", sysl)
    shutil.rmtree(tmp)
    print("made SYS:L from Extras3.2.adf:", ", ".join(sorted(p.name for p in sysl.iterdir())))

OS_HOOKS = "Assign >NIL: VTC: VTCX:\nRun >NIL: C:Execute BOOTX:go\n"

# BOOT-CONSOLE-OS: an --os rig boots the copy's own S:Startup-Sequence, not BOOTX:s/startup-sequence (STARTUP), so
# the bootcap line there never ran and every --os start failed the "boot console open" gate (rig 96, 2026-11-05).
# W8a (2026-11-09): the first fix moved the image's sequence to S:Startup-Sequence.os behind a wrapper, so the file the
# Installer edits had no IPrefs line and instssblock.sh could not put the Patina-Flat block in. The real sequence now
# stays at S:Startup-Sequence, as on a real system; a marked prefix on its first lines re-runs it once through bootcap
# (guarded by RAM:.bootcap, which the inner run finds and skips). The markers are not "UP-Term" ones: Uninstall's
# unstartup.sh strips those.
OS_BOOTCAP_BEGIN = ";BEGIN rig bootcap"
OS_BOOTCAP_END = ";END rig bootcap"
OS_STARTUP_PREFIX = (OS_BOOTCAP_BEGIN + "\nIf NOT EXISTS RAM:.bootcap\n  Echo >RAM:.bootcap \"\"\n"
                     "  BOOTX:bootcap BOOTX:boot.console C:Execute S:Startup-Sequence\n  EndCLI >NIL:\nEndIf\n" + OS_BOOTCAP_END + "\n")
OS_STARTUP_ORIG = "Startup-Sequence.os"   # the earlier design's moved copy; folded back by os_tree_bootcap


def os_tree_bootcap(tree):
    """The --os copy's S:Startup-Sequence runs through BOOTX:bootcap, every start: the rig prefix is put on its first
    lines once. A copy made by the earlier wrapper design (S:Startup-Sequence.os holds the real sequence) is folded back."""
    s = pathlib.Path(tree) / "S"
    seq, old = s / "Startup-Sequence", s / OS_STARTUP_ORIG
    if old.exists():
        old.replace(seq)
    if not seq.exists():
        sys.exit("rig: %s has no S:Startup-Sequence" % tree)
    text = seq.read_text()
    if OS_BOOTCAP_BEGIN not in text:
        seq.write_text(OS_STARTUP_PREFIX + text)

RIG_MUTE_FLAG = pathlib.Path.home() / ".config" / "upterm" / "rig-mute"


# Rigs start silent (owner 2026-10-30: a rig played a song into a meeting,
# twice). start --sound gives Paula volume 100; the rig-mute flag file still
# wins over --sound, so the owner can silence every session's rigs at once.
SOUND = "--sound" in sys.argv
# start --no-clipboard turns FS-UAE clipboard sharing off, so a crash hunt can rule out the
# host clipboard being copied into guest memory while it runs (NVIM-HEAP-CORRUPT, 2026-10-31)
CLIPBOARD = "--no-clipboard" not in sys.argv


def rig_volume():
    """Paula volume for a new rig: 100 only with --sound and no rig-mute flag file, else 0."""
    return 100 if SOUND and not RIG_MUTE_FLAG.exists() else 0


def xdf_unpack(image, tmp):
    """xdftool unpack of an ADF/HDF volume into the new directory tmp (an RDB hard disk file such as sys.hdf: its first
    partition, DH0:). The image is only read (-r). Returns tmp/<volume name>, the volume's file tree; next to it xdftool
    leaves <volume name>.xdfmeta (protection bits, dates, comments). Raises OSError when xdftool fails."""
    tmp = pathlib.Path(tmp)
    shutil.rmtree(tmp, ignore_errors=True)
    tmp.mkdir(parents=True)
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    try:
        r = subprocess.run([xdf, "-r", str(image), "unpack", str(tmp)], capture_output=True, text=True)
    except OSError as e:
        raise OSError("xdftool could not unpack %s: %s" % (image, e))
    metas = list(tmp.glob("*.xdfmeta"))
    if r.returncode != 0 or len(metas) != 1:
        raise OSError("xdftool could not unpack %s: %s" % (image, (r.stderr or r.stdout).strip()[-200:]))
    return tmp / metas[0].name[:-len(".xdfmeta")]

def unpack_volume(image, dst):
    """The whole file tree of an ADF/HDF volume as a host directory FS-UAE
    mounts (its free space is the Mac's): xdftool unpack, then the protection
    bits, dates and comments of its .xdfmeta file written as FS-UAE's .uaem
    sidecar files (flags in hspa rwed order, date, comment). The image is only
    read. Returns the volume's name."""
    tmp = pathlib.Path(str(dst) + ".unpack")
    try:
        vol = xdf_unpack(image, tmp).name
    except OSError as e:
        sys.exit("rig: %s" % e)
    for line in (tmp / (vol + ".xdfmeta")).read_text(encoding="utf-8", errors="replace").splitlines():
        path, _, rest = line.partition(":")
        if rest.startswith("DOS"):
            continue    # the volume's own line (file system type, dates)
        flags, date, comment = (rest.split(",", 2) + ["", ""])[:3]
        f = "".join(c if c in flags else "-" for c in "hsparwed")
        m = re.match(r"(\d\d)\.(\d\d)\.(\d{4}) (\S+)", date)
        when = "%s-%s-%s %s" % (m.group(3), m.group(2), m.group(1), m.group(4)) if m else "1978-01-01 00:00:00.00"
        target = tmp / vol / path
        if target.exists():
            pathlib.Path(str(target) + ".uaem").write_text("%s %s %s\n" % (f, when, comment))
    shutil.rmtree(dst, ignore_errors=True)
    shutil.move(str(tmp / vol), str(dst))
    shutil.rmtree(tmp)
    return vol

# The RTG driver the clean OS images lack (3.1: no uaegfx, no Picasso96): the files FS-UAE's graphics_card = uaegfx
# needs, taken from the master system disk (paths.SYSTEM_HDF, only read), so `rig.py rtg` has a mode to switch to.
OS_RTG_FILES = ["Devs/Monitors/uaegfx", "Devs/Monitors/uaegfx.info", "Libs/Picasso96API.library",
                "Libs/Picasso96/emulation.library", "Libs/Picasso96/rtg.library", "Libs/Picasso96/fastlayers.library"]

def os_tree_rtg(dst):
    """RTG-RESET-LOOP: put the uaegfx Picasso96 driver into a clean --os tree that has none (once, when the tree is made)."""
    if (dst / "Devs/Monitors/uaegfx").exists():
        return
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    paths.require_input(SRC_HDF, "UPTERM_SYSTEM_HDF", "the system disk image (source of the uaegfx RTG driver)")
    for rel in OS_RTG_FILES:
        out = dst / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([xdf, str(SRC_HDF), "read", rel, str(out)], check=True, capture_output=True)

def drop_060_libs(libs_dir, keep=()):
    """--no-060lib on a host-directory system: delete the libs060() names from <tree>/Libs (the tree keeps earlier runs
    and the clean image may ship its own 68060.library)."""
    for lib, name, var in paths.libs060():
        if name in keep:
            paths.require_input(lib, var, name)
            shutil.copyfile(lib, pathlib.Path(libs_dir) / name)
        else:
            (pathlib.Path(libs_dir) / name).unlink(missing_ok=True)

def os_image_copy():
    """<rig>/os-<name>/ (a host directory, FS-UAE's hard drive) from the owner's
    clean image (once, or anew with --fresh), the two hooks appended to its
    S:User-Startup; with --060/--max also the 68060.library. A directory and
    not an HDF copy: the clean images are 12 MB, a real system disk is far
    larger (owner 2026-10-11)."""
    dst = RIG / ("os-%s" % OS)
    label = RIG / ("os-%s.label" % OS)
    if not dst.exists() or not label.exists() or FRESH:
        src = paths.OS_IMAGES / ("Workbench_%s.hdf" % OS_NAMES[OS])
        paths.require_input(src, "UPTERM_OS_IMAGES", "the clean Workbench %s image" % OS_NAMES[OS])
        label.write_text(unpack_volume(src, dst))
        kitstamp.drop(RIG / "vtc")   # a new DH0: holds none of the shadows
        us = dst / "S/User-Startup"
        prior = us.read_text(errors="replace") if us.exists() else ""
        us.write_text(prior + ("" if prior.endswith("\n") or not prior else "\n") + OS_HOOKS)   # 3.2.2 ends its comment box without a newline: the first hook line was part of it (VTC: never as
        # the Workbench in 256 colours (rig.py aga256's file): the clean images have AGA only and a Workbench of few
        # colours, whose full colour map gives UP-Term's windows no pens for the xterm 256 colours (cube_rig,
        # screen_rig, tmux_rig: every colour the nearest Workbench pen; owner 2026-10-11)
        sm = RIG / "vtc/screenmode.aga256.prefs"
        paths.require_input(sm, "UPTERM_RIG", "the rig's 256-colour ScreenMode prefs (VTC:screenmode.aga256.prefs)")
        (dst / "Prefs/Env-Archive/Sys").mkdir(parents=True, exist_ok=True)
        shutil.copyfile(sm, dst / "Prefs/Env-Archive/Sys/screenmode.prefs")
        os_tree_rtg(dst)
    if not (dst / "C/Installer").exists():
        # the clean 3.0/3.1 installs have no Installer (it is on the Install disk)
        paths.require_input(paths.INSTALLER, "UPTERM_INSTALLER", "an Installer program")
        shutil.copyfile(paths.INSTALLER, dst / "C/Installer")
    if M060:
        if NO060LIB:
            drop_060_libs(dst / "Libs", KEEP060LIB)
        elif not NOFPU:   # on the FPU-less 68LC060 SetPatch's Phase5 68060.library Gurus 80000006 before ENV: (rig 4, 2026-10-23)
            for lib, name, var in paths.libs060():
                paths.require_input(lib, var, name)
                shutil.copyfile(lib, dst / "Libs" / name)
        paths.require_input(paths.LIB68040, "UPTERM_LIB68040", "the 68040.library stub")
        shutil.copyfile(paths.LIB68040, dst / "Libs/68040.library")

def fresh_sys_hdf():
    """RIG/sys.hdf as a new APFS clone of the master image: instant, and no disk used until the rig writes into it.
    Every start does this, so what a killed, crashed or hung run left in DH0: (S:User-Startup blocks, ENVARC:, assigns,
    a planted file) never reaches the next boot (owner 2026-10-24, RIG-FRESH-SYS). A full 1.5 GB copy is never the
    fallback: the host disk has no room for one per rig."""
    paths.require_input(SRC_HDF, "UPTERM_SYSTEM_HDF", "the system disk image")
    dst = RIG / "sys.hdf"
    new = RIG / "sys.hdf.new"
    RIG.mkdir(parents=True, exist_ok=True)   # a rig number that never ran has no dir yet (RIG-CLONE-NEW-NUMBER)
    new.unlink(missing_ok=True)
    r = subprocess.run(["cp", "-c", str(SRC_HDF), str(new)], capture_output=True, text=True)
    if r.returncode != 0:
        new.unlink(missing_ok=True)
        sys.exit("rig: cannot clone the system disk %s to %s (cp -c: %s). The rig needs an APFS clone: a full 1.5 GB "
                 "copy would fill the host disk." % (SRC_HDF, dst, r.stderr.strip() or r.returncode))
    os.replace(new, dst)
    kitstamp.drop(RIG / "vtc")   # a new DH0: holds none of the shadows

def sys_hdf_cpu_lib(image):
    """The rig's own sys.hdf copy follows the machine: no Libs/68060.library on the FPU-less 68LC060 (SetPatch loads it
    and it Gurus 80000006 before ENV:, rig 4 2026-10-23), the paths.libs060() set on a 060 with FPU; other CPUs untouched.
    The set is written even where the master image already has a 68060.library: the master's is Phase5's 44.3, whose
    SetPatch run resets OS 3.1 in a loop (paths.LIB68060)."""
    if not M060:
        return
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    have = subprocess.run([xdf, str(image), "list", "Libs"], capture_output=True, text=True).stdout
    names = {l.split()[0] for l in have.splitlines() if l.split()}
    if NOFPU or NO060LIB:
        for _lib, name, _var in paths.libs060():
            if name in names and (NO060LIB or name == "68060.library"):
                subprocess.run([xdf, str(image), "delete", "Libs/" + name], check=True, capture_output=True)
        return
    for lib, name, var in paths.libs060():
        paths.require_input(lib, var, name)
        if name in names:
            subprocess.run([xdf, str(image), "delete", "Libs/" + name], check=True, capture_output=True)
        subprocess.run([xdf, str(image), "write", str(lib), "Libs/" + name], check=True, capture_output=True)

def kit_snapshot(src, dest):
    """Copy the host file src to dest once and return the md5 of those bytes. A rig start installs and checks that one
    copy, never the live build file: a `make` in the main checkout may rebuild src between the write and the read-back
    (RIG-START-MAKE-RACE)."""
    data = pathlib.Path(src).read_bytes()
    pathlib.Path(dest).write_bytes(data)
    return hashlib.md5(data).hexdigest()

def xdf_put(run, items, tag):
    """Make each (amiga path, host src, check or None) of items hold a snapshot of src (kit_snapshot) in the image run()
    opens, in batched xdftool calls (RIG-START-HOST-SLOW: one call per write, delete and read-back cost sys_hdf_kit
    48-163 s per start). Every target is read first and only the ones whose md5 differs from the snapshot are written;
    those are read back and compared, and check() runs on each snapshot and each read-back; any mismatch refuses the
    start."""
    snaps, back = RIG / "kit-snap.tmp", RIG / "kit-check.tmp"
    for t in (snaps, back):
        shutil.rmtree(t, ignore_errors=True)
        t.mkdir(parents=True)
    try:
        want = []
        for i, (_, src, check) in enumerate(items):
            want.append(kit_snapshot(src, snaps / str(i)))
            if check:
                check(snaps / str(i))
        def differing(idx):
            ops = []
            for i in idx:
                (back / str(i)).unlink(missing_ok=True)
                ops += ["+", "read", items[i][0], str(back / str(i))]
            if ops:
                run(*ops[1:], check=False)   # a missing file aborts the chain: it and every later one count as differing
            return [i for i in idx if not (back / str(i)).is_file()
                    or hashlib.md5((back / str(i)).read_bytes()).hexdigest() != want[i]]
        stale = differing(range(len(items)))
        if not stale:
            return
        listed, ops = {}, []
        for i in stale:
            if (back / str(i)).is_file():   # read above: it exists, so no listing is needed
                ops += ["+", "delete", items[i][0], "+", "write", str(snaps / str(i)), items[i][0]]
                continue
            parent, leaf = items[i][0].rsplit("/", 1)
            parts = parent.split("/")
            for depth in range(1, len(parts) + 1):
                d = "/".join(parts[:depth])
                if d not in listed:
                    r = run("list", d, check=False)
                    if r.returncode != 0:
                        run("makedir", d)
                    listed[d] = {l.split()[0] for l in r.stdout.splitlines() if l.split()} if r.returncode == 0 else set()
            if leaf in listed[parent]:
                ops += ["+", "delete", items[i][0]]
            ops += ["+", "write", str(snaps / str(i)), items[i][0]]
        run(*ops[1:])
        bad = differing(stale)
        for i in stale:
            if items[i][2] and i not in bad:
                items[i][2](back / str(i))
        if bad:
            sys.exit("rig: the clone's %s differs from %s after the write (%s)" % (items[bad[0]][0], items[bad[0]][1], tag))
    finally:
        shutil.rmtree(back, ignore_errors=True)
        shutil.rmtree(snaps, ignore_errors=True)

def sys_hdf_kit(image):
    """Every file the kit installs on the system disk equals what the current build would install (RIG-KIT-DERIVE;
    supersedes sys_hdf_ixnet, RIG-SYSHDF-EARLY). The master image holds older copies of files that load before
    BOOTX:go (ixnet.library 7a43f99c opened AmiTCP:libs: an 'insert AmiTCP:' requester on every rig; ixemul.library,
    up-console.device, C:vsh differ; ixnet refuses an ixemul of another revision), and install.dos files it lacks.
    kit_entries() is the set, derived (kitset.py); the clone gets each entry that has a place on the system disk, every
    file is read back and compared by md5, and the start is refused on any mismatch or when a source fails its check
    (ixnet: tools/libguard.py). The master image is never touched. The UP-Term: places live on the partition the
    kit's User-Startup assigns (sys_hdf_kit_upterm writes them there too); the boot still shadows them and the spelled
    keymap places from VTC: (KIT_SHADOWS, refresh_kit_shadows)."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    def run(*a, check=True):
        return subprocess.run([xdf, str(image), *a], check=check, capture_output=True, text=True)
    for e in kit_entries(NOFPU, M060):
        if e.clone:
            paths.require_input(e.src, "UPTERM_ROOT", e.src.name)
    xdf_put(run, [(e.clone, e.src, e.check) for e in kit_entries(NOFPU, M060) if e.clone], "RIG-KIT-DERIVE")
    sys_hdf_kit_upterm(image)

def system_user_startup(image):
    """S/User-Startup text of the system the rig boots, or None. An `--os <OS>` rig boots the host tree
    RIG/os-<OS> (its User-Startup carries the installer's UP-Term: assign), every other rig boots `image`."""
    if OS:
        f = RIG / ("os-%s" % OS) / "S/User-Startup"
        return f.read_text(errors="replace") if f.exists() else None
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    us = RIG / "user-startup.tmp"
    us.unlink(missing_ok=True)
    if subprocess.run([xdf, str(image), "read", "S/User-Startup", str(us)], capture_output=True).returncode != 0:
        return None
    text = us.read_text(errors="replace")
    us.unlink()
    return text

def upterm_assign(text):
    """(volume, directory) of the kit's `Assign UP-Term: "<vol>:<dir>"` line in a User-Startup text, or None."""
    m = re.search(r'^\s*Assign\s+UP-Term:\s+"?([^:"\s]+):([^"\s]*)"?', text or "", re.M | re.I)
    return (m.group(1), m.group(2).strip("/")) if m else None

def clone_upterm_place(image):
    """(partition, directory) of UP-Term: in the clone, or None. The kit's ';BEGIN UP-Term assign' block in
    S:User-Startup names a volume path ("Rushhours:Tools/UP-Term"); the volume is the RDB partition with that disk
    name (DH1 on the master image). A clone with no such block or no such partition has no UP-Term: of its own."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    a = upterm_assign(system_user_startup(image))
    if not a:
        return None
    vol, d = a[0].lower(), a[1]
    rdb = shutil.which("rdbtool") or str(pathlib.Path.home() / ".local/bin/rdbtool")
    info = subprocess.run([rdb, str(image), "info"], capture_output=True, text=True).stdout
    for part in re.findall(r"^Partition: #\d+ '([^']+)'", info, re.M):
        show = subprocess.run([xdf, str(image), "open", "part=" + part, "+", "root", "show"], capture_output=True, text=True).stdout
        n = re.search(r"disk name:\s*(.+)", show)
        if n and n.group(1).strip().lower() == vol:
            return part, d
    return None

def sys_hdf_kit_upterm(image):
    """sys_hdf_kit for the UP-Term: places (RIG-WARM-SRV-RACE). The master image's UP-Term:bin holds older Patina,
    patina-menu, patina-gui and patina-index (all four md5s differed from the build, 2026-10-28). On a fresh clone
    the kit's User-Startup line `Run >NIL: UP-Term:bin/Patina` started those while BOOTX:go's shadow Copy wrote the
    new ones over the same files, and the warm servers PATINA.MENUSRV/GUISRV never came up (3 of 3 fresh starts;
    every `rig.py reboot`, whose clone already held the copies, had them). The clone now gets every UP-Term: file of
    the kit before it boots, read back and compared by md5 like the system disk's; the boot's shadow then writes the
    same bytes."""
    place = clone_upterm_place(image)
    if not place:
        return
    part, base = place
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    def run(*a, check=True):
        return subprocess.run([xdf, str(image), "open", "part=" + part, "+", *a], check=check, capture_output=True, text=True)
    def amiga(dest):
        return "/".join(x for x in (base, dest[len("UP-Term:"):]) if x)
    xdf_put(run, [(amiga(e.dest), e.src, None) for e in kit_entries(NOFPU, M060) if e.dest.startswith("UP-Term:")],
            "RIG-WARM-SRV-RACE")

# RIG-START-BUILD-RACE: name -> bytes sys_hdf_upterm_bin put/found in the clone's UP-Term:bin. require_upterm_current
# compares the booted drawer against these, not the live build/amiga: a build landing mid-boot tore the rig down.
UPTERM_BIN_SNAPSHOT = {}

def sys_hdf_upterm_bin(image):
    """RIG-BLACK-SCREEN / RIG-START-SYNC: upterm_sync for the clone, on the host, before it boots. The master image's
    UP-Term:bin holds an old patina-flat (242884 bytes, before PENS, 93ebc21a), and the PENS block (KIT_PENS_BLOCK_TEXT)
    runs it without Run: an old binary took PENS for a resident start and held the boot CLI, C:LoadWB never ran, and on
    RTG rigs IPrefs' switch left no screen open ("screens: 00", rig 21, 2026-11-25). The Patina programs are not kit
    entries (sys_hdf_kit_upterm, KIT_SHADOWS never see them), so every build/amiga file the drawer holds is made current
    (ensure_built), written where it differs, and read back; the start is refused on a mismatch."""
    place = clone_upterm_place(image)
    # a worktree's build/amiga holds only what it built: without the main checkout's files (merge_build) the master's
    # old patina-flat stayed and held the boot CLI, no screen on 6/6 boots (NEWSHELL4, 2026-11-26)
    built = merge_build()
    if not place or not built.is_dir():
        return []
    part, base = place
    d = "/".join(x for x in (base, "bin") if x)
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    def run(*a, check=True):
        return subprocess.run([xdf, str(image), "open", "part=" + part, "+", *a], check=check, capture_output=True, text=True)
    r = run("list", d, check=False)
    if r.returncode != 0:
        return []
    listed = {l.split()[0].lower() for l in r.stdout.splitlines() if l.split()}
    held = [f.name for f in sorted(built.iterdir()) if f.is_file() and f.name.lower() in listed]
    if not held:
        return []
    ensure_built([built / n for n in held])   # before the compare: a rebuild after it would leave the drawer stale again
    snap = {n: (built / n).read_bytes() for n in held}   # one read: a build landing now cannot split compare/write/check
    tmp = RIG / "upterm-bin.tmp"
    put = RIG / "upterm-bin.put"
    def read_back(names):
        shutil.rmtree(tmp, ignore_errors=True)
        tmp.mkdir(parents=True)
        ops = []
        for n in names:
            ops += ["+", "read", d + "/" + n, str(tmp / n)]
        run(*ops[1:], check=False)
        return lambda n: (tmp / n).read_bytes() if n in names and (tmp / n).is_file() else None
    try:
        stale = stale_names(built, read_back(held), snap)
        UPTERM_BIN_SNAPSHOT.clear()
        UPTERM_BIN_SNAPSHOT.update(snap)
        if not stale:
            return []
        put.mkdir(parents=True, exist_ok=True)
        ops = []
        for n in stale:
            (put / n).write_bytes(snap[n])
            ops += ["+", "delete", d + "/" + n, "+", "write", str(put / n), d + "/" + n]
        run(*ops[1:])
        back = read_back(stale)
        bad = [n for n in stale if back(n) != snap[n]]
        if bad:
            sys.exit("rig: the clone's %s/%s differs from build/amiga after the write (RIG-BLACK-SCREEN)" % (d, ", ".join(bad)))
        print("[OK] put %d into the clone's %s: %s" % (len(stale), d, ", ".join(stale)))
        return stale
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
        shutil.rmtree(put, ignore_errors=True)

# The window manager's program before it became Winner. No pin builds it: build/amiga/Patina is a leftover of 1 Dec with the
# ARexx port PATINA, beside servers of the pins with the ports WINNER.MENUSRV/GUISRV.
OLD_WM = "Patina"

def sys_hdf_no_old_wm(image):
    """A fresh clone loses the master image's UP-Term:bin/Patina and its WBStartup icon. It started the pins' patina-gui and
    patina-menu but asked PATINA.* ports to end them, so both outlived it and held UP-Term:bin: upkg_rename_rig's four
    cases stopped in setup (2026-12-20). The base has no window manager; a test that needs one installs or starts it."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    subprocess.run([xdf, str(image), "delete", "WBStartup/%s.info" % OLD_WM], capture_output=True)   # absent: nothing to remove
    place = clone_upterm_place(image)
    if place:
        part, base = place
        subprocess.run([xdf, str(image), "open", "part=" + part, "+", "delete",
                        "/".join(x for x in (base, "bin", OLD_WM) if x)], capture_output=True)   # absent: the same

def user_startup_with_block_before_kit(data, name, text):
    """data (S:User-Startup bytes) with the rig block <name> (text) before the first kit ';BEGIN UP-Term' block, or at
    the end when no kit block is there (a kit installed later appends its blocks after it); an earlier copy is removed
    first."""
    data = user_startup.strip_upterm_blocks(data, name)
    at = data.find(KIT_BLOCK.encode("latin-1"))
    if at < 0:
        if data and not data.endswith(b"\n"):
            data += b"\n"
        return data + text.encode("latin-1")
    return data[:at] + text.encode("latin-1") + data[at:]


def user_startup_with_wasabid_block(data):
    """data with the rig's wasabid block before the kit's blocks (user_startup_with_block_before_kit)."""
    return user_startup_with_block_before_kit(data, WASABID_UP_BLOCK, WASABID_UP_BLOCK_TEXT)


def user_startup_with_rig_blocks(data):
    """Every rig-only block in S:User-Startup: the shadow block, then the wasabid and SolidWin blocks before the kit's
    blocks."""
    data = user_startup_with_wasabid_block(user_startup_with_shadows_block(data))
    return user_startup_with_block_before_kit(data, SOLIDWIN_UP_BLOCK, SOLIDWIN_UP_BLOCK_TEXT)


# PENS-BEFORE-LISTER (S92e): the kit block install.dos appends to S:User-Startup (same text). A clone of an image installed by
# an older kit lacks it, so the rig appends it like a fresh Install would (RIG-KIT-DERIVE: the clone boots what the build installs).
KIT_PENS_BLOCK = "UP-Term Flat-Pens"
KIT_PENS_BLOCK_TEXT = (";BEGIN UP-Term Flat-Pens\nAssign >NIL: Flat: EXISTS\nIf NOT WARN\n  If EXISTS Flat:patina-flat\n"
                       "    Flat:patina-flat PENS\n  EndIf\nEndIf\n;END UP-Term Flat-Pens\n")


def user_startup_with_kit_pens_block(data):
    """data with the kit's icon pens block at the end (after the assign block), when it is not there yet."""
    if (";BEGIN %s\n" % KIT_PENS_BLOCK).encode("latin-1") in data:
        return data
    if data and not data.endswith(b"\n"):
        data += b"\n"
    return data + KIT_PENS_BLOCK_TEXT.encode("latin-1")


def sys_hdf_shadows_block(image):
    """RIG-BOOT-STALE-BIN: the rig's shadow block goes into the image's S:User-Startup before the kit's Patina block."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    us = RIG / "user-startup.tmp"
    us.unlink(missing_ok=True)
    if subprocess.run([xdf, str(image), "read", "S/User-Startup", str(us)], capture_output=True).returncode != 0:
        return
    data = us.read_bytes()
    new = user_startup_with_kit_pens_block(user_startup_with_rig_blocks(data))
    if new != data:
        us.write_bytes(new)
        subprocess.run([xdf, str(image), "delete", "S/User-Startup"], check=True, capture_output=True)
        subprocess.run([xdf, str(image), "write", str(us), "S/User-Startup"], check=True, capture_output=True)
    us.unlink()

def os_tree_shadows_block(tree):
    """sys_hdf_shadows_block for a host-directory system (--os <name>, --os32); every start, so a kit installed or
    reinstalled since (its Patina block is written at the end of the file) gets the block before it again."""
    for sub in ("S", "s"):
        us = pathlib.Path(tree) / sub / "User-Startup"
        if us.is_file():
            data = us.read_bytes()
            new = user_startup_with_kit_pens_block(user_startup_with_rig_blocks(data))
            if new != data:
                us.write_bytes(new)

def strip_user_startup_blocks(image, name):
    """Remove the ';BEGIN <name>' blocks from the image's S:User-Startup (none: nothing happens)."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    us = RIG / "user-startup.tmp"
    us.unlink(missing_ok=True)
    if subprocess.run([xdf, str(image), "read", "S/User-Startup", str(us)], capture_output=True).returncode != 0:
        return   # no S:User-Startup: no block
    data = us.read_bytes()
    clean = user_startup.strip_upterm_blocks(data, name)
    if clean != data:
        us.write_bytes(clean)
        subprocess.run([xdf, str(image), "delete", "S/User-Startup"], check=True, capture_output=True)
        subprocess.run([xdf, str(image), "write", str(us), "S/User-Startup"], check=True, capture_output=True)
    us.unlink()

def sys_hdf_no_wasabid(image):
    """The master image's S:User-Startup carries the kit's ';BEGIN UP-Term wasabi' block (Run >NIL: C:wasabid). That
    wasabid starts before BOOTX:go sets wasabi.key, so it serves an empty key on its default port 1234, and FS-UAE's
    bsdsocket shares the Mac's ports: rig 1's BOOTX:wasabid (port 1234) lost the port to it and every request got
    'auth failed: bad key' (2026-10-25). The block goes from the clone; the master is never touched."""
    strip_user_startup_blocks(image, "UP-Term wasabi")

def sys_hdf_strip_file_blocks(image, path, name):
    """Remove the ';BEGIN <name>' blocks from the image file <path> ("S/Startup-Sequence"); none: nothing happens."""
    sys_hdf_edit_file(image, path, lambda data: user_startup.strip_upterm_blocks(data, name))

def loadresource_from_sys(data):
    """The Startup-Sequence's `C:LoadResource LIBS:diskfont.library ...` names SYS:Libs/ instead of LIBS:.
    LOADRESOURCE-MULTI-ASSIGN: LoadResource finds its file with Lock(), and Lock() looks only in the first directory of
    a multi-directory assign. The rig's LIBS: starts with VTC:ixp6 (RIG_LIBS), so the line printed
    "'LIBS:diskfont.library' - object not found" (rc 20, nothing preloaded) whenever it ran after the rig's assigns:
    always since the boot script makes them, by chance before. By hand on rig 29 (KS 40.63, 2026-11-27): LIBS: rc 20,
    DH0:Libs/ rc 0, and `List LIBS:diskfont.library` fails the same way. OpenLibrary searches every directory."""
    return b"".join(re.sub(rb"(?i)\bLIBS:", b"SYS:Libs/", l) if re.match(rb"(?i)\s*(C:)?LoadResource\s", l) else l
                    for l in data.splitlines(keepends=True))

def sys_hdf_edit_file(image, path, edit):
    """Rewrite the image file <path> as edit(bytes); absent or unchanged: nothing is written."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    tmp = RIG / "block-strip.tmp"
    tmp.unlink(missing_ok=True)
    if subprocess.run([xdf, str(image), "read", path, str(tmp)], capture_output=True).returncode != 0:
        return
    data = tmp.read_bytes()
    clean = edit(data)
    if clean != data:
        tmp.write_bytes(clean)
        subprocess.run([xdf, str(image), "delete", path], check=True, capture_output=True)
        subprocess.run([xdf, str(image), "write", str(tmp), path], check=True, capture_output=True)
    tmp.unlink()

KIT_WBSTARTUP_ICONS = ("WBStartup/Winner.info", "WBStartup/Patina.info", "WBStartup/patina-index.info")   # Patina: a kit before 1.7

def sys_hdf_skip_blocks(image):
    """I1145: --no-solidwin / --no-patina-block take the kit's blocks out of the clone's S:User-Startup.
    --no-patina-block also removes what starts Patina since Leg W: the two SYS:WBStartup icons and the
    ';BEGIN UP-Term Patina-Flat' block of S:Startup-Sequence (the User-Startup blocks stay stripped for an older kit)."""
    if NOSOLIDWIN:
        strip_user_startup_blocks(image, "UP-Term SolidWin")
    if NOPATINABLOCK:
        strip_user_startup_blocks(image, "UP-Term Patina")
        sys_hdf_strip_file_blocks(image, "S/Startup-Sequence", "UP-Term Patina-Flat")
        xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
        for icon in KIT_WBSTARTUP_ICONS:
            subprocess.run([xdf, str(image), "delete", icon], capture_output=True)   # absent: nothing to remove

# RIG-A500-CLAUDE-STALE: the add-on programs (kitset.ADDONS: C:Claude, C:amiga-pi) are 68020 code whose add-ons refuse a
# 68000 (CPU68000=NO). The master image holds C:Claude and the boot's shadow pass put the build's copy there on every
# start, so installer_rig's addon-claude --a500 found C:Claude before the Install it checks refuses. A real 68000 never
# has them: the --a500 clone loses them (sys_hdf_a500) and its boot does not shadow them in (KIT_SHADOWS).
A500_NO_ADDONS = tuple(dest for _, dest, _ in kitset.ADDONS)

def sys_hdf_a500(image):
    """--a500: the clone's S:User-Startup loses every UP-Term block (assign, console, device, Patina, Patina index ...)
    before it boots. The master image carries the kit's blocks, and the kit is built for the 68020 (Makefile CPU ?= 68020):
    on the 68000 the block's `Run >NIL: UP-Term:bin/Patina` and patina-index put up two Software Failure requesters at
    boot and installer_rig's D10 case failed on them (RIG-A500-KIT-BOOT, 2026-10-29). install_rig strips the same blocks
    only after the boot. A real 68000 never has them: the base Installer refuses the 68000. The master is never touched.
    Since Leg W Patina and patina-index also start from SYS:WBStartup icons and the Startup-Sequence Patina-Flat block:
    those go too (patina-index #80000004 at boot on rig 29, ST2-A500-CRASH 2026-11-27). Runs after sys_hdf_shadows_block,
    which appends the kit's Flat-Pens block (patina-flat, 68020) again."""
    strip_user_startup_blocks(image, "UP-Term")
    sys_hdf_strip_file_blocks(image, "S/Startup-Sequence", "UP-Term")
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    for dest in A500_NO_ADDONS:   # the master's C:Claude (11 Oct single kit); KIT_SHADOWS leaves them out on --a500 too
        subprocess.run([xdf, str(image), "delete", "C/" + dest[2:]], capture_output=True)   # absent: nothing to remove
    for icon in KIT_WBSTARTUP_ICONS:
        subprocess.run([xdf, str(image), "delete", icon], capture_output=True)   # absent: nothing to remove
    # no graphics card on the A500: the uaegfx monitor only printed "P96 needs an 68020 or better!" to the boot console
    for n in ("uaegfx", "uaegfx.info"):
        subprocess.run([xdf, str(image), "delete", "Devs/Monitors/" + n], capture_output=True)   # absent: nothing to remove

def restore_loadwb(image):
    """C/LoadWB becomes the master's kept original (C/loadwb_old) again: the master image replaces the Workbench
    with Directory Opus 5.82 by a LoadWB that starts it. Used by --no-dopus; the 5.104 clone edit writes
    5.104's LoadDB over C/LoadWB instead."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    old = RIG / "loadwb_old.tmp"
    old.unlink(missing_ok=True)
    subprocess.run([xdf, str(image), "read", "C/loadwb_old", str(old)], check=True, capture_output=True)
    subprocess.run([xdf, str(image), "delete", "C/LoadWB"], check=True, capture_output=True)
    subprocess.run([xdf, str(image), "write", str(old), "C/LoadWB"], check=True, capture_output=True)
    old.unlink()

def remove_opus5(image):
    """The master also has Directory Opus 5.82 at DH0:Opus5 with the DOpus5: assign and PATH lines in S:User-Startup
    (block ';BEGIN DirectoryOpus 5'); with them the add-on's install.dos takes its "already installed" branch
    (plan D9, owner 2026-10-26). The block goes and so do Opus5 and its icon
    (xdftool has no rename; the clone is disposable, so removing equals hiding), on the clone only."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    strip_user_startup_blocks(image, "DirectoryOpus 5")
    subprocess.run([xdf, str(image), "delete", "Opus5", "all"], check=True, capture_output=True)
    subprocess.run([xdf, str(image), "delete", "Opus5.info"], check=True, capture_output=True)

RIG_NO_BOARD_MONITORS = ("REPLAY",)   # the master image's DEVS:Monitors drivers for boards FS-UAE does not have

def rig_monitor_drops(names):
    """The DEVS:Monitors entries (driver and its .info) the clone drops: those for a board the rig has not got."""
    return [n for n in names if n.split(".")[0] in RIG_NO_BOARD_MONITORS]

def sys_hdf_monitors(image):
    """RIG-IPREFS-SYSREQ: the master image is the A1200's and its DEVS:Monitors carries REPLAY, the P96 driver of
    the FPGA Replay board. FS-UAE has no Replay board, so when S:Startup-Sequence runs the monitors REPLAY prints
    "Picasso96: Could not create graphics board context for 'REPLAY'" to the boot console. That output opens the
    initial CLI window ('AmigaDOS', 640x256) on the PAL Workbench screen before C:IPrefs; IPrefs then has a window
    open when it resets the screen to the RTG mode in ENVARC:Sys/screenmode.prefs and raises "Intuition is attempting
    to reset the Workbench screen", and DOpus' backdrop and the Winner bar keep Retry failing. The clone drops the
    driver; the master is never touched."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    have = subprocess.run([xdf, str(image), "list", "Devs/Monitors"], capture_output=True, text=True).stdout
    names = [l.split()[0] for l in have.splitlines() if l.split()]
    for n in rig_monitor_drops(names):
        subprocess.run([xdf, str(image), "delete", "Devs/Monitors/" + n], check=True, capture_output=True)

def sys_hdf_no_dopus(image):
    """--no-dopus: a rig without Directory Opus (the not-running notice, plan D5). The master image replaces the
    Workbench with Directory Opus 5 in two files: Libs/workbench.library (45.130) and C/LoadWB, which starts DOpus
    when S:Startup-Sequence runs it; the original LoadWB is kept as C/loadwb_old. In the clone C/LoadWB becomes
    loadwb_old again and Libs/workbench.library goes (the Kickstart 3.1 ROM carries the stock one), so there is no
    DOPUS.1 port. The master image is never touched."""
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    restore_loadwb(image)
    subprocess.run([xdf, str(image), "delete", "Libs/workbench.library"], check=True, capture_output=True)
    remove_opus5(image)

DOPUS_ARCHIVE = "DOpus5_104_os3.lha"
DOPUS_BLOCK = "dopus5-user-startup.txt"   # the Installer's ';BEGIN DOpus5' block, recorded by `rig.py dopus`
DOPUS_STAMP = "dopus5.stamp"              # the archive's md5 the install used
DOPUS_ENVARC = "dopus5-envarc"            # the Installer's ENVARC:DOpus5* files, copied beside the block

def dopus_archive_md5():
    """The md5 dist/addons/dopus/archives.txt records for the 5.104 archive."""
    for line in (ROOT / "dist/addons/dopus/archives.txt").read_text().splitlines():
        f = line.split()
        if len(f) >= 2 and f[0] == DOPUS_ARCHIVE:
            return f[1]
    sys.exit("rig: %s is not in dist/addons/dopus/archives.txt" % DOPUS_ARCHIVE)

def dopus_install():
    """The rig's VTC: drawer when it holds the current 5.104 install of `rig.py dopus` (block, stamp = the archive's md5,
    DOpus5/DirectoryOpus), else None after a [WARN]: the one check both the sys.hdf clone (sys_hdf_dopus) and the
    host-directory systems (--os <name>, --os32: os_tree_dopus) use."""
    vtc = RIG / "vtc"
    block, stamp = vtc / DOPUS_BLOCK, vtc / DOPUS_STAMP
    if not (block.exists() and stamp.exists() and stamp.read_text().strip() == dopus_archive_md5()
            and (vtc / "DOpus5/DirectoryOpus").exists()):
        print("[WARN] Directory Opus 5.104 is not installed in this rig's VTC: drawer (no current %s): the Workbench "
              "stays as the system has it; run `UPTERM_RIG=%d python3 tools/rig/rig.py dopus` once" % (DOPUS_STAMP, paths.RIG_N))
        return None
    dopus_addon_stage(vtc)
    return vtc

DOPUS_TOOLBAR = "build/dopus-toolbar"   # `make dopus-toolbar`: what dist/addons/dopus/install.dos copies from Files/toolbar

def dopus_addon_stage(vtc):
    """The Patina DOpus add-on, host side (install.dos' last step): toolbar images into DOpus5:Images/Patina and the
    banks into DOpus5:Buttons, with the stale single bank and old size sets removed as install.dos does. DOpus5: is
    VTCX:DOpus5 = vtc/DOpus5, so every clone and --os tree sees it. No built toolbar: a [WARN], the add-on is left out."""
    src = ROOT / DOPUS_TOOLBAR
    if not (src / "Buttons/Patina-toolbar-filled-24").exists():
        print("[WARN] %s not built (make dopus-toolbar): the rig's Directory Opus has no Patina toolbar" % DOPUS_TOOLBAR)
        return
    dop = vtc / "DOpus5"
    for old in (dop / "Buttons").glob("Patina-toolbar*"):
        old.unlink()
    shutil.rmtree(dop / "Images/Patina", ignore_errors=True)
    shutil.copytree(src / "Images", dop / "Images/Patina")
    shutil.copytree(src / "Buttons", dop / "Buttons", dirs_exist_ok=True)
    for env in ("default", "workbench"):
        dopus_userpens_zero(dop / "Environment" / env)

# ENVR's `WORD palette_count` (user colours), patina/dopusenv_core.h DE_ENVR_USERPENS
DOPUS_ENVR_USERPENS = 308

def dopus_userpens_zero(path):
    """What Patina's dopustb_env_apply does on the Amiga (de_userpens_zero), done here so the rig's first boot has it: the
    environment file's user colour count to 0, so DOpus takes no pens of its own on the Workbench screen. In place."""
    if not path.is_file():
        return
    b = bytearray(path.read_bytes())
    i, end = 12, min(len(b), int.from_bytes(b[4:8], "big") + 8)
    if b[:4] != b"FORM" or b[8:12] != b"EPUS":
        return
    while i + 8 <= end:
        sz = int.from_bytes(b[i + 4:i + 8], "big")
        if b[i:i + 4] == b"ENVR" and sz >= DOPUS_ENVR_USERPENS + 2 and i + 8 + sz <= end:
            at = i + 8 + DOPUS_ENVR_USERPENS
            if b[at:at + 2] != b"\0\0":
                b[at:at + 2] = b"\0\0"
                path.write_bytes(bytes(b))
            return
        i += 8 + sz + (sz & 1)

def os_tree_dopus(tree):
    """Directory Opus 5.104 on a host-directory system (--os <name>, --os32): the Installer's ';BEGIN DOpus5' block
    replaces any earlier one in <tree>/S/User-Startup (the tree keeps what an earlier run wrote, so the block is
    stripped first) and its ENVARC:DOpus5* files go into Prefs/Env-Archive. The block's `Resident LoadWB
    DOpus5:C/LoadDB` makes the Startup-Sequence's by-name `LoadWB` (after User-Startup) start DOpus as the Workbench,
    so C/LoadWB stays the system's own. Libs/workbench.library stays."""
    vtc = dopus_install()
    if vtc is None:
        return
    tree = pathlib.Path(tree)
    os_tree_no_dopus(tree)
    us = tree / "S/User-Startup"
    data = us.read_bytes() if us.is_file() else b""
    if data and not data.endswith(b"\n"):
        data += b"\n"
    us.write_bytes(data + (vtc / DOPUS_BLOCK).read_bytes())
    envarc = vtc / DOPUS_ENVARC
    dst = tree / "Prefs/Env-Archive"
    dst.mkdir(parents=True, exist_ok=True)
    for f in sorted(envarc.glob("DOpus5*")) if envarc.is_dir() else []:
        shutil.copyfile(f, dst / f.name)

def sys_hdf_dopus(image):
    """The master image carries Directory Opus 5.82 as the Workbench (block ';BEGIN DirectoryOpus 5' assigning
    DOpus5: dh0:Opus5, C/LoadWB = LoadDB 62.0). The clone gets 5.104 instead, from the install `rig.py dopus` made
    once in the rig's host VTC: drawer (VTCX:DOpus5, it survives every clone): the 5.82 block is replaced by the
    block the 5.104 Installer wrote ("Instead of Workbench"), its ENVARC:DOpus5* files go back, C/LoadWB becomes
    5.104's LoadDB (S:Startup-Sequence calls C:LoadWB by path) and Opus5 + Opus5.info go.
    Libs/workbench.library stays. No stamp for the current archive: a [WARN] and 5.82 stays. The master is never touched."""
    vtc = dopus_install()
    if vtc is None:
        return
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    remove_opus5(image)   # strips the 5.82 block, deletes Opus5 and Opus5.info
    # S:Startup-Sequence ends in `C:LoadWB` by path, which skips the Resident name of the block: C/LoadWB itself is
    # 5.104's LoadDB (as on rig 8), so the boot starts Directory Opus 5.104 as the Workbench
    subprocess.run([xdf, str(image), "delete", "C/LoadWB"], check=True, capture_output=True)
    subprocess.run([xdf, str(image), "write", str(vtc / "DOpus5/C/LoadDB"), "C/LoadWB"], check=True, capture_output=True)
    us = RIG / "user-startup.tmp"
    us.unlink(missing_ok=True)
    subprocess.run([xdf, str(image), "read", "S/User-Startup", str(us)], check=True, capture_output=True)
    data = us.read_bytes()
    if data and not data.endswith(b"\n"):
        data += b"\n"
    us.write_bytes(data + (vtc / DOPUS_BLOCK).read_bytes())
    subprocess.run([xdf, str(image), "delete", "S/User-Startup"], check=True, capture_output=True)
    subprocess.run([xdf, str(image), "write", str(us), "S/User-Startup"], check=True, capture_output=True)
    us.unlink()
    envarc = vtc / DOPUS_ENVARC
    for f in sorted(envarc.glob("DOpus5*")) if envarc.is_dir() else []:
        dst = "Prefs/Env-Archive/" + f.name
        subprocess.run([xdf, str(image), "delete", dst], capture_output=True)   # absent in the master: nothing to delete
        subprocess.run([xdf, str(image), "write", str(f), dst], check=True, capture_output=True)

SCREENMODE_NAME = RIG / "screenmode.name"   # the last `rig.py aga|aga256|rtg`: a start re-applies it to the fresh sys.hdf

def screenmode_prefs_name():
    """The name in `vtc/screenmode.<name>.prefs` of the last `rig.py aga|aga256|rtg` (aga is the 16-colour aga16), or None."""
    if not SCREENMODE_NAME.exists():
        return None
    name = SCREENMODE_NAME.read_text().strip()
    return {"aga": "aga16"}.get(name, name)

def screenmode_display_id(data):
    """DisplayID of the SCRM chunk in a ScreenMode prefs file (IFF FORM PREF), or None when absent or short."""
    pos = 12
    while pos + 8 <= len(data):
        size = int.from_bytes(data[pos + 4:pos + 8], "big")
        if data[pos:pos + 4] == b"SCRM":
            body = data[pos + 8:pos + 8 + size]
            return int.from_bytes(body[16:20], "big") if len(body) >= 20 else None
        pos += 8 + size + (size & 1)
    return None

def screenmode_is_native(data):
    """True when the saved mode is a chipset one (monitor part of the DisplayID below 0x10: default, NTSC, PAL ... DblPAL),
    False for RTG (uaegfx 0x5004....) and for unreadable prefs."""
    display_id = screenmode_display_id(data)
    return display_id is not None and (display_id >> 16) < 0x10

def saved_screenmode_prefs():
    """Path of the ScreenMode prefs the rig boots with: the --os tree's own copy, else the last aga|aga256|rtg choice, else None."""
    if OS:
        f = RIG / ("os-%s" % OS) / "Prefs/Env-Archive/Sys/screenmode.prefs"
    else:
        name = screenmode_prefs_name()
        f = RIG / ("vtc/screenmode.%s.prefs" % name) if name else None
    return f if f and f.exists() else None

def sys_hdf_screenmode(image):
    """`rig.py aga|aga256|rtg` writes ENVARC:Sys/screenmode.prefs and reboots; the reboot clones sys.hdf anew, so the
    chosen mode is put into the fresh image from the host here (it persists as RIG/screenmode.name, not in the disk)."""
    if not SCREENMODE_NAME.exists():
        return
    src = RIG / ("vtc/screenmode.%s.prefs" % screenmode_prefs_name())
    # a plain `stop` deletes vtc/ but keeps screenmode.name, and stage_rig_vtc runs after this clone: write the file here
    for name, did, w, h, depth in SCREENMODE_PREFS:
        if name == screenmode_prefs_name() and not src.exists():
            src.parent.mkdir(parents=True, exist_ok=True)
            src.write_bytes(screenmode_prefs_bytes(did, w, h, depth))
    paths.require_input(src, "UPTERM_RIG", "the ScreenMode prefs of `rig.py %s`" % SCREENMODE_NAME.read_text().strip())
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    dst = "Prefs/Env-Archive/Sys/screenmode.prefs"
    subprocess.run([xdf, str(image), "delete", dst], capture_output=True)   # absent in the master: nothing to delete
    subprocess.run([xdf, str(image), "write", str(src), dst], check=True, capture_output=True)

# RIG-KEYMAP-SWEDISH (owner 2026-12-18): a rig follows the system setting. FS-UAE sends keys by position, so the
# Amiga boots with the keymap of the Mac's active keyboard layout (ENVARC:Sys/input.prefs, which IPrefs loads);
# wasabid's MapANSI(NULL) and the rig scripts then follow that keymap. Mac layout ID suffix -> Amiga keymap name.
MAC_KEYMAPS = {"US": "usa", "ABC": "usa", "USInternational-PC": "usa", "Australian": "usa",
               "British": "gb", "British-PC": "gb", "Irish": "gb",
               "Swedish": "s", "Swedish-Pro": "s", "Finnish": "s", "Danish": "dk", "Norwegian": "n",
               "German": "d", "Austrian": "d", "French": "f", "Belgian": "f", "Italian": "i", "Italian-Pro": "i",
               "Spanish": "e", "Spanish-ISO": "e", "SwissFrench": "ch1", "SwissGerman": "ch2",
               "Canadian": "cdn", "Portuguese": "po", "Polish": "polska", "Turkish": "tr", "Greek": "greek"}

def mac_layout_id():
    """The Mac's active keyboard layout input source ID (com.apple.keylayout.Swedish-Pro), '' when unreadable."""
    r = subprocess.run(["defaults", "read", "com.apple.HIToolbox", "AppleCurrentKeyboardLayoutInputSourceID"],
                       capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else ""

def amiga_keymap(layout_id):
    """The Amiga keymap name for a Mac layout ID; 'usa' with a [WARN] for a layout the table does not know."""
    name = MAC_KEYMAPS.get(layout_id.rsplit(".", 1)[-1]) if layout_id.startswith("com.apple.keylayout.") else None
    if name is None:
        print("[WARN] rig keymap: Mac layout %r has no Amiga keymap in MAC_KEYMAPS, the rig uses usa" % layout_id)
        return "usa"
    return name

def input_prefs_bytes(keymap):
    """ENVARC:Sys/input.prefs (FORM PREF: PRHD, INPT = prefs/input.h InputPrefs) naming keymap, with the Input
    prefs defaults the master sys.hdf holds: pointer ticks 1, double-click 1.5 s, repeat delay 0.6 s, rate 0.05 s."""
    inpt = (keymap.encode("latin-1")[:15].ljust(16, b"\0") + struct.pack(">H", 1)
            + struct.pack(">IIIIII", 1, 500000, 0, 600000, 0, 50000) + struct.pack(">h", 0))
    body = b"PREF" + b"PRHD" + struct.pack(">I", 6) + bytes(6) + b"INPT" + struct.pack(">I", len(inpt)) + inpt
    return b"FORM" + struct.pack(">I", len(body)) + body

def rig_keymap():
    """The Amiga keymap this rig boots with: the Mac's active layout's."""
    layout = mac_layout_id()
    km = amiga_keymap(layout)
    print("rig keymap: %s (Mac layout %s)" % (km, layout or "unknown"))
    return km

def os_tree_keymap(tree):
    """An --os/--os32 tree boots with the Mac layout's keymap (rig_keymap). AmigaOS 3.2 installs the keymaps in
    Storage/Keymaps, where IPrefs does not look: the one needed is copied to Devs/Keymaps, as its user would."""
    km = rig_keymap()
    devs, storage = tree / "Devs/Keymaps", tree / "Storage/Keymaps"
    if km != "usa" and not (devs / km).exists():
        if (storage / km).exists():
            devs.mkdir(parents=True, exist_ok=True)
            for name in (km, km + ".info"):
                if (storage / name).exists():
                    shutil.copy2(storage / name, devs / name)
        else:
            print("[WARN] rig keymap: %s has no keymap %s, the rig uses usa" % (tree.name, km))
            km = "usa"   # a prefs file naming a missing keymap makes IPrefs fail at boot
    dst = tree / "Prefs/Env-Archive/Sys/input.prefs"
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(input_prefs_bytes(km))

def sys_hdf_keymap(image):
    """The sys.hdf clone boots with the Mac layout's keymap (rig_keymap); the master image is never touched."""
    src = RIG / "input.prefs"
    RIG.mkdir(parents=True, exist_ok=True)
    src.write_bytes(input_prefs_bytes(rig_keymap()))
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    dst = "Prefs/Env-Archive/Sys/input.prefs"
    subprocess.run([xdf, str(image), "delete", dst], capture_output=True)   # absent in the master: nothing to delete
    subprocess.run([xdf, str(image), "write", str(src), dst], check=True, capture_output=True)

def cpu_lines():
    """The A1200 machine's cpu and fpu keys: 68060 + 68060 FPU (default), 68020 + 68882 (--a1200); --nofpu: the
    68LC060 and no fpu key, or the 68020 and no fpu key (FS-UAE: cpu accepts 68LC060, fpu 68881/68882/68040/68060)."""
    if M060:
        cpu = "68LC060" if NOFPU else "68060" if MMU else "68060-NOMMU"
    else:
        cpu = "68020"
    return ["cpu = %s" % cpu] + ([] if NOFPU else ["fpu = %s" % ("68060" if M060 else "68882")])

def unimplemented_lines():
    """The 060 runs the instructions it lacks in the emulator (no 68060.library needed), the FPU's too when there is one."""
    return (["uae_cpu_no_unimplemented = false"] + ([] if NOFPU else ["uae_fpu_no_unimplemented = false"])) if M060 else []

# The Amiga picture each screen mode puts in the window, in Amiga pixels: the master sys.hdf's
# ScreenMode prefs is uaegfx mode 0x5004xxxx (800x600, `rig.py rtg`); `rig.py aga|aga256` and the
# --os images are PAL hires (640x256, line-doubled to 640x512 and cropped there by FS-UAE's zoom).
SCREEN_SIZES = {"rtg": (800, 600), "aga4": (640, 512), "aga8": (640, 512), "aga": (640, 512), "aga256": (640, 512), "aga256lace": (640, 512)}
WINDOW_BUDGET = (1280, 1024)   # the window size the rigs opened at before integer scaling

def window_size():
    """The window in host pixels: the picture of the screen mode times the largest whole factor within WINDOW_BUDGET."""
    name = SCREENMODE_NAME.read_text().strip() if SCREENMODE_NAME.exists() else "aga256" if OS else "rtg"
    w, h = SCREEN_SIZES[name]
    k = max(1, min(WINDOW_BUDGET[0] // w, WINDOW_BUDGET[1] // h))
    return w * k, h * k

def window_lines():
    """The window fits the picture: with scale = integer a fixed 1280x1024 window showed the 800x600 RTG
    Workbench at x1 inside wide black bands (owner 2026-10-26: "they open windows much bigger than the
    content"). The window is the picture times the largest whole factor that stays inside WINDOW_BUDGET."""
    name = SCREENMODE_NAME.read_text().strip() if SCREENMODE_NAME.exists() else "aga256" if OS else "rtg"
    w, h = SCREEN_SIZES[name]
    k = max(1, min(WINDOW_BUDGET[0] // w, WINDOW_BUDGET[1] // h))
    zoom = ["zoom = full"] if OVERSCAN else [] if name == "rtg" else ["zoom = 640x512"]   # --overscan: every mode, rtg included
    # each rig opens at its own spot: all rigs at one spot covered each other fully, and a covered window
    # made `screencapture -l` return a stale frame (2026-12-05). x wraps in the ~232 pt a 1512 pt display
    # leaves beside a 1280 window; y steps every 6 rigs, so 30 consecutive rigs never share a spot
    n = paths.RIG_N
    pos = ["window_x = %d" % (n % 6 * 40), "window_y = %d" % (30 + n // 6 % 5 * 40)]
    return ["window_width = %d" % (w * k), "window_height = %d" % (h * k)] + pos + zoom   # AGA: crop the overscan border, or x2 no longer fits

def amiberry_machine():
    """The machine setup() builds for FS-UAE, as the dict tools/rig/amiberry.py spells in Amiberry's keys."""
    if STOCK:
        base = dict(model="A1200", cpu="68020", chip_kb=2048, fast_mb=0, speed="real", compatible=False, cycle_exact=False, jit=False)
    elif A500:
        base = dict(model="A500", cpu="68000", chip_kb=512, fast_mb=8, speed="real", compatible=True, cycle_exact=True, jit=False)
    else:
        z3 = Z3_MB if Z3_MB and M060 else 1024 if MAX else 128 if M060 else 64
        cpu = "68060" if M060 else "68020"
        base = dict(model="A1200", cpu=cpu, chip_kb=2048, fast_mb=8, z3_mb=z3, rtg=True,
                    fpu=None if NOFPU else ("68060" if M060 else "68882"),
                    mmu="68060" if MMU else None,
                    speed="max" if FAST or M060 else "real", compatible=EXACT, cycle_exact=EXACT,
                    jit=not (EXACT or MMU or NOJIT), no_unimplemented=M060)
    drives = [dict(path=str(RIG / ("os-%s" % OS if OS else "os32" if OS32 else "sys.hdf")), hdf=not (OS or OS32),
                   label=(RIG / ("os-%s.label" % OS)).read_text().strip() if OS else "System",
                   ro=not RW, pri=10 if OS else 0),
              dict(path=str(RIG / "vtc"), label="VTCX", pri=0),
              dict(path=str(RIG / "boot"), label="BOOTX", pri=0 if OS else 10)]
    if OS:
        drives.append(dict(path=str(RIG / "work"), label="Work", pri=-128))
    w, h = window_size()
    return dict(base, title=title_text(), rom=str(KICK), bsdsocket=True, drives=drives, volume=rig_volume(),
                clipboard=bool(CLIPBOARD), window=(w, h),
                serial_tcp=None if "--serial" in sys.argv else paths.serial_tcp_port(),
                shots_dir=str(RIG / "shots"))   # passed to Amiberry as -o screenshot_dir=, see amiberry.command


def title_line():
    """The window title names the rig and its machine: with several rigs open the
    owner saw only identical FS-UAE windows (2026-10-24) and could not tell them apart. It also names the
    session and task from --purpose: with rigs of several sessions open the owner could not tell what each
    one did or whose it was (2026-10-25). A start without --purpose says so in the title."""
    return "title = " + title_text()

def title_text():
    machine = ("A1200 stock" if STOCK else "A500" if A500 else
               "060 max" if MAX else "060" if M060 else "68020")
    return "vtcon rig %d (%s%s) - %s" % (paths.RIG_N, machine, ", OS %s" % OS if OS else ", OS 3.2" if OS32 else "",
                                                  PURPOSE or "purpose not given (rig.py start --purpose)")

# The Mac keys the rig's fs-uae maps (setup writes them into the config).
HOST_KEYS = [
    # both Cmd keys are Right-Amiga, so Cmd+C/Cmd+V copy and paste from either
    # side as on the Mac. FS-UAE's own modifier was the left Cmd (its log: "Using
    # default modifier key LSUPER") and took those keys; it moves to the right
    # Ctrl, and from 2026-11-06 to the Menu key, which a Mac keyboard lacks. The F12 menu is unchanged and still opens FS-UAE's own menu.
    "modifier_key = menu",
    "keyboard_key_lsuper = action_key_amiga_right",
    "keyboard_key_rsuper = action_key_amiga_right",
    # so no Cmd key is Left-Amiga, which Patina's bindings need (Super is
    # "rawkey lcommand"), and macOS keeps Cmd+Space for Spotlight anyway. The left
    # Option key is Left-Amiga: Left Option+Space opens the Patina menu. On the
    # owner's Mac the right Option key reaches FS-UAE as Cmd (Right Option+M
    # minimised the window, s61 2026-11-06) and there is no right Ctrl key, so the
    # earlier ralt and rctrl mappings never reached the Amiga. The rig has no
    # Amiga Left Alt key as a result (owner's choice, s61).
    "keyboard_key_lalt = action_key_amiga_left",
]


# The ScreenMode prefs files VTC: holds (IFF PREF/PRHD/SCRM, 62 bytes): rig.py aga|aga256|rtg copy them to
# ENVARC:Sys/screenmode.prefs and os_image_copy puts aga256 into a clean image. They had no source in the repo;
# a rig other than rig 1 got them only by a hand copy. (name, DisplayID, width, height, depth) as rig 1 holds them.
# aga4: depth 2 (--screen aga4 only), for 4-colour pixel checks (RA-3 2026-12-13).
# aga8: depth 3, for checks that need a Workbench of 8 colours (Patina AA gate, S10 2026-12-01).
SCREENMODE_PREFS = [("aga4", 0x00029000, 0x280, 0x100, 2), ("aga8", 0x00029000, 0x280, 0x100, 3), ("aga16", 0x00029000, 0x280, 0x100, 4), ("aga256", 0x00029000, 0x280, 0x100, 8),
                    ("aga256lace", 0x00029004, 0x280, 0x200, 8),   # PAL hires laced 640x512x8 (RIG-LACE-MODE)
                    ("rtg", 0x50041303, 0xffff, 0xffff, 24), ("rtg360", 0x50041303, 0x280, 0x168, 24)]


def screenmode_prefs_bytes(display_id, width, height, depth):
    import struct
    scrm = struct.pack(">16xIHHHH", display_id, width, height, depth, 1)
    return (b"FORM" + struct.pack(">I", 4 + 8 + 6 + 8 + len(scrm)) + b"PREF" + b"PRHD" + struct.pack(">I", 6)
            + bytes(6) + b"SCRM" + struct.pack(">I", len(scrm)) + scrm)


def stage_rig_vtc(vtc):
    """What a rig's VTC: drawer needs to start, for build/rig and build/rigN alike (setup calls it): the ScreenMode
    prefs, and the UP-Term drawer the boot's UP-Term: assign points at, with bin/vsh, the icons and the Prefs launcher
    (stage_upterm, as `rig.py install` makes it), and the Patina themes and font (stage_patina_assets: a rig that
    never ran `install` listed no themes), and VTC:etc that the boot's ETC: assign (ixemul's /etc) points at, with
    the vtcon termcap the boot's TERMCAP=/etc/termcap names (rig 1's etc was made by hand once; when its folder
    went, every rebuilt or seeded rig lacked ETC: and start failed "the boot lacks the assigns ETC", 2026-11-02).
    Files already there are kept."""
    vtc.mkdir(parents=True, exist_ok=True)
    (vtc / "etc").mkdir(exist_ok=True)
    termcap = vtc / "etc/termcap"
    if not termcap.exists():
        shutil.copy2(ROOT / "terminfo/vtcon.termcap", termcap)
    for name, did, w, h, depth in SCREENMODE_PREFS:
        f = vtc / ("screenmode.%s.prefs" % name)
        if not f.exists():
            f.write_bytes(screenmode_prefs_bytes(did, w, h, depth))
    vsh = ROOT / "build/amiga/vsh"
    if not (vtc / paths.UPTERM_DRAWER / "bin/vsh").is_file():
        paths.require_input(vsh, "UPTERM_ROOT", "build/amiga/vsh (run make for the Amiga programs)")
        stage_upterm(vtc / paths.UPTERM_DRAWER, vsh)
    stage_patina_assets(vtc)
    # icat (ICAT-STACK): a fresh rig answered "icat: Unknown command"; VTC: for VTC:icat, the drawer's bin for the PATH
    icat = ROOT / "build/amiga/icat"
    if icat.is_file():
        for dst in (vtc / "icat", vtc / paths.UPTERM_DRAWER / "bin/icat"):
            if not dst.exists():
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(icat, dst)
    else:
        print("no build/amiga/icat: the rig has no icat (run make build/amiga/icat)")


def seed_rig_vtc(src, dst):
    """Rig N>1's VTC: starts as a copy of rig 1's (only read there; .uaem files carry the protection bits);
    `install` and the scripts keep it. A drawer that already exists but was made by something else first
    (a kit install or a stage into a fresh rig) still gets every file of rig 1's it lacks, e.g. VTC:etc that
    the boot's ETC: assign needs; files already there are never replaced.
    No rig 1 drawer (build/rig is only the first rig's folder; a checkout may never have run rig 1): nothing to
    copy, and setup's stage_rig_vtc then builds the drawer from the repo, the source rig 1's own drawer came from."""
    if not src.is_dir():
        return
    if not dst.exists():
        print("copying rig 1's VTC: drawer ...")
        shutil.copytree(src, dst, symlinks=True)
        return
    def keep(s, d, **kw):
        if not os.path.lexists(d):
            shutil.copy2(s, d, follow_symlinks=False)
    shutil.copytree(src, dst, symlinks=True, dirs_exist_ok=True, copy_function=keep)

def setup():
    (RIG / "boot").mkdir(parents=True, exist_ok=True)
    if paths.RIG_N > 1:
        seed_rig_vtc(paths.RIG_HOME / "rig/vtc", RIG / "vtc")
    stage_rig_vtc(RIG / "vtc")
    (RIG / "shots").mkdir(exist_ok=True)
    (paths.REPORTS / "shots").mkdir(parents=True, exist_ok=True)   # kept output: scripts write here, rig.py stop leaves it
    if OS32 and not (RIG / "os32").exists():
        print("copying the 3.2 system (168 MB) ...")
        paths.require_input(OS32_SRC, "UPTERM_OS32_TREE", "the AmigaOS 3.2 tree")
        shutil.copytree(OS32_SRC, RIG / "os32", symlinks=True)
        kitstamp.drop(RIG / "vtc")   # a new DH0: holds none of the shadows
    if OS32:
        os32_hd_layout()
    if OS:
        # the clean system partition is 12 MB: the kit goes to a second, roomy
        # drive, Work:, as on an Amiga with System and Work partitions
        (RIG / "work").mkdir(exist_ok=True)
        os_image_copy()
        os_tree_bootcap(RIG / ("os-%s" % OS))
    elif not OS32 and not (RIG / "sys.hdf").exists():
        fresh_sys_hdf()
    if OS or OS32:
        tree = RIG / ("os-%s" % OS if OS else "os32")
        # --no-dopus strips the blocks; otherwise the tree gets 5.104 as the clone does (`rig.py dopus` installed it)
        os_tree_no_dopus(tree) if NO_DOPUS else os_tree_dopus(tree)
        os_tree_no_wasabid(tree)
        os_tree_shadows_block(tree)
        os_tree_keymap(tree)
    (RIG / "boot/s").mkdir(exist_ok=True)
    # --060: at host speed the boot shell's window is open (something prints
    # into it) when IPrefs switches the Workbench to the saved RTG mode, and
    # Intuition cannot reset the screen ("Please close all windows"): the
    # Workbench stays PAL on some boots (2026-10-05, twice). The system's
    # Startup-Sequence runs with its output to NIL: there.
    # RIG-BOOT-CONSOLE-BLIND: the output goes to BOOTX:boot.console for every machine (it went to the boot shell's
    # window, or to NIL: on --060), so start reads what the boot printed (boot_console_errors) instead of the owner by eye.
    (RIG / "boot/s/startup-sequence").write_text(STARTUP)
    # --stock: creep's Workbench prints topaz 8, 77 columns in a 640-wide
    # window. The rig boots from BOOTX:, which had no Devs/system-configuration,
    # so Intuition took its built-in 60-column topaz (61 columns measured,
    # 2026-10-04). The 3.2 install's own file (FontHeight 8) goes in for --stock
    # only: the default rig's serial and other settings stay as they were.
    sysconf = RIG / "boot/devs/system-configuration"
    if STOCK:
        if not (RIG / "os32/Devs/system-configuration").is_file():
            sys.exit("rig: --stock copies the 3.2 install's Devs/system-configuration: start it with --os32")
        sysconf.parent.mkdir(exist_ok=True)
        shutil.copyfile(RIG / "os32/Devs/system-configuration", sysconf)
    elif sysconf.exists():
        sysconf.unlink()
    # the pinned wasabid (`make wasabi`), every start; one daemon, no other agent in the boot
    with phase("setup stage wasabid/bootcap/amissl/ixemul/screennotify"):
        shutil.copyfile(rigwasabi.build_dir() / "wasabid", RIG / "boot/wasabid")
        stage_bootcap(RIG / "boot")
        stage_amissl(RIG / "vtc", M060)
        stage_ixemul(RIG / "vtc", NOFPU)
        stage_screennotify(RIG / "vtc")
        stage_openmui(RIG / "vtc", OPENMUI, OPENMUI_EXTRAS)
    # a stale build/amiga program is rebuilt here, even when VTC: already holds the same old bytes (S92-STALE-STAGE)
    with phase("setup ensure_built (stale-binary check)"):
        ensure_built([src for src, dst in program_pairs(RIG / "vtc", ROOT / "build/amiga")])
    with phase("setup refresh_programs (host VTC: copy)"):
        refresh_programs(RIG / "vtc", ROOT / "build/amiga")   # the files build_drift checks, as install copies them
    with phase("setup refresh_kit_shadows"):
        refresh_kit_shadows(RIG / "vtc")
    with phase("setup build_drift"):
        stale = build_drift(RIG / "vtc")
    if stale:
        print("[WARN] %d file(s) in VTC: differ from the build: %s; `rig.py install` puts the build there"
              % (len(stale), ", ".join(stale)))
    with phase("setup start_media_drift"):
        media_drift = list(start_media_drift(RIG / "vtc", RIG / "sys.hdf"))
    for rel, why in media_drift:
        print("[WARN] UP-Term:%s is %s in the rig's UP-Term: tree; `rig.py install` puts the kit's copy there" % (rel, why))
    (RIG / "boot/go").write_text(GO)
    (RIG / "boot/shadows-up").write_text(__getattr__("SHADOWS_UP_SCRIPT"))
    (RIG / "boot/wasabid-up").write_text(WASABID_UP_SCRIPT)
    (RIG / "boot/solidwin-up").write_text(
        'Echo >>BOOTX:boot.log "rig SolidWin skipped (--no-solidwin)"\n' if NOSOLIDWIN else SOLIDWIN_UP_SCRIPT)
    (RIG / "boot" / kitstamp.LIST).write_text("".join(n + "\n" for n in sorted({x[0] for x in kit_shadows()})))
    kitstamp.check(RIG / "boot", RIG / "vtc")
    (RIG / "boot/Mountlist").write_text(MOUNTLIST)
    machine = [
        "[fs-uae]", "amiga_model = A1200", "accuracy = 1", "chip_memory = 2048",
        "bsdsocket_library = 1",
    ] if STOCK else [
        "[fs-uae]", "amiga_model = A500", "accuracy = 1", "fast_memory = 8192",
        "bsdsocket_library = 1", "jit_compiler = 0",
        "uae_cpu_speed = real", "uae_cpu_cycle_exact = true", "uae_cpu_compatible = true",
    ] if A500 else [
        "[fs-uae]", "amiga_model = A1200",
    ] + cpu_lines() + [
        "fast_memory = 8192",
        # 64 MB more, as an accelerator's: GNU screen with four panes (tcsh in
        # each) left 663 KB of the 8 MB (owner 2026-09-30: "you can add more ram")
        "zorro_iii_memory = %d" % (Z3_MB * 1024 if Z3_MB and M060 else 1048576 if MAX else 131072 if M060 else 65536),
        "bsdsocket_library = 1", "graphics_card = uaegfx",
        # the RTG card's pointer as a sprite: Picasso96's software pointer is
        # hidden and drawn again around every blit, so it flickered with the
        # blinking cursor (owner 2026-10-03: "the mouse pointer still blinks")
        "uae_gfxcard_hardware_sprite = true",
        "jit_compiler = %d" % (0 if EXACT or MMU or NOJIT else 1),   # the JIT and the emulated MMU exclude each other
        # without this FS-UAE runs the A1200's 68020 at about its real speed
        # (no JIT on an ARM host): UPDemo BENCH and cellbench measured a
        # stock machine, 2026-10-04
        "uae_cpu_speed = %s" % ("max" if FAST or M060 else "real"),
        "uae_cpu_cycle_exact = %s" % ("true" if EXACT else "false"),
        "uae_cpu_compatible = %s" % ("true" if EXACT else "false"),
    ] + unimplemented_lines()
    paths.require_rom(KICK)
    paths.FSUAE_LOG_DIR.mkdir(parents=True, exist_ok=True)
    if AMIBERRY:
        CFG.write_text("\n".join(amiberry.config_lines(amiberry_machine())) + "\n")
        if "start" not in sys.argv:
            print("rig ready:", CFG)
        return
    CFG.write_text("\n".join(machine + [
        # FS-UAE's log in this rig's dir, capped by paths.cap_fsuae_log; not the shared ~/Documents/FS-UAE log
        # that grew to 7.9 GB (2026-10-17). No log_* option is set: the rig needs none of them.
        "logs_dir = %s" % paths.FSUAE_LOG_DIR,
        # the flood source (2026-10-17): with the default flag value 1 every set-protection / filenote /
        # set-date on a host drawer logs "need_metadata_file", "writing mode ----rwed" and "writing comment" (3 lines
        # each, unconditional write_log in fsdb_host.cpp) and writes a .uaem for DEFAULT bits. nhsparwed keeps
        # every note, time and non-default bit in .uaem (all anything reads) and drops only the default-bit writes.
        "uaem_write_flags = nhsparwed",
        "hard_drive_0 = %s" % (RIG / ("os-%s" % OS if OS else "os32" if OS32 else "sys.hdf")),
        ] + (["hard_drive_0_label = %s" % (RIG / ("os-%s.label" % OS)).read_text()] if OS else []) + [
        # Writable: read-only (--ro) put up "Volume System is write
        # protected" requesters that stalled the rig (the owner saw them,
        # 2026-09-29). stop write-protects DH0: through wasabid before its
        # SIGKILL, so no write is left in flight to validate on next boot.
        "hard_drive_0_read_only = %d" % (0 if RW else 1),
    ] + (["hard_drive_0_priority = 10"] if OS else []) + [
        "hard_drive_1 = %s" % (RIG / "vtc"), "hard_drive_1_label = VTCX",
        "hard_drive_2 = %s" % (RIG / "boot"), "hard_drive_2_label = BOOTX",
        "hard_drive_2_priority = %d" % (0 if OS else 10), "joystick_port_1 = none",
        "kickstart_file = %s" % KICK,
    ] + (["hard_drive_3 = %s" % (RIG / "work"), "hard_drive_3_label = Work", "hard_drive_3_priority = -128"] if OS else []) + [
        # audible output on every rig: "interrupts" is emulated with no output and
        # volume 0 muted it, so no rig made sound (owner, 2026-10-26). The flag file
        # ~/.config/upterm/rig-mute mutes every rig started while it exists (owner in
        # a meeting, 2026-10-30); delete it to get sound back
        "uae_sound_output = exact", "volume = %d" % rig_volume(), "initial_input_grab = 0",
        # floppy drive clicks and head steps off; Paula audio stays on (owner, 2026-10-27)
        "floppy_drive_volume = 0", "floppy_drive_volume_empty = 0",
        # floppy at max speed, 0 = turbo (owner, 2026-11-27)
        "floppy_drive_speed = 0",
        # the Amiga's clipboard.device unit 0 and the Mac's clipboard are one: a copy
        # in UP-Term pastes on the Mac and back (off without it, 2026-10-12)
        "clipboard_sharing = %d" % CLIPBOARD,
    ] + HOST_KEYS + [title_line(),
    ] + window_lines() + [
        # sharp pixels: nearest-neighbour texture filter instead of the default linear blur
        # (the owner found the rigs blurry, 2026-10-26)
        "texture_filter = nearest",
        # whole-number zoom only (the Amiga mode shown at x1, x2, never 1.6x), FS-UAE scale = integer
        # (owner, 2026-10-26)
        "scale = integer",
        # the serial port into a file: kprintf traces (ixemul's DEBUG_VERSION)
        "serial_port = %s" % SERIAL,
        "screenshots_output_dir = %s" % (RIG / "shots"),
        ] + debugger_lines() + [""]))
    if "--serial" not in sys.argv:
        # FS-UAE opens serial_port for writing but does not create it: with no file there it writes no trace
        pathlib.Path(SERIAL).touch()
    if "start" not in sys.argv:
        print("rig ready:", CFG)

def start_system_args(start_file=None):
    """The system flags (--os <name> / --os32) of the rig's last `start`, from START_ARGS (written by start()), as the
    argument list a later start takes; [] when the record is missing or names none (the sys.hdf clone). The same rule
    as OS / OS32 above, applied to the recorded list: a command that boots this rig again (`rig.py dopus`) uses the
    system the rig was started with unless its own argv names one."""
    try:
        args = json.loads(pathlib.Path(start_file or START_ARGS).read_text())
    except (OSError, ValueError):
        return []
    out = []
    if "--os" in args[:-1]:
        out += ["--os", args[args.index("--os") + 1]]
    if "--os32" in args:
        out.append("--os32")
    return out

def debugger_lines():
    """--debugger: the UAE console debugger reads the FIFO DBG_IN and writes DBG_LOG (see launch_fsuae)."""
    # use_debugger: the debugger prompt comes up at boot, before the Amiga runs; set breaks there and `g`. The
    # F12+D hot key cannot be sent to the SDL window as a synthetic key (tried, no effect).
    return ["console_debugger = 1", "uae_use_debugger = 1"] if DEBUGGER else []

def dbg():
    """rig.py dbg "<line>": one line into the running debugger's FIFO."""
    if not DBG_IN.exists():
        sys.exit("rig: no debugger FIFO %s (start with --debugger)" % DBG_IN)
    fd = os.open(str(DBG_IN), os.O_RDWR | os.O_NONBLOCK)
    try:
        os.write(fd, (" ".join(sys.argv[2:]) + "\n").encode())
    finally:
        os.close(fd)

def dbgbreak():
    """rig.py dbgbreak: SIGUSR1 into this rig's FS-UAE. A build with debuggable() = 1 and a SIGUSR1 handler that
    calls activate_debugger() (Emulators/fs-uae-debug, UPTERM_FSUAE) drops into the console debugger on the FIFO."""
    pids = [int(l.split()[0]) for l in mine()]
    if not pids:
        sys.exit("rig: no FS-UAE running for %s" % CFG)
    for pid in pids:
        os.kill(pid, signal.SIGUSR1)
    print("rig: SIGUSR1 sent to %s" % pids)

def softreset():
    """rig.py softreset: SIGUSR2 into this rig's FS-UAE, which soft-resets the Amiga from its own frame loop (works when the
    Amiga is hung). Needs the patched build (tools/rig/fsuae-debug.patch); an unpatched fs-uae would die on SIGUSR2, so refuse."""
    procs = [l.split(None, 1) for l in mine()]
    if not procs:
        sys.exit("rig: no FS-UAE running for %s" % CFG)
    for pid, cmd in procs:
        exe = cmd.split()[0]  # shortcut: a binary path with spaces is not found, reported as unpatched
        try:
            patched = SOFTRESET_MARKER in pathlib.Path(exe).read_bytes()
        except OSError:
            patched = False
        if not patched:
            sys.exit("rig: pid %s runs an fs-uae without the soft reset patch (tools/rig/fsuae-debug.patch, UPTERM_FSUAE=<patched binary>); not signalling" % pid)
    for pid, _ in procs:
        os.kill(int(pid), signal.SIGUSR2)
    print("rig: SIGUSR2 (soft reset) sent to %s" % [int(p) for p, _ in procs])

SOFTRESET_MARKER = b"fsuae-softreset-v1"

def coreaudio_answers():
    """True when CoreAudio answers system_profiler within 8 s. Its own function so host tests that stub
    subprocess can stub this probe too (RIG-TEST-PROBE-NONE)."""
    # -nospawn: else system_profiler forks a setsid child that run's timeout kill would orphan
    try:
        subprocess.run(["system_profiler", "-nospawn", "SPAudioDataType"], stdin=subprocess.DEVNULL,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=8)
    except subprocess.TimeoutExpired:
        return False
    return True

def fsuae_argv():
    """FS-UAE command line. A wedged coreaudiod (spinning, never answers) blocks SDL_InitAudio
    forever, so the emulator sits at 0% CPU before the kickstart runs ("go not started");
    then the rig boots with dummy audio instead of hanging (2026-12-02, rigs 7/8/9/46)."""
    argv = ["nice", "-n", "19", str(paths.FSUAE), str(CFG)]
    if not coreaudio_answers():
        print("[WARN] rig: CoreAudio does not answer (coreaudiod wedged; fix: sudo killall coreaudiod); booting with no sound")
        argv.append("--audio_driver=dummy")
    return argv

def fsuae_stdio():
    """stdin, stdout, stderr for the FS-UAE process: the debugger FIFO and log with --debugger, else null."""
    if not DEBUGGER:
        return subprocess.DEVNULL, subprocess.DEVNULL, subprocess.DEVNULL
    if not DBG_IN.exists():
        os.mkfifo(str(DBG_IN))
    # read-write so the FIFO never reaches end of file between two dbg lines
    return os.open(str(DBG_IN), os.O_RDWR), open(DBG_LOG, "wb"), subprocess.STDOUT

def setup_config_only():
    """Rewrite just the config, so --rw on or off takes effect."""
    # a --os / --os32 rig has no sys.hdf: its first start (a fresh build/rigN) stages the drawer here too
    if (RIG / "sys.hdf").exists() or OS or OS32:
        setup()

def require_vsh(vsh):
    """Exit with one clear message when build/amiga/vsh is missing; a silent skip would hide it (the other
    programs staged beside it are optional, vsh is not)."""
    if not pathlib.Path(vsh).is_file():
        sys.exit("rig: %s not found: run `make build/amiga/vsh` (or `make amiga`) first" % vsh)


def stage_upterm(dest, vsh):
    """The kit's UP-Term: drawer as far as the icon needs it (R9): bin/vsh, the tool
    of UP-Term.info, and the icon and its text file, made as `make dist-base` makes them. Winner and
    patina-menu go to bin beside vsh when they were built, at paths.UPTERM_BIN (the rig drawer; the
    rig scripts start them from there, as UP-Term: moves with a kit install); before this the rig had no Winner."""
    require_vsh(vsh)
    (dest / "bin").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(vsh, dest / "bin/vsh")
    for name in ("Winner", "patina-menu", "patina-gui", "patina-index", "AmTile"):
        if (vsh.parent / name).is_file():
            shutil.copyfile(vsh.parent / name, dest / "bin" / name)
    subprocess.run([sys.executable, "-I", str(ROOT / "tools/mkicon.py"), str(dest / "UP-Term.info")], check=True)
    (dest / "UP-Term").write_text("UP-Term: double-click the icon to open a terminal with vsh.\n")
    # the Prefs editor's icon (W-R3), as make dist-base makes it; GO copies it to SYS:Prefs
    subprocess.run([sys.executable, "-I", str(ROOT / "tools/mkicon.py"), str(dest / "UP-Term-Prefs.info"),
                    "--tool", "C:UP-Term-Prefs", "--plain"], check=True)
    (dest / "UP-Term-Prefs").write_text("UP-Term Prefs: edit the profiles in ENVARC:up-term/up-term.\n")
    # the drawer's own icon, beside it (VTC:Apps.info): without it the drawer cannot be opened from the
    # Workbench, and Directory Opus showed only the stale Apps and UP-Term icons (rig 1, 2026-10-14)
    subprocess.run([sys.executable, "-I", str(ROOT / "tools/mkicon.py"),
                    str(dest.with_name(dest.name + ".info")), "--drawer"], check=True)

def stage_patina_assets(vtc):
    """RIG-NO-THEMES: the pinned Patina's dist/patina-themes to VTC:patina-themes and the kit's JetBrainsMono.ttf (the
    Makefile's JBMONO_TTF, installed as Files/fonts/JetBrainsMono.ttf) to VTC:fonts; the boot
    (PATINA_ASSETS_BOOT) puts them at UP-Term:Patina/Themes and FONTS:."""
    themes = sorted((paths.PATINA_PIN / "src/dist/patina-themes").glob("*.theme"))   # Patina's since the split (S9)
    if themes:
        (vtc / "patina-themes").mkdir(parents=True, exist_ok=True)
        for f in themes:
            shutil.copyfile(f, vtc / "patina-themes" / f.name)
        # Live as well: VTC: is the host drawer of a running rig, and the boot copy above ran before `install`
        # staged anything, so a rig started first never got the themes (rig 8, 2026-11-01). The drawer is the one
        # the boot's UP-Term: assign and patina_gui_rig --setup (UP-Term: VTCX:Apps) point at.
        live = vtc / paths.UPTERM_DRAWER / "Patina/Themes"
        live.mkdir(parents=True, exist_ok=True)
        for f in themes:
            shutil.copyfile(f, live / f.name)
    else:
        print("no themes in %s: the rig's theme list stays empty" % (paths.PATINA_PIN / "src/dist/patina-themes"))
    ttf = ROOT / "build/jbmono/JetBrainsMono-Regular.ttf"
    if ttf.is_file():
        (vtc / "fonts").mkdir(exist_ok=True)
        shutil.copyfile(ttf, vtc / "fonts/JetBrainsMono.ttf")
    else:
        print("no %s: run make jbmono, or the menu falls back to a bitmap font" % ttf)

def clean_stale_icons(vtc):
    """Icons at the root of the host drawer that belong to nothing the rig or a kit has: VTC:UP-Term and
    VTC:UP-Term.info (a launcher project copied there by hand on 2026-09-29 while P8 was written; no committed
    rig code makes them, and the kit's launcher is VTC:Apps/UP-Term), and a drawer icon whose drawer is gone
    (VTC:Apps.info after installer_rig deleted Apps). The .uaem files are FS-UAE's metadata of them."""
    gone = []
    old = vtc / "UP-Term"
    if old.is_file():   # the drawer of that name (and its drawer icon) is the rig's own
        gone.append("UP-Term")
    info = vtc / "UP-Term.info"
    if info.is_file() and info.read_bytes()[48:49] == b"\x04":   # a project icon, not the drawer icon
        gone.append("UP-Term.info")
    for icon in sorted(vtc.glob("*.info")):
        data = icon.read_bytes()
        # do_Type 2 = WBDRAWER (a volume's Disk.info and project icons have no drawer to miss)
        if len(data) > 48 and data[48] == 2 and not (vtc / icon.name[:-5]).is_dir():
            gone.append(icon.name)
    for name in gone:
        for f in (vtc / name, vtc / (name + ".uaem")):
            if f.is_file():
                f.unlink()
                print("removed stale", f.name)

def migrate_upterm_drawer(vtc):
    """VTC:upterm -> VTC:Apps, with its icon made again by stage_upterm. Through a temporary name:
    the Mac's filesystem is case-insensitive, and a half-done rename must not lose the drawer."""
    old, new = vtc / paths.OLD_UPTERM_DRAWER, vtc / paths.UPTERM_DRAWER
    tmp = vtc / "Apps.migrating"
    if old.is_dir() and not new.is_dir():
        old.rename(tmp)
        tmp.rename(new)
        print("renamed", old.name, "to", new.name, "in", vtc)
    elif old.is_dir():   # an Apps drawer already there (installer_rig makes one): move in what it lacks
        for f in sorted(old.iterdir()):
            if not (new / f.name).exists():
                f.rename(new / f.name)
        shutil.rmtree(old, ignore_errors=True)
    for name in (paths.OLD_UPTERM_DRAWER + ".info", paths.OLD_UPTERM_DRAWER + ".uaem", paths.OLD_UPTERM_DRAWER + ".info.uaem"):
        (vtc / name).unlink(missing_ok=True)

def stage_terminfo(src, dest):
    """VTC:terminfo (the rig's TERMINFO, GO) as the kit's terminal entries (make build/kit-terminfo/stamp:
    vtcon, vtcon-amiga, screen, in first-letter and hex directories). An older copy of it lacked
    vtcon-amiga, the TERM of an AMIGA-personality vsh window, and ncurses' clear answered
    "'vtcon-amiga': unknown terminal type" and printed nothing (W-T6, 2026-10-13)."""
    for f in sorted(src.glob("*/*")):
        if f.is_file():
            (dest / f.parent.name).mkdir(parents=True, exist_ok=True)
            shutil.copyfile(f, dest / f.parent.name / f.name)

def stage_amissl(vtc, m060):
    """VTC:amissl/AmiSSL/amissl_v362.library (RIG_LIBS): the kit's AmiSSL library for the CPU the rig
    boots as (68060 with --060/--max, else 68020-40), flat, where amisslmaster.library looks for it."""
    src = paths.VENDOR / "amissl-5.27/AmiSSL/Libs/AmigaOS3/AmiSSL" / ("68060" if m060 else "68020-40") / "amissl_v362.library"
    if not src.is_file():
        sys.exit("rig: the kit's AmiSSL 5.27 library not found: %s (vendor/amissl-5.27, the kit's AmiSSL drawer)" % src)
    dst = vtc / "amissl/AmiSSL" / src.name
    dst.parent.mkdir(parents=True, exist_ok=True)
    if not (dst.is_file() and dst.read_bytes() == src.read_bytes()):
        shutil.copyfile(src, dst)

def stage_ixemul(vtc, nofpu):
    """VTC:ixp6, first in LIBS: (RIG_LIBS), as the kit's patched ixemul.library and its ixnet.library, every
    start: the soft-float ixemul with --nofpu, else the FPU one. Before this only ixpty_rig and stackext_rig
    filled it, and a rig kept what they last put there: rig 7's 19 Oct ixemul (199528 bytes; the build's is
    200644) made patina-menu stop with "Illegal instruction" and draw no menu (2026-10-25). Those scripts
    still put their own library there after boot, for that boot."""
    ixemul = paths.IXEMUL_LIB_SOFT if nofpu else paths.IXEMUL_LIB
    for src, var in ((ixemul, "IXEMUL"), (paths.IXNET_LIB, "IXNET")):
        paths.require_input(src, var, src.name)
    libguard.require_clean_ixnet(paths.IXNET_LIB)
    (vtc / "ixp6").mkdir(parents=True, exist_ok=True)
    for src, name in ((ixemul, "ixemul.library"), (paths.IXNET_LIB, "ixnet.library")):
        dst = vtc / "ixp6" / name
        if not (dst.is_file() and dst.read_bytes() == src.read_bytes()):
            shutil.copyfile(src, dst)
            print("refreshed ixp6/%s" % name, dst.stat().st_size, "bytes")

def stage_bootcap(boot):
    """BOOTX:bootcap, every start: the boot script runs S:Startup-Sequence through it so its output lands in
    BOOTX:boot.console (BOOT-CONSOLE-CAPTURE, STARTUP)."""
    subprocess.run(["make", "-s", "build/amiga/bootcap"], cwd=ROOT, check=True)
    shutil.copyfile(ROOT / "build/amiga/bootcap", boot / "bootcap")

def openmui_root(d):
    """--openmui/--openmui-extras <dir>: the folder holding Libs/ (OpenMUI-*.lha unpacks to <x>/OpenMUI/, so <x> works too)."""
    p = pathlib.Path(d)
    for c in (p, p / "OpenMUI", p / "OpenMUI-Extras"):
        if (c / "Libs").is_dir():
            return c
    sys.exit("rig: --openmui %s: no Libs/ there (layouts: <dir>/Libs/{muimaster.library,mui|MUI,OpenMUI}, the OpenMUI-*.lha folder)" % d)

def openmui_check(d):
    """--openmui <dir>: <root>/Libs/muimaster.library, or exit with the reason."""
    lib = openmui_root(d) / "Libs/muimaster.library"
    if not lib.is_file():
        sys.exit("rig: --openmui %s: no Libs/muimaster.library there" % d)
    return lib

# "Prefs": where an older rig.py staged the prefs program; cleared so a rig moves to VTC:openmui
OPENMUI_STAGED = ("muimaster.library", "muiscreen.library", "up-mcc.library", "mui", "MUI", "OpenMUI", "Prefs")

def stage_openmui(vtc, d, extras=""):
    """--openmui <dir> [--openmui-extras <dir>]: OpenMUI's libraries and classes in VTC:ixp6 (first in LIBS:, RIG_LIBS, so
    they win over the real MUI classes in DH0:MUI/Libs), before the first boot, so patina-gui and patina-menu open
    OpenMUI, not MUI 3.8 (the kit's install copies it in only after they ran, and a loaded library cannot be flushed).
    Libs/* of both packages are merged into ixp6; Prefs/OpenMUI and the Extras themes go to VTC:openmui, which GO
    copies to SYS:Prefs, ENVARC:OpenMUI/Themes[/Old], ENVARC:UP-MCC and ENV:UP-MCC (OPENMUI_GO). This rig's VTC: only;
    marker ixp6/.openmui lets the next start without the flag remove them again."""
    ix, mark, st = vtc / "ixp6", vtc / "ixp6/.openmui", vtc / "openmui"
    if not d:
        if mark.exists():
            for n in OPENMUI_STAGED:
                (ix / n).unlink(missing_ok=True) if (ix / n).is_file() else shutil.rmtree(ix / n, ignore_errors=True)
            shutil.rmtree(st, ignore_errors=True)
            mark.unlink()
        return
    root = openmui_root(d)
    openmui_check(d)
    ix.mkdir(parents=True, exist_ok=True)
    for n in OPENMUI_STAGED:
        (ix / n).unlink(missing_ok=True) if (ix / n).is_file() else shutil.rmtree(ix / n, ignore_errors=True)
    shutil.rmtree(st, ignore_errors=True)
    roots = [root] + ([openmui_root(extras)] if extras else [])
    for r in roots:
        for f in sorted((r / "Libs").iterdir()):
            if f.name.endswith(".info"):
                continue
            if f.is_dir():
                shutil.copytree(f, ix / f.name, dirs_exist_ok=True, ignore=shutil.ignore_patterns("*.info"))
            else:
                shutil.copyfile(f, ix / f.name)
    # OpenMUI loads its class files from LIBS:OpenMUI/; without them ARexx commands return rc 20
    if not (ix / "OpenMUI").is_dir():
        print("rig: warning: %s has no Libs/OpenMUI (old build); ARexx commands will fail" % d)
    # the prefs program (+ its icon): OPENMUI_GO copies VTC:openmui/Prefs into SYS:Prefs
    if (root / "Prefs/OpenMUI").is_file():
        (st / "Prefs").mkdir(parents=True)
        for n in ("OpenMUI", "OpenMUI.info"):
            if (root / "Prefs" / n).is_file():
                shutil.copyfile(root / "Prefs" / n, st / "Prefs" / n)
    else:
        print("[WARN] %s has no Prefs/OpenMUI; SYS:Prefs gets no OpenMUI prefs program" % d)
    if extras:
        er = openmui_root(extras)
        for sub in ("OpenMUI", "OpenMUI/Old", "UP-MCC"):
            src = er / "Themes" / sub
            for f in sorted(src.glob("*")) if src.is_dir() else []:
                if f.is_file() and f.suffix in (".prefs", ".theme"):
                    (st / "Themes" / sub).mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(f, st / "Themes" / sub / f.name)
    mark.write_text(str(d))
    print("staged OpenMUI from %s%s into ixp6" % (d, " + " + extras if extras else ""))

def stage_screennotify(vtc):
    """VTC:ixp6/screennotify.library (first in LIBS:, RIG_LIBS), every start: the pinned Aminet 1.0 (`make
    screennotify`, both SHA-256 checked), so the handler's Workbench window leaves the screen while IPrefs resets it
    and no "Intuition is attempting to reset the Workbench screen" System Request waits on it (WB-RESET-SCREENNOTIFY,
    handler/wbpark.h). Its licence keeps it out of the repository and the kit: only the rigs carry it."""
    subprocess.run(["make", "-s", "screennotify"], cwd=ROOT, check=True)
    src = ROOT / "build/screennotify/ScreenNotify/libs/screennotify.library"
    dst = vtc / "ixp6/screennotify.library"
    dst.parent.mkdir(parents=True, exist_ok=True)
    if not (dst.is_file() and dst.read_bytes() == src.read_bytes()):
        shutil.copyfile(src, dst)
        print("refreshed ixp6/screennotify.library", dst.stat().st_size, "bytes")

def pinned_programs():
    """The programs of the pinned Patina and Winner builds, name -> path. A program a pin has not built yet is built
    first (ensure_built, the Makefile's pin rules). Before, a missing pin build was skipped without a word and the rig
    kept the old build/amiga copy: on the --a500 rig that one has no 68000 guard, Uninstall's `Winner QUIT`
    gurued #80000004 and every installer_rig case failed with connection refused (RIG-A500-CONNREFUSED)."""
    missing = [f for f in paths.PIN_PROGRAMS.values() if not f.is_file()]
    if missing:
        ensure_built(missing)
    still = [str(f) for f in missing if not f.is_file()]
    if still:
        print("[WARN] the pinned builds lack %s: the rig keeps its old copies" % ", ".join(still))
    return {n: f for n, f in paths.PIN_PROGRAMS.items() if f.is_file()}

def program_pairs(vtc, built):
    """The one list of (build file, VTC: copy) pairs for the build/amiga programs: each file of `built`, in VTC: and in
    the UP-Term drawer's bin, and the dist's userland programs in that bin. build_drift (the start [WARN]) checks these pairs, and refresh_programs (install, the
    start, the menu rig's stale_guard) copies them; before, install, start and restage each had their own set and
    the start printed 16 stale programs on every boot (RIG-START-VTC-DRIFT, MENU-STALE-RESTAGE-DRIFT)."""
    pairs = []
    files = {f.name: f for f in built.iterdir() if f.is_file()}
    # the Patina programs come from the pinned Patina build, not build/amiga (patina split S8-c)
    files.update(pinned_programs())
    # --a500: VTC:vtcon-handler is the 68000 build (built_handler); the 68020 one fails its startup there
    if A500 and "vtcon-handler" in files:
        files["vtcon-handler"] = built_handler()
    for name, f in sorted(files.items()):
        pairs += [(f, vtc / name), (f, vtc / paths.UPTERM_DRAWER / "bin" / name)]
    # the dist's userland in the UP-Term drawer's bin too: the boot's shadow copies it only into what UP-Term:
    # names, so VTC:Apps/bin kept a stale curl that outlived Esc by 22-27 s in the RJ.7 run (rig 7,
    # RJ7-CURL-SHADOW, 2026-10-29)
    # one source per VTC: file: a name this tree builds keeps the build's copy, else build_drift listed it twice and
    # refresh_programs copied the build, then the dist's older userland copy over it
    built_names = {src.name for src, dst in pairs}
    # GG:bin/sh is vsh too: the boot assigns GG: to VTC:gg when it holds one, and ixemul programs and the rig tests
    # run it as /gg/bin/sh. Not in this list before, so the gate saw it drift and refreshed only VTC:vsh and
    # Apps/bin/vsh: rig 10 ran the old vsh (s22, 2026-10-29)
    if (built / "vsh").is_file():
        pairs.append((built / "vsh", vtc / "gg/bin/sh"))
    for name in userland_present():
        if name not in built_names:
            pairs.append((USERLAND_SRC / name, vtc / paths.UPTERM_DRAWER / "bin" / name))
    return pairs

# VTC: files no current code writes. vtc/bin/sh is the 63032-byte program of 30 Sep, left in every build/rig*/vtc by
# the staging before 695288d5; vsh goes to VTC:vsh and VTC:gg/bin/sh, and a stale VTC:bin/sh was run for vsh in the
# VSH-JOB-SIGNALS hunt (STALE-VTC-SH, 2026-10-29). refresh_programs removes them.
RETIRED_VTC_FILES = ("bin/sh", OLD_WM, paths.UPTERM_DRAWER + "/bin/" + OLD_WM)

_BUILT_CURRENT = set()   # names ensure_built made current in this process (RIG-START-HOST-SLOW)

def ensure_built(files, run=None):
    """Makes every file of this tree's build/amiga in `files` current before it is pushed to a rig: make's own graph
    (one `make -n` pass, paths.stale_targets) says which are older than their sources, and those are rebuilt with `make`; a failed build exits with
    `[ERROR] ... <program>`. A file make has no rule for or fails on (rc 2) is pushed as it is, with a [WARN]. Nothing stale: one make pass, no
    build. Held under paths.build_lock. Before, install and the refresh gate copied build/amiga as-is, and rig 91 ran a pre-K40d handler after a merge
    (RIG-PUSH-STALE-BUILD). Files outside this tree's build/amiga (the main checkout's, via merge_build) are not ours to build."""
    if os.environ.get("RIG_NO_BUILD") == "1":   # release staging pushes a fixed kit build; it must not be rebuilt under it
        print("[WARN] RIG_NO_BUILD=1: build/amiga pushed as it is, no stale check")
        return []
    run = run or subprocess.run
    # this tree's build/amiga and the two pinned builds (the Makefile's pin rules build those, patina split S8-c)
    own = {(ROOT / "build/amiga").resolve(), paths.PATINA_BUILD.resolve(), paths.WINNER_BUILD.resolve()}
    picked = {f.name: f.resolve() for f in map(pathlib.Path, files)
              if f.resolve().parent in own and f.name not in _BUILT_CURRENT}
    names = sorted(picked)
    if not names:
        return []
    env = {**os.environ, "UPTERM_ROOT": str(paths.UPTERM_ROOT)}
    targets = [os.path.relpath(picked[n], ROOT.resolve()) for n in names]
    with paths.build_lock(ROOT):   # parallel rig starts on this tree wait here instead of racing in build/
        stale = _build_stale(targets, run, env)
    _BUILT_CURRENT.update(names)   # one start calls this 4 times (each a make -n parse, 8-43 s); later calls skip these names
    return stale


def _build_stale(targets, run, env):
    stale = paths.stale_targets(targets, run, ROOT, on_error=lambda t, r: print(
        "[WARN] make -n failed (rc %d) for %s, it may be stale: %s" % (r.returncode, t, r.stderr.strip()[-300:])))
    if not stale:
        return []
    # make -n names more than it rebuilds: a FORCE prerequisite (vtcon-handler.000's sub-make) or an empty-recipe one
    # (the Patina moved/ files, cp -p keeps them older than their .stamp) counts as remade under -n, so only a file
    # the real make changed is reported (RIG-STALE-FALSE: rig 8 printed current upprefs and vtcon-handler.000)
    def stamp(t):
        f = ROOT / t
        return hashlib.md5(f.read_bytes()).hexdigest() if f.is_file() else None   # mtime_ns can repeat within one tick
    before = {t: stamp(t) for t in stale}
    # Rig starts never queue (owner 2026-11-30): through the buildq heavy lane a start sat behind other apps' long
    # builds while holding build_lock, which blocked every rig start on this tree. Direct at nice 19, -j3.
    cmd = ["nice", "-n", "19", "make", "-j3", *stale]
    r = run(cmd, cwd=ROOT, capture_output=True, text=True, env=env)
    if r.returncode:
        sys.exit("[ERROR] make failed for stale program(s) %s, not pushing them:\n%s"
                 % (", ".join(t.rsplit("/", 1)[1] for t in stale), (r.stdout + r.stderr)[-1500:]))
    rebuilt = [t for t in stale if stamp(t) != before[t]]
    if rebuilt:
        print("[BUILD] rebuilt before push: " + ", ".join(t.rsplit("/", 1)[1] for t in rebuilt))
    return rebuilt

def refresh_programs(vtc, built, required=()):
    """Copies every program of program_pairs that differs (or, for the `required` names, is absent from VTC: itself).
    The copy replaces the file whole (temp file, rename), so a running rig never reads half a program. A program that
    differs is made current first (ensure_built), so a stale build/amiga file is never what lands on the rig."""
    done = []
    pairs = program_pairs(vtc, built)
    ensure_built([src for src, dst in pairs if dst.is_file() and dst.read_bytes() != src.read_bytes()])
    for name in RETIRED_VTC_FILES:
        if (vtc / name).is_file():
            (vtc / name).unlink()
            print("removed retired", name)
            done.append(name)
    for src, dst in pairs:
        absent = src.name in required and dst.parent == vtc and not dst.is_file()
        if (absent or dst.is_file()) and (absent or dst.read_bytes() != src.read_bytes()):
            tmp = dst.with_name(dst.name + ".new")
            shutil.copyfile(src, tmp)
            os.replace(tmp, dst)
            print("refreshed", dst.relative_to(vtc), dst.stat().st_size, "bytes")
            done.append(str(dst.relative_to(vtc)))
    return done

def build_drift(vtc):
    """The VTC: files that differ from the host build they come from: build/amiga programs in VTC: and in the
    UP-Term drawer's bin, GG:bin/sh (vsh), all from program_pairs. install() refreshes them, but a rig not installed since the last build
    runs old ones and every check there tests old code (2026-10-25: rigs 3 and 4 held 16 and 19 stale programs,
    rigs 5 and 6 an old pty-handler, while rig 7's stale ixemul was hunted as a menu bug)."""
    stale = [str(dst.relative_to(vtc)) for src, dst in program_pairs(vtc, ROOT / "build/amiga")
             if dst.is_file() and dst.read_bytes() != src.read_bytes()]
    for name in a1200_drift.DIST_SOURCES:
        src, dst = ROOT / "dist" / name, vtc / name
        if dst.is_file() and dst.read_bytes() != src.read_bytes():
            stale.append(name)
    for name in userland_present():   # staged by install for the boot's UP-Term:bin shadows
        dst = vtc / USERLAND_STAGE / name
        if dst.is_file() and dst.read_bytes() != (USERLAND_SRC / name).read_bytes():
            stale.append("%s/%s" % (USERLAND_STAGE, name))
    return stale

def media_drift(vtc):
    """[(drawer path, "missing" or "differs")] for the kit media (a1200_drift.KIT_MEDIA) the rig's UP-Term: drawer lacks
    or holds a different copy of. UPDemo falls back to a coded picture without its media, and the eye check then judges
    the fallback (RIG-DRIFT-MEDIA, rig 91, 2026-11-03)."""
    out = []
    for rel, src in a1200_drift.KIT_MEDIA.items():
        dst = vtc / paths.UPTERM_DRAWER / rel
        if not dst.is_file():
            out.append((rel, "missing"))
        elif dst.read_bytes() != (ROOT / "dist" / src).read_bytes():
            out.append((rel, "differs"))
    return out

def start_media_drift(vtc, image):
    """media_drift for a start, only when the rig's UP-Term: is the host drawer VTC:Apps. A kit installed in the image
    assigns UP-Term: to its own volume (clone_upterm_place), where media_drift's host tree is not the one UPDemo reads:
    the check then warned "missing" for files `List UP-Term:share/updemo` showed (RIG-REBOOT-FALSE-MISSING, rig 96).
    That rig's media is checked inside the Amiga by a1200_drift.py."""
    if clone_upterm_place(image):
        return []
    a = upterm_assign(system_user_startup(image))   # an --os rig's volume is no partition of sys.hdf: the assign line is enough
    if a and a[0].lower() != "vtc":
        return []
    return media_drift(vtc)

def stage_kit_media(vtc):
    """The kit media (a1200_drift.KIT_MEDIA) into the rig's UP-Term: drawer, what install.dos copies on a real install."""
    for rel, src in a1200_drift.KIT_MEDIA.items():
        dst = vtc / paths.UPTERM_DRAWER / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / "dist" / src, dst)

# A refreshed file the running Amiga holds in memory (a library, device or handler) is not replaced by the copy: the rig
# runs the old one until it boots again.
HELD_SUFFIXES = (".library", ".device", ".handler")
HELD_DRAWERS = ("libs/", "devs/", "l/", "ixp6/")
GATE_STATE = {"busy": False, "sig": None}

def held_in_memory(name):
    return name.endswith(HELD_SUFFIXES) or name.startswith(HELD_DRAWERS)

def gate_signature(vtc):
    """(path, size, mtime) of every program_pairs file: unchanged since the last clean check = nothing to hash again."""
    sig = []
    for src, dst in program_pairs(vtc, ROOT / "build/amiga"):
        for f in (src, dst):
            try:
                st = f.stat()
                sig.append((str(f), st.st_size, st.st_mtime_ns))
            except OSError:
                sig.append((str(f), None, None))
    return tuple(sig)

def owns_rig(vtc):
    """True when this checkout (ROOT) is the one that ran `rig.py start` for the rig whose VTC: is `vtc` (owner.json beside
    it). No record (a rig started before owners were recorded) or an unreadable one counts as foreign (owner 2026-11-04:
    a read-only probe from another session pushed a build to rig 91 and rebooted it)."""
    try:
        rec = json.loads((pathlib.Path(vtc).parent / OWNER_FILE.name).read_text())
        return pathlib.Path(rec["root"]).resolve() == pathlib.Path(ROOT).resolve()
    except (OSError, ValueError, KeyError, TypeError):
        return False

def foreign_owner(rec, purpose, gone=None, caller_pid=None):
    """The purpose text of the live owner in owner.json record `rec` when it is not the caller (--purpose `purpose`),
    else None. No record, no recorded purpose, the same purpose, or an owner session pid that no longer runs (owner_gone)
    count as the caller's own (RIG16-SHARED, 2026-11-26: two chains on rig 16 stopped each other's runs). The pid alone
    does not decide: one session runs several chains. But a caller WITHOUT --purpose from the owner's own session
    (caller_pid == recorded pid) is the owner: a plain `rig.py stop` by the agent that started the rig was refused as
    "owned by" its own purpose and needed --force (RIG-TOOL-GAPS, 2026-12-07)."""
    if not isinstance(rec, dict) or not rec.get("purpose") or rec["purpose"] == purpose:
        return None
    if purpose is None and caller_pid and caller_pid == rec.get("pid"):
        return None
    return None if (gone or owner_gone)(rec.get("pid")) else rec["purpose"]

def refuse_foreign_owner():
    """Exit rc 1 with `[ERROR] rig N owned by <purpose>` when a running rig belongs to another live owner (foreign_owner)."""
    try:
        rec = json.loads(OWNER_FILE.read_text())
    except (OSError, ValueError):
        return
    who = foreign_owner(rec, PURPOSE, caller_pid=session_pid())
    if who:
        sys.exit("[ERROR] rig %d owned by %s" % (paths.RIG_N, who))

def ensure_current(vtc=None):
    """The one gate before every command to a rig: VTC: is hashed against the build (build_drift) and a drifted file is
    refreshed (refresh_programs) before the command runs, so no check tests a stale binary (owner 2026-10-29: "we have lost a
    lot of time testing with stale binaries"). Prints `[REFRESH] rig N: <count> file(s): <names>` on drift, nothing without.
    A held-in-memory file (held_in_memory) needs a boot: a quiet running rig is rebooted (reboot(): stop flushes the
    volumes), one with a command in flight (paths.long_run_active, or a command within WATCHDOG_QUIET s: the watchdog's own
    guard) only gets a [WARN]. Only the checkout that started the rig refreshes (owns_rig); on a foreign rig, or one with no
    owner record, a drift prints one `[WARN] rig N: ... not refreshed` line and nothing is pushed or rebooted.
    Returns the refreshed names."""
    vtc = pathlib.Path(vtc) if vtc else RIG / "vtc"
    if GATE_STATE["busy"] or not vtc.is_dir() or not (ROOT / "build/amiga").is_dir():
        return []
    GATE_STATE["busy"] = True
    try:
        sig = gate_signature(vtc)
        if sig == GATE_STATE["sig"]:
            return []
        done = []
        if not owns_rig(vtc):
            drift = build_drift(vtc)
            if drift:
                print("[WARN] rig %d: %d file(s) differ from this checkout's build (%s) but the rig was started by another "
                      "checkout; not refreshed" % (paths.RIG_N, len(drift), ", ".join(drift[:4])))
            GATE_STATE["sig"] = sig
            return []
        if build_drift(vtc):
            with contextlib.redirect_stdout(io.StringIO()):
                done = refresh_programs(vtc, ROOT / "build/amiga")
            names = ", ".join(done[:4]) + (", ..." if len(done) > 4 else "")
            print("[REFRESH] rig %d: %d file(s): %s" % (paths.RIG_N, len(done), names))
        GATE_STATE["sig"] = gate_signature(vtc)
        if any(held_in_memory(n) for n in done) and mine():
            last = paths.last_command()
            if paths.long_run_active() or (last is not None and time.time() - last < WATCHDOG_QUIET):
                print("[WARN] rig %d: a library, device or handler changed and a command is running; `rig.py reboot` "
                      "when it is done" % paths.RIG_N)
            else:
                print("[REFRESH] rig %d: LIBS: changed, rebooting" % paths.RIG_N)
                reboot([])
        return done
    finally:
        GATE_STATE["busy"] = False

def kit_restore():
    """The next boot puts the kit's own files back (KIT_SHADOWS); `install` turns shadowing on again."""
    (RIG / "vtc/kit-restore").write_text("")
    kitstamp.drop(RIG / "vtc")
    print("kit-restore: reboot the rig (stop, start); the kit's files come back from VTC:kit-orig")

def refresh_kit_shadows(vtc):
    """Every program the boot puts at a kit name (KIT_SHADOWS) is the current build in VTC:, even
    when the drawer never held it (W-R3 Prefs editor, W-R4 UPDemo and the other C: commands).
    A stale VTC: copy is worse than none: each boot puts it over what the kit's install wrote, and
    a kit check after a reboot runs the old program (rig 3, 2026-10-19: Execute install.dos wrote
    the 237268-byte C:vsh, the next boot put VTC:'s 236784-byte one of 09:54 back)."""
    for name in sorted({x[0] for x in kit_shadows()}):
        src, dst = kit_shadow_src(name), vtc / name
        if src.is_file() and not (dst.is_file() and dst.read_bytes() == src.read_bytes()):
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dst)
            print("refreshed", name, dst.stat().st_size, "bytes")

_MERGED_BUILD = None


def build_amiga():
    """The build/amiga directory `install` reads: this tree's, or after merge_build() one that also holds the main
    checkout's files this tree has not built."""
    return _MERGED_BUILD or ROOT / "build/amiga"


def merge_build():
    """A fresh worktree (`make worktree-ready` not run) has no build/amiga/*: every file it has not built is taken
    from the main checkout's build/amiga, one [WARN] line per file, this tree's own winning. Returns the directory
    install reads (symlinks, in a temporary directory) and sets it as build_amiga()."""
    global _MERGED_BUILD
    mine, main = ROOT / "build/amiga", paths.MAIN_CHECKOUT / "build/amiga"
    # the Patina programs come from the pinned Patina build, never build/amiga (patina split S8-c)
    pin = pinned_programs()
    own = {f.name for f in mine.iterdir() if f.is_file()} if mine.is_dir() else set()
    theirs = [f for f in sorted(main.iterdir()) if f.is_file() and f.name not in own and f.name not in pin and f.name != OLD_WM] \
        if main.is_dir() and main.resolve() != mine.resolve() else []
    if not theirs and not pin:
        _MERGED_BUILD = None
        return build_amiga()
    d = pathlib.Path(tempfile.mkdtemp(prefix="rig-build-amiga-"))
    for f in sorted(mine.iterdir()) if mine.is_dir() else []:
        if f.is_file() and f.name not in pin and f.name != OLD_WM:
            (d / f.name).symlink_to(f.resolve())
    for f in pin.values():
        (d / f.name).symlink_to(f.resolve())
    for f in theirs:
        (d / f.name).symlink_to(f.resolve())
        print("[WARN] %s missing: installing the main checkout's %s (make worktree-ready, then make amiga, for this tree's)"
              % (mine / f.name, f))
    _MERGED_BUILD = d
    return d


def built_handler():
    """The handler every rig run needs, from build_amiga() (this tree's, else the main checkout's)."""
    # --a500 (a 68000): the 68000 build; the 68020 one fails its startup there (XCON-68000-HANDLER)
    f = build_amiga() / ("vtcon-handler.000" if A500 else "vtcon-handler")
    if not f.is_file():
        sys.exit("[ERROR] no %s: run make amiga (make worktree-ready seeds build/ from the main checkout)" % f)
    return f


# Programs the rig scripts run as VTC:<name> that a rig's VTC: may not hold yet: install copies them even when
# absent (the loop below refreshes only files already there). UPTerm: typewin.quiet_screen_text runs
# `VTC:UPTerm ACTIVE screen FILE`; a rig whose VTC: predates it answered "Unknown command", and every
# screen_text() fell back to Select all + Copy (the owner saw the text menu fully selected, 2026-10-28).
VTC_REQUIRED = ("UPTerm", "icat")


def install():
    with paths.long_run():
        _install()

def _install():
    ensure_built(sorted(f for f in (ROOT / "build/amiga").iterdir() if f.is_file()) if (ROOT / "build/amiga").is_dir() else [])
    require_vsh(build_amiga() / "vsh")
    merge_build()
    (RIG / "vtc/kit-restore").unlink(missing_ok=True)
    shutil.copyfile(built_handler(), RIG / "vtc/vtcon-handler")
    print("installed", (RIG / "vtc/vtcon-handler").stat().st_size, "bytes")
    # every other build/amiga program the drawer already holds: rig 2's VTC:
    # starts as a copy of old builds, and a script that runs VTC:<name> must
    # run the current one. The UP-Term drawer's bin too, the places build_drift checks: before, install
    # refreshed only VTC:, so the start [WARN] kept listing Apps/bin programs (vtcon-a1 P7, 2026-10-27)
    refresh_programs(RIG / "vtc", build_amiga(), VTC_REQUIRED)
    refresh_kit_shadows(RIG / "vtc")
    kitstamp.check(RIG / "boot", RIG / "vtc")   # a changed kit file: the next boot shadows it
    stage_patina_assets(RIG / "vtc")
    stage_kit_media(RIG / "vtc")
    # the themes beside the handler: the rig has no kit, so no
    # ENVARC:up-term/themes, and the theme requesters and /theme fall back
    # to VTC:themes (prefs_theme_drawer, W30)
    # the glyph pages (UT1): UP-Term: is assigned to VTC:Apps on a rig with no
    # kit (GO), and the windows read UP-Term:unifont/ and emoji/
    for drawer in ("unifont", "emoji"):
        src = ROOT / "build" / drawer / "pages"
        if src.is_dir():
            dst = RIG / "vtc" / paths.UPTERM_DRAWER / drawer
            dst.mkdir(parents=True, exist_ok=True)
            for f in sorted(src.iterdir()):
                if f.is_file() and f.name != "stamp" and not (dst / f.name).is_file():
                    shutil.copyfile(f, dst / f.name)
        else:
            print("no %s: run make %s for glyphs above U+00FF on the rig" % (src, drawer))
    for vtc in sorted(paths.RIG_HOME.glob("rig*/vtc")):   # every rig drawer, the ones that are off too
        clean_stale_icons(vtc)
        migrate_upterm_drawer(vtc)
    stage_upterm(RIG / "vtc" / paths.UPTERM_DRAWER, build_amiga() / "vsh")
    if (ROOT / "build/kit-terminfo/stamp").is_file():
        stage_terminfo(ROOT / "build/kit-terminfo", RIG / "vtc/terminfo")
    else:
        print("no %s: run make build/kit-terminfo/stamp, or VTC:terminfo stays as it was" % (ROOT / "build/kit-terminfo"))
    (RIG / "vtc/themes").mkdir(exist_ok=True)
    for f in sorted((ROOT / "themes").glob("*.conf")):
        shutil.copyfile(f, RIG / "vtc/themes" / f.name)
    print("installed in VTC:; a rig with a kit runs the build after the next boot (KIT_SHADOWS copy it over the kit's files)")

def screenmode(name):
    """Install a ScreenMode prefs file (saved from ours) and reboot."""
    sys.path.insert(0, str(ROOT / "tools/rig"))
    import ami
    # aga is the aga16 file; aga8/aga256 are the aga16 file with depth 3/8 (SCRM sm_Depth)
    cmd = b"Copy VTC:screenmode.%s.prefs ENVARC:Sys/screenmode.prefs" % {"aga": "aga16"}.get(name, name).encode()
    print(ami.req(0x02, (20).to_bytes(2, "big") + cmd)[4:].decode("latin-1"))
    SCREENMODE_NAME.write_text(name)   # the reboot's fresh sys.hdf gets the mode from here (sys_hdf_screenmode)
    args = reboot_args(sys.argv[2:])
    if "--screen" in args[:-1]:   # the last start's --screen would undo this choice
        i = args.index("--screen")
        args = args[:i] + ["--screen", name] + args[i + 2:]
    stop()
    # a new process: the machine flags are read from sys.argv when rig.py is loaded
    subprocess.run([sys.executable, str(pathlib.Path(__file__).resolve()), "start"] + args, check=True)

def reboot_args(given):
    """The arguments a reboot starts with: the ones given to this command, else the last start's (paths.reboot_args)."""
    return paths.reboot_args(given, START_ARGS)

def reboot(given=None):
    """Stop safely (stop() flushes the volumes) and start again on the same sys.hdf. A start clones DH0: from the master,
    which threw away what an install wrote: installer_rig's reboot check failed on the clone and a master build lost its
    install (2026-10-27, RIG-REBOOT, MASTER-BUILD-NOREBOOT). `given` replaces this command line's arguments (ensure_current
    passes [], as its caller's argv is not rig.py's)."""
    args = reboot_args(sys.argv[2:] if given is None else given)
    # --emu names the NEXT start; stop the emulator the rig is running (recorded by start), else it stays up (2026-11-09)
    running = paths.EMU_FILE.read_text().strip() if paths.EMU_FILE.is_file() else ""
    stop(running if running in ("amiberry", "fsuae") else None)
    # a new process: the machine flags are read from sys.argv when rig.py is loaded
    subprocess.run([sys.executable, str(pathlib.Path(__file__).resolve()), "start", "--keep-sys"] + args, check=True)

port_listeners = paths.port_listeners   # module attribute: the start tests stub it

def refuse_port_clash(port=None):
    """RIG-PORT-CLASH: this rig's wasabid port (paths.wasabi_port) is held by another process (another rig's
    emulator, 2026-10-30 rig 2 on 1241 = rig 8's): the two rigs would share one Amiga. Exit non-zero, nothing written."""
    port = paths.WASABI_PORT if port is None else port
    pids = port_listeners(port)
    if pids:
        sys.exit("[ERROR] rig %d: wasabi port %d is already listened on by pid %s (another rig's emulator or a stale one); "
                 "not starting. Check UPTERM_RIG, or stop that process." % (paths.RIG_N, port, " ".join(pids)))

def os_tree_no_dopus(tree):
    """--no-dopus on a host-directory system (--os <name>, --os32): the tree is copied once and keeps what an earlier
    run installed, so the Directory Opus S:User-Startup blocks (assign, PATH) go from the rig's copy. A clean tree has
    none (nothing happens). RIG-OS32-NODOPUS: the flag was only read for the sys.hdf clone."""
    for sub in ("S", "s"):
        us = pathlib.Path(tree) / sub / "User-Startup"
        if us.is_file():
            data = us.read_bytes()
            clean = data
            for name in ("DirectoryOpus 5", "DOpus5"):
                clean = user_startup.strip_upterm_blocks(clean, name)
            if clean != data:
                us.write_bytes(clean)

def os_tree_no_wasabid(tree):
    """sys_hdf_no_wasabid for a host-directory system (--os <name>, --os32), every start. The tree is copied once and
    keeps what an install wrote, so the kit's ';BEGIN UP-Term wasabi' block (Run >NIL: C:wasabid) of an installed kit
    started a second wasabid beside BOOTX:wasabid, and through FS-UAE's bsdsocket it bound host port 1234 (rig 1's)
    (RIG-KIT-WASABID-DUP). Only the rig's copy loses the block; the Installer still writes it for a real machine."""
    for sub in ("S", "s"):
        us = pathlib.Path(tree) / sub / "User-Startup"
        if us.is_file():
            data = us.read_bytes()
            clean = user_startup.strip_upterm_blocks(data, "UP-Term wasabi")
            if clean != data:
                us.write_bytes(clean)

def mine(emu=None):
    """This rig's emulator processes: of `emu` (default: paths.EMU)."""
    emu = emu or paths.EMU
    out = subprocess.run(["ps", "-eo", "pid,command"], capture_output=True, text=True).stdout
    return [l for l in out.splitlines() if emu_key(emu) in l and ("amiberry" if emu == "amiberry" else "fs-uae") in l.lower()]

def serialwatch():
    """Amiberry rigs: connect to the rig's serial TCP port (paths.serial_tcp_port) and append what the Amiga sends
    (kprintf, `Echo >SER:`) to SERIAL, the file an FS-UAE rig writes through serial_port. Retries until the emulator
    is gone; one watcher per rig (lock)."""
    import socket
    with open(RIG / ".serialwatch.lock", "w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            return
        time.sleep(2)
        while mine():
            try:
                with socket.create_connection(("127.0.0.1", paths.serial_tcp_port()), timeout=5) as s, open(SERIAL, "ab", buffering=0) as out:
                    s.settimeout(5)
                    while mine():
                        try:
                            data = s.recv(4096)
                        except socket.timeout:
                            continue
                        if not data:
                            break
                        out.write(data)
            except OSError:
                pass
            time.sleep(1)

LOGWATCH_EVERY = 30   # seconds between two log caps while a rig runs

def logwatch():
    """Runs beside FS-UAE (start spawns it) and caps the FS-UAE logs and serial.log every LOGWATCH_EVERY s
    until the rig stops. ami.req caps too, but a rig nobody talks to gets no ami.req, and one run's log
    filled the Mac's disk (7.9 GB, 2026-10-17). One watcher per rig: a second one exits on the lock."""
    paths.FSUAE_LOG_DIR.mkdir(parents=True, exist_ok=True)
    with open(paths.FSUAE_LOG_DIR / ".logwatch.lock", "w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            return
        time.sleep(LOGWATCH_EVERY)   # the emulator process shows up during this first wait
        while mine():
            paths.cap_fsuae_log(extra=[SERIAL])
            time.sleep(LOGWATCH_EVERY)

START_RETRIES = 2
BOOT_POLL = 2       # seconds between two looks at wasabid and boot.log
BOOT_STALL = 180    # seconds boot.log may stay unchanged after "go started" before the boot counts as frozen
BOOT_CAP = 1200     # seconds a boot may take in all, progress or not
BOOT_NOTE = 60      # a boot older than this prints where it stands, every BOOT_NOTE s


# What AmigaDOS and its commands print when a boot command fails: one list, matched case-insensitively.
BOOT_CONSOLE_ERRORS = ("is already mounted", "object not found", "failed returncode", "unknown command",
                       "not a valid dos disk", "can't open", "cannot open", "can't find", "not found",
                       "no such device", "device not mounted", "error in", "requested to", "not a directory",
                       "object in use", "failed to", "bad program", "no free store", "could not")

BOOT_CONSOLE_MARKER = "boot console open"   # bootcap's first line, before the Startup-Sequence runs

def boot_console_captured(text):
    """bootcap ran and opened BOOTX:boot.console: its marker is the first line. Without it the error check reads
    nothing (the 0-byte file of the Execute redirect, BOOT-CONSOLE-CAPTURE) and a clean result proves nothing."""
    return BOOT_CONSOLE_MARKER in [l.strip() for l in text.splitlines()[:1]]

def boot_console_errors(text):
    """The lines of the boot console (BOOTX:boot.console: what the Startup-Sequence and S:User-Startup printed before
    the Workbench opened) that are AmigaDOS error shapes (BOOT_CONSOLE_ERRORS)."""
    return [l.strip() for l in text.splitlines() if any(e in l.lower() for e in BOOT_CONSOLE_ERRORS)]

BOOT_MARKERS = ("assigns.done", "shadows.done")   # one writer each: BOOTX:go, the S:User-Startup shadow pass

def go_assigns_done(boot):
    """BOOTX:go has made the rig's assigns and the shadow pass (S:User-Startup) has mounted XCON: (its last step):
    both marker files are in the boot drawer. go runs beside the Startup-Sequence (Run >NIL: C:Execute BOOTX:go),
    while the early S:User-Startup block (BOOTX:wasabid-up) starts wasabid on its own, so wasabid can answer before
    go reaches its assigns (rig 68, RIG-START-ASSIGN-RACE 2026-11-03). Not boot.log lines: go and the shadow pass
    append to boot.log at once, and an append that lands on the same end offset overwrites the other's line ("env
    ok" over "UP-Term" left " shadows done", rig 5 hung, RIG-BOOTLOG-APPEND-RACE 2026-11-30)."""
    return all((boot / m).exists() for m in BOOT_MARKERS)

def boot_frozen(text, since_change, elapsed):
    """The boot is dead: BOOTX:go started and boot.log gained nothing for BOOT_STALL s, or BOOT_CAP passed.
    Slow is not dead (RIG-SLOW-BOOT, 2026-10-28): go's shadow copies are ~1000 UAE-filesystem round trips, and under
    host load (two other emulators, load 22-40) the kit block ran 36 s instead of 1 s and a whole boot took ~10 minutes;
    a fixed 120 s wait killed such boots as "frozen", `ami.py reboot` gave them up at 240 s, and the kill + retry looked
    like a reboot loop. the progress lines (go: wait done, env ok, assigns done, wasabid started; the S:User-Startup shadow pass: kit shadows
    done, UP-Term shadows done, XCON mounted; RIG-GO-EARLY) show a live boot. Before "go started" nothing writes (KS boot, SetPatch, the 060
    library's reset), so that phase only has the cap."""
    if elapsed >= BOOT_CAP:
        return True
    # only a LAST line "wasabid started" means status() answers next poll: since RIG-GO-EARLY wasabid starts before the kit
    # blocks, and a boot stuck after it waited the whole BOOT_CAP (longer than assign_rig's 700 s) (RIG-A500-DEFAULT-TIMEOUT)
    last = text.strip().splitlines()[-1] if text.strip() else ""
    return "go started" in text and not last.startswith("wasabid started") and since_change >= BOOT_STALL


def stale_base(root, fetch=True):
    """RIG-STALE-BASE-GUARD: (head, origin_main, missing) when the checkout at root does not contain origin/main, else
    None. A rig built from a branch cut before a landed fix tested old code (s29-flat-colour, 2026-11-01). No network:
    the fetch failure is a [WARN] and the last known origin/main is used."""
    def git(*a):
        return subprocess.run(["git", "-C", str(root), *a], capture_output=True, text=True)
    if fetch and git("fetch", "-q", "origin").returncode != 0:
        print("[WARN] rig: git fetch origin failed (no network?); checking against the last known origin/main")
    if git("rev-parse", "--verify", "-q", "origin/main").returncode != 0:
        return None
    if git("merge-base", "--is-ancestor", "origin/main", "HEAD").returncode == 0:
        return None
    short = lambda ref: git("rev-parse", "--short", ref).stdout.strip()
    return short("HEAD"), short("origin/main"), int(git("rev-list", "--count", "HEAD..origin/main").stdout.strip() or 0)

def guard_stale_base(root, argv, fetch=True):
    """Refuse (SystemExit naming RIG-STALE-BASE) unless argv carries --allow-stale-base with a non-empty reason."""
    allow = argv.index("--allow-stale-base") if "--allow-stale-base" in argv else None
    reason = argv[allow + 1].strip() if allow is not None and allow + 1 < len(argv) else ""
    if allow is not None and not reason:
        sys.exit("rig: --allow-stale-base needs a non-empty reason (RIG-STALE-BASE)")
    stale = stale_base(root, fetch)
    if stale is None:
        return
    head, om, missing = stale
    if allow is None:
        sys.exit("rig: RIG-STALE-BASE: HEAD %s does not contain origin/main %s (%d origin/main commits missing); rebase or "
                 "merge origin/main, or pass --allow-stale-base \"<reason>\"" % (head, om, missing))
    print("[WARN] rig: RIG-STALE-BASE overridden: HEAD %s lacks %d origin/main commits (%s); reason: %s" % (head, missing, om, reason))

def phase_note(name, t_from, t_to=None):
    """RIG-START-HOST-SLOW: one `[TIME] <name> <s>s` line to stderr, appended to RIG/start-timing.log (never truncated,
    retries append). The span is t_from to t_to (default now), both time.time()."""
    line = "[TIME] %s %.1fs" % (name, (t_to or time.time()) - t_from)
    print(line, file=sys.stderr, flush=True)
    try:
        with open(RIG / "start-timing.log", "a") as f:
            f.write("%s %s\n" % (time.strftime("%H:%M:%S"), line))
    except OSError:
        pass

@contextlib.contextmanager
def phase(name):
    """Time the with-block of one `start` step with phase_note, also when it raises or exits."""
    t = time.time()
    try:
        yield
    finally:
        phase_note(name, t)

def start(retries=START_RETRIES):
    """Boot; a boot whose boot.log stops advancing (boot_frozen: the emulator froze before anything under test
    loaded, seen 3 times on 2026-09-29, cause not found) is killed and retried. A slow boot is waited for.
    One start per rig at a time: the mine() check below and the FS-UAE launch are seconds apart (the system disk
    clone), so two starts begun together both saw no emulator and both launched one on the same sys.hdf, and the
    Amiga showed a disk checksum error (rig 3, 2026-10-30). A second start waits on start.lock for the first, then
    finds its emulator in mine() and says "already running"."""
    if not KEEP_SYS:   # a reboot restarts the run the guard already passed
        with phase("guard-stale-base"):
            guard_stale_base(ROOT, sys.argv)
        with phase("gc-idle-rigs"):
            gc()   # idle rig folders of other numbers (RULES.md rule 7) go before this rig's own folder is made
    RIG.mkdir(parents=True, exist_ok=True)
    with open(RIG / "start.lock", "a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)   # released when the block ends or the process dies
        return start_ks13() if KS13 else _start(retries)

# --ks13 exec: 1.3 has no TCP stack for wasabid, so BOOTX: (a host drawer: UAE's filesys mounts on KS 1.3) is the
# channel. The floppy copy's Startup-Sequence runs BOOTX:loop13 in the background; it polls BOOTX:ks13.cmd each
# second and Runs it from RAM:ks13.run; ami.exec13 writes that script (output and rc to fresh BOOTX: names).
# shortcut: 1.3 Execute has no Skip BACK, so the loop is unrolled KS13_POLLS times (about 1 h of polls, then the
# rig stops answering); a 68000 exec daemon on BOOTX: would lift that if a run ever needs longer.
KS13_POLLS = 3600
# Each command runs from a RAM: copy in its own Run CLI. Traced on rig 31 (Echo >SER: per step): a BOOTX: file the
# host deletes stays EXISTS on the Amiga side of the UAE filesys, so a BOOTX: busy flag never cleared and the second
# command was never picked up (ami.exec13 never reuses an output name for the same reason). Now the Amiga deletes
# BOOTX:ks13.cmd itself (Copy closes it), and RAM:ks13.run is the busy flag: its Delete fails while a running
# Execute holds it and succeeds once it is done.
# loop13 starts with FailAt 1000: a failed command must not end the loop.
KS13_POLL = ("If EXISTS BOOTX:ks13.cmd\nDelete >NIL: RAM:ks13.run\nIf NOT EXISTS RAM:ks13.run\n"
             "Copy BOOTX:ks13.cmd RAM:ks13.run\nDelete >NIL: BOOTX:ks13.cmd\nRun >NIL: Execute RAM:ks13.run\n"
             "EndIf\nEndIf\nWait 1\n")
KS13_BOOT_SECS = 600   # a 7 MHz floppy boot; the up marker came after 64 s on rig 31

def start_ks13():
    """--ks13: boot KS 1.3 + the WB 1.3 floppy (copy) with BOOTX: = <rig>/boot13 (C: of the floppy copied there so
    the poll loop never loads from the floppy), print "up" once BOOTX:loop13 wrote BOOTX:ks13.up."""
    if mine():
        refuse_foreign_owner()
        clash = owner_clash(OWNER_FILE.read_text() if OWNER_FILE.exists() else "", PURPOSE)
        if clash:
            sys.exit(clash)
        print("already running")
        return
    if AMIBERRY or paths.FSUAE.suffix == ".app":
        sys.exit("rig: --ks13 runs on the bare FS-UAE binary only")
    paths.require_rom(KICK)
    if not paths.ADF_WB13.is_file():
        sys.exit("rig: Workbench 1.3 floppy not found: %s (set UPTERM_ADF_WB13=<file>)" % paths.ADF_WB13)
    xdf = shutil.which("xdftool") or str(pathlib.Path.home() / ".local/bin/xdftool")
    boot, adf = RIG / "boot13", RIG / "wb13.adf"
    shutil.rmtree(boot, ignore_errors=True)
    boot.mkdir(parents=True)
    shutil.copyfile(paths.ADF_WB13, adf)
    with tempfile.TemporaryDirectory(dir=RIG) as tmp:
        subprocess.run([xdf, str(adf), "unpack", tmp], check=True, capture_output=True)
        shutil.move(str(next(pathlib.Path(tmp).glob("*/c"))), str(boot / "c"))
        ss = pathlib.Path(tmp) / "startup-sequence"
        subprocess.run([xdf, str(adf), "read", "s/startup-sequence", str(ss)], check=True, capture_output=True)
        text = ss.read_text(encoding="latin-1")
        if "\nLoadWB" not in text:
            sys.exit("rig: %s: no LoadWB line in S:Startup-Sequence to hook BOOTX:loop13 before" % paths.ADF_WB13)
        ss.write_text(text.replace("\nLoadWB", "\nRun >NIL: Execute BOOTX:loop13\nLoadWB", 1), encoding="latin-1")
        subprocess.run([xdf, str(adf), "delete", "s/startup-sequence", "+", "write", str(ss), "s/startup-sequence"],   # write refuses an existing name
                       check=True, capture_output=True)
    # CD: the CLI looks in the current directory before C:, so If/Wait/Delete load from the host drawer
    (boot / "loop13").write_text('FailAt 1000\nCD BOOTX:c\nEcho >BOOTX:ks13.up "up"\n' + KS13_POLL * KS13_POLLS, encoding="latin-1")
    START_ARGS.write_text(json.dumps([a for a in sys.argv[2:] if a != "--keep-sys"]))
    OWNER_FILE.write_text(json.dumps({"root": str(ROOT), "purpose": PURPOSE, "pid": session_pid()}))
    paths.EMU_FILE.write_text(paths.EMU + "\n")
    paths.FSUAE_LOG_DIR.mkdir(parents=True, exist_ok=True)
    CFG.write_text("\n".join([
        "[fs-uae]", "amiga_model = A500", "accuracy = 1", "fast_memory = 8192", "jit_compiler = 0",
        "uae_cpu_speed = real", "uae_cpu_cycle_exact = true", "uae_cpu_compatible = true",   # as --a500
        "kickstart_file = %s" % KICK, "floppy_drive_0 = %s" % adf,
        "logs_dir = %s" % paths.FSUAE_LOG_DIR, "uaem_write_flags = nhsparwed",
        # -128: a data drive, DF0: boots
        "hard_drive_0 = %s" % boot, "hard_drive_0_label = BOOTX", "hard_drive_0_priority = -128",
        "joystick_port_1 = none", "uae_sound_output = exact", "volume = %d" % rig_volume(), "initial_input_grab = 0",
        "floppy_drive_volume = 0", "floppy_drive_volume_empty = 0", "clipboard_sharing = 0",
        # floppy at max speed, 0 = turbo (owner, 2026-11-27)
        "floppy_drive_speed = 0",
    ] + HOST_KEYS + [title_line()] + window_lines() + [
        "texture_filter = nearest", "scale = integer", "serial_port = %s" % SERIAL,
        "screenshots_output_dir = %s" % (RIG / "shots"), ""]))
    pathlib.Path(SERIAL).touch()
    paths.cap_fsuae_log(limit=0)
    fin, fout, ferr = fsuae_stdio()
    proc = subprocess.Popen(fsuae_argv(), stdin=fin, stdout=fout, stderr=ferr,
                            start_new_session=True)
    t0 = time.time()
    while not (boot / "ks13.up").exists():
        if proc.poll() is not None:
            sys.exit("rig: FS-UAE exited (rc %s) before BOOTX:loop13 ran" % proc.returncode)
        if time.time() - t0 > KS13_BOOT_SECS:
            sys.exit("rig: no BOOTX:ks13.up after %d s (the 1.3 boot did not reach BOOTX:loop13; FS-UAE log %s)"
                     % (KS13_BOOT_SECS, paths.FSUAE_LOG_DIR))
        time.sleep(1)
    print("up (KS 1.3, %d s)" % (time.time() - t0))
    start_watchdog()

def boot_device_path():
    """The path of the rig's first hard drive (the boot device), read from CFG: FS-UAE `hard_drive_0 = <path>`, Amiberry
    `uaehf0=dir,rw,DH0:<volume>:<path>,<pri>` or `uaehf0=hdf,rw,DH0:<path>,...` (amiberry.drive_line). None when the
    config lists none."""
    for l in CFG.read_text().splitlines():
        if AMIBERRY and l.startswith("uaehf0="):
            kind, _, rest = l.split("=", 1)[1].split(",", 2)
            dev = rest.split(",")[0]          # DH0:<volume>:<path>  or  DH0:<path>
            body = dev.split(":", 1)[1]
            return body.split(":", 1)[1] if kind == "dir" else body
        if not AMIBERRY and l.startswith("hard_drive_0 ="):
            return l.split("=", 1)[1].strip()
    return None

def boot_device_check():
    """Refuse to launch the emulator without a boot device: the config must exist and its first hard drive must be a
    present, non-empty directory or file. An emulator with no boot device just sits on the insert-disk screen."""
    if not CFG.exists():
        sys.exit("rig: not starting: config %s is missing" % CFG)
    hd = boot_device_path()
    if not hd:
        sys.exit("rig: not starting: %s lists no first hard drive (no boot device)" % CFG)
    p = pathlib.Path(hd)
    if not p.exists() or (p.is_dir() and not any(p.iterdir())) or (p.is_file() and p.stat().st_size == 0):
        sys.exit("rig: not starting: boot device %s is missing or empty" % p)

def emu_exit_error(proc, was_up, running=None):
    """The boot wait's error text when the emulator exited, else None. `proc` is the launch's Popen (exact rc), or
    None for `open -a`, where the emulator counts as gone only after it was once seen in ps (rig 98 hung 29 min on a
    fs-uae that got SDL_QUIT)."""
    rc = proc.poll() if proc else None
    if rc is None and (proc or not was_up or (running or mine)()):
        return None
    return "[ERROR] fs-uae exited (rc %s) during boot, rig %s; log %s" % (
        "?" if rc is None else rc, os.environ.get("UPTERM_RIG", "1"), paths.FSUAE_LOG_DIR)

def boot_lost_after_up(reset0, reset_now, alive):
    """None when the rig is still up after 'up', else why the boot was lost.

    Rigs 16, 17 and 19 (2026-11-25/26) answered the 'up' ping, then the guest gurued and ColdRebooted seconds
    later (on a 68060 into the RIG-RESET-LOOP). The post-up checks then died on ECONNRESET/ECONNREFUSED or an
    auth hang, and _start returned rc 1 with no retry and no watchdog. A new CPU reset in the fs-uae log or a
    failed ping means the boot is lost and goes to the boot retry."""
    if reset_now > reset0:
        return "the Amiga reset (%d CPU reset(s))" % (reset_now - reset0)
    if not alive:
        return "wasabid stopped answering"
    return None

def owner_clash(owner_text, purpose):
    """The refusal text when this rig runs for another --purpose, else None (RIG16-SHARED, 2026-11-26).

    Two chains were given rig 16: one's `start` found the other's running rig, printed "already running" with rc 0,
    measured that rig for 60 s and then `stop`ped it under the blink chain. A start with a --purpose that differs
    from the running rig's owner.json purpose now exits non-zero instead of taking the rig over. A start without
    --purpose, or a rig whose purpose was never recorded, keeps the old answer (reboot paths pass the last
    start's arguments, so they carry the same purpose)."""
    try:
        owner = json.loads(owner_text).get("purpose") if owner_text else None
    except ValueError:
        owner = None
    if not purpose or not owner or " ".join(owner.split()) == purpose:
        return None
    return ("[ERROR] rig %d is already running for another purpose (%r); this start is for %r. Not taking it over: "
            "use another UPTERM_RIG, or stop that rig with its owner's OK." % (paths.RIG_N, owner, purpose))

def _start(retries):
    # before anything is written: a start while the rig runs (or boots, when
    # status still says down) must not rewrite BOOTX:go, BOOTX:s/startup-sequence
    # and BOOTX:Mountlist, or delete BOOTX:boot.log, under the running system
    if mine():
        refuse_foreign_owner()
        clash = owner_clash(OWNER_FILE.read_text() if OWNER_FILE.exists() else "", PURPOSE)
        if clash:
            sys.exit(clash)
        print("already running")
        return
    with phase("refuse_port_clash"):
        refuse_port_clash()
    if SCREEN:
        RIG.mkdir(parents=True, exist_ok=True)
        SCREENMODE_NAME.write_text(SCREEN)   # the clone below (sys_hdf_screenmode) boots with it
    # the system disk is new from the master on every start: nothing a dead run wrote into DH0: survives, and a rig
    # that never had one gets it here. Only here: no emulator of this rig runs (mine() above).
    if KEEP_SYS and not OS and not OS32 and (RIG / "sys.hdf").exists():
        # `rig.py reboot`: DH0: stays as the last run left it. The clone-time edits are in it already; only the
        # wasabi block goes again (an install may have written it, and its wasabid takes port 1234, sys_hdf_no_wasabid)
        if SCREEN:   # --keep-sys with --screen: the kept image gets the asked mode too
            with phase("sys_hdf_screenmode"):
                sys_hdf_screenmode(RIG / "sys.hdf")
        with phase("sys_hdf_no_wasabid"):
            sys_hdf_no_wasabid(RIG / "sys.hdf")
        with phase("sys_hdf_upterm_bin"):
            sys_hdf_upterm_bin(RIG / "sys.hdf")   # before the boot runs the PENS block (RIG-BLACK-SCREEN)
        with phase("sys_hdf_shadows_block"):
            sys_hdf_shadows_block(RIG / "sys.hdf")
        with phase("sys_hdf_loadresource"):
            sys_hdf_edit_file(RIG / "sys.hdf", "S/Startup-Sequence", loadresource_from_sys)
        if A500:   # after the shadows block, which appends the kit's Flat-Pens block
            with phase("sys_hdf_a500"):
                sys_hdf_a500(RIG / "sys.hdf")
        with phase("sys_hdf_skip_blocks"):
            sys_hdf_skip_blocks(RIG / "sys.hdf")
    elif not OS and not OS32:
        with phase("fresh_sys_hdf"):
            fresh_sys_hdf()
        with phase("sys_hdf_screenmode"):
            sys_hdf_screenmode(RIG / "sys.hdf")
        with phase("sys_hdf_keymap"):
            sys_hdf_keymap(RIG / "sys.hdf")
        with phase("sys_hdf_monitors"):
            sys_hdf_monitors(RIG / "sys.hdf")
        with phase("sys_hdf_no_wasabid"):
            sys_hdf_no_wasabid(RIG / "sys.hdf")
        if NO_DOPUS:
            with phase("sys_hdf_no_dopus"):
                sys_hdf_no_dopus(RIG / "sys.hdf")
        else:
            with phase("sys_hdf_dopus"):
                sys_hdf_dopus(RIG / "sys.hdf")
        with phase("sys_hdf_kit"):
            sys_hdf_kit(RIG / "sys.hdf")
        with phase("sys_hdf_no_old_wm"):   # only here: a kept disk (rig.py reboot) may hold a released Patina under test
            sys_hdf_no_old_wm(RIG / "sys.hdf")
        with phase("sys_hdf_upterm_bin"):
            sys_hdf_upterm_bin(RIG / "sys.hdf")   # before the boot runs the PENS block (RIG-BLACK-SCREEN)
        with phase("sys_hdf_shadows_block"):
            sys_hdf_shadows_block(RIG / "sys.hdf")
        with phase("sys_hdf_loadresource"):
            sys_hdf_edit_file(RIG / "sys.hdf", "S/Startup-Sequence", loadresource_from_sys)
        if A500:   # after the shadows block, which appends the kit's Flat-Pens block
            with phase("sys_hdf_a500"):
                sys_hdf_a500(RIG / "sys.hdf")
        with phase("sys_hdf_skip_blocks"):
            sys_hdf_skip_blocks(RIG / "sys.hdf")
        with phase("sys_hdf_cpu_lib"):
            sys_hdf_cpu_lib(RIG / "sys.hdf")   # the master image is never touched; this and any other write into DH0: runs after the clone
    RIG.mkdir(parents=True, exist_ok=True)
    START_ARGS.write_text(json.dumps([a for a in sys.argv[2:] if a != "--keep-sys"]))
    OWNER_FILE.write_text(json.dumps({"root": str(ROOT), "purpose": PURPOSE, "pid": session_pid()}))
    paths.EMU_FILE.write_text(paths.EMU + "\n")   # stop/status of a later call find this rig's emulator without the flag
    with phase("setup_config_only"):
        setup_config_only()
    paths.cap_fsuae_log(limit=0)   # a fresh log per start (the tail of the last run stays in <name>.tail)
    log = RIG / "boot/boot.log"
    if log.exists():
        log.unlink()
    for m in BOOT_MARKERS:
        (RIG / "boot" / m).unlink(missing_ok=True)
    (RIG / "boot/boot.console").unlink(missing_ok=True)
    with phase("boot_device_check"):
        boot_device_check()   # no boot device = an emulator on the insert-disk screen; refuse before launching either one
    t_launch = time.time()
    emu_proc = None   # the Popen handle where the launch keeps one (not `open -a`)
    if AMIBERRY:
        # Amiberry's console log goes where cap_fsuae_log, fsuae_crash and fsuae_reset_count already read
        paths.FSUAE_LOG_DIR.mkdir(parents=True, exist_ok=True)
        emu_proc = subprocess.Popen(["nice", "-n", "19"] + amiberry.command(amiberry.launch_path(RIG, CFG, title_text()), amiberry_machine()["shots_dir"]), stdin=subprocess.DEVNULL,
                         stdout=open(paths.FSUAE_LOG_DIR / "fs-uae.log.txt", "ab"), stderr=subprocess.STDOUT,
                         start_new_session=True)
    elif paths.FSUAE.suffix == ".app":
        subprocess.run(["open", "-g", "-n", "-a", str(paths.FSUAE), "--args", str(CFG)], check=True)
    else:  # a bare binary: detached, so the rig outlives this command; nice 19 so the
        # machine-load gates of other sessions do not block on the rig
        fin, fout, ferr = fsuae_stdio()
        emu_proc = subprocess.Popen(fsuae_argv(), stdin=fin,
                         stdout=fout, stderr=ferr, start_new_session=True)
    subprocess.Popen([sys.executable, str(pathlib.Path(__file__).resolve()), "logwatch"], stdin=subprocess.DEVNULL,
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    if AMIBERRY and "--serial" not in sys.argv:
        subprocess.Popen([sys.executable, str(pathlib.Path(__file__).resolve()), "serialwatch"], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    t0 = time.time()
    phase_note("emulator-launch", t_launch, t0)
    # the stall and cap clocks run on time.monotonic(): it stops while the Mac sleeps, as the emulator does. On wall time a
    # lid-closed A500 boot passed BOOT_CAP during the sleep and was killed as "frozen" at the next DarkWake (rig 43, 2026-12-07)
    m0 = time.monotonic()
    seen, changed, noted = "", m0, m0
    emu_seen = False
    while True:
        time.sleep(BOOT_POLL)
        emu_seen = emu_seen or bool(mine())
        gone = emu_exit_error(emu_proc, emu_seen)
        if gone:
            sys.exit(gone)
        text = log.read_text() if log.exists() else ""
        if go_assigns_done(RIG / "boot") and status(quiet=True):
            print("up")
            phase_note("boot-until-wasabid-up", t0)
            t_post = time.time()
            missing = boot_assigns_missing()
            if missing:
                sys.exit("rig: the boot lacks the assigns %s (BOOTX:go or the boot hook did not run)" % " ".join(missing))
            console = RIG / "boot/boot.console"
            ctext = console.read_text(errors="replace") if console.exists() else ""
            if not boot_console_captured(ctext):
                sys.exit("rig: the boot console was not captured (no %r line in boot.console; BOOTX:bootcap did not run)"
                         % BOOT_CONSOLE_MARKER)
            bad = boot_console_errors(ctext)
            if bad:
                for l in bad:
                    print("[ERROR] rig: boot console: %s" % l)
                sys.exit("rig: the boot printed %d error line(s) (see boot.console in the rig's boot drawer)" % len(bad))
            reset0 = paths.fsuae_reset_count()
            err = None
            try:
                with phase("post-up guard_shell_startup"):
                    guard_shell_startup()
                with phase("post-up guard_upterm_assign"):
                    guard_upterm_assign()
                with phase("post-up require_upterm_current (UP-Term:bin stale check)"):
                    require_upterm_current()
                with phase("post-up warn_guru"):
                    rigwasabi.warn_guru()
                with phase("post-up start_watchdog"):
                    start_watchdog()
                if M060:
                    with phase("post-up retry_wb_reset"):
                        retry_wb_reset()
            except (SystemExit, OSError) as e:
                err = e
            phase_note("post-up-total", t_post)
            lost = boot_lost_after_up(reset0, paths.fsuae_reset_count(), status(quiet=True))
            if not lost:
                if err is not None:
                    raise err
                return
            print("[ERROR] rig: %s after 'up' (RIG-RESET-LOOP / guest guru; %s)" % (lost, err or "no error raised"))
            break
        now = time.monotonic()
        if text != seen:
            seen, changed = text, now
        if now - m0 >= BOOT_NOTE and now - noted >= BOOT_NOTE:
            noted = now
            last = text.strip().splitlines()[-1] if text.strip() else "(go not started)"
            print("boot %d s: %s" % (now - m0, last), flush=True)
        if boot_frozen(text, now - changed, now - m0):
            break
    print("[ERROR] no wasabid answer; boot.log:",
          log.read_text().strip().replace("\n", " | ") if log.exists() else "(none: go never ran)")
    frozen_boot_screen()
    if retries > 0:
        print("retrying the boot")
        stop()
        return _start(retries - 1)
    # out of retries: stop the last boot's emulator and fail the command. Falling off the end returned rc 0, so
    # getty_rig (check=True) went on against a rig that never came up and died in wasabi Conn with
    # ConnectionRefusedError, and the third boot's FS-UAE (with its logwatch) kept running unattended (rig 1, 2026-10-25).
    stop()
    sys.exit("rig: the boot failed %d times (no wasabid answer); see the boot.log lines above" % (START_RETRIES + 1))

def frozen_boot_screen():
    """Record what the emulator window shows when a boot never answers, before the retry stops it.

    A frozen boot has no wasabid, so the guest cannot report what it waits on. Rig 94 (2026-11-08) showed
    "Please insert volume System: in any drive" to the owner, but the retry stopped the emulator and overwrote
    boot.log, so nothing was left to find the cause from. The screenshot goes to paths.REPORTS/shots (survives
    the stop); the requester or alert lines it shows are printed as [ERROR] lines."""
    png, lines = emuwin.window_text(CFG, paths.reports_dir("shots"), "boot-freeze")
    hits = emuwin.requester_lines(lines)
    for l in hits:
        print("[ERROR] frozen boot screen: %s" % l)
    if not hits:
        print("[INFO] frozen boot screen: no requester text read (%s)" % (" | ".join(lines[:6]) or "no text"))
    if png:
        print("[INFO] frozen boot screenshot: %s" % png)
    return hits


# the assigns every rig script uses, made by the boot hook and BOOTX:go: a
# boot that lacks one has a requester waiting ("Please insert volume VTC:"
# three times on 2026-10-10: ENV:, UP-Term:, VTC:). Read from Assign LIST,
# which never asks for a volume.
BOOT_ASSIGNS = ["VTC", "ETC", "LIBS", "ENV"]

def boot_assigns_missing():
    """The names of BOOT_ASSIGNS (and GG: when VTC:gg/bin/sh is on the rig) the
    booted system does not have; [] when all are there."""
    import struct
    import ami
    out = ami.req(0x02, struct.pack(">H", 30) + b"Assign LIST", 60)[4:].decode("latin-1")
    have = {l.split()[0].rstrip(":").upper() for l in out.splitlines() if l.strip() and not l[0].isspace()}
    need = BOOT_ASSIGNS + (["GG"] if (RIG / "vtc/gg/bin/sh").exists() else [])
    return [n for n in need if n.upper() not in have]

def upterm_assign_cmds(user_startup):
    """The Amiga commands that make UP-Term: when the boot lost it: the kit's own target from its User-Startup block,
    else the rig's UPTERM_ASSIGN fallback (VTC:Apps)."""
    a = upterm_assign(user_startup)
    return ['Assign >NIL: UP-Term: "%s:%s"' % a] if a else ["Assign >NIL: UP-Term: VTC:" + paths.UPTERM_DRAWER]

def stale_names(built, remote_bytes, expect=None):
    """Names of the files in `built` whose copy on the rig (remote_bytes(name): bytes, None when not installed there)
    differs. A program the rig does not hold is not stale: nothing runs it. expect (name -> bytes) replaces the build
    file's bytes for the names it holds (RIG-START-BUILD-RACE)."""
    out = []
    expect = expect or {}
    for f in sorted(built.iterdir()):
        if f.is_file():
            r = remote_bytes(f.name)
            if r is not None and r != (expect[f.name] if f.name in expect else f.read_bytes()):
                out.append(f.name)
    return out

def upterm_bin():
    """The running rig's real UP-Term:bin, resolved from `Assign UP-Term: EXISTS` (patina_gui_rig.kit_upterm_dir), not assumed.
    3.1 kit rigs run programs from there (Rushhours:Tools/UP-Term/bin), which build_drift (host VTC: only) never sees."""
    import struct
    import ami
    from patina_gui_rig import kit_upterm_dir
    out = ami.req(0x02, struct.pack(">H", 30) + b"Assign UP-Term: EXISTS", 60)[4:].decode("latin-1")
    return kit_upterm_dir(out).rstrip("/") + "/bin"

def upterm_sync(check=False, expect=None):
    """rig.py upterm-sync [--check]: the build/amiga programs in the rig's UP-Term:bin against the build. --check prints
    [WARN] N stale in <path>: names, or [OK]. Without it the build copies are put there and read back (rc 1 if one differs).
    Rig 84 ran a fixed Patina beside pre-fix patina-gui and patina-menu out of this drawer, nothing warned."""
    import ami
    built = merge_build()   # this tree's build/amiga, the pinned Patina programs, the main checkout's for the rest
    d = upterm_bin()
    import struct
    # only names the drawer holds: reading all of build/amiga back costs one round trip per file on every start
    held = set(ami.req(0x02, struct.pack(">H", 30) + ("List \"%s\" FILES QUICK NOHEAD" % d).encode("latin-1"), 60)[4:]
               .decode("latin-1").lower().split())
    stale = stale_names(built, lambda n: ami.read_file(d + "/" + n) if n.lower() in held else None, expect)
    if check or not stale:
        print("[WARN] %d stale in %s: %s" % (len(stale), d, ", ".join(stale)) if stale else "[OK] %s matches build/amiga" % d)
        return stale
    ensure_built([built / n for n in stale])
    for n in stale:
        ami.put(str(built / n), d + "/" + n)
    bad = stale_names(built, lambda n: ami.read_file(d + "/" + n) if n in stale else None)
    print("[ERROR] still differs in %s: %s" % (d, ", ".join(bad)) if bad else "[OK] put %d into %s: %s" % (len(stale), d, ", ".join(stale)))
    if bad:
        sys.exit(1)
    return stale

def require_upterm_current():
    """RIG-START-SYNC: a stale UP-Term:bin fails the start (it was a [WARN]: rig 21 booted an old patina-flat that held
    the boot CLI at the PENS line, black screen). sys_hdf_upterm_bin makes a clone current before it boots; a drawer
    this still finds stale (an --os host tree, a copy the boot wrote) needs `rig.py upterm-sync` and a reboot."""
    try:
        stale = upterm_sync(check=True, expect=UPTERM_BIN_SNAPSHOT)   # what the clone booted, not a build since
    except BaseException as e:   # a failed look (no answer, no build/amiga) still never fails the start
        print("[WARN] rig: UP-Term:bin staleness check failed: %s" % e)
        return
    if stale:
        sys.exit("rig: UP-Term:bin is older than build/amiga (%s); run `rig.py upterm-sync`, then `rig.py reboot` "
                 "(RIG-START-SYNC)" % ", ".join(stale))

def upterm_sync_command():
    upterm_sync(check="--check" in sys.argv[2:])

def guard_upterm_assign():
    """S85: rig 84 booted with UP-Term: and lost it later, so Patina read no themes. After the boot, a missing assign is
    made again here (WARN, not an error: the boot's own go already runs the fallback)."""
    import struct
    import ami
    def run(cmd):
        return struct.unpack(">I", ami.req(0x02, struct.pack(">H", 30) + cmd.encode("latin-1"), 60)[:4])[0]
    if run("Assign >NIL: UP-Term: EXISTS") == 0:
        return
    us = ami.read_file("S:User-Startup")
    cmds = upterm_assign_cmds(us.decode("latin-1") if us else "")
    for cmd in cmds:
        run(cmd)
    ok = run("Assign >NIL: UP-Term: EXISTS") == 0
    print("[WARN] rig: the boot left no UP-Term: assign; made again with %s (%s)" % (cmds[0], "ok" if ok else "STILL MISSING"))

def upgrade_shell_path(lines):
    """lines of S:Shell-Startup with an earlier Path block (OLD_SHELL_PATH_BLOCKS) replaced by
    SHELL_STARTUP_PATH; the same list when there is none."""
    for old in OLD_SHELL_PATH_BLOCKS:
        for i in range(len(lines) - len(old) + 1):
            if lines[i:i + len(old)] == old:
                return lines[:i] + SHELL_STARTUP_PATH + lines[i + len(old):]
    return lines

def guard_shell_startup():
    """An earlier go's Path block in S:Shell-Startup (bare, or guarded on VTC: only) becomes the
    SHELL_STARTUP_PATH block (the system disk keeps it across setups, so go's own "added once" never
    rewrites it)."""
    import ami
    tmp = RIG / "shell-startup.tmp"
    try:
        tmp.write_bytes(ami.req(0x03, b"S:Shell-Startup"))
    except BaseException as e:
        print("[WARN] S:Shell-Startup not read:", e)
        return
    lines = tmp.read_text(encoding="latin-1").split("\n")
    new = upgrade_shell_path(lines)
    if new == lines:
        tmp.unlink()
        return
    tmp.write_text("\n".join(new), encoding="latin-1")
    ami.put(str(tmp), "S:Shell-Startup")
    tmp.unlink()
    print("S:Shell-Startup: the VTC:gg/bin path line is guarded by the drawer now")

WB_RESET_RETRIES = 3   # Retry clicks before the start fails: Retry never succeeds while windows stay open

# The front screen sizes of a chipset (PAL/NTSC, laced or not) Workbench: retry_wb_reset's sign that IPrefs' RTG switch failed
NATIVE_WB = {(640, 200), (640, 256), (640, 400), (640, 512)}


def wb_reset_retry_gadgets(tree):
    """The Retry gadgets of IPrefs' "attempting to reset the Workbench screen"
    requester in a UITREE dump, and a description of any OTHER requester that
    offers Retry (an AssignWedge "Volume Request", a "Please insert volume"
    System Request with more gadgets, ...). Only a window titled "System Request"
    whose labelled gadgets are exactly Retry and Cancel counts as IPrefs'
    (RIG-VOLREQ-MISREAD: rig.py clicked Retry on a Volume Request three times).
    Gadget boxes are absolute screen pixels (UITREE gives them so)."""
    wins = []
    for line in tree:
        f = line.split()
        if line.startswith("W "):
            title = line.rstrip().rsplit('"', 2)[-2] if line.rstrip().endswith('"') else ""
            wins.append((title, [], []))
        elif line.startswith("G ") and wins:
            label = line.rstrip().rsplit('"', 2)[-2] if line.rstrip().endswith('"') else ""
            if label:
                wins[-1][1].append(label)
            if label == "Retry":
                w, h = map(int, f[4].split("x"))
                wins[-1][2].append((int(f[2]), int(f[3]), w, h))
    gads, other = [], []
    for title, labels, retry in wins:
        if not retry:
            continue
        if title == "System Request" and sorted(labels) == ["Cancel", "Retry"]:
            gads.extend(retry)
        else:
            other.append('"%s" [%s]' % (title, "|".join(labels)))
    return gads, " ; ".join(other)


WB_SCREEN_WAIT = 120  # s after wasabid answers for a screen to open and turn RTG; raise it on a loaded host
LATE_REQ_WATCH = 65   # s after the RTG switch a late System Request may still come (IPrefs on the RTG DOpus screen, ~boot+65 s)


def sysreq_window_lines(tree):
    """The W line of every window titled "System Request" in a UITREE dump, each with the G lines (gadgets and
    label rows: the requester body text) that follow it."""
    out, keep = [], False
    for line in tree:
        if line.startswith("W "):
            keep = '"System Request"' in line
        elif not line.startswith("G "):
            keep = False
        if keep:
            out.append(line.strip())
    return out


def capture_sysreq(ami, tree, state):
    """RIG5-SYSREQ-CAPTURE: at the FIRST sight of a System Request (any text, any screen), write its window and body
    text plus the Assign and Info output to build/rigN/logs/late-sysreq.log, once per start. Diagnostic only: it
    changes no behaviour and never raises. Assign and Info get 15 s each: with the requester open they may block."""
    if state.get("done"):
        return
    lines = sysreq_window_lines(tree)
    if not lines:
        return
    state["done"] = True
    parts = ["%s first System Request seen" % time.strftime("%Y-%m-%d %H:%M:%S"), *lines, "--- UITREE ---", *tree]
    for cmd in ("Assign", "Info"):
        try:
            r = ami.req(0x02, struct.pack(">H", 15) + cmd.encode("latin-1"))
            parts.append("--- %s (rc %d) ---\n%s" % (cmd, int.from_bytes(r[:4], "big"), r[4:].decode("latin-1")))
        except (SystemExit, OSError) as e:
            parts.append("--- %s failed: %s ---" % (cmd, e))
    try:
        paths.FSUAE_LOG_DIR.mkdir(parents=True, exist_ok=True)
        with open(paths.FSUAE_LOG_DIR / "late-sysreq.log", "a") as f:
            f.write("\n".join(parts) + "\n")
    except OSError:
        pass


def late_sysreq(ami, log, after, state=None):
    """RIG-LATE-REQ: a System Request raised AFTER the Workbench turned RTG (IPrefs' second reset, on the
    'Directory Opus' screen) was never seen and start returned 0. Fail the start on it, and keep its window
    list in paths.REPORTS (retry.log goes when the rig stops). Retry is not clicked: windows are open by then."""
    tree = ami.req(0x0D).decode("latin-1").splitlines()
    gads, other = wb_reset_retry_gadgets(tree)
    sysreq = [l.strip() for l in tree if l.startswith("W ") and '"System Request"' in l]
    if not (gads or other or sysreq):
        return
    capture_sysreq(ami, tree, state if state is not None else {})
    shown = " | ".join(l.strip() for l in tree if l.startswith(("S ", "W ", "G ")))
    line = "%.0fs after RTG: late System Request: %s\n" % (after, shown)
    log.write(line)
    log.flush()
    paths.REPORTS.mkdir(parents=True, exist_ok=True)
    with open(paths.REPORTS / "late-sysreq.log", "a") as f:
        f.write(time.strftime("%Y-%m-%d %H:%M:%S ") + line + "\n".join(tree) + "\n")
    sys.exit("rig: a System Request came %.0f s after the Workbench turned RTG (RIG-LATE-REQ; IPrefs reset on the RTG "
             "screen?). Saw: %s (see %s)" % (after, shown, paths.REPORTS / "late-sysreq.log"))


def retry_wb_reset():
    """--060: the boot comes up on a PAL Workbench with Intuition's "attempting
    to reset the Workbench screen ... close all windows" requester (IPrefs'
    switch to the saved RTG mode raced a window; ledger W43). Retry then
    succeeds (the owner, 2026-10-05). The requester shows a while after
    wasabid answers, so wait for it (up to WB_SCREEN_WAIT s) and click the
    gadget labelled Retry.
    A saved native (chipset) ScreenMode has no RTG switch to wait for: it returns at once.
    Once RTG it keeps looking for a late System Request for LATE_REQ_WATCH s (late_sysreq).
    What it saw goes to build/rig/retry.log."""
    sys.path.insert(0, str(ROOT / "tools/rig"))
    import ami
    log = open(RIG / "retry.log", "a")
    saved = saved_screenmode_prefs()
    if saved and screenmode_is_native(saved.read_bytes()):
        log.write("saved ScreenMode is native (DisplayID 0x%08x): no RTG switch to wait for\n" % screenmode_display_id(saved.read_bytes()))
        log.close()
        return
    t0 = time.time()
    clicks = 0
    rtg0 = None   # when the Workbench last turned RTG
    noted = False
    blank = False   # the last poll saw no screen open at all
    cap = {}   # capture_sysreq's once-per-start flag
    while rtg0 is not None or time.time() - t0 < WB_SCREEN_WAIT:
        b = ami.req(0x0A)
        width, height = int.from_bytes(b[2:4], "big"), int.from_bytes(b[4:6], "big")
        blank = (width, height) == (0, 0)
        if blank:   # no screen (IPrefs closed the Workbench for its RTG switch, not reopened yet): a black display, not RTG
            rtg0 = None
            time.sleep(2)
            continue
        if (width, height) not in NATIVE_WB:   # the 640x360 RTG mode is 640 wide too
            now = time.time()
            if rtg0 is None:
                rtg0 = now
            if now - t0 > 20 and not noted:   # RTG, and nothing came for 20 s
                noted = True
                log.write("%.0fs RTG %dx%d\n" % (now - t0, width, height))
                log.flush()
            if now - rtg0 > LATE_REQ_WATCH:
                return
            if now - t0 > 20:
                late_sysreq(ami, log, now - rtg0, cap)
            else:   # RIG5-SYSREQ-CAPTURE: look from the first RTG poll on, not only after 20 s
                capture_sysreq(ami, ami.req(0x0D).decode("latin-1").splitlines(), cap)
            time.sleep(2)
            continue
        rtg0 = None
        tree = ami.req(0x0D).decode("latin-1").splitlines()
        log.write("%.0fs PAL\n%s\n" % (time.time() - t0, "\n".join(tree[:20])))
        capture_sysreq(ami, tree, cap)
        # the requester: the gadget labelled Retry; ami.py's UITREE gives gadgets
        # in absolute screen pixels
        gads, other = wb_reset_retry_gadgets(tree)
        if other:
            log.write("other requester: %s\n" % other)
            log.flush()
            sys.exit("rig: a requester other than IPrefs' Workbench reset System Request is open (RIG-VOLREQ-MISREAD); "
                     "not clicking it. Saw: %s" % other)
        if gads:
            if clicks >= WB_RESET_RETRIES:
                shown = " | ".join(l.strip() for l in tree if l.startswith(("S ", "W ", "G ")) and ("Request" in l or "Retry" in l or "Cancel" in l or l.startswith("S ")))
                log.write("gave up after %d Retry clicks: %s\n" % (clicks, shown))
                log.flush()
                sys.exit("rig: IPrefs' System Request (Workbench screen reset) stayed after %d Retry clicks; windows were open "
                         "while IPrefs reset the screen (RIG-IPREFS-SYSREQ). Saw: %s" % (clicks, shown))
            clicks += 1
            x, y, w, h = min(gads)
            kx, ky = ami.pointer_scale()
            cx, cy = x + w // 2, y + h // 2
            log.write("click %d,%d\n" % (cx, cy))
            ami.script(("move", int(cx * kx), int(cy * ky)), ("wait", 2), ("button", 0, 1),
                       ("wait", 2), ("button", 0, 0), ("wait", 5))
            time.sleep(6)
        else:
            time.sleep(2)
    if blank:
        log.write("%.0fs no screen open\n" % (time.time() - t0))
        log.flush()
        sys.exit("rig: no screen open after %d s (black display; IPrefs' RTG switch closed the Workbench and never "
                 "reopened it). Raise WB_SCREEN_WAIT in tools/rig/rig.py on a loaded host" % WB_SCREEN_WAIT)
    print("[WARN] the Workbench stayed PAL (W43)")

def stop(emu=None):
    """Safe stop: killing FS-UAE while the Amiga writes to its disk corrupts the filesystem (rig 2, 2026-10-13).
    Wait until wasabid takes a command (nothing else is running), stay quiet for 8 s (FFS writes its delayed buffers),
    lock the volumes (the OS flushes them; a later write is refused, not half done), ask FS-UAE to quit (TERM) at
    once, and kill it only if it ignores that. The lock comes last: during the old 8 s after it, any Amiga writer
    raised "Volume System is write protected" in the emulator (RIG-STOP-WRITEPROTECT-REQ, 2026-11-25)."""
    if mine(emu) and status(quiet=True):
        try:
            sys.path.insert(0, str(ROOT / "tools/rig"))
            import ami
            for _ in range(60):   # a running command answers "one at a time"/"still running": wait it out
                try:
                    ami.req(0x02, (10).to_bytes(2, "big") + b"Echo >NIL: idle", timeout=15)
                    break
                except BaseException:
                    time.sleep(5)
            time.sleep(8)
            for vol in ("DH0:", "DH1:"):
                try:
                    ami.req(0x02, (10).to_bytes(2, "big") + b"C:Lock " + vol.encode() + b" ON", timeout=15)
                except BaseException:
                    pass
        except BaseException:
            pass
    subprocess.run(["pkill", "-TERM", "-f", emu_key(emu or paths.EMU)])
    for _ in range(90):   # FS-UAE closes its disks before it exits
        if not mine(emu):
            break
        time.sleep(1)
    if mine(emu):
        subprocess.run(["pkill", "-9", "-f", emu_key(emu or paths.EMU)])
    print("stopped" if not mine(emu) else "[ERROR] still running")

WATCHDOG_EVERY = 60   # seconds between two idle checks
WATCHDOG_QUIET = 5    # the last command must be at least this old: a stop never lands on a write in flight
WATCHDOG_IDLE_MINUTES = 15   # owner 2026-11-03: 60 idle minutes held a core far too long
WATCHDOG_RESET_LOOP = 10   # "CPU reset" lines added between two checks: a reset loop (a healthy warm reboot adds 1 or 2)

def idle_minutes():
    """--idle-minutes N of this command line (default 15; 0 = no watchdog)."""
    if "--idle-minutes" in sys.argv[:-1]:
        return int(sys.argv[sys.argv.index("--idle-minutes") + 1])
    return WATCHDOG_IDLE_MINUTES

def session_pid():
    """pid of the Claude Code session that runs this command (nearest ancestor named `claude`), None outside one.
    The watchdog stops the rig when that pid is gone (S94-STALE-GUARD: rig 3 ran 6.6 h after its session ended)."""
    pid = os.getppid()
    for _ in range(12):
        out = subprocess.run(["ps", "-o", "ppid=,comm=", "-p", str(pid)], capture_output=True, text=True).stdout.split(None, 1)
        if len(out) < 2:
            return None
        if os.path.basename(out[1].strip()) == "claude":
            return pid
        pid = int(out[0])
        if pid <= 1:
            return None
    return None

def owner_gone(owner_pid):
    """True when the owner session pid was recorded and no longer runs."""
    if not owner_pid:
        return False
    try:
        os.kill(owner_pid, 0)
    except ProcessLookupError:
        return True
    except PermissionError:
        pass
    return False

def watchdog_step(now, rig_n, idle_min, last_cmd, long_active, stop_fn, owner_dead=False):
    """One watchdog check; calls stop_fn() and returns True when the rig has been idle long enough or its owner
    session is gone (owner_dead beats a hold and long_active; never rig 1).
    Never rig 1, never with idle_min 0, never while a long run holds its flag, never within WATCHDOG_QUIET s of
    a command; a rig nothing ever talked to counts as idle from last_cmd None only when idle_min is exceeded
    by the caller's start stamp (start touches the stamp)."""
    if rig_n == 1:
        return False
    if owner_dead:
        stop_fn()
        return True
    if idle_min <= 0 or long_active or last_cmd is None:
        return False
    quiet = now - last_cmd
    if quiet < WATCHDOG_QUIET or quiet < idle_min * 60:
        return False
    stop_fn()
    return True

def owner_input(hid_idle_s, front_pid, emu_pids):
    """True when the owner is using this rig's window: host keyboard/mouse input within the last WATCHDOG_EVERY s
    (hid_idle_s, None when unknown) while one of this rig's emulator pids (emu_pids) is the frontmost app
    (RIG-IDLE-OWNER-INPUT: two eye-check rigs were stopped while the owner typed and clicked in them)."""
    return hid_idle_s is not None and hid_idle_s < WATCHDOG_EVERY and front_pid in emu_pids

def owner_at_window():
    """owner_input() from the live host: HIDIdleTime of IOHIDSystem (ns) and the frontmost app's pid (lsappinfo);
    neither needs the Accessibility permission. Any read failure counts as no input."""
    try:
        hid = subprocess.run(["ioreg", "-c", "IOHIDSystem", "-d", "4"], capture_output=True, text=True, timeout=10).stdout
        m = re.search(r'"HIDIdleTime" = (\d+)', hid)
        front = subprocess.run(["lsappinfo", "info", "-only", "pid", subprocess.run(["lsappinfo", "front"],
                               capture_output=True, text=True, timeout=10).stdout.strip()],
                               capture_output=True, text=True, timeout=10).stdout
        f = re.search(r'"pid"=(\d+)', front)
    except (OSError, subprocess.SubprocessError):
        return False
    pids = {int(l.split()[0]) for l in mine()}
    return owner_input(int(m.group(1)) / 1e9 if m else None, int(f.group(1)) if f else None, pids)

def reset_loop_step(prev_resets, resets, recover_fn):
    """One reset-loop check; calls recover_fn() and returns True when the FS-UAE log grew by WATCHDOG_RESET_LOOP or
    more "CPU reset" lines since the last check (paths.fsuae_reset_count). The first check (prev_resets None) only
    takes the baseline. A gurued 68060 rig loops in Kickstart's early alert until something cold-starts it
    (RIG-RESET-LOOP); the recovery is a stop and a start on the same system disk, as `rig.py reboot` does."""
    if prev_resets is None or resets - prev_resets < WATCHDOG_RESET_LOOP:
        return False
    recover_fn()
    return True

RESET_LOOP_LOGS_KEPT = 3   # reset-loop-*.fs-uae.log copies kept next to watchdog.log

def save_reset_loop_log(log):
    """Copy the looping run's FS-UAE log next to `log` (watchdog.log) as reset-loop-<stamp>.fs-uae.log and return the
    first-fault text for the watchdog line. The restart's `start` truncates the live log and keeps only its last
    1 MB as .tail, which a loop at ~8 resets/s fills with reset lines, and the next start overwrites even that: the
    guest crash that started the loop was lost every time (RIG31-RESET-LOOP, 2026-10-31). Keeps the newest
    RESET_LOOP_LOGS_KEPT copies."""
    src = paths.FSUAE_LOG_DIR / "fs-uae.log.txt"
    stamp = time.strftime("%Y%m%d-%H%M%S")
    dest = log.parent / ("reset-loop-%s.fs-uae.log" % stamp)
    try:
        shutil.copyfile(src, dest)
    except OSError as e:
        return "fs-uae log not saved (%s)" % e
    for old in sorted(log.parent.glob("reset-loop-*.fs-uae.log"))[:-RESET_LOOP_LOGS_KEPT]:
        old.unlink()
    crash = paths.fsuae_crash()
    first = crash[0] if crash else "no CPU exception logged (ROM reset)"
    return "first fault: %s; log saved as %s" % (first, dest)

def recover_reset_loop(log):
    """Save the looping run's FS-UAE log (save_reset_loop_log), stop() the looping emulator (nothing answers,
    nothing writes: the safe stop falls through to TERM), then a detached `start --keep-sys` with the last start's
    arguments; its own watchdog replaces this one."""
    saved = save_reset_loop_log(log)
    with log.open("a") as f:
        f.write("%s reset loop (%d+ CPU resets in %d s): restarting rig %d; %s\n"
                % (time.strftime("%F %T"), WATCHDOG_RESET_LOOP, WATCHDOG_EVERY, paths.RIG_N, saved))
    stop()
    with log.open("a") as f:
        subprocess.Popen([sys.executable, str(pathlib.Path(__file__).resolve()), "start", "--keep-sys"] + reboot_args([]),
                         stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT, start_new_session=True)

def start_watchdog():
    """Launch the detached watchdog for this rig (not rig 1, not with --idle-minutes 0)."""
    n = idle_minutes()
    if paths.RIG_N == 1 or (n <= 0 and not session_pid()):
        return
    paths.touch_command()   # the idle clock starts at boot
    subprocess.Popen([sys.executable, str(pathlib.Path(__file__).resolve()), "watchdog", "--idle-minutes", str(n)],
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    print("watchdog: stops rig %d after %d idle minutes or when session pid %s ends, restarts it from a reset loop (--idle-minutes 0 = idle off)" % (paths.RIG_N, n, session_pid()))

def watchdog():
    """The loop `start` detaches: every WATCHDOG_EVERY s one watchdog_step; leaves when the rig is gone (stopped by
    other means) or after it stopped it, through stop(), the safe stop. A newer watchdog replaces this one (pid file)."""
    pidf = RIG / "watchdog.pid"
    pidf.write_text(str(os.getpid()))
    log = RIG / "watchdog.log"
    n = idle_minutes()
    try:
        owner_pid = json.loads(OWNER_FILE.read_text()).get("pid")
    except (OSError, ValueError):
        owner_pid = None
    resets = None
    while pidf.exists() and pidf.read_text() == str(os.getpid()):
        if not mine():
            break
        gone = owner_gone(owner_pid)
        if owner_at_window():
            paths.touch_command()   # the owner typing or clicking in this rig's window is activity, as a command is
        def do_stop():
            with log.open("a") as f:
                f.write("%s %s: stopping rig %d\n" % (time.strftime("%F %T"), "owner session pid %s gone" % owner_pid if gone else "idle %d min" % n, paths.RIG_N))
            stop()
        if watchdog_step(time.time(), paths.RIG_N, n, paths.last_command(), paths.long_run_active(), do_stop, gone):
            break
        count = paths.fsuae_reset_count()
        if reset_loop_step(resets, count, lambda: recover_reset_loop(log)):
            break
        resets = count
        time.sleep(WATCHDOG_EVERY)
    if pidf.exists() and pidf.read_text() == str(os.getpid()):
        pidf.unlink()

def status(quiet=False):
    sys.path.insert(0, str(ROOT / "tools/rig"))
    import ami
    try:
        r = ami.req(0x01, timeout=3)
        if not quiet:
            print(r.decode("latin-1"))
            h = hold_info()
            if h:
                print("hold: until %s (pid %d), the idle watchdog stays off" % (time.strftime("%F %T", time.localtime(h[1])), h[0]))
        return True
    except BaseException as e:
        if not quiet and "rig identity" in str(e):
            print(e)   # up, but not this rig's daemon: say whose port it is, not just "down"
        if not quiet:
            crash = paths.fsuae_crash() if mine() else None
            if crash:
                print("crashed: %s, %d CPU reset(s) since (fs-uae log %s)" % (crash[0], crash[1], paths.FSUAE_LOG_DIR))
            else:
                print("down")
        return False

HOLD_HOURS = 4   # `rig.py hold` default: a rig left up for the owner's eye check
HOLD_POLL = 5    # seconds between two checks of the hold loop

def hold_info(rig_dir=None):
    """(pid, deadline epoch) of this rig's live hold, None when there is none (no file, dead pid, bad content)."""
    f = (pathlib.Path(rig_dir) if rig_dir else RIG) / "hold.pid"
    try:
        pid, deadline = f.read_text().split()[:2]
        pid = int(pid)
        os.kill(pid, 0)
        return pid, float(deadline)
    except PermissionError:
        return pid, float(deadline)
    except (OSError, ValueError):
        return None

def hold_run(hours, rig_dir=None, now=time.time, sleep=time.sleep, running=None, poll=HOLD_POLL):
    """Hold paths.long_run() for `hours`, so the idle watchdog never stops the rig (RIG-EYECHECK-HOLD). Returns when
    the time is up, the rig stops (running() false), a newer hold or `hold --release` removes hold.pid, or SIGTERM /
    Ctrl-C arrives; the long-run flag and hold.pid are gone on every exit and the idle clock restarts after it
    (long_run touches the command stamp). running defaults to mine()."""
    d = pathlib.Path(rig_dir) if rig_dir else RIG
    running = running or mine
    pidf = d / "hold.pid"
    me = os.getpid()
    deadline = now() + hours * 3600
    old = {s: signal.signal(s, lambda *_: sys.exit(0)) for s in (signal.SIGTERM, signal.SIGINT)}
    try:
        with paths.long_run(d):
            pidf.write_text("%d %f\n" % (me, deadline))
            try:
                while now() < deadline and running() and pidf.exists() and pidf.read_text().split()[:1] == [str(me)]:
                    sleep(poll)
            finally:
                if pidf.exists() and pidf.read_text().split()[:1] == [str(me)]:
                    pidf.unlink()
    finally:
        for s, h in old.items():
            signal.signal(s, h)

def hold_release(rig_dir=None):
    """End this rig's hold: SIGTERM its process (its long-run flag goes with it). True when one was running."""
    d = pathlib.Path(rig_dir) if rig_dir else RIG
    info = hold_info(d)
    (d / "hold.pid").unlink(missing_ok=True)
    if info:
        try:
            os.kill(info[0], signal.SIGTERM)
        except OSError:
            return False
    return info is not None

def hold():
    """`rig.py hold [--hours N]`: keep the idle watchdog off this rig for N hours (default 4, fractions allowed) while it
    stays up for an eye check. A detached process holds paths.long_run(); it ends on time, on `rig.py stop`, or on
    `rig.py hold --release`. --foreground holds in this process (Ctrl-C ends it). Not for a rig that is not running."""
    a = sys.argv[2:]
    if "--release" in a:
        print("hold: released" if hold_release() else "hold: none on %s" % paths.RIG_NAME)
        return
    hours = float(a[a.index("--hours") + 1]) if "--hours" in a[:-1] else HOLD_HOURS
    if hours <= 0:
        sys.exit("rig: --hours must be above 0")
    if not mine():
        sys.exit("rig: %s is not running; nothing to hold" % paths.RIG_NAME)
    if "--foreground" in a:
        hold_run(hours)
        return
    hold_release()
    subprocess.Popen([sys.executable, str(pathlib.Path(__file__).resolve()), "hold", "--foreground", "--hours", str(hours)],
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    print("hold: %s kept up for %g h (`rig.py hold --release` or `rig.py stop` ends it)" % (paths.RIG_NAME, hours))

def muforce():
    import muforce as mf
    mf.main(sys.argv[2:])

def wasabi():
    import wasabi as wb
    wb.main(sys.argv[2:])

def dopus():
    """`rig.py dopus [--force] [--own-screen]`: install Directory Opus 5.104 into this rig's VTC: drawer once (tools/rig/dopus_rig.py);
    --own-screen also saves the environment that puts DOpus on its own screen (DOPUS.1, 1344x1080)."""
    import dopus_rig
    dopus_rig.main()

# the commands that talk to a running rig; start, setup and install bring VTC: to the build themselves, stop, status,
# reboot, kit-restore, logwatch and watchdog send it nothing. Every other path to a rig (ami.py, the scripts) passes ami.req.
GATED = ("dbg", "dbgbreak", "wasabi", "muforce", "aga8", "aga", "aga256", "aga256lace", "rtg", "dopus")

CLEAR_TRIES = 4
GC_IDLE_SECONDS = 2 * 3600   # a rig folder idle this long, with no emulator on it and no start in progress, is stale

def remove_folder(folder):
    """Rename `folder` to <folder>.del (a slow rmtree must not race the next start of this number), then rmtree it;
    retried CLEAR_TRIES times. Returns True when nothing is left; on failure prints [ERROR] and returns False, the .del
    named in the message (never left silently)."""
    folder = pathlib.Path(folder)
    gone = folder.with_name(folder.name + ".del")
    if gone.exists():
        shutil.rmtree(gone, ignore_errors=True)
    if folder.exists():
        folder.rename(gone)
    err = None
    for attempt in range(CLEAR_TRIES):
        try:
            shutil.rmtree(gone)
            return True
        except FileNotFoundError:
            return True
        except OSError as e:
            err = e
            time.sleep(1 + attempt)
    print("[ERROR] rig: could not remove %s after %d tries (%s); remove it by hand" % (gone, CLEAR_TRIES, err), file=sys.stderr)
    return False

def clear():
    """Free this rig's folder (RULES.md rule 7). Refused while this rig's fs-uae runs: rig 9 ran with build/rig9
    deleted under it and build/rig4 vanished the same way (RIG-FOLDER-VANISHED), because the documented
    `mv build/rig<n> build/rig<n>.del && rm -rf` ran with no check. Stop the rig first (`rig.py stop`).
    Rig 1 (build/rig) is the owner's and is refused unless `--rig1` is given: a `rig.py clear` with UPTERM_RIG unset
    removed it on 2026-11-02 (rig-gc.log 13:04:21 build/rig.del) and every later start that copies rig 1's VTC: failed.
    The files written on the rig are saved first (save_and_remove, the step gc shares); a failed save keeps the folder."""
    if paths.RIG_N == 1 and "--rig1" not in sys.argv[2:]:
        sys.exit("rig: rig 1 (%s) is the owner's; refusing to clear it. Set UPTERM_RIG=<n> for your own rig, or add --rig1 "
                 "if the owner asked for it" % RIG)
    if mine():
        sys.exit("rig: %s is running (fs-uae on %s); `rig.py stop` it first, folder not removed" % (paths.RIG_NAME, CFG))
    if not RIG.exists():
        print("rig: %s already gone" % RIG)
        return
    done = save_and_remove(RIG, paths.RIG_N, RIG.parent, tag="rig clear")   # files written on the rig survive first
    if done is None or not done[0]:
        sys.exit(1)
    print("rig: removed", RIG)

def stop_command():
    """`rig.py stop`: stop() (emulator exit), then, for rig N > 1, clear() the folder so it does not pile up. Not for rig 1
    (the owner's), not with --keep (a script that stops and starts again mid-run: the folder holds its verdict files),
    not while the emulator still runs. The internal stop() of reboot, the start retries and the watchdog never clears.
    An eye-check hold (`rig.py hold`) ends first. A running rig of another live owner is refused unless --force
    (refuse_foreign_owner)."""
    if mine() and "--force" not in sys.argv[2:]:
        refuse_foreign_owner()
    hold_release()
    stop()
    rigwasabi.stop_stream("debug")   # the Guru capture reconnects forever; a stopped rig ends it (start restarts it)
    if "--keep" in sys.argv[2:] or paths.RIG_N == 1 or mine():
        return
    clear()

def gc_decision(n, has_process, lock_held, newest, now, max_age=GC_IDLE_SECONDS):
    """(delete, reason) for the folder of rig N. Pure: rig 1 and a missing rig number are never touched; a live emulator, a
    held start.lock or activity (`newest`, epoch seconds, None = unknown) younger than max_age keep it."""
    if n <= 1:
        return False, "rig 1 is the owner's"
    if has_process:
        return False, "emulator running"
    if lock_held:
        return False, "start in progress"
    if newest is not None and now - newest < max_age:
        return False, "active %d min ago" % ((now - newest) // 60)
    return True, "idle %s, no emulator" % ("%d min" % ((now - newest) // 60) if newest is not None else "unknown time")

def folder_newest(folder):
    """Newest activity of a rig folder: its last-command stamp, else the newest mtime of its top-level entries."""
    t = paths.last_command(folder)
    if t is not None:
        return t
    times = []
    for e in pathlib.Path(folder).iterdir():
        try:
            times.append(e.stat().st_mtime)
        except OSError:
            pass
    return max(times) if times else pathlib.Path(folder).stat().st_mtime

def folder_size(folder):
    total = 0
    for root, _dirs, files in os.walk(folder):
        for f in files:
            try:
                total += os.lstat(os.path.join(root, f)).st_size
            except OSError:
                pass
    return total

def lock_held(folder):
    """True when another process holds <folder>/start.lock (a start in progress)."""
    f = pathlib.Path(folder) / "start.lock"
    if not f.exists():
        return False
    with open(f, "r") as fh:
        try:
            fcntl.flock(fh, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            return True
        fcntl.flock(fh, fcntl.LOCK_UN)
    return False

def process_lines():
    return subprocess.run(["ps", "-eo", "pid,command"], capture_output=True, text=True).stdout.splitlines()

def folder_in_use(folder, lines):
    """True when an fs-uae or Amiberry command line names a path inside `folder` (the config path, or Amiberry's win/ drawer)."""
    key = str(folder) + "/"
    return any(key in l and ("fs-uae" in l.lower() or "amiberry" in l.lower()) for l in lines)

# The host directories a rig mounts as Amiga drives (rig_config, amiberry drives): VTC: (vtc), BOOTX: (boot), Work: (work),
# and DH0: when it is a directory (os32 for --os32, os-<name> for --os). The default DH0:, the disk image sys.hdf, is read
# through xdftool instead (sys_hdf_user_files); its files are saved under sys/ (RIG-GC-SAVE-USER-FILES part 2).
RIG_DRIVE_DIRS = re.compile(r"vtc|boot|work|os32|os-[^.]+")
SYS_IMAGE = "sys.hdf"      # the rig's DH0: image, an APFS clone of SRC_HDF (fresh_sys_hdf)
SYS_SAVE_DIR = "sys"       # its saved files: build/rig-saved/<n>/<date-time>/sys/<path on DH0:>

def rig_save_sources(home):
    """The clone source of each drive, for save_rig_user_files: VTC: is seeded from rig 1's (seed_rig_vtc), the 3.2 DH0:
    is a copy of the OS32 tree (setup), sys.hdf is a clone of the master image SRC_HDF (fresh_sys_hdf). A drive directory
    not named here has no source tree: its files count as written on the rig when they are newer than the drive's
    creation (drive_created)."""
    return {"vtc": pathlib.Path(home) / "rig/vtc", "os32": paths.OS32_TREE, SYS_IMAGE: SRC_HDF}

def drive_created(folder, drive):
    """Epoch seconds the drive directory was made: for os-<name> the .label file written right after the unpack
    (os_image_copy), else the directory's birth time (macOS st_birthtime; st_ctime elsewhere)."""
    label = pathlib.Path(folder) / (drive + ".label")
    if drive.startswith("os-") and label.exists():
        return label.stat().st_mtime
    st = (pathlib.Path(folder) / drive).stat()
    return getattr(st, "st_birthtime", st.st_ctime)

def rig_user_files(folder, sources):
    """Relative paths (drive/...) of the files in a rig folder's drive directories that were written on the rig: missing
    in the drive's clone source or different in content (filecmp: size and mtime, else the bytes); a drive with no
    source: modified after drive_created. Symlinks are never user data (the clones keep them as links)."""
    folder = pathlib.Path(folder)
    found = []
    for drive in sorted(p.name for p in folder.iterdir() if p.is_dir() and not p.is_symlink() and RIG_DRIVE_DIRS.fullmatch(p.name)):
        src = sources.get(drive)
        src = pathlib.Path(src) if src is not None else None
        created = None if src is not None and src.is_dir() else drive_created(folder, drive)
        for root, _dirs, files in os.walk(folder / drive):
            for f in files:
                p = pathlib.Path(root) / f
                if p.is_symlink() or not p.is_file():
                    continue
                rel = p.relative_to(folder)
                if created is not None:
                    user = p.stat().st_mtime > created
                else:
                    s = src / rel.relative_to(drive)
                    user = not s.is_file() or not filecmp.cmp(s, p, shallow=True)
                if user:
                    found.append(rel)
    return found

def tree_digests(root):
    """{relative posix path: sha1} of every regular file under root (symlinks skipped): the content comparison of an
    unpacked DH0: image against its master (sys_master_digests)."""
    root = pathlib.Path(root)
    out = {}
    for r, _dirs, files in os.walk(root):
        for f in files:
            p = pathlib.Path(r) / f
            if p.is_symlink() or not p.is_file():
                continue
            out[p.relative_to(root).as_posix()] = hashlib.sha1(p.read_bytes()).hexdigest()
    return out

def sys_master_digests(home, master):
    """tree_digests of the master DH0: image (SRC_HDF), cached in <home>/rig-saved/sys-master.json (one entry per file,
    about 300 KB for the 3063 files of nyhd2.hdf) and rebuilt when the master's path, size or mtime changes. A rebuild
    unpacks the master once (about 4 s, 51 MB on 2026-11-11) into <home>/rig-saved/sys-master.unpack and deletes that
    right after: no unpacked copy of the image is kept. Raises OSError."""
    master = pathlib.Path(master)
    st = master.stat()
    key = [str(master), st.st_size, st.st_mtime]
    cache = pathlib.Path(home) / "rig-saved" / "sys-master.json"
    try:
        data = json.loads(cache.read_text())
        if data.get("key") == key:
            return data["files"]
    except (OSError, ValueError, AttributeError, KeyError):
        pass
    tmp = cache.with_name("sys-master.unpack")
    try:
        files = tree_digests(xdf_unpack(master, tmp))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    new = cache.with_name(cache.name + ".new")
    new.write_text(json.dumps({"key": key, "files": files}))
    os.replace(new, cache)
    return files

def save_rig_user_files(folder, sources, dest, home=None):
    """Copy every file written on the rig from `folder` to `dest`, relative paths and times kept: the drive directories'
    files (rig_user_files), and the files of the DH0: image sys.hdf that are new or different in content from its master
    (sources["sys.hdf"], sys_master_digests) as sys/<path>. The image is unpacked (xdf_unpack, about 4 s and 51 MB) into
    <folder>/sys.hdf.unpack, deleted before this returns. The rest (the kit, the clone sources) is left to the removal.
    Returns the saved relative paths; raises OSError when an unpack or a copy fails (the caller then keeps the folder).
    `dest` is made only when there is something to save, and never reused: an existing one raises FileExistsError.
    `home` holds the master digest cache (default: the folder's parent, build/)."""
    folder = pathlib.Path(folder)
    copies = [(folder / rel, rel) for rel in rig_user_files(folder, sources)]
    image, master = folder / SYS_IMAGE, sources.get(SYS_IMAGE)
    tmp = folder / (SYS_IMAGE + ".unpack")
    try:
        if master is not None and image.is_file():
            known = sys_master_digests(home or folder.parent, master)
            vol = xdf_unpack(image, tmp)
            for rel, digest in sorted(tree_digests(vol).items()):
                if known.get(rel) != digest:
                    copies.append((vol / rel, pathlib.Path(SYS_SAVE_DIR) / rel))
        if not copies:
            return []
        dest = pathlib.Path(dest)
        dest.mkdir(parents=True, exist_ok=False)
        for src, rel in copies:
            (dest / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dest / rel, follow_symlinks=False)
        return [rel for _src, rel in copies]
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

def save_and_remove(folder, n, home, now=None, sources=None, remove=None, tag="rig gc"):
    """The one path that removes a rig folder: gc, clear, and `rig.py stop` (through clear). First every file written on
    the rig goes to build/rig-saved/<n>/<date-time>/ (save_rig_user_files); a save that fails keeps the folder, prints
    [ERROR] and returns None. Then remove (default remove_folder). Returns (removed, saved paths, bytes saved, dest)."""
    home = pathlib.Path(home)
    now = time.time() if now is None else now
    dest = saved_dest(home, n, now)
    try:
        saved = save_rig_user_files(folder, rig_save_sources(home) if sources is None else sources, dest, home)
    except OSError as e:
        print("[ERROR] %s: could not save the files written on %s to %s (%s); folder kept" % (tag, folder, dest, e),
              file=sys.stderr)
        return None
    nbytes = sum((dest / rel).stat().st_size for rel in saved)
    print("[INFO] %s: rig %d: saved %d files (%d bytes) written on the rig to %s" % (tag, n, len(saved), nbytes,
          dest if saved else "(nothing to save)"))
    return (remove or remove_folder)(folder), saved, nbytes, dest

def saved_dest(home, n, now):
    """build/rig-saved/<n>/<date-time>[-k]: a new folder per collection, so a later collection of rig N never writes
    over an earlier save."""
    base = pathlib.Path(home) / "rig-saved" / str(n) / time.strftime("%Y%m%d-%H%M%S", time.localtime(now))
    dest, k = base, 1
    while dest.exists():
        k += 1
        dest = base.with_name("%s-%d" % (base.name, k))
    return dest

KEEP_FILE = "keep"   # build/rig<N>/keep, made by hand: the sweep never removes that rig

def gc(home=None, own_n=None, lines=None, now=None, remove=None, sources=None):
    """Sweep build/rig<N> folders (N > 1, not this rig's own number): remove the idle ones (gc_decision) and every leftover
    build/rig*.del. Before a removal, every file written on the rig (drive directories and the sys.hdf image) is copied
    to build/rig-saved/<N>/<date-time>/ (save_and_remove, the step clear and stop share; RIG-GC-SAVE-USER-FILES: a sweep removed rig 3 and with it the owner's DCTelnet.Prefs and
    phonebook, files that existed nowhere else); a folder whose save fails is kept and an [ERROR] line printed. Each
    removal is printed and appended to <home>/rig-gc.log (time, folder, size, reason, files saved). Returns the removed
    folder names."""
    home = pathlib.Path(home or paths.RIG_HOME)
    own_n = paths.RIG_N if own_n is None else own_n
    lines = process_lines() if lines is None else lines
    now = time.time() if now is None else now
    removed = []
    if not home.is_dir():
        return removed
    def log(folder, size, reason):
        line = "%s %s %d bytes %s" % (time.strftime("%F %T", time.localtime(now)), folder, size, reason)
        print("rig gc: removed " + line)
        with open(home / "rig-gc.log", "a") as fh:
            fh.write(line + "\n")
    for d in sorted(home.iterdir()):
        m = re.fullmatch(r"rig(\d*)(\.del)?", d.name)
        if not m or not d.is_dir():
            continue
        n = int(m.group(1) or 1)
        if m.group(2):
            if n > 1 and folder_in_use(d, lines):
                continue
            size, reason = folder_size(d), "leftover .del"
        else:
            if n == own_n or (d / KEEP_FILE).exists():
                continue
            delete, reason = gc_decision(n, folder_in_use(d, lines), lock_held(d), folder_newest(d), now)
            if not delete:
                continue
            size = folder_size(d)
        done = save_and_remove(d, n, home, now, sources, remove, "rig gc")
        if done is None:
            continue
        ok, saved, nbytes, dest = done
        if ok:
            removed.append(d.name)
            log(d, size, "%s, %d files (%d bytes) saved%s" % (reason, len(saved), nbytes, " to %s" % dest if saved else ""))
    return removed

# Options that take the next argument as their value; that value may be a number (--os 32, --ram 128).
VALUE_OPTIONS = paths.VALUE_OPTIONS
# Commands whose arguments are free text for another tool (debugger lines, muforce and wasabi arguments).
FREE_ARGS = ("dbg", "muforce", "wasabi")


def bare_number_argument(argv):
    """The first all-digit argument after the command that is not an option's value, else None. The rig is selected
    by the UPTERM_RIG environment variable only; `rig.py clear 55` once ignored the 55 and deleted rig 1."""
    if len(argv) < 2 or argv[1] in FREE_ARGS:
        return None
    for i in range(2, len(argv)):
        if argv[i].isdigit() and argv[i - 1] not in VALUE_OPTIONS:
            return argv[i]
    return None


def main(argv):
    """Run the command argv[1]. --help, -h, help and ? (alone or after a command) print this file's usage (rc 0), the command not run; no command or an
    unknown one prints it to stderr (rc 2)."""
    cmds = {"setup": setup, "start": start, "stop": stop_command, "clear": clear, "gc": gc, "reboot": reboot, "install": install, "kit-restore": kit_restore,
            "status": status, "upterm-sync": upterm_sync_command, "logwatch": logwatch, "serialwatch": serialwatch, "muforce": muforce, "dbg": dbg, "dbgbreak": dbgbreak, "softreset": softreset, "watchdog": watchdog, "hold": hold, "wasabi": wasabi, "aga8": lambda: screenmode("aga8"), "aga": lambda: screenmode("aga"),
            "aga256": lambda: screenmode("aga256"), "aga256lace": lambda: screenmode("aga256lace"), "rtg": lambda: screenmode("rtg"), "dopus": dopus}
    helps = ("--help", "-h", "help", "?")
    if len(argv) > 1 and (argv[1] in helps or (argv[1] in cmds and any(a in helps for a in argv[2:]))):
        print(__doc__)   # also `rig.py stop --help`: usage, never the command's side effect
        return 0
    if len(argv) < 2 or argv[1] not in cmds:
        print(__doc__, file=sys.stderr)
        print("rig.py: %s" % ("no command" if len(argv) < 2 else "unknown command %r" % argv[1]), file=sys.stderr)
        return 2
    number = bare_number_argument(argv)
    if number is not None:
        print('rig: "%s" is not an argument; select the rig with UPTERM_RIG=%s python3 tools/rig/rig.py %s' % (number, number, argv[1]), file=sys.stderr)
        return 2
    if argv[1] in GATED:
        ensure_current()
    cmds[argv[1]]()
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv))
