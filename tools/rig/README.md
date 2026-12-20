# The test rig

An emulated Amiga (FS-UAE) that the host drives through wasabid. Every
`*_rig.py` here boots nothing itself: it needs the rig up (`rig.py start`) and
then types into it, reads its files and screen, and prints PASS or FAIL.
No real Amiga is needed to develop UP-Term; the rig is how the Amiga code is
tested. Do not run two scripts at once on one rig: they share its emulator (a second rig: see below).

Where this fits: step 3 of "Set up the whole thing" in the `upterm` repo's
README. Build the Amiga programs first (`make amiga` in vtcon).

## What the rig needs, and where each piece comes from

Nothing below is in any repository (all of it is licensed material or large);
`rig.py` stops with a one-line message when a piece is missing.

| Piece | Where `rig.py` looks | Where it comes from |
|---|---|---|
| FS-UAE | `$CODE_ROOT/Emulators/fs-uae/fs-uae` when it exists (a local 3.1.66 build, branch `fix/arm64-fpu-inf`, that keeps FPU Inf values), else `/Applications/FS-UAE.app` (started with `open -a`) | fs-uae.net, macOS build. Not checked by `upterm-doctor`. Set `UPTERM_FSUAE=<path>` to boot another one: an `.app` bundle (opened with `open -a`) or a bare `fs-uae` binary (run directly), such as a local build with the arm64 FPU Inf fix. |
| Amiberry | `/Applications/Amiberry.app` (v8.2.0; `UPTERM_AMIBERRY=<app or binary>` for another) | Second emulator backend (`amiberry.py`), chosen per start with `rig.py start --emu amiberry` or for a session with `UPTERM_RIG_EMU=amiberry`; FS-UAE stays the default until the proof in `thoughts/shared/research/s29-amiberry-port.md` is signed off. The same flags build the machine for both. The window title comes from a symlink `build/rigN/win/<title>.uae` to `vtcon-rig.uae` (Amiberry has no title option), so `--purpose` shows. Gaps: no serial-to-file, no Mac key remap (Cmd and Option), no `--debugger`, no `uaem_write_flags`. |
| Kickstart 3.1 ROM (40.068, A1200) | `$UPTERM_ROM`, else `$UPTERM_ROOT/roms/kick40068-a1200.rom` (outside every repository; header 40.68, sha1 `e2154572...`); `--kick <file>` for one boot | Your own legal copy (Amiga Forever, or dumped from your A1200). Set `UPTERM_ROM=<file>`. |
| System disk | `$UPTERM_ROOT/images/nyhd2.hdf` (`~/Code/UP-Term/images`), cloned to `build/rigN/sys.hdf` on every `rig.py start` (APFS `cp -c`: instant, no disk until written) | A hard-disk image of a working Workbench 3.x install (the owner's own; there is no public source). Set `UPTERM_SYSTEM_HDF=<image>` (default `$UPTERM_ROOT/images/nyhd2.hdf`; not under `~/Downloads`, which macOS keeps from the CLI). What it must hold, not verified for a smaller image: C:Assign, S:Startup-Sequence, Libs/Devs/Fonts, the Classes and MUI drawers the rig adds to `LIBS:`. |
| AmigaOS 3.2 tree (only for `--os32`) | `~/Downloads/AmigaOS-3.2-full (1)` (a host drawer, copied to `build/rig/os32`), ROM `~/Desktop/KICK_323.rom` (3.2.3) | An installed AmigaOS 3.2 tree and its Kickstart 3.2.3 ROM, from Hyperion (licensed). Set `UPTERM_OS32_TREE=<drawer>` and `UPTERM_OS32_ROM=<rom>` (defaults as shown). Also needs `media/AmigaOS3.2CD/ADF/Extras3.2.adf` inside the tree and `xdftool` (`pip install amitools`) to make SYS:L once. |
| wasabid | `build/rig/boot/wasabid`, copied from `build/wasabi/wasabid` (`make wasabi`, pinned) on every `setup`/`start` | https://github.com/creep-ltx/wasabi (MIT). The rig key is `rigwasabi`, set in `go` with `SetEnv wasabi.key`; it listens on 1234 + N - 1 (`paths.wasabi_port`). `--stock` no longer changes the daemon. |
| ncurses 5.5, less, nano, BitchX (what the userland and tmux/screen rigs and the tmux and screen builds use) | `build/rig/vtc/pkgs/ncurses-5.5-1-p-bin-m68k` and siblings | Aminet `dev/gg/ncurses-5.5-1-bin-m68k` (Geek Gadgets) unpacked there. The `-p-` in the directory name is the owner's; whether it marks a modified unpack is not verified. tmux-amiga and screen-amiga read the same directory (`NCURSES=`), so build the rig tree before them. |
| Python 3.14 | the host | `python3 --version` must be 3.14 or newer (the upterm doctor checks). The rig scripts use the standard library plus Pillow (`import PIL`, for screenshots: `python3 -m pip install pillow`; found by grepping the imports, not run on a clean machine). |

## Bring it up

    export UPTERM_ROM=<path to your Kickstart 3.1 A1200 ROM>   # once per shell
    python3 tools/rig/rig.py setup          # copies the system disk once, writes build/rig/vtcon-rig.fs-uae and the boot drawer
    python3 tools/rig/rig.py start --max    # boots it in the background, waits for wasabid (two retries)
    python3 tools/rig/rig.py status         # is wasabid answering on 127.0.0.1:1234 (rig 1)
    python3 tools/rig/ami.py exec "Version" # a command on the emulated Amiga; the first thing to try
    python3 tools/rig/rig.py stop           # kills this rig only (matched by its config path); rig N > 1: then removes build/rig<N>
    python3 tools/rig/rig.py stop --keep    # stop only, folder kept: for a script that stops and starts again mid-run
    python3 tools/rig/rig.py hold [--hours N]  # keep this running rig up for an eye check (default 4 h): holds paths.long_run() so the 15 min idle watchdog leaves it; `hold --release`, `stop`, time up or the rig stopping ends it; `status` shows it; host test `make test ONLY=rig_hold`
    python3 tools/rig/rig.py gc             # removes idle rig folders (see below)

`stop` of rig 2 and up clears the rig's folder (the same code as `rig.py clear`, rename to `.del`, then rmtree, retried; an
[ERROR] names a `.del` that would not go). Rig 1 (`build/rig`) is never cleared. A script that stops the rig and starts it
again passes `--keep`: the folder holds its resumable verdict files. `start` and `gc` sweep every other `build/rig<N>`
(N > 1) that has no emulator on it, no held `start.lock` and no command for 2 hours, plus any `build/rig*.del`. `touch build/rig<N>/keep`
exempts a rig from the sweep (not from its own `stop` or `clear`). Each removal
is printed and appended to `build/rig-gc.log` (time, folder, size, reason).

`start` prints the boot log (`build/rig/boot/boot.log`) when wasabid never
answers. Keep the machine flags the same between `setup` and `start`.

Machine flags (on `start`, and `setup` when the config alone changes):

| Flag | Machine |
|---|---|
| none | the owner's machine: `--max` (below). Every test rig runs as this, so no script falls back to the 020 |
| `--a1200` | A1200, 68020 + 68882, 8 MB fast + 64 MB Zorro III, RTG card, JIT, real CPU speed (timing runs only) |
| `--nofpu` | the same machine with no FPU: the default becomes a 68LC060, with `--a1200` a 68020 with no `fpu` key (for the soft-float `ixemul.library`; `--mmu` is ignored) |
| `--fast` | the `--a1200` machine at the host's speed |
| `--a500` | A500, 68000 at 7 MHz cycle-exact, OCS, 512 KB chip + 512 KB slow + 8 MB Zorro II fast, no FPU, no RTG card, KS 40.63 (68000 speed runs, plan W7) |
| `--060` | 68060 (no MMU) + FPU at the host's speed, 128 MB Zorro III |
| `--max` | `--060` with 1 GB Zorro III. The default machine, so the flag is optional. |
| `--exact` | cycle-exact, no JIT (slow) |
| `--stock` | an A1200 as it left the factory: 2 MB chip, no fast RAM, no card (for benchmark comparisons) |
| `--os32` | AmigaOS 3.2 tree and ROM (see the table above) |
| `--kick <file>` | another Kickstart ROM for this boot |
| `--serial <path>` | serial port to a host pty (`getty_rig.py` does this itself) |
| `--openmui <dir>` | stages `<dir>/Libs/*` (muimaster.library, MUI or mui, OpenMUI; `<dir>` may be the folder OpenMUI-*.lha unpacks to) and `Prefs/OpenMUI` (to `SYS:Prefs`) into this rig's `VTC:ixp6` (first in `LIBS:`) before boot, so Patina opens OpenMUI, not MUI 3.8; error and exit 1 without `Libs/muimaster.library` |
| `--openmui-extras <dir>` | with `--openmui`: the OpenMUI-Extras folder; its `Libs/*` join `VTC:ixp6`, `Themes/OpenMUI/*.prefs` + `Old/*.prefs` go to `ENVARC:OpenMUI/Themes[/Old]`, `Themes/UP-MCC/*.theme` to `ENVARC:UP-MCC` and `ENV:UP-MCC` (GO, first boot) |
| `--ro` | DH0: read-only (stalls on "write protected" requesters; avoid) |

`dvmatrix.sh <kickstart file> <label>` boots the rig on another ROM and runs the console.device checks on it.

In a fresh git worktree run `make worktree-ready` first (seeds build/ from the main checkout; `rig.py install` falls back to the main checkout's handler with a [WARN] when the worktree has none).

`rig.py install` copies `build/amiga/vtcon-handler` into the VTC: drawer
(host folder `build/rig/vtc`); a reboot is needed for DOS to load a new
handler. `rig.py aga` and `rig.py rtg` choose the Workbench screen mode from the
next boot (they reboot a running rig). A test that needs a mode from the start
passes `--screen aga|aga256|rtg` to the start instead (with `--a1200 --purpose ...`):
the first boot is on that mode, no reboot mid-test.

Kept output (reports, screenshots, verdicts) is written to `build/rig-reports/rig<N>/` (`paths.REPORTS`), never into the rig folder: `rig.py stop` deletes `build/rig<N>` for N > 1. Test: `tests/test_rig_reports_not_in_rig_dir.py`.

Layout of `build/rig/` (gitignored): `sys.hdf` (DH0:), `boot/` (BOOTX:, boots
first: assigns, mounts XCON:, starts wasabid with key `rigwasabi`), `vtc/`
(VTC:, the binaries under test), `shots/` (screenshots), `serial.log`.

## A second rig, to run two jobs in parallel

`UPTERM_RIG=2` selects rig 2: the same FS-UAE backend and the same config
generator (`rig.py`), so results are comparable, but a separate machine:

| | rig 1 (default) | rig 2 (`UPTERM_RIG=2`) |
|---|---|---|
| directory | `build/rig` | `build/rig2` (own `sys.hdf`, `vtc/`, `boot/`, `shots/`, config) |
| wasabid | port 1234 | port 1235 (`go` starts `wasabid 1235 name rig2`) |
| FS-UAE process | matched by `build/rig/vtcon-rig.fs-uae` | matched by `build/rig2/vtcon-rig.fs-uae` |

```
UPTERM_RIG=2 python3 tools/rig/rig.py setup    # once: copies UPTERM_SYSTEM_HDF (1.5 GB) and rig 1's vtc/ (about 400 MB, read only)
UPTERM_RIG=2 python3 tools/rig/rig.py start    # then status / install / stop, as for rig 1
UPTERM_RIG=2 python3 tools/rig/ami.py ping
UPTERM_RIG=2 python3 tools/rig/<script>_rig.py
```

`paths.py` is the one reader of `UPTERM_RIG` (`paths.RIG`, `paths.WASABI_PORT, paths.WASABI_KEY, paths.wasabi_port()`);
`ami.py` takes its port from it (`AMI_PORT` still wins) and the scripts take
their `build/rig` directories from `paths.RIG`. `stop` kills only the FS-UAE
whose config path is that rig's. The two machines share nothing but the
read-only ROM and the source disk image; rig 2's `vtc/` is a copy taken at
setup, so run `UPTERM_RIG=2 ... rig.py install` after a rebuild. Two scripts
may run at once only if they run on different rigs. Rig 2 needs CPU for its own
JIT: timing benchmarks run while another rig works are not comparable.

Not yet on rig 2: `install_rig.py` still reads `build/rig/vtc` (an other
agent's file, left alone), and `dvmatrix.sh` still logs to `build/rig/shots`.
Amiberry (`/Applications/Amiberry.app`) could become a rig 3 with another
config writer; it was not needed because a second FS-UAE runs beside the first.

## MuForce: crash feedback on a rig

`rig.py muforce on|off|log` runs MuForce (Thomas Richter's Enforcer for the MMU; NDK 3.2R4 MuTools) on the
rig. It reports an access to address 0 or to missing memory, and a write to ROM, with the PC, the registers
and the task, and lets the program go on. Its `FILE` option (documented in `MuForce.guide`) writes the report
to `VTC:muforce/hits.log`, which is the host file `build/<rig>/vtc/muforce/hits.log`: the Mac and an agent read
it with no wasabid call.

    python3 tools/rig/rig.py start --max --mmu    # once: a 68060 with an emulated MMU (slower, no JIT)
    python3 tools/rig/rig.py muforce on           # copies MuForce + libraries to VTC:muforce, starts MuForce
    python3 tools/rig/ami.py exec "VTC:muhit"     # make build/amiga/muhit: one read of address 0 (muhit rom: a ROM write)
    python3 tools/rig/rig.py muforce log          # one line per hit: access, address, PC, task, CLI command
    python3 tools/rig/rig.py muforce log --raw    # the report itself
    python3 tools/rig/rig.py muforce off          # MuForce QUIT

- The default rig is 68060-NOMMU (the JIT needs that) and cannot run MuForce: `muforce on` stops with the
  `--mmu` hint. Restart without `--mmu` for the normal machine. With the JIT on the emulated MMU is not seen
  (`MuForce requires a working MMU`), so `--mmu` also turns the JIT off.
- Inputs, from the Mac (`paths.py`): `UPTERM_MUTOOLS` (default `~/Downloads/NDK3.2R4/MuTools`: MuForce,
  disassembler.library) and `UPTERM_MMULIB` (default `~/Library/CloudStorage/Dropbox/WB/Libs/mmu.library`, 42.8).
  The NDK does not ship mmu.library (only its MuManual); it is in Thomas Richter's MMULib archive.
- Licence: MuForce and mmu.library are under the THOR-Software Licence (v3 for MuForce, `MuForce.guide`):
  freely distributable, no payment, no modified redistribution. Nothing of it is in this repository or the
  kit; the rig copies it from the Mac. SegTracker is not installed (it is a separate Aminet tool): hits then
  carry the task and the CLI command name, which `muhit` shows as `Background CLI` / `VTC:muhit`.
- `make test ONLY=rig_muforce` tests the report parser and the arguments.

## The client, and a real Amiga

`ami.py` is the rig's client of wasabid (wasabi's own Python client, build/wasabi, behind the API the rig scripts use): `ping | info | exec "cmd" [secs] | shot out.png | get | put | uitree | ui | key | type | rexx | menus | screens | gclick`
(its docstring has the exact forms). It talks to the emulator by default. For
a real Amiga running wasabid:

    AMI_HOST=<the Amiga's address> AMI_PORT=<its port> AMI_TOKEN=<its wasabi key> python3 tools/rig/ami.py ping

(`AMI_PORT`, default 1234 + rig - 1.) Gaps are named errors (`ami.py gap: ...`): BREAK of the running command and the pointer position have no wasabi command; raw key codes, region grabs, gadgets by id and tick-timed input are mapped (the docstring says how). wasabid runs whatever it is sent: use the key and a trusted network (see tools/nas/README.md).


## Mac: amiga MCP for Claude Code

Claude Code in this repo gets an `amiga` MCP server (wasabi's `wasabi_mcp.py`, MIT,
pinned in tools/nas/wasabi.rev, Python standard library only, no venv) that drives a
rig's wasabid: tools `amiga_run`, `amiga_ls`, `amiga_read_file`, `amiga_write_file`,
`amiga_ps`, `amiga_kill`, `amiga_arexx`, `amiga_screenshot`, `amiga_windows`,
`amiga_ui_*`, `amiga_mouse`, `amiga_key_*`, `amiga_health`, `amiga_info`.

- Install: `make wasabi` (builds wasabid and the client into build/wasabi; the wrapper
  finds wasabi_mcp.py there). Nothing outside the repo is touched.
- The rig must have wasabid running: `rig.py wasabi on` (a rig started without it has
  nothing for the server to talk to).
- Next step: start Claude Code in the repo and approve the `amiga` project MCP
  server from `.mcp.json`.
- Target: rig 1 (127.0.0.1:1234, key `rigwasabi`) by default. `UPTERM_RIG=2` or `3`
  selects that rig's port (1234 + N - 1, the rule of tools/rig/wasabi.py). A real
  Amiga: `AMI_HOST`, `AMI_PORT`, `AMI_TOKEN` (the wasabid key), or wasabi's own
  `WASABI_HOST`, `WASABI_PORT`, `WASABI_KEY`, which win. Set them in the shell that
  starts Claude Code.
- Key safety: never commit a real Amiga's key; the rig's `rigwasabi` is not a secret.
  The link is encrypted only when the Amiga has AmiSSL and keys (the rig is local and
  plain).
- Wrapper: `tools/rig/wasabimcp.py` (`--print` shows the chosen host and port);
  test: `make test ONLY=rig_wasabimcp`.

## Debugging on a rig: which tool answers which question

| Question | Tool | Example (rig 3; drop `UPTERM_RIG=3` for rig 1) |
|---|---|---|
| Which files, libraries and DOS calls does a program make, and which fail | wasabi snoop | `rig.py wasabi on; rig.py wasabi snoop start; ami.py exec "List SYS:"; rig.py wasabi snoop stop; rig.py wasabi snoop log 40` (`--task 'List*'` on start filters by task name; a `= fail (Error 205: Object not found)` line is the failing call) |
| What does the program print with KPrintF / RawPutChar | wasabi debug | `rig.py wasabi debug start; ami.py exec "VTC:myprog"; rig.py wasabi debug log` |
| The program died with a system alert: which alert, which task, which PC | wasabi guru | `rig.py wasabi guru` (the last alert, `T:lastguru`, and alert lines in the two logs). Only alerts that reach `Alert()`: a program that faults on a CPU trap is not caught here, MuForce is the tool for that |
| Did a task run out of stack, which tasks are alive | wasabi ps | `rig.py wasabi ps` (column FREE = stack headroom; `rig.py wasabi ps 'vsh*'` filters) |
| An illegal memory access (address 0, ROM write, non-existent memory) with registers and PC | MuForce | `rig.py start --mmu` (slower, no JIT), `rig.py muforce on`, run the program, `rig.py muforce log` |

Steps: `rig.py wasabi on` once, start the streams before the program, stop them after, read the logs from the host
(`build/rig<N>/wasabi/snoop.log`, `debug.log`); `rig.py wasabi off` when done.

The rest of the wasabi client works on a rig too, with the flags `rig.py wasabi` itself uses:

    python3 build/wasabi/wasabi --host 127.0.0.1 --port $((1233+N)) --key rigwasabi <command>

| Client command | What it does on a rig | State |
|---|---|---|
| `ping`, `info` | daemon alive; versions, memory, volumes | tested (rig 3) |
| `ls`, `put`, `get`, `del`, `mkdir` | files by the network, `get X -` prints to stdout | tested |
| `run "cmd"` | a command with live output and its exit code | tested (`Echo hi`) |
| `screen --list`, `grab file.png` | screens; the front screen as a PNG (native path) | tested; the PNG was not looked at, the corrupted-column finding of the 2026-10-03 research is not re-checked |
| `speedtest 1MB --pings 5` | latency and throughput | tested |
| `discover` | finds daemons by broadcast (each rig answers with `name rig<N>`) | tested |
| `snoop`, `debug` streams | as above | snoop tested; debug: the stream opens, no KPrintF output was produced to see |
| `mouse move|click|doubleclick|down|up`, `kill target [--force]` | pointer and menus; stop a task (Ctrl-C, or RemTask) | untested |
| `deploy` (put + run/reboot/restart), `reboot`, `restart`, `update`, `quit` | `quit` is `rig.py wasabi off` (tested); the others are untested. `reboot` would reboot the rig: use `rig.py stop` / `start` | untested |
| Guru report | no alert was provoked | untested |

## wasabi (call trace, debug output, Guru, task list)

wasabi (MIT, https://github.com/creep-ltx/wasabi) is a daemon on the Amiga (`wasabid`) that patches ~30 dos/exec/icon/diskfont
calls (SnoopDOS style), RawPutChar and `Alert()`, and a one-file Python client. `make wasabi` clones it into
`build/wasabi`, pinned at 07c2ba7 (0.11b4), builds `wasabid` with Bebbo's gcc (`~/opt/amiga`, `AGCC=`) against the
AmiSSL 5.27 SDK (`AMISSL_SDK`, the one `make amiga` uses; the CyberGraphX headers are upstream's own since 0.9), and keeps the client, `wasabi_mcp.py` and the helper modules beside it;
`make wasabi-clean` removes it. TLS is optional at run time since 0.8: an emulator on loopback and an Amiga without
AmiSSL or keys run plain. Research: thoughts/shared/research/2026-10-14_wasabi-0.8-eval.md.

    rig.py wasabi on                              wasabid into VTC:wasabi, key set, started, waits for a ping
    rig.py wasabi off                             stops the daemon (its patches come off with it)
    rig.py wasabi snoop|debug start|stop|log [N]  streams into build/rig<N>/wasabi/{snoop,debug}.log; log = last N lines (snoop: with a count per call)
    rig.py wasabi guru | ps [PATTERN]

Rig N listens on port 1234 + N - 1 (TCP, and UDP for discovery): FS-UAE's bsdsocket gives the Amiga the Mac's
sockets, so two rigs on one port clash (`paths.wasabi_port`, the one place). The key is the rig key
`rigwasabi` (set with `SetEnv wasabi.key`, i.e. RAM only), never a real one.

`rig.py start` boots wasabid in every rig (it is the only daemon: no amiagent). Its patches are off until `snoop`/`debug`
start a stream, so rig control and timing runs are unaffected; `rig.py wasabi on` only restarts it after `off`.

## Which script proves what

One reachability test per feature; the rest test where the behaviour lives.
Each script's docstring has its full steps and its pass condition.

The reachability tests (the product's top-level entry, with a sentinel):

| Command | Proves |
|---|---|
| `make test-rig` (`reach.py`) | `XCON:` is served by the freshly built handler: installs it, reboots the rig if it differs, runs the probe through DOS, requires PASS |
| `concon_rig.py` | the system's CON:/RAW: served by UP-Term through `C:UPConsole` |
| `condev_rig.py` | UP-Term's console.device under the ROM con-handler |
| `install_rig.py` | the kit: unpack `build/dist/up-term`, run `Files/install.dos`, check what it did, Uninstall (needs `make dist` first) |
| `standalone_rig.py` | what each add-on (Claude, amiga-pi, Neovim, Python 3) does on a stock Workbench 3.2 with no UP-Term file, in a ROM CON: and a KingCON window (K2-1; the screen text is read from the pixels, not OCR) |
| `installer_rig.py` | the real Installer on the kit's Install icon, as a user starts it |
| `ptytest_rig.py`, `ixpty_rig.py` | `PTY:` and BSD ptys through the patched ixemul |
| `tmux_rig.py`, `screen_rig.py` | tmux and GNU screen through the XCON: window (screen: 256 colours) |

Other groups (one line each; docstrings say more):

| Area | Scripts |
|---|---|
| Colours, fonts, screens | `cube_rig`, `colour_check`, `aspect_rig`, `outline_rig`, `ownscreen_rig`, `fullscreen_rig`, `vttest_rig` (vttest screens against the engine) |
| Window behaviour | `resize_rig`, `winch_rig`, `closecrash_rig`, `autoprobe_rig`, `tabs_rig`, `menus_rig`, `slash_rig`, `pf1_rig`, `prefs_rig`, `mouse_rig`, `snip_rig` |
| Input, signals | `intr_rig`, `stackext_rig` (gcc 16 library A/B), `ixpipe_rig`, `umask_rig`, `vshpath_rig` |
| Shell and completion | `kingcon_rig`, `h8_rig`, `userland_rig` (every ported Unix tool against the Mac's output; resumable, verdicts in `build/rig-reports/rig/userland/`) |
| console.device | `chainprobe_rig`, `cdprobe_rig`, `cudump_rig`, `dosnode_rig`, `mediumprobe_rig`, `devctl_rig`, `devverify_rig`, `devspeed_rig`, `rkc_rig`, `soak_rig` |
| Serial login | `getty_rig` (a host pty is the terminal on the cable) |
| C:Claude against recorded answers (no key, no Anthropic; start `tools/claude_fixture.py` first) | `claude_rig`, `claude_rig2`, `claude_rig3`, `claude_rig4` |
| Speed | `conbench_rig`, `phase_rig`, `race_rig`, `tablat` |
| Support | `paths.py` (the one reader of `UPTERM_ROOT`, `UPTERM_ROM`, `UPTERM_SYSTEM_HDF`, `UPTERM_OS32_TREE`, `UPTERM_OS32_ROM`, `UPTERM_FSUAE`), `ami.py`, `fakeircd.py` (a scripted IRC server), `dvmatrix.sh` |

The exact command and prerequisites for each (which `make` target builds its
probe, whether it needs a fresh boot) are in the table in `RULES.md`,
section "Commands".

## Soft reset of a hung rig

`UPTERM_RIG=<n> python3 tools/rig/rig.py softreset` sends SIGUSR2 to the rig's fs-uae, which soft-resets the Amiga from its own
frame loop (the signal handler only sets a flag). It needs no guest, so it works when the Amiga is hung. It needs the patched
build: apply `tools/rig/fsuae-debug.patch` (`git apply`, in `Emulators/fs-uae`), build, and start the rig with
`UPTERM_FSUAE=<that binary>`. On an unpatched fs-uae (which would die on SIGUSR2) it prints why and exits non-zero without signalling.
Test: `python3 tests/test_rig_softreset.py` (needs an existing `build/amiga` directory).
