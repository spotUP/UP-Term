# patina.mk: the Patina program rules (patina split S5, thoughts/shared/patina-split-plan-v2.md).
# Shaped for the stand-alone patina repo, where this file becomes the Makefile:
#   PATINA  the tree that holds the Patina-owned files: patina/, tests/ suites, tools/probes/ and the move set
#           (tools/patina-move-set.txt) at their own paths
#   UPCORE  the tree that holds the shared UP-Term sources Patina compiles (tools/patina-upcore.txt), at the same
#           relative paths, so every #include "dir/file.h" resolves with -I$(UPCORE)
# The including Makefile may set both, plus VC, NOBREAK, KEYMAP_DEFAULT_INC, UPKGUI_SYS, MENU_ICONS_INC and
# AMHELP_INC; when one is unset this file defines its own (the toolchain block below).
BUILD ?= build
PATINA ?= $(CURDIR)
UPCORE ?= $(PATINA)/upcore
PATINA_MOVED ?= $(PATINA)
PATINA_INC := -I$(PATINA_MOVED) -I$(PATINA) -I$(UPCORE)
PATINA_NETINCLUDE ?= $(UPCORE)/third_party/roadshow-netinclude

# Toolchain: vbcc with the NDK 3.2r4 headers (installed by hand into vendor/, gitignored).
ifndef VC
ifndef VBCC_PREFIX
VBCC_PREFIX := $(shell brew --prefix vbcc 2>/dev/null || echo /opt/homebrew/opt/vbcc)
endif
VBCC_CFG ?= $(CURDIR)/$(BUILD)/vbcc-aos68k.cfg
VBCC_CFG_GEN := $(shell mkdir -p $(BUILD) && sed 's|@VBCC_PREFIX@|$(VBCC_PREFIX)|g' $(UPCORE)/tools/vbcc-aos68k.cfg.in > $(BUILD)/vbcc-aos68k.cfg.tmp && { cmp -s $(BUILD)/vbcc-aos68k.cfg.tmp $(BUILD)/vbcc-aos68k.cfg && rm $(BUILD)/vbcc-aos68k.cfg.tmp || mv $(BUILD)/vbcc-aos68k.cfg.tmp $(BUILD)/vbcc-aos68k.cfg; })
$(BUILD)/vbcc-aos68k.cfg: ;
CPU ?= 68020
NDK ?= $(PATINA)/vendor/ndk-3.2r4-Include_H
VC := vc +$(VBCC_CFG) -I$(NDK) -cpu=$(CPU) -O2 -warn=-1 -dontwarn=163,166,167,168,170,306,307,81 -warnings-as-errors
endif
NOBREAK ?= $(UPCORE)/handler/nobreak.c
ifndef KEYMAP_DEFAULT_INC
KEYMAP_DEFAULT_INC := $(BUILD)/amiga/keymap_default.inc
$(KEYMAP_DEFAULT_INC): $(UPCORE)/tools/gen_keymap_default.py $(UPCORE)/dist/keymap
	@mkdir -p $(dir $@)
	python3 $(UPCORE)/tools/gen_keymap_default.py $(UPCORE)/dist/keymap $@
endif
# libupkgui (patina-menu): a pinned upterm-ports commit (tools/upkgui.rev), unpacked and built under build/upkgui.
ifndef UPKGUI_SYS
UPTERM_ROOT ?= $(abspath $(PATINA)/..)
UPTERM_PORTS ?= $(UPTERM_ROOT)/upterm-ports
UPKGUI_REV := $(strip $(shell cat $(PATINA)/tools/upkgui.rev))
UPKGUI_HOME ?= $(PATINA)/$(BUILD)/upkgui/$(UPKGUI_REV)
UPKGUI_SYS ?= $(UPKGUI_HOME)/src/build/sysroot/UP-Term
$(UPKGUI_HOME)/.stamp:
	rm -rf $(UPKGUI_HOME)
	mkdir -p $(UPKGUI_HOME)/src
	git -C $(UPTERM_PORTS) archive $(UPKGUI_REV) | tar -x -C $(UPKGUI_HOME)/src
	$(MAKE) -C $(UPKGUI_HOME)/src UPTERM_ROOT=$(UPTERM_ROOT) upkg-ui
	touch $@
$(UPKGUI_SYS)/lib/libupkgui.a: $(UPKGUI_HOME)/.stamp
endif
# Generated headers: the including Makefile names them and owns their rules (stand-alone rules: S7).
MENU_ICONS_INC ?= $(BUILD)/amiga/menu_icons.inc
AMHELP_INC ?= $(BUILD)/amiga/amhelp.inc

# Patina: the Super-key commodity (plan 2026-10-22-patina-commodity.md, Phase C). A plain
# vbcc CLI/WBStartup program, no ixemul. Parser, loader and semaphore reader are the handler's.
# leaf_core.c calls the prefs and amconf modules; every program linking it links this set.
PATINA_LEAF_DEPS := $(UPCORE)/handler/kcmode.c $(UPCORE)/handler/slash.c $(UPCORE)/config/upconf.c $(UPCORE)/config/upconf_rows.c $(UPCORE)/config/amconf_core.c $(UPCORE)/config/amconf_keys.c $(UPCORE)/config/amconf_dos.c $(UPCORE)/prefs/prefs_core.c $(UPCORE)/prefs/settings_def.c $(UPCORE)/prefs/prefs_dos.c

# Stack high-water probe (patina/stkprobe.h), a measuring tool and off by default. `make STKPROBE=1 BUILD=build/stkprobe
# build/stkprobe/amiga/patina-index ...` links it into patina-index, patina-icons, patina-flat and AmTile with a 131072-byte
# stack and publishes <PREFIX>_STK_USED (GetEnv). Use a separate BUILD directory: make does not see the knob as a dependency.
STKPROBE_SRC :=
STKPROBE_FLAGS :=
ifeq ($(STKPROBE),1)
STKPROBE_SRC := $(PATINA)/patina/stkprobe.c $(PATINA)/patina/sentinel_dos.c
STKPROBE_FLAGS := -DAMDBG_STK
endif
PATINA_SRC := $(PATINA)/patina/menu_core.c $(PATINA)/patina/desk_confirm_dos.c $(PATINA)/patina/sentinel_dos.c $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(PATINA)/patina/note.c $(PATINA)/patina/note_core.c $(PATINA)/patina/shot.c $(PATINA)/patina/shot_core.c $(PATINA)/patina/rexx_host.c $(PATINA)/patina/taskalive.c $(PATINA)/patina/menusrv_core.c $(PATINA)/patina/termenv.c $(PATINA)/patina/uterm_dos.c $(UPCORE)/claude/util.c $(UPCORE)/handler/frontscr.c $(UPCORE)/handler/pubscr.c $(PATINA)/patina/leaf_core.c $(PATINA)/patina/leaf_pkg.c $(PATINA)/patina/wblaunch.c $(PATINA)/patina/menu_open.c $(PATINA)/patina/patina.c $(PATINA)/patina/demo.c $(PATINA)/patina/demo_core.c $(PATINA)/patina/cx.c $(PATINA)/patina/act.c $(PATINA)/patina/win.c $(PATINA)/patina/win_apply.c $(PATINA)/patina/bar_usable.c $(UPCORE)/config/win_core.c $(PATINA)/patina/tile_core.c $(PATINA_MOVED)/config/cxdesc.c $(PATINA)/patina/menu_tree.c $(UPCORE)/config/keymap.c $(UPCORE)/config/keymap_load.c $(PATINA_LEAF_DEPS) $(UPCORE)/handler/upactive.c $(UPCORE)/handler/upmru.c $(PATINA)/patina/clipwatch.c $(PATINA)/patina/clips_core.c $(UPCORE)/handler/clip.c $(UPCORE)/handler/clipfmt.c $(UPCORE)/handler/be32.c $(PATINA)/patina/index_core.c $(PATINA)/patina/pkgs_core.c $(PATINA_MOVED)/render/gthemes_core.c $(PATINA)/patina/gthemes_cur_dos.c $(PATINA)/patina/gthemes_dos.c $(UPCORE)/prefs/prefs_asl.c $(PATINA)/patina/desk_dos.c $(PATINA)/patina/win_refresh.c $(PATINA_MOVED)/render/flat_core.c $(PATINA_MOVED)/render/desk_core.c $(PATINA_MOVED)/render/gthemes_scan_dos.c $(PATINA)/patina/proclaunch.c $(PATINA)/patina/poll_timer.c $(PATINA)/patina/tick.c $(PATINA)/patina/tick_core.c $(PATINA)/patina/wbmode_core.c $(PATINA)/patina/wbmode.c $(PATINA)/patina/status_core.c $(PATINA)/patina/barconf_core.c $(PATINA)/patina/barconf_dos.c $(PATINA)/patina/themewin.c $(PATINA)/patina/bar.c $(PATINA)/patina/bar_core.c $(PATINA)/patina/menu_theme.c $(UPCORE)/render/pens_amiga.c $(UPCORE)/handler/upreq.c $(UPCORE)/handler/keymap_act.c $(PATINA)/patina/wbreset_core.c $(PATINA)/patina/wbreset.c $(PATINA)/patina/wbreset_patch.c $(PATINA)/patina/ipatch.c $(PATINA)/patina/strut_patch.c $(PATINA)/patina/inst_core.c $(PATINA)/patina/borderblank_core.c $(PATINA)/patina/help_core.c $(PATINA)/patina/borderblank_patch.c $(NOBREAK) $(PATINA)/patina/dopustb_core.c $(PATINA)/patina/dopusenv_core.c $(PATINA)/patina/dopustb_bank_core.c $(PATINA)/patina/dopustb_dos.c $(PATINA)/patina/iconfile_core.c $(PATINA)/patina/menu_font.c $(UPCORE)/render/fontpair.c
$(BUILD)/amiga/Patina: $(PATINA_SRC) $(PATINA)/patina/inst_core.h $(PATINA)/patina/win_refresh.h $(PATINA_MOVED)/render/flat_shared.h $(PATINA_MOVED)/render/flat_core.h $(PATINA)/patina/note.h $(PATINA)/patina/note_core.h $(PATINA)/patina/shot.h $(PATINA)/patina/shot_core.h $(PATINA)/patina/rexx_host.h $(PATINA)/patina/taskalive.h $(PATINA)/patina/menusrv_core.h $(PATINA)/patina/menu_open.h $(UPCORE)/config/segstack.h $(UPCORE)/config/cmdpath.h $(PATINA)/patina/clipwatch.h $(PATINA)/patina/clips_core.h $(UPCORE)/handler/clip.h $(PATINA)/patina/wblaunch.h $(PATINA)/patina/act.h $(PATINA)/patina/leaf.h $(PATINA)/patina/win.h $(PATINA)/patina/demo.h $(PATINA)/patina/demo_core.h $(PATINA)/patina/win_apply.h $(PATINA)/patina/bar_usable.h $(UPCORE)/config/win_core.h $(PATINA)/patina/tile_core.h $(UPCORE)/handler/frontscr.h $(PATINA)/patina/cx.h $(PATINA_MOVED)/config/cxdesc.h $(PATINA)/patina/menu_core.h $(UPCORE)/claude/util.h $(UPCORE)/config/keymap.h $(UPCORE)/config/keymap_load.h $(UPCORE)/handler/upactive.h $(UPCORE)/handler/keymap_act.h $(UPCORE)/config/upconf.h $(UPCORE)/config/upconf_lex.h $(KEYMAP_DEFAULT_INC) $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(UPCORE)/prefs/prefs_dos.h $(PATINA)/patina/index_core.h $(PATINA)/patina/pkgs_core.h $(PATINA_MOVED)/render/gthemes_core.h $(PATINA)/patina/gthemes_dos.h $(PATINA)/patina/desk_dos.h $(PATINA_MOVED)/render/desk_core.h $(PATINA_MOVED)/render/gthemes_scan_dos.h $(PATINA)/patina/proclaunch.h $(PATINA)/patina/poll_timer.h $(PATINA)/patina/tick.h $(PATINA)/patina/tick_core.h $(PATINA)/patina/wbmode_core.h $(PATINA)/patina/wbmode.h $(PATINA)/patina/status_core.h $(PATINA)/patina/barconf_core.h $(PATINA)/patina/barconf_dos.h $(PATINA)/patina/themewin.h $(PATINA)/patina/bar.h $(PATINA)/patina/bar_core.h $(PATINA)/patina/menu_theme.h $(UPCORE)/render/pens_amiga.h $(UPCORE)/handler/upreq.h $(PATINA)/patina/uterm_dos.h $(UPCORE)/handler/tabprog.h $(UPCORE)/handler/menu_ids.h $(UPCORE)/demo/updemo.h $(UPCORE)/shell/vsh_quote.h $(UPCORE)/config/upassign.h
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 -I$(BUILD)/amiga -I$(PATINA_NETINCLUDE) -o $@ $(PATINA_SRC)

PATINA_MENU_SRC := $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(PATINA)/patina/rexx_host.c $(PATINA)/patina/poll_timer.c $(PATINA)/patina/taskalive.c $(PATINA)/patina/menusrv_core.c $(PATINA)/patina/termenv.c $(PATINA)/patina/uterm_dos.c $(PATINA)/patina/menu_open.c $(PATINA)/patina/menu.c $(PATINA)/patina/leaf.c $(PATINA)/patina/wblaunch.c $(PATINA)/patina/leaf_core.c $(PATINA)/patina/leaf_pkg.c $(UPCORE)/handler/frontscr.c $(UPCORE)/handler/pubscr.c $(PATINA)/patina/menu_core.c $(PATINA)/patina/menu_tree.c $(PATINA)/patina/index_core.c $(PATINA)/patina/index_load.c $(PATINA)/patina/ixwatch.c $(UPCORE)/config/keymap.c $(UPCORE)/config/win_core.c $(UPCORE)/config/keymap_load.c $(UPCORE)/handler/keymap_act.c $(UPCORE)/handler/upmru.c $(UPCORE)/handler/upreq.c $(UPCORE)/handler/upactive.c $(PATINA)/patina/clips_core.c $(UPCORE)/handler/clip.c $(UPCORE)/handler/clipfmt.c $(UPCORE)/handler/be32.c $(PATINA_MOVED)/render/gthemes_core.c $(PATINA)/patina/gthemes_cur_dos.c $(PATINA)/patina/gthemes_dos.c $(PATINA)/patina/desk_dos.c $(PATINA)/patina/bar_core.c $(PATINA)/patina/win_refresh.c $(PATINA_MOVED)/render/flat_core.c $(PATINA_MOVED)/render/desk_core.c $(PATINA_MOVED)/render/gthemes_scan_dos.c $(PATINA)/patina/proclaunch.c $(PATINA)/patina/pkgs_core.c $(PATINA)/patina/pkgs_dos.c $(PATINA_LEAF_DEPS) $(UPCORE)/prefs/prefs_asl.c $(PATINA)/patina/job_core.c $(PATINA)/patina/job_dos.c $(PATINA)/patina/sentinel_dos.c $(PATINA)/patina/menu_theme.c $(PATINA)/patina/wbreset_core.c $(PATINA)/patina/wbreset.c $(PATINA)/patina/dopustb_core.c $(PATINA)/patina/dopusenv_core.c $(PATINA)/patina/dopustb_bank_core.c $(PATINA)/patina/dopustb_dos.c $(PATINA)/patina/iconfile_core.c $(PATINA)/patina/menu_font.c $(UPCORE)/render/fontpair.c
.PHONY: patina-menu
patina-menu: $(BUILD)/amiga/patina-menu
$(BUILD)/amiga/patina-menu: $(PATINA_MENU_SRC) $(PATINA)/patina/iconpen_dos.h $(PATINA_MOVED)/render/iconpen_core.h $(PATINA)/patina/win_refresh.h $(PATINA_MOVED)/render/flat_shared.h $(PATINA_MOVED)/render/flat_core.h $(PATINA)/patina/rexx_host.h $(PATINA)/patina/taskalive.h $(PATINA)/patina/menusrv_core.h $(PATINA)/patina/menu_open.h $(PATINA)/patina/termenv.h $(UPCORE)/handler/frontscr.h $(PATINA)/patina/clips_core.h $(PATINA)/patina/menu_core.h $(PATINA)/patina/index_core.h $(PATINA)/patina/ixwatch.h $(PATINA)/patina/leaf.h $(PATINA)/patina/wblaunch.h $(UPCORE)/config/keymap.h $(UPCORE)/config/keymap_load.h $(UPCORE)/config/upconf.h $(UPCORE)/handler/keymap_act.h $(UPCORE)/handler/upreq.h $(UPCORE)/handler/upactive.h $(KEYMAP_DEFAULT_INC) $(UPKGUI_SYS)/lib/libupkgui.a $(PATINA_MOVED)/render/gthemes_core.h $(PATINA)/patina/gthemes_dos.h $(PATINA)/patina/desk_dos.h $(PATINA_MOVED)/render/desk_core.h $(PATINA_MOVED)/render/gthemes_scan_dos.h $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(UPCORE)/prefs/prefs_dos.h $(PATINA)/patina/proclaunch.h $(UPCORE)/config/cmdpath.h $(PATINA)/patina/pkgs_core.h $(PATINA)/patina/pkgs_dos.h $(PATINA)/patina/job_core.h $(PATINA)/patina/job_dos.h $(PATINA)/patina/sentinel_dos.h $(PATINA)/patina/menu_theme.h $(PATINA)/patina/uterm_dos.h $(UPCORE)/handler/tabprog.h $(UPCORE)/handler/menu_ids.h $(UPCORE)/demo/updemo.h $(UPCORE)/shell/vsh_quote.h $(UPCORE)/config/upassign.h
	@mkdir -p $(BUILD)/amiga
	$(UPTERM_PORTS)/tools/m68k-cc $(PATINA_INC) -m68020 -O2 -Wall -I$(BUILD)/amiga -I$(UPKGUI_SYS)/include -I$(UPKGUI_SYS)/include/ncursesw -o $@ $(PATINA_MENU_SRC) $(UPKGUI_SYS)/lib/libupkgui.a $(UPKGUI_SYS)/lib/libncursesw.a $(UPKGUI_SYS)/lib/libixcompat.a

# jobprobe: RJ.1 proof of patina/job_dos.c on the rig (tools/probes/jobrun/jobprobe.c)
$(BUILD)/amiga/jobprobe: $(PATINA)/tools/probes/jobrun/jobprobe.c $(PATINA)/patina/taskalive.c $(PATINA)/patina/job_core.c $(PATINA)/patina/job_dos.c $(PATINA)/patina/sentinel_dos.c $(PATINA)/patina/leaf_core.c $(PATINA_MOVED)/render/gthemes_core.c $(PATINA)/patina/proclaunch.c $(PATINA_LEAF_DEPS) $(PATINA)/patina/job_core.h $(PATINA)/patina/job_dos.h $(PATINA)/patina/sentinel_dos.h $(PATINA)/patina/proclaunch.h $(PATINA)/patina/taskalive.h $(UPCORE)/handler/tabprog.h $(UPCORE)/handler/menu_ids.h $(UPCORE)/demo/updemo.h $(UPCORE)/shell/vsh_quote.h
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 -I$(BUILD)/amiga -o $@ $(PATINA)/tools/probes/jobrun/jobprobe.c $(PATINA)/patina/taskalive.c $(PATINA)/patina/job_core.c $(PATINA)/patina/job_dos.c $(PATINA)/patina/sentinel_dos.c $(PATINA)/patina/leaf_core.c $(PATINA_MOVED)/render/gthemes_core.c $(PATINA)/patina/proclaunch.c $(PATINA_LEAF_DEPS)

# patina-gui: the drawn menu and key viewer (plan 2026-10-23-patina-drawn-menu.md, G5). A plain vbcc
# Intuition program, no ixemul, same command line as patina-menu.
PATINA_GUI_SRC := $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(PATINA)/patina/rexx_host.c $(PATINA)/patina/poll_timer.c $(PATINA)/patina/taskalive.c $(PATINA)/patina/menusrv_core.c $(PATINA)/patina/termenv.c $(PATINA)/patina/uterm_dos.c $(PATINA)/patina/menu_open.c $(PATINA)/patina/gui.c $(PATINA)/patina/menu_fontspec_core.c $(PATINA)/patina/iclabel_core.c $(PATINA)/patina/icon_core.c $(PATINA)/patina/icon_gfx.c $(PATINA)/patina/leaf.c $(PATINA)/patina/wblaunch.c $(PATINA)/patina/leaf_core.c $(PATINA_MOVED)/config/cxdesc.c $(PATINA)/patina/leaf_pkg.c $(PATINA)/patina/menu_core.c $(PATINA)/patina/menu_tree.c $(PATINA)/patina/index_core.c $(PATINA)/patina/index_load.c $(PATINA)/patina/ixwatch.c $(PATINA)/patina/menu_geom.c $(PATINA)/patina/menu_icon.c $(PATINA)/patina/menu_font.c $(PATINA)/patina/menu_theme.c $(UPCORE)/render/emoji.c $(UPCORE)/render/fontpair.c $(UPCORE)/render/unifont.c $(UPCORE)/render/pens_amiga.c $(UPCORE)/handler/frontscr.c $(UPCORE)/handler/pubscr.c $(UPCORE)/config/keymap.c $(UPCORE)/config/win_core.c $(UPCORE)/config/keymap_load.c $(UPCORE)/handler/keymap_act.c $(UPCORE)/handler/upmru.c $(UPCORE)/handler/upreq.c $(UPCORE)/handler/upactive.c $(PATINA)/patina/clips_core.c $(UPCORE)/handler/clip.c $(UPCORE)/handler/clipfmt.c $(UPCORE)/handler/be32.c $(PATINA_LEAF_DEPS) $(PATINA_MOVED)/render/gthemes_core.c $(PATINA)/patina/gthemes_cur_dos.c $(PATINA)/patina/gthemes_dos.c $(PATINA)/patina/desk_dos.c $(PATINA)/patina/bar_core.c $(PATINA)/patina/win_refresh.c $(PATINA_MOVED)/render/flat_core.c $(PATINA_MOVED)/render/desk_core.c $(PATINA_MOVED)/render/gthemes_scan_dos.c $(PATINA)/patina/proclaunch.c $(PATINA)/patina/pkgs_core.c $(PATINA)/patina/pkgs_dos.c $(PATINA)/patina/menu_text.c $(PATINA)/patina/menu_text_core.c $(PATINA)/patina/richaa_core.c $(PATINA)/patina/roundaa_core.c $(PATINA)/patina/flat_glyph.c $(UPCORE)/render/aa_ink.c $(UPCORE)/render/ttf.c $(UPCORE)/render/otag.c $(UPCORE)/render/outline.c $(UPCORE)/prefs/prefs_asl.c $(PATINA)/patina/job_core.c $(PATINA)/patina/job_dos.c $(PATINA)/patina/sentinel_dos.c $(PATINA)/patina/wbreset_core.c $(PATINA)/patina/wbreset.c $(PATINA)/patina/help_core.c $(PATINA)/patina/themeprev_core.c $(NOBREAK) $(PATINA)/patina/dopustb_core.c $(PATINA)/patina/dopusenv_core.c $(PATINA)/patina/dopustb_bank_core.c $(PATINA)/patina/dopustb_dos.c $(PATINA)/patina/iconfile_core.c
.PHONY: patina-gui
patina-gui: $(BUILD)/amiga/patina-gui
$(BUILD)/amiga/patina-gui: $(PATINA_GUI_SRC) $(PATINA)/patina/iconpen_dos.h $(PATINA_MOVED)/render/iconpen_core.h $(PATINA)/patina/win_refresh.h $(PATINA_MOVED)/render/flat_shared.h $(PATINA_MOVED)/render/flat_core.h $(PATINA)/patina/rexx_host.h $(PATINA)/patina/taskalive.h $(PATINA)/patina/menusrv_core.h $(PATINA)/patina/menu_open.h $(PATINA)/patina/clips_core.h $(PATINA)/patina/menu_core.h $(PATINA)/patina/index_core.h $(PATINA)/patina/ixwatch.h $(PATINA)/patina/icon_core.h $(PATINA)/patina/icon_gfx.h $(PATINA)/patina/wblaunch.h $(PATINA)/patina/menu_geom.h $(PATINA)/patina/menu_icon.h $(PATINA)/patina/menu_font.h $(UPCORE)/render/emoji.h $(UPCORE)/render/fontpair.h $(UPCORE)/render/unifont.h $(MENU_ICONS_INC) $(PATINA)/patina/menu_theme.h $(PATINA)/patina/leaf.h $(PATINA_MOVED)/config/cxdesc.h $(UPCORE)/render/pens_amiga.h $(UPCORE)/handler/frontscr.h $(UPCORE)/config/keymap.h $(UPCORE)/config/keymap_load.h $(UPCORE)/config/upconf.h $(UPCORE)/handler/keymap_act.h $(UPCORE)/handler/upreq.h $(UPCORE)/handler/upactive.h $(UPCORE)/prefs/prefs_core.h $(KEYMAP_DEFAULT_INC) $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(UPCORE)/prefs/prefs_dos.h $(PATINA_MOVED)/render/gthemes_core.h $(PATINA)/patina/gthemes_dos.h $(PATINA)/patina/desk_dos.h $(PATINA_MOVED)/render/desk_core.h $(PATINA_MOVED)/render/gthemes_scan_dos.h $(PATINA)/patina/menu_text.h $(PATINA)/patina/menu_text_core.h $(PATINA)/patina/iclabel_core.h $(UPCORE)/render/aa_ink.h $(UPCORE)/render/aa_ink_rule.h $(UPCORE)/render/pen_match.h $(UPCORE)/render/ttf.h $(UPCORE)/render/otag.h $(UPCORE)/render/outline.h $(PATINA)/patina/proclaunch.h $(PATINA)/patina/pkgs_core.h $(PATINA)/patina/pkgs_dos.h $(PATINA)/patina/job_core.h $(PATINA)/patina/job_dos.h $(PATINA)/patina/sentinel_dos.h $(PATINA)/patina/help_core.h $(AMHELP_INC) $(PATINA)/patina/themeprev_core.h $(PATINA)/patina/uterm_dos.h $(UPCORE)/handler/tabprog.h $(UPCORE)/handler/menu_ids.h $(UPCORE)/demo/updemo.h $(UPCORE)/shell/vsh_quote.h $(UPCORE)/config/upassign.h
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 -I$(BUILD)/amiga -o $@ $(PATINA_GUI_SRC)

# patina-index: the app index scanner (plan 2026-10-23-patina-app-index.md, X2). A plain vbcc DOS program,
# no ixemul; it writes ENVARC:Patina/apps, which Patina reads (it never scans itself).
PATINA_INDEX_SRC := $(PATINA)/patina/taskalive.c $(PATINA)/patina/index.c $(UPCORE)/install/hardvol.c $(PATINA)/patina/index_core.c $(PATINA)/patina/pkgs_core.c $(PATINA)/patina/ixwatch.c $(PATINA)/patina/menu_tree.c $(UPCORE)/config/upconf.c $(UPCORE)/config/upconf_rows.c $(UPCORE)/config/amconf_core.c $(UPCORE)/config/amconf_keys.c $(UPCORE)/config/amconf_dos.c $(UPCORE)/prefs/prefs_core.c $(UPCORE)/prefs/settings_def.c $(UPCORE)/prefs/prefs_dos.c $(UPCORE)/handler/kcmode.c $(UPCORE)/handler/slash.c $(PATINA_MOVED)/render/gthemes_core.c
.PHONY: patina-index
patina-index: $(BUILD)/amiga/patina-index
$(BUILD)/amiga/patina-index: $(PATINA_INDEX_SRC) $(PATINA)/patina/stkprobe.h $(PATINA)/patina/stkprobe.c $(PATINA)/patina/taskalive.h $(PATINA)/patina/index_core.h $(PATINA)/patina/pkgs_core.h $(PATINA)/patina/ixwatch.h $(PATINA)/patina/menu_core.h $(UPCORE)/config/upconf.h $(UPCORE)/tty/qmark.h $(UPCORE)/install/hardvol.h $(UPCORE)/install/fssm.h $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(UPCORE)/prefs/prefs_dos.h $(PATINA_MOVED)/render/gthemes_core.h
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 $(STKPROBE_FLAGS) -o $@ $(PATINA_INDEX_SRC) $(STKPROBE_SRC)

# patina-flat: the resident flat-UI program (plan 2026-10-29-patina-flat-ui-patch.md FLAT-C0). A plain vbcc DOS program,
# no ixemul; it keeps the public state block "Patina.Flat" that Patina writes. flat_core.c is host-tested.
.PHONY: patina-flat
patina-flat: $(BUILD)/amiga/patina-flat
$(BUILD)/amiga/patina-flat: $(UPCORE)/device/romspan.h $(PATINA)/patina/stkprobe.h $(PATINA_MOVED)/render/flat_shared.h $(PATINA)/patina/flat.c $(NOBREAK) $(PATINA)/patina/iclabel_core.c $(PATINA)/patina/iclabel_core.h $(UPCORE)/render/aa_ink.h $(UPCORE)/render/aa_ink_rule.h $(PATINA)/patina/menu_font.c $(PATINA)/patina/menu_font.h $(UPCORE)/render/fontpair.c $(UPCORE)/render/fontpair.h $(PATINA)/patina/flat_rf.s $(PATINA)/patina/flat_mn.s $(PATINA)/patina/flat_cg.s $(PATINA)/patina/flat_mui.s $(PATINA)/patina/flat_tx.s $(PATINA)/patina/flat_dg.s $(PATINA)/patina/flat_stk.s $(PATINA)/patina/flat_glyph.c $(PATINA_MOVED)/render/flat_glyph.h $(PATINA)/patina/roundaa_core.c $(PATINA)/patina/roundaa_core.h $(UPCORE)/render/emoji.c $(UPCORE)/render/emoji.h $(UPCORE)/render/unifont.c $(UPCORE)/render/unifont.h $(UPCORE)/render/pen_match.h $(PATINA_MOVED)/render/flat_core.c $(PATINA_MOVED)/render/desk_core.c $(PATINA_MOVED)/render/desk_core.h $(PATINA_MOVED)/render/gthemes_core.c $(PATINA)/patina/gthemes_cur_dos.c $(PATINA)/patina/gthemes_dos.h $(PATINA_MOVED)/render/gthemes_core.h $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA_MOVED)/render/iconpen_core.h $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(PATINA)/patina/flat_role_core.h $(PATINA)/patina/iconpen_dos.h $(UPCORE)/handler/pubscr.c $(UPCORE)/handler/pubscr.h $(UPCORE)/handler/be32.c $(UPCORE)/handler/be32.h $(PATINA)/patina/taskalive.c $(PATINA)/patina/win_refresh.c $(PATINA)/patina/win_refresh.h $(PATINA_MOVED)/render/flat_core.h $(PATINA)/patina/taskalive.h $(UPCORE)/tty/qmark.h $(UPCORE)/config/upassign.h $(PATINA)/patina/poll_timer.c $(PATINA)/patina/poll_timer.h $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(PATINA_LEAF_DEPS)
	@mkdir -p $(BUILD)/amiga
	@mkdir -p $(BUILD)/amiga/obj
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_rf.o $(PATINA)/patina/flat_rf.s
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_mn.o $(PATINA)/patina/flat_mn.s
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_cg.o $(PATINA)/patina/flat_cg.s
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_mui.o $(PATINA)/patina/flat_mui.s
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_tx.o $(PATINA)/patina/flat_tx.s
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_dg.o $(PATINA)/patina/flat_dg.s
	vasmm68k_mot -quiet -Fhunk -o $(BUILD)/amiga/obj/flat_stk.o $(PATINA)/patina/flat_stk.s
	$(VC) $(PATINA_INC) -dontwarn=153,65 $(STKPROBE_FLAGS) -o $@ $(PATINA)/patina/flat.c $(STKPROBE_SRC) $(NOBREAK) $(BUILD)/amiga/obj/flat_rf.o $(BUILD)/amiga/obj/flat_mn.o $(BUILD)/amiga/obj/flat_cg.o $(BUILD)/amiga/obj/flat_mui.o $(BUILD)/amiga/obj/flat_tx.o $(BUILD)/amiga/obj/flat_dg.o $(BUILD)/amiga/obj/flat_stk.o $(PATINA)/patina/flat_glyph.c $(PATINA)/patina/roundaa_core.c $(PATINA)/patina/iclabel_core.c $(UPCORE)/render/emoji.c $(UPCORE)/render/unifont.c $(PATINA)/patina/menu_font.c $(UPCORE)/render/fontpair.c $(PATINA_MOVED)/render/flat_core.c $(PATINA_MOVED)/render/desk_core.c $(PATINA)/patina/gthemes_cur_dos.c $(PATINA_MOVED)/render/gthemes_core.c $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(UPCORE)/handler/pubscr.c $(UPCORE)/handler/be32.c $(PATINA)/patina/taskalive.c $(PATINA)/patina/win_refresh.c $(PATINA)/patina/poll_timer.c $(PATINA_LEAF_DEPS)

# patina-icons: filled icons on the Workbench default icons, APPLY and RESTORE (plan 2026-10-31-patina-lucide-icons.md L8, L9).
# A plain vbcc DOS program; every decision is patina/iconapply_core.c (host suite iconapply).
.PHONY: patina-icons

patina-icons: $(BUILD)/amiga/patina-icons
$(BUILD)/amiga/patina-icons: $(PATINA)/patina/icons.c $(PATINA)/patina/stkprobe.h $(PATINA)/patina/iconapply_core.c $(PATINA)/patina/iconapply_core.h $(PATINA)/patina/iconfile_core.c $(PATINA)/patina/iconfile_core.h $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA_MOVED)/render/iconpen_core.h $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(PATINA)/patina/flat_role_core.h $(PATINA)/patina/iconpen_dos.h $(UPCORE)/handler/pubscr.c $(UPCORE)/handler/pubscr.h $(PATINA_MOVED)/render/gthemes_core.c $(PATINA_MOVED)/render/gthemes_core.h $(PATINA_MOVED)/render/desk_core.c $(PATINA_MOVED)/render/desk_core.h $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(UPCORE)/handler/be32.c $(UPCORE)/handler/be32.h $(UPCORE)/tty/qmark.h $(PATINA_LEAF_DEPS)
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 $(STKPROBE_FLAGS) -o $@ $(NOBREAK) $(STKPROBE_SRC) $(PATINA)/patina/icons.c $(PATINA)/patina/iconfile_core.c $(PATINA)/patina/iconapply_core.c $(PATINA_MOVED)/render/iconpen_core.c $(UPCORE)/handler/pubscr_core.c $(PATINA)/patina/iconpen_dos.c $(PATINA)/patina/flat_role_core.c $(UPCORE)/handler/pubscr.c $(PATINA_MOVED)/render/gthemes_core.c $(PATINA_MOVED)/render/desk_core.c $(UPCORE)/handler/be32.c $(PATINA_LEAF_DEPS)

# FLAT-C3: vbcc's assembly of the dispatcher objects, checked by tests/test_flat_budget.py (entry frames <= 64 bytes, no libc call)
FLAT_ASM_DIR := $(BUILD)/amiga/flat_asm
.PHONY: flat-budget
# S62-FLAT-RF-TX-BUDGET: the RectFill and Text hooks (flat_rf_c, flat_tx_c) reach iclabel_core (the label shades) and
# render/emoji.c (ce_mix, the corner antialias blend), so their assembly is checked too.
FLAT_BUDGET_ASM := $(FLAT_ASM_DIR)/flat.s $(FLAT_ASM_DIR)/flat_glyph.s $(FLAT_ASM_DIR)/flat_core.s $(FLAT_ASM_DIR)/roundaa_core.s \
	$(FLAT_ASM_DIR)/iclabel_core.s $(FLAT_ASM_DIR)/emoji.s $(FLAT_ASM_DIR)/pubscr.s $(FLAT_ASM_DIR)/pubscr_core.s \
	$(FLAT_ASM_DIR)/gthemes_core.s
# FLAT-EXCLUDE-BUDGET: scr_themed (c8_skip, gs_ring) matches the exclude patterns with gt_screen_match, so its frame counts too.
# S74-TIME-ROW: cg_feed (under flat_cg_c) locks the default public screen through handler/pubscr.c, so its frames count too.
flat-budget: $(FLAT_BUDGET_ASM)
	python3 $(PATINA)/tests/test_flat_budget.py $(FLAT_BUDGET_ASM)
$(FLAT_ASM_DIR)/%.s: $(PATINA)/patina/%.c $(PATINA_MOVED)/render/flat_core.h $(PATINA_MOVED)/render/flat_glyph.h $(PATINA)/patina/roundaa_core.h $(PATINA)/patina/iclabel_core.h
	@mkdir -p $(FLAT_ASM_DIR)
	$(VC) $(PATINA_INC) -dontwarn=153,65 -S -o $@ $<
$(FLAT_ASM_DIR)/pubscr.s $(FLAT_ASM_DIR)/pubscr_core.s: $(FLAT_ASM_DIR)/%.s: $(UPCORE)/handler/%.c $(UPCORE)/handler/pubscr.h $(UPCORE)/handler/pubscr_core.h
	@mkdir -p $(FLAT_ASM_DIR)
	$(VC) $(PATINA_INC) -dontwarn=153,65 -S -o $@ $<
$(FLAT_ASM_DIR)/emoji.s: $(UPCORE)/render/emoji.c $(UPCORE)/render/emoji.h
	@mkdir -p $(FLAT_ASM_DIR)
	$(VC) $(PATINA_INC) -dontwarn=153,65 -S -o $@ $<
$(FLAT_ASM_DIR)/flat_core.s: $(PATINA_MOVED)/render/flat_core.c $(PATINA_MOVED)/render/flat_core.h
	@mkdir -p $(FLAT_ASM_DIR)
	$(VC) $(PATINA_INC) -dontwarn=153,65 -S -o $@ $<
$(FLAT_ASM_DIR)/gthemes_core.s: $(PATINA_MOVED)/render/gthemes_core.c $(PATINA_MOVED)/render/gthemes_core.h
	@mkdir -p $(FLAT_ASM_DIR)
	$(VC) $(PATINA_INC) -dontwarn=153,65 -S -o $@ $<

# amnotify: the notice CLI (plan 2026-10-29-patina-p4-capture-notify-power.md R4.10). A plain vbcc DOS program; it sends
# NOTIFY lines to PATINA.NOTIFY and shares note_core.c (its argument parse) with Patina.
.PHONY: amnotify
amnotify: $(BUILD)/amiga/amnotify
$(BUILD)/amiga/amnotify: $(PATINA)/patina/amnotify.c $(PATINA)/patina/note_core.c $(PATINA)/patina/rexx_host.c $(PATINA)/patina/poll_timer.c $(PATINA)/patina/note.h $(PATINA)/patina/note_core.h $(PATINA)/patina/rexx_host.h $(UPCORE)/tty/qmark.h
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 -o $@ $(PATINA)/patina/amnotify.c $(PATINA)/patina/note_core.c $(PATINA)/patina/rexx_host.c $(PATINA)/patina/poll_timer.c


# AmTile: the autotiling commodity (plan 2026-10-28-patina-autotile.md, phase 2). A plain vbcc program like Patina;
# tile_core.c is its pure part, win_apply.c the OS calls it shares with win.c.
AMTILE_SRC := $(UPCORE)/handler/frontscr.c $(UPCORE)/handler/pubscr.c $(UPCORE)/handler/pubscr_core.c $(PATINA)/patina/poll_timer.c $(PATINA)/patina/tile.c $(PATINA)/patina/tile_core.c $(UPCORE)/config/win_core.c $(PATINA)/patina/win_apply.c $(PATINA)/patina/win_refresh.c $(PATINA)/patina/bar_usable.c $(PATINA)/patina/rexx_host.c $(PATINA_LEAF_DEPS)
.PHONY: AmTile
AmTile: $(BUILD)/amiga/AmTile
$(BUILD)/amiga/AmTile: $(AMTILE_SRC) $(PATINA)/patina/stkprobe.h $(UPCORE)/tty/qmark.h $(PATINA)/patina/win_refresh.h $(PATINA)/patina/poll_timer.h $(PATINA)/patina/rexx_host.h $(PATINA)/patina/tile_core.h $(UPCORE)/config/win_core.h $(PATINA)/patina/win_apply.h $(PATINA)/patina/bar_usable.h $(PATINA)/patina/bar_core.h $(UPCORE)/config/amconf_core.h $(UPCORE)/config/amconf_dos.h $(UPCORE)/prefs/prefs_dos.h
	@mkdir -p $(BUILD)/amiga
	$(VC) $(PATINA_INC) -dontwarn=153,65 $(STKPROBE_FLAGS) -o $@ $(AMTILE_SRC) $(STKPROBE_SRC)
