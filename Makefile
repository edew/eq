# eq top-level Makefile.
#
# Builds the Linux targets of NetQuake (WinQuake/) and QuakeWorld (QW/) as
# 32-bit i386 binaries, which the hand-written x86 assembly requires.
#
#   make            debug build into build/
#   make RELEASE=1  optimised build into build/

CC      ?= gcc
ARCHFLAGS := -m32
LDFLAGS   := -no-pie
BUILD   := build

COMMON_CFLAGS := $(ARCHFLAGS) -Dstricmp=strcasecmp -fcommon -fno-strict-aliasing \
	-std=gnu89 -w
ifdef RELEASE
COMMON_CFLAGS += -O2 -g
else
COMMON_CFLAGS += -O0 -g
endif

LDLIBS_BASE := -lm
LDLIBS_GLX  := -lGL -lX11 -lXext -ldl

TARGETS := $(BUILD)/glquake.glx $(BUILD)/qwsv $(BUILD)/glqwcl.glx

all: $(TARGETS)

clean:
	rm -rf $(BUILD)

.PHONY: all clean

###########################################################################
# NetQuake (WinQuake/)
###########################################################################

NQ := WinQuake

NQ_GL := cl_demo cl_input cl_main cl_parse cl_tent chase cmd common console \
	crc cvar host host_cmd keys menu mathlib net_dgrm net_loop net_main \
	net_vcr net_udp net_bsd pr_cmds pr_edict pr_exec r_part sbar sv_main \
	sv_phys sv_move sv_user zone view wad world cd_linux sys_linux snd_dma \
	snd_mem snd_mix snd_linux gl_draw gl_mesh gl_model gl_refrag gl_rlight \
	gl_rmain gl_rmisc gl_rsurf gl_screen gl_test gl_warp gl_vidlinuxglx
NQ_GL_ASM := math worlda snd_mixa sys_dosa

NQ_GL_OBJS := $(patsubst %,$(BUILD)/nq-gl/%.o,$(NQ_GL) $(NQ_GL_ASM))

$(BUILD)/nq-gl/%.o: $(NQ)/%.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -c $< -o $@
$(BUILD)/nq-gl/%.o: $(NQ)/%.s
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -DELF -x assembler-with-cpp -c $< -o $@

$(BUILD)/glquake.glx: $(NQ_GL_OBJS)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_GLX) $(LDLIBS_BASE)

###########################################################################
# QuakeWorld (QW/)
###########################################################################

QWC := QW/client
QWS := QW/server

QWSV_SV := pr_cmds pr_edict pr_exec sv_init sv_main sv_nchan sv_ents sv_send \
	sv_move sv_phys sv_user sv_ccmds world sys_unix model
QWSV_CL := cmd common crc cvar mathlib md4 zone pmove pmovetst net_chan net_udp

QWCL_GL := cl_demo cl_ents cl_input cl_main cl_parse cl_pred cl_tent cl_cam \
	cmd common console crc cvar keys mathlib md4 menu net_chan net_udp \
	pmove pmovetst r_part sbar skin snd_dma snd_mem snd_mix view wad zone \
	cd_linux sys_linux snd_linux gl_draw gl_mesh gl_model gl_ngraph \
	gl_refrag gl_rlight gl_rmain gl_rmisc gl_rsurf gl_screen gl_warp \
	gl_vidlinuxglx
QWCL_GL_ASM := math snd_mixa sys_dosa

QWSV_OBJS := $(patsubst %,$(BUILD)/qwsv-obj/sv_%.o,$(QWSV_SV)) \
	$(patsubst %,$(BUILD)/qwsv-obj/cl_%.o,$(QWSV_CL))
QWCL_GL_OBJS := $(patsubst %,$(BUILD)/qw-gl/%.o,$(QWCL_GL) $(QWCL_GL_ASM))

QWSV_CFLAGS := $(COMMON_CFLAGS) -DSERVERONLY -I$(QWS) -I$(QWC)

$(BUILD)/qwsv-obj/sv_%.o: $(QWS)/%.c
	@mkdir -p $(@D)
	$(CC) $(QWSV_CFLAGS) -c $< -o $@
$(BUILD)/qwsv-obj/cl_%.o: $(QWC)/%.c
	@mkdir -p $(@D)
	$(CC) $(QWSV_CFLAGS) -c $< -o $@
$(BUILD)/qw-gl/%.o: $(QWC)/%.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -c $< -o $@
$(BUILD)/qw-gl/%.o: $(QWC)/%.s
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -DELF -x assembler-with-cpp -c $< -o $@

$(BUILD)/qwsv: $(QWSV_OBJS)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_BASE)
$(BUILD)/glqwcl.glx: $(QWCL_GL_OBJS)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_GLX) $(LDLIBS_BASE)
