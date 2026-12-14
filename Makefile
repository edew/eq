# eq top-level Makefile.
#
# Builds the Linux targets of NetQuake (WinQuake/) and QuakeWorld (QW/) as
# 32-bit i386 binaries, which the hand-written x86 assembly requires.
#
#   make              debug build into build/
#   make RELEASE=1    optimised build into build/
#   make ASAN=1       AddressSanitizer build into build-asan/
#   make STUBGL=1     engines linked against a no-op GL/GLX/Xlib (sim/stubgl.c)
#                     for headless fuzzing, into build-stub/ (with ASAN=1:
#                     build-stub-asan/)
#
#   make test         golden demo tests against build/glquake.glx
#   make test-asan    golden demo tests against an ASan build
#   make golden-update  re-record the golden baselines (tests/golden/)
#   make fuzz-build   stub-GL engines (plain and ASan), libFuzzer harnesses
#                     (build-fuzz/) and their seed corpora
#   make fuzz-smoke   every harness for 30 s and 200 simulator seeds; fails on
#                     a crash signature not in tests/fuzz/known/
#   make fuzz H=nq_demo T=600   one harness (H=sim: the simulator) for T seconds

# The whole build uses the LLVM toolchain and nothing from GCC: clang and its
# integrated assembler, lld, compiler-rt in place of libgcc, LLVM's libunwind
# where an unwinder is needed (the sanitizers) and libc++ for eqsim.
# --gcc-toolchain pointing nowhere stops clang from borrowing headers, crt
# files or libraries from a GCC installation that happens to be present.
CC      := clang
CXX     := clang++
NOGCC   := --gcc-toolchain=/nonexistent
# Fix __DATE__/__TIME__ (clang honours this): QW draws a build number
# derived from the date on screen, so without it the golden frames change daily.
export SOURCE_DATE_EPOCH := 1797163200
# SSE2 float math: every float operation rounds exactly as C says, so results
# do not depend on when the compiler spills x87's 80-bit registers. With x87,
# gcc and clang builds render different frames; with SSE2 they are identical.
# The hand-written assembly still uses x87 and is unaffected.
ARCHFLAGS := -m32 -msse2 -mfpmath=sse $(NOGCC)
LDFLAGS   := -no-pie -fuse-ld=lld --rtlib=compiler-rt
# FUZZ=1: objects with libFuzzer coverage and ASan, stub GL, into
# build-fuzz/; only the harnesses link (make fuzz-build).
ifdef FUZZ
STUBGL  := 1
endif
# build/, build-asan/, build-stub/ or build-stub-asan/
BUILD   := build$(if $(STUBGL),-stub)$(if $(ASAN),-asan)
ifdef FUZZ
BUILD   := build-fuzz
endif

COMMON_CFLAGS := $(ARCHFLAGS) -Dstricmp=strcasecmp -fcommon -fno-strict-aliasing \
	-std=gnu89 -w -MMD -MP -Isim
ifdef RELEASE
COMMON_CFLAGS += -O2 -g
else
COMMON_CFLAGS += -O0 -g
endif
ifdef FUZZ
# the harness provides main; the engine's is renamed out of the way
SANFLAGS := -fsanitize=address,fuzzer-no-link -fno-omit-frame-pointer
COMMON_CFLAGS += $(SANFLAGS) -Dmain=eq_engine_main
else ifdef ASAN
SANFLAGS := -fsanitize=address -fno-omit-frame-pointer
COMMON_CFLAGS += $(SANFLAGS)
LDFLAGS += $(SANFLAGS)
endif
# ASan's slow unwinder calls _Unwind_Backtrace; plain C binaries need none.
# It comes from LLVM's libunwind, named by soname: Debian's i386 and amd64
# libunwind-21-dev conflict, so only the i386 runtime (llvm-libunwind1:i386)
# is installed, without the libunwind.so link that --unwindlib would need.
LDFLAGS += --unwindlib=none
ifneq ($(FUZZ)$(ASAN),)
LDFLAGS += -l:libunwind.so.1
endif

LDLIBS_BASE := -lm
ifdef STUBGL
LDLIBS_GLX  := -ldl	# stubgl.o is a prerequisite of the GL binaries
else
LDLIBS_GLX  := -lGL -lX11 -lXext -ldl
endif

TARGETS := $(BUILD)/glquake.glx $(BUILD)/qwsv $(BUILD)/glqwcl.glx

all: $(TARGETS)

clean:
	rm -rf $(BUILD)

GOLDEN := tests/golden/run_golden.py

ENGINES := $(BUILD)/glquake.glx $(BUILD)/glqwcl.glx $(BUILD)/qwsv

test: $(ENGINES) build/eqsim
	$(GOLDEN) --bin-dir $(BUILD)

test-asan: build/eqsim
	$(MAKE) ASAN=1 build-asan/glquake.glx build-asan/glqwcl.glx build-asan/qwsv
	$(GOLDEN) --bin-dir build-asan

golden-update: $(ENGINES) build/eqsim
	$(GOLDEN) --bin-dir $(BUILD) --update --repeat 2

STUB_ENGINES = $(1)/glquake.glx $(1)/glqwcl.glx $(1)/qwsv

fuzz-build: build/eqsim
	$(MAKE) STUBGL=1 $(call STUB_ENGINES,build-stub)
	$(MAKE) STUBGL=1 ASAN=1 $(call STUB_ENGINES,build-stub-asan)
	$(MAKE) FUZZ=1 fuzz-harnesses
	tests/fuzz/make_corpus.py

fuzz-smoke: fuzz-build
	tests/fuzz/run_fuzz.py --time 30 --sim 200

H ?= nq_demo
T ?= 600
fuzz: fuzz-build
ifeq ($(H),sim)
	tests/fuzz/run_fuzz.py --harness --sim $$(( $(T) * 10 ))
else
	tests/fuzz/run_fuzz.py --harness $(H) --time $(T) --jobs $$(nproc)
endif

.PHONY: all clean test test-asan golden-update fuzz-build fuzz-smoke fuzz

###########################################################################
# Simulator (sim/eqsim), native C++
###########################################################################

SIM_CXXFLAGS := -std=c++20 -O2 -g -Wall -Wextra -MMD -MP -stdlib=libc++ $(NOGCC)
SIM_LDFLAGS  := -stdlib=libc++ $(NOGCC) -fuse-ld=lld --rtlib=compiler-rt \
	--unwindlib=libunwind
EQSIM_SRCS := main util scenario engine world fuzz
EQSIM_OBJS := $(patsubst %,build/eqsim-obj/%.o,$(EQSIM_SRCS))

build/eqsim-obj/%.o: sim/eqsim/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(SIM_CXXFLAGS) -c $< -o $@

build/eqsim: $(EQSIM_OBJS)
	$(CXX) $(SIM_LDFLAGS) -o $@ $^ -lpthread

all: build/eqsim

# Header dependencies generated by -MMD.
-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

###########################################################################
# Simulator link and frame capture (sim/), shared by every engine
###########################################################################

SIMLINK_OBJ  := $(BUILD)/sim-c/simlink.o
FRAMECAP_OBJ := $(BUILD)/sim-c/framecap.o
# sanitizer builds: libgcc-style __register_frame for Mesa (sim/unwind_shim.c)
UNWIND_SHIM  := $(if $(FUZZ)$(ASAN),$(BUILD)/sim-c/unwind_shim.o)

$(BUILD)/sim-c/%.o: sim/%.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -c $< -o $@

###########################################################################
# NetQuake (WinQuake/)
###########################################################################

NQ := WinQuake

NQ_GL := cl_demo cl_input cl_main cl_parse cl_tent chase cmd common console \
	crc cvar host host_cmd keys menu mathlib net_dgrm net_loop net_main \
	net_vcr net_udp net_bsd pr_cmds pr_edict pr_exec r_part sbar sv_main \
	sv_phys sv_move sv_user zone view wad world cd_linux sys_linux snd_dma \
	snd_mem snd_mix snd_linux gl_draw gl_mesh gl_model gl_refrag gl_rlight \
	gl_rmain gl_rmisc gl_rsurf gl_screen gl_test gl_warp gl_vidlinuxglx \
	sim_glue
NQ_GL_ASM := math worlda snd_mixa sys_dosa

NQ_GL_OBJS := $(patsubst %,$(BUILD)/nq-gl/%.o,$(NQ_GL) $(NQ_GL_ASM)) \
	$(SIMLINK_OBJ) $(FRAMECAP_OBJ)

$(BUILD)/nq-gl/%.o: $(NQ)/%.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -c $< -o $@
$(BUILD)/nq-gl/%.o: $(NQ)/%.s
	@mkdir -p $(@D)
	$(CC) $(ARCHFLAGS) -Isim -DELF -x assembler-with-cpp -c $< -o $@

$(BUILD)/glquake.glx: $(NQ_GL_OBJS) $(UNWIND_SHIM) $(if $(STUBGL),$(BUILD)/sim-c/stubgl.o)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_GLX) $(LDLIBS_BASE)

###########################################################################
# QuakeWorld (QW/)
###########################################################################

QWC := QW/client
QWS := QW/server

QWSV_SV := pr_cmds pr_edict pr_exec sv_init sv_main sv_nchan sv_ents sv_send \
	sv_move sv_phys sv_user sv_ccmds world sys_unix model
QWSV_CL := cmd common crc cvar mathlib md4 zone pmove pmovetst net_chan net_udp sim_glue

QWCL_GL := cl_demo cl_ents cl_input cl_main cl_parse cl_pred cl_tent cl_cam \
	cmd common console crc cvar keys mathlib md4 menu net_chan net_udp \
	pmove pmovetst r_part sbar skin snd_dma snd_mem snd_mix view wad zone \
	cd_linux sys_linux snd_linux gl_draw gl_mesh gl_model gl_ngraph \
	gl_refrag gl_rlight gl_rmain gl_rmisc gl_rsurf gl_screen gl_warp \
	gl_vidlinuxglx sim_glue
QWCL_GL_ASM := math snd_mixa sys_dosa

QWSV_OBJS := $(patsubst %,$(BUILD)/qwsv-obj/sv_%.o,$(QWSV_SV)) \
	$(patsubst %,$(BUILD)/qwsv-obj/cl_%.o,$(QWSV_CL)) $(SIMLINK_OBJ)
QWCL_GL_OBJS := $(patsubst %,$(BUILD)/qw-gl/%.o,$(QWCL_GL) $(QWCL_GL_ASM)) \
	$(SIMLINK_OBJ) $(FRAMECAP_OBJ)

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
	$(CC) $(ARCHFLAGS) -Isim -DELF -x assembler-with-cpp -c $< -o $@

$(BUILD)/qwsv: $(QWSV_OBJS)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_BASE)
$(BUILD)/glqwcl.glx: $(QWCL_GL_OBJS) $(UNWIND_SHIM) $(if $(STUBGL),$(BUILD)/sim-c/stubgl.o)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_GLX) $(LDLIBS_BASE)

###########################################################################
# libFuzzer harnesses (tests/fuzz/harness), built by make fuzz-build
###########################################################################

FUZZ_DIR := tests/fuzz/harness
NQ_HARNESSES   := nq_demo nq_sv_message nq_cmd nq_model nq_wad nq_pak nq_progs
QWCL_HARNESSES := qw_demo qw_skin
QWSV_HARNESSES := qw_sv_packet
HARNESSES := $(NQ_HARNESSES) $(QWCL_HARNESSES) $(QWSV_HARNESSES)

ifdef FUZZ
HARNESS_CFLAGS := -I$(FUZZ_DIR) -DEQ_ROOT='"$(CURDIR)"'
# Ubuntu builds compiler-rt's libFuzzer against libstdc++ (its symbols use
# std::__cxx11), so it cannot link with libc++. Take libstdc++ as a runtime
# library by soname (libstdc++6:i386, which Mesa's i386 llvmpipe also needs):
# no GCC headers or dev packages, and clang still sees no GCC installation.
HARNESS_LINK = $(CC) $(ARCHFLAGS) $(LDFLAGS) -fsanitize=fuzzer,address -nostdlib++ -o $@ $^ -ldl -lm \
	-l:libstdc++.so.6
FUZZ_COMMON := $(BUILD)/harness/fuzz.o $(BUILD)/sim-c/stubgl.o

$(BUILD)/harness/fuzz.o: $(FUZZ_DIR)/fuzz.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) $(HARNESS_CFLAGS) -c $< -o $@

$(patsubst %,$(BUILD)/harness/%.o,$(NQ_HARNESSES)): $(BUILD)/harness/%.o: $(FUZZ_DIR)/nq.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -I$(NQ) $(HARNESS_CFLAGS) -DHARNESS_$* -c $< -o $@
$(patsubst %,$(BUILD)/harness/%.o,$(QWCL_HARNESSES)): $(BUILD)/harness/%.o: $(FUZZ_DIR)/qwcl.c
	@mkdir -p $(@D)
	$(CC) $(COMMON_CFLAGS) -I$(QWC) $(HARNESS_CFLAGS) -DHARNESS_$* -c $< -o $@
$(patsubst %,$(BUILD)/harness/%.o,$(QWSV_HARNESSES)): $(BUILD)/harness/%.o: $(FUZZ_DIR)/qwsv.c
	@mkdir -p $(@D)
	$(CC) $(QWSV_CFLAGS) $(HARNESS_CFLAGS) -DHARNESS_$* -c $< -o $@

$(patsubst %,$(BUILD)/%,$(NQ_HARNESSES)): $(BUILD)/%: $(BUILD)/harness/%.o $(FUZZ_COMMON) $(NQ_GL_OBJS)
	$(HARNESS_LINK)
$(patsubst %,$(BUILD)/%,$(QWCL_HARNESSES)): $(BUILD)/%: $(BUILD)/harness/%.o $(FUZZ_COMMON) $(QWCL_GL_OBJS)
	$(HARNESS_LINK)
$(patsubst %,$(BUILD)/%,$(QWSV_HARNESSES)): $(BUILD)/%: $(BUILD)/harness/%.o $(FUZZ_COMMON) $(QWSV_OBJS)
	$(HARNESS_LINK)

fuzz-harnesses: $(patsubst %,$(BUILD)/%,$(HARNESSES))
.PHONY: fuzz-harnesses
endif
