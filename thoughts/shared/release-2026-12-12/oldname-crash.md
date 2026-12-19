# Crash of rig 9 during the up-patina install over an old Amarchy install (2026-12-19)

Verdict: CAUSE NOT DETERMINED. The crash is real, intermittent and reproduced once by me. None of the three
suspects (old Amarchy's exit, the new installer, wasabid's snoop trace) is proven or ruled out.

S = /private/tmp/claude-501/s/501134551527/scratchpad (cleared by a reboot or cleanup).
Machine: FS-UAE rig 9, `--max` (68060 without MMU, JIT requested; whether it ran was not determined), KS 3.1 40.68,
wasabid 0.11b2, the old Amarchy binary S/oldam/Amarchy. Installer under test: S/install.dos.agent.
It differs from /Users/spot/Code/Patina-wt-oldname/dist/addons/patina/install.dos at 9ee5e50; the difference was not reviewed.

## Counts (crashed / counted runs)

| Condition | Result | Where |
|---|---|---|
| Full installer case `shell`, trace on (mine) | 1/31 | crash 18:13 S/full1-on.log; S/count-on-a.txt (8), S/fullloop-on.txt (22) |
| Full installer case `shell`, trace off (mine) | 0/30 | S/count-off-a.txt (8), S/fullloop-off.txt (22) |
| Plain QUIT of the old Amarchy, no installer, trace on | 0/30 | S/quitloop-on.txt |
| Plain QUIT of the old Amarchy, no installer, trace off | 0/30 | S/quitloop-off.txt |
| Earlier mixed cases, same kind of machine | 1/7, trace on in the crashed run | S/oldname-*.log, S/crash-1716.fs-uae.log |
| Earlier runs, `--mmu` with MuForce, no JIT | 0/10, no hit | ledger row AMARCHY-LEFTOVERS |
| Holder present (case `held`) | not repeated; the earlier single run passed | - |

1/31 against 0/30 does not separate trace on from trace off: at a rate near 1 in 31, 30 clean runs are expected about
one time in three. 0/30 still allows a rate of up to about 10 % (95 % bound).

Limit of the comparison: the passing runs were repeated inside the same boots, 8 and 22 in a row. Crash 2 came on the
first full case after a fresh boot. Only one other counted full case of mine (the first trace-off run, 18:26) was also
the first after a boot. If a fresh boot matters, the loops tested it only twice.

Not counted: 18:04 (wasabid stopped answering before any installer step) and the 18:18 and 18:22 loop starts (connection refused,
the installer never ran). The files may show `CRASH` for these.

## Evidence

Crash 1, 17:16:55, trace on (S/crash-1716.fs-uae.log, S/oldname-crash1716.snoop):

    Illegal instruction: 0009 at 10000072 -> 0080330A
    A-Trap AB00 at 0082A8D6 -> 00000000
    Exception 3 (c) at c -> 88e17c00!
    Your Amiga program just did something terribly stupid 88E17C00 PC=0000000E

A healthy machine has 00F80AD2 in the illegal vector (0x10) and 00F80ADE in the A-line vector (0x28). So low memory already
held wrong values at the first logged fault. [CORRECTED 2026-12-19, third agent: this reading was wrong for run 10 and is unproven
for crash 1. In run 10 low memory was unchanged and the fault was code running at address 0. See the section
"Cause trapped" at the end: the writer is sed, running below its stack.] ~~That is the one hard fact about the
mechanism: something wrote over the CPU vectors. Who wrote it is not in the logs.~~

- 17:16:51.982 old Amarchy has ended: `UP-Term:bin/Amarchy  RunCommand("", 1 byte(s)) = rc 0`
- 17:16:55.126 last event: `Delete CurrentDir(lock 0x0400cb89) = 0x0400adaf`

Crash 2, 18:13:30, trace on (S/full1.snoop, S/full-on.fs-uae.log,
/Users/spot/Code/UP-Term/build/rig9/reset-loop-20261219-181410.fs-uae.log):

- 18:13:29.093 old Amarchy has ended
- `18:13:30.709 UP-Term:bin/vsh RunCommand("ENVARC:up-term/unstartup.sh "Amarchy-Pens" S:User-Startup", 58 byte(s)) = rc 0`
- `18:13:30.805 Copy RunCommand("T:User-Startup.up-term S:User-Startup CLONE QUIET", 50 byte(s)) = rc 0`
- `18:13:30.814 snoop | If GetVar("_pchar") = fail (Error 205: Object not found)`
- `18:13:30.925 client | snoop: connection lost (connection closed by the Amiga)`
- emulator log: `CPU reset PC=f80dc8 (Kickstart ROM)..`, then a reset loop. No Illegal, A-Trap or Exception line.

The two crashes look different in the emulator log. That they are one fault is an inference from the same place in the install.
The 15:58 reset loop has the same log signature as crash 2; its cause is still not shown.

## What this supports

- Both crashes came after the old Amarchy had ended (3.1 s and 1.7 s later), at the end of the startup-block section:
  QUIT at install.dos line 42, Amarchy-Pens block from line 83 (Patina-wt-oldname, 9ee5e50).
- A plain quit of the old Amarchy did not crash in 60 cycles, and low memory was healthy after every passed full run.
- Both crashes had the trace on. With these counts that can be chance.
- Both crashed runs were slow between Amarchy's exit and the Pens block (3.03 s and 1.62 s, against 0.58-1.32 s in my 30 passed
  traced runs). Earlier slow runs (3.92 s, 4.43 s) passed, so slowness alone is not the cause.

Read in source, neither shown to happen: `ipatch_leave()` in ipatch.c drops the busy count before the last instructions of
the hook, and the Delay(5) sits before the busy check, so a task can still be in code that is being unloaded. In wasabi's
patches.c (309-470, 530-760) I found no low-memory write, but a stack pointer outside the task's bounds is
"assumed to be roomy" there.

## Recommendation

No fix can be recommended as proven. A `Wait` after install.dos line 42 is NOT supported: both crashes came 1.7 s or more
after the old Amarchy had ended.

If the old Amarchy turns out to be the cause, the released binary cannot change. The installer could then leave out the QUIT
(lines 41-43), remove its startup blocks and files, and ask for a reboot, so that the old program never unpatches a running
system. Untested, and the old program then keeps running until the reboot.

Next measurement that separates the suspects: one full case per fresh boot, trace on and off alternating, with the first
0x30 bytes of memory read after the QUIT and after each block. The step after which the vectors are wrong names the
suspect.

## Not checked

Holder case repeats, JIT off without MMU, whether the JIT runs at all, the 18:04 loss of wasabid, the real A1200.

## Fresh-boot series, 2026-12-19 evening (second agent)

Method: `S/freshboot.sh` (S = /private/tmp/claude-501/s/501134551527/scratchpad). Each run: rig 9 stopped with
`--keep`, then started again with `--max` (new sys.hdf clone), then one full installer case `shell` with
`S/install.dos.agent`. The rig tool's `reboot` could not be used: the installed disk prints
"Can't find UP-Term:Python3" on boot and the rig tool refuses that boot.
Low memory 0x0-0x2F and the AMARCHY port were sampled 10 times a second by one ARexx process (`S/lowwatch.rexx`,
prints only on change, host timestamps). The installer script stayed unchanged. The watcher adds one process and
reads address 0, which assumes VBR = 0 on the 68060.

Measured:

- `S/install.dos.agent` equals 9ee5e50 `dist/addons/patina/install.dos` with the five `@include` lines expanded. No other difference.
- Counted runs: 11 of the planned 18 (loop ended with rc 143 at run 12, cause not found). Trace off: 1 crash in 8.
  Trace on: 0 crashes in 3. So the crash does NOT need the wasabi trace.
- Crash run 10 (trace off, first case after a fresh boot), `S/fb-10.low`, `S/fb-10.fs-uae.log`:
  AMARCHY port gone at 19:37:16.7, wasabid connection closed at 19:37:20.8 (4.1 s later), then a reset loop (20 "CPU reset").
  First fault line: `Illegal instruction: 5b7a at 0000000A -> 00F80AD2`.
- Low memory 0x0-0x2F did not change in any run, the crash run included (one value per boot from start to the last sample).
  Vector 0x10 = 00F80AD2 and 0x28 = 00F80ADE, ExecBase pointer unchanged.
- The old test binary (260756 bytes, md5 eca772db501903ff63fcdd3262624f21) has no `*_BUSY_WAIT`, no
  `AMARCHY_STRUT_INSTALLED` and no `AMARCHY_BORDERBLANK_INSTALLED` string. It predates the gate fix f42b41b (2026-11-07).

Inferred:

- The vectors are not overwritten. The CPU jumps to address 0 and executes the vector table as code: opcode 5b7a is the
  low word of the long at 0x8 (10055B7A), PC 0x0A. The exception handler address 00F80AD2 in the log line is the healthy
  ROM handler, not a damaged vector. A jump to 0 is a call through a cleared or freed pointer.
- Best source candidate: the pre-f42b41b remove path in Patina history, `amarchy/wbreset_patch.c` `wbr_patch_remove`
  (at 9e28285^ lines 147-165): it unarms the gates, waits for `busy`, then `ipatch_free`s the gates and `FreeMem(g_pub)`,
  and Amarchy exits and its code is unloaded. f42b41b names this race ("the restart Guru"). Not proven for this crash:
  no trace of who called through the patch in the 4 s after the QUIT.
- No installer step is named: the crash run had trace off, so only "4.1 s after the port went away" is known.

Proposed fix (not committed): `~/Code/Patina-wt-oldname/dist/addons/patina/install.dos` lines 41-43, remove the
`rx "ADDRESS AMARCHY 'QUIT'"` step. Keep the removal of the old startup blocks and files and ask for a reboot, so the
old program never unpatches a running system. The evidence supports this: every crash follows the QUIT by 1.7 to 4.1 s,
and the old binary cannot be changed. Not tested: the install with the old Amarchy still running (deleting its files
while it runs; check 14 "ENV:Amarchy is gone" and the port check in patina_oldname_rig.py will need a change).

Not checked: runs 12-18, the fallback itself on a rig, the caller that jumps to 0, the real A1200.

## Cause trapped, 2026-12-19 night (third agent, illegal-instruction catcher)

Verdict: CAUSE SHOWN for the trapped fault. It is not Patina code and not the old Amarchy binary. `UPTREAL:bin/sed`
(GNU sed on ixemul.library), which install.dos runs only on the old-name path to copy ENVARC:Amarchy/prefs and bar.conf
(Patina-wt-oldname, branch fix/old-name-cleanup 9ee5e50, dist/addons/patina/install.dos:124 and :134), goes about 20000
bytes deep on the shell's default 16384-byte stack and writes below it.

Method: a resident catcher on the illegal-instruction vector (oldname-crash-nc/nullcatch.s) records registers, both
stacks and the task, writes the record to the serial log and parks a user-mode faulter. Proven first with a program
that calls address 0 (record with PC 0000000A, machine alive). Then one installer case "shell" per fresh boot
(oldname-crash-nc/ncloop.sh, results ncloop.txt): runs 1-5 clean, run 6 trapped.

Facts (run 6, files in thoughts/shared/release-2026-12-12/oldname-crash-nc/):
- Faulting task 10481AA0 "Background CLI", cli_CommandName `UPTREAL:bin/sed`, user mode, stack 104992F0-1049D2F0
  (16384 bytes). PC 104985AC, A0 = 104990E0 = ixemul.library base, A6 = SysBase (hit6.nc, hit6.insp).
- 104985AC is inside ixemul.library's jump table (table 10498150-104990E0, 664 entries). 71 entries no longer
  start with 4EF9. The range 104984B0-10498640 holds stack frames instead: return addresses into sed's code
  segment (1075EA0A, 1075F222, 10762C5E; segment 10741AD0 + 2A15C) and into ixemul code (1081xxxx), and saved
  frame pointers into sed's own stack (1049BE2C, 1049BEDC). Two more entries hold the long 10770BAC (hit6.bin).
- The lowest written address is 104984B0 = 20032 bytes below the stack top, 3648 bytes below the stack's lower bound.
  The library base itself (104990E0-104992E2), between the table and the stack, is intact: a large local buffer
  that was not written spans it.
- The same 16384-byte block was the old Amarchy process's stack before the QUIT (nc-6.seg: TASK 1008BF48, same
  bounds). Amarchy's exit freed it; the script shell's next command, sed, got it. ixemul.library lay directly below.
- The fault came after the AMARCHY port went (nc-6.seg: port 0 at 40.36 s); the harness then hung on the parked sed.

Inferences:
- The overflow happens on every old-name install (sed's depth does not depend on memory layout). It crashes only
  when something vital lies below the stack, about 1 run in 10 here. Otherwise it corrupts memory silently.
- Run 10's `Illegal instruction at 0000000A` is the same fault with another trashed entry (a jump through stack
  data to 0). Not trapped: run 10 had no catcher.
- The 2-4 s delay after the QUIT is the time until the script reaches the sed lines, not a race in Amarchy.
- The "restart Guru" race of Patina f42b41b (the old binary predates it: built between 0e89197 and 9e28285, it has
  the first-generation CloseWorkBench/OpenWorkBench gates that are freed on exit) is real in that binary but was
  NOT what was trapped. No record shows a caller in the old gates.

Is the code in today's Patina: no sed call in Patina main 0df4089 (git grep on main: 0 files). The sed lines exist
only in the unmerged branch fix/old-name-cleanup. No Patina C code is involved.

Fix tested and merged the same night (section "Fix tested" below). As first proposed: oldname-crash-nc/sed-stack.patch (also S/nc/sed-stack.patch) adds
`Stack 262144` before the sed block in dist/addons/patina/install.dos. Dropping the QUIT would not fix this: sed
would still overflow, only into other memory.

Not checked:
- The patch on a rig (needs a stack high-water measurement of sed, or about 30 clean fresh-boot runs).
- sed's exact maximum depth; whether other ixemul tools of the kit overflow the default stack the same way
  (kit scripts that set a stack use 20000-65536; other callers of bin/sed were not searched beyond the kit's dist tree).
- Crash 1 (illegal at 10000072) and the JIT-off / MuForce runs: not re-run with the catcher.
- The installer way out (no QUIT, remove files, ask for a reboot): not tested, the trapped cause does not call for it.

## Fix tested, 2026-12-19 night

`Stack 262144` before the sed block, Patina 4d7f8b4, merged to local main as cc875ad. Rig 9, no fresh boot per case:
shell 16/16, upkg 16/16, held 17/17, keep 10/10. A probe run right after the line reports bounds 262144 under the
AmigaDOS Shell and under upkg's shell; keep skips the sed block, so it has no probe. The proof is the stack size against
the measured depth of 20032 bytes, not a crash count: the crash came about once in ten runs and no series of fresh boots
was run with the fix. The user's Shell keeps the larger stack after the install.
Root fix for all kit tools built without a stack cookie variable: ledger row PORTS-STACK-VAR.
