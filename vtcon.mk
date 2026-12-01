# vtcon.mk -- what a program built from vtcon's sources needs of vtcon: the paths of the sibling checkouts, the
# vbcc toolchain, the git stamp, the generated headers and the list of vtcon files Patina links.
# vtcon's Makefile includes it, and after the repo split so does Patina's (with VTCON=<vtcon checkout>;
# plan thoughts/shared/plans/2026-11-24-split-patina-repo.md, S3). Every vtcon path in here is below $(VTCON).
# Needs BUILD set before the include.
# Its rules must not become the includer's default goal: the goal is kept here and handed back at the end.
VTCON_MK_GOAL := $(.DEFAULT_GOAL)
VTCON ?= $(CURDIR)

# the generated version header; named here because the host rules above its own rule list it as a prerequisite
UPTERM_VERSION_H := $(BUILD)/amiga/upterm_version.h

# The workspace directory that holds vtcon and the other UP-Term repos side by
# side (see the upterm meta-repo); every sibling default below hangs off it.
# tools/rig/paths.py reads the same variable, with the same default.
# A git worktree sits inside the main checkout (.claude/worktrees/x), so the workspace is the main checkout's parent,
# and vendor/ (gitignored) is the main checkout's when the worktree has none: both asked of tools/rig/paths.py.
VENDOR := $(shell python3 -I $(VTCON)/tools/rig/paths.py vendor)
UPTERM_ROOT ?= $(abspath $(shell python3 -I $(VTCON)/tools/rig/paths.py main-checkout)/..)
# the upterm-ports checkout (a worktree works too); every upterm-ports path uses it
# default: the kit-main worktree (the stale main checkout lacks git_SUMMARY); dist-check-ports refuses a checkout without it
UPTERM_PORTS ?= $(if $(wildcard $(UPTERM_ROOT)/upterm-ports/.claude/worktrees/kit-main),$(UPTERM_ROOT)/upterm-ports/.claude/worktrees/kit-main,$(UPTERM_ROOT)/upterm-ports)
MAIN_CHECKOUT := $(shell python3 -I $(VTCON)/tools/rig/paths.py main-checkout)

# --- Amiga (vbcc, NDK 3.2; the same setup as DCTelnet) -----------------------
# vbcc's install prefix: tools/vbcc-aos68k.cfg.in names it, so the cfg vc reads
# is generated into build/ (rewritten only when its content changes).
ifndef VBCC_PREFIX
VBCC_PREFIX := $(shell brew --prefix vbcc 2>/dev/null || echo /opt/homebrew/opt/vbcc)
endif
VBCC_CFG ?= $(CURDIR)/$(BUILD)/vbcc-aos68k.cfg
VBCC_CFG_GEN := $(shell mkdir -p $(BUILD) && sed 's|@VBCC_PREFIX@|$(VBCC_PREFIX)|g' $(VTCON)/tools/vbcc-aos68k.cfg.in > $(BUILD)/vbcc-aos68k.cfg.tmp && { cmp -s $(BUILD)/vbcc-aos68k.cfg.tmp $(BUILD)/vbcc-aos68k.cfg && rm $(BUILD)/vbcc-aos68k.cfg.tmp || mv $(BUILD)/vbcc-aos68k.cfg.tmp $(BUILD)/vbcc-aos68k.cfg; })
# written by the line above; the empty rule lets `make build/vbcc-aos68k.cfg` ask for it
$(BUILD)/vbcc-aos68k.cfg: ;
CPU      ?= 68020
# The AmigaOS 3.2 SDK headers. vendor/ is gitignored (4.1 MB of third-party
# headers), so unpack NDK3.2R4 there once, or point this at your own copy:
#   make amiga VTCON_NDK=<path>/Include_H
VTCON_NDK ?= $(VENDOR)/ndk-3.2r4-Include_H
VC       := vc +$(VBCC_CFG) -I$(VTCON_NDK) -I$(PATINA_MOVED) -I$(CURDIR) -cpu=$(CPU) -O2 -warn=-1 -dontwarn=163,166,167,168,170,306,307,81 -warnings-as-errors
# Roadshow's bsdsocket headers (NDK3.2R4 SANA+RoadshowTCP-IP/netinclude), in the tree and freely distributable;
# C:Claude, C:uptelnet and Patina compile against them (see the C:Claude block of the Makefile)
VTCON_NETINCLUDE ?= $(VTCON)/third_party/roadshow-netinclude

GITREV  := $(shell git rev-parse --short HEAD 2>/dev/null)$(shell git diff --quiet 2>/dev/null || echo -dirty)
# The base's version and the build day in the $VER of every base program (C:UPTerm, vtcon-handler,
# pty-handler, vsh, hl, mdv, icat, sz, rz, uptelnet, upgetty, UPConsole, UPDemo), so "Version UPTerm" says the base it
# came with: the version from dist/packages.txt (the one tools/mkkit.py writes into UP-Term.version), the
# day as mkkit.py writes it. C:Claude ships in the up-claude add-on and says that row's version
# (UPCLAUDE_VERSION). The header is rewritten only when it changes, so the programs rebuild when a
# version or the day moves, not on every make.
# Written while the Makefile is read, not by a FORCE rule: `-q` runs no recipe, so a FORCE header counted as remade
# and every program including it was stale on every query (rig.py ensure_built rebuilt 17 programs on every start,
# S92-STALE-STAGE2). The mtime moves only when the text does, so a build and a query agree.
UPTERM_VERSION_WRITE := $(shell mkdir -p $(dir $(UPTERM_VERSION_H)) && printf '\#define UPTERM_VERSION "%s"\n\#define UPTERM_DATE "%s"\n\#define UPCLAUDE_VERSION "%s"\n' "$$(python3 $(VTCON)/tools/pkgs.py get base version)" "$$(date +%d.%m.%y)" "$$(python3 $(VTCON)/tools/pkgs.py get claude version)" > $(UPTERM_VERSION_H).new && if cmp -s $(UPTERM_VERSION_H).new $(UPTERM_VERSION_H); then rm $(UPTERM_VERSION_H).new; else mv $(UPTERM_VERSION_H).new $(UPTERM_VERSION_H); fi)


# shortcut: Flat page hidden for Patina v1.1 (owner 2026-12-01), unhide when the flat look is finished.
# The dist goals build the release form (UP_FLAT_RELEASE, prefs/prefs_ui.h: flat look off, Flat page hidden); every other
# goal builds the dev form (both on). UP_FLAT_H records the form, rewritten only when it changes (the version header
# pattern above), so the programs that compile prefs/settings_def.c rebuild when the form switches.
# A dist make exports UP_FLAT_RELEASE=1, so its recursive $(MAKE) calls (dist-base, dist-dopus, dist-boot) keep the
# release form instead of rewriting UP_FLAT_H to the dev form mid-cut. dist-full and dist-boot pack no prefs program:
# dist-full repacks build/up-term.lha from `make dist` (dist-base depends on amiga), dist-boot builds only tcpprobe.
UP_FLAT_RELEASE ?= $(if $(filter dist%,$(MAKECMDGOALS)),1,0)
UP_FLAT_H := $(BUILD)/amiga/up_flat.h
UP_FLAT_WRITE := $(shell mkdir -p $(dir $(UP_FLAT_H)) && printf '\#define UP_FLAT_FORM %s\n' $(UP_FLAT_RELEASE) > $(UP_FLAT_H).new && if cmp -s $(UP_FLAT_H).new $(UP_FLAT_H); then rm $(UP_FLAT_H).new; else mv $(UP_FLAT_H).new $(UP_FLAT_H); fi)
ifeq ($(UP_FLAT_RELEASE),1)
VC += -DUP_FLAT_RELEASE
export UP_FLAT_RELEASE
endif

KEYMAP_DEFAULT_INC := $(BUILD)/amiga/keymap_default.inc
# the shipped keymap, compiled into the handler (the table when no keymap file exists)
$(KEYMAP_DEFAULT_INC): $(VTCON)/tools/gen_keymap_default.py $(VTCON)/dist/keymap
	@mkdir -p $(dir $@)
	python3 $(VTCON)/tools/gen_keymap_default.py $(VTCON)/dist/keymap $@

# the empty _chkabort the programs that handle Ctrl-C in their own Wait link (CHKABORT_PROGRAMS in the Makefile)
NOBREAK := $(VTCON)/handler/nobreak.c

# an empty value lets the includer's next target be the default, as if this file had no rules
.DEFAULT_GOAL := $(VTCON_MK_GOAL)
