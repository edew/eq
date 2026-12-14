# eq top-level Makefile.
#
# Builds the Linux targets of NetQuake (WinQuake/) and QuakeWorld (QW/) as
# 32-bit i386 binaries: the engine still assumes 32-bit pointers in places
# (progs edict offsets, network structs) and the golden frames were recorded so.
#
#   make              debug build into build/
#   make RELEASE=1    optimised build into build/
#   make ASAN=1       AddressSanitizer build into build-asan/
#   make STUBGL=1     engines linked against a no-op GL/GLX/Xlib (sim/stub_gl.cpp)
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
# where an unwinder is needed (the sanitizers). No C++ standard library is used.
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
ARCHFLAGS := -m32 -msse2 -mfpmath=sse $(NOGCC)
LDFLAGS   := -Wl,--error-limit=0 -no-pie -fuse-ld=lld --rtlib=compiler-rt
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

# The engine is C++20 without exceptions, RTTI or the C++ standard library:
# -nostdinc++ hides every C++ library header (only the C library's remain) and
# the binaries are linked by the C driver, so no libc++ comes along either.
COMMON_CFLAGS := $(ARCHFLAGS) -std=c++20 -fno-exceptions -fno-rtti -nostdinc++ \
	-fno-threadsafe-statics -fno-strict-aliasing \
	-Wall -Wextra -Wpedantic -Wmissing-prototypes -Wmissing-variable-declarations -Wextra-semi \
	-Wextra-semi-stmt -Wshadow-all -Wimplicit-fallthrough -Wzero-as-null-pointer-constant \
	-Wcomma -Wunreachable-code-aggressive -Wcast-qual -Wundef -Wvla -Wold-style-cast \
	-Wconversion -Wdouble-promotion -Wformat=2 -Wswitch-default -Wmissing-noreturn \
	-Wreserved-identifier -Wunused-macros -Wconditional-uninitialized -Wfloat-equal -Werror \
	-MMD -MP -Isim
ifdef RELEASE
COMMON_CFLAGS += -O2 -g
else
COMMON_CFLAGS += -O0 -g
endif
ifdef FUZZ
# the harness provides main; the engine's is renamed out of the way
SANFLAGS := -fsanitize=address,fuzzer-no-link -fno-omit-frame-pointer
COMMON_CFLAGS += $(SANFLAGS) -Dmain=engine_main -DENGINE_MAIN_RENAMED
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
LDLIBS_GLX  := -ldl	# stub_gl.o is a prerequisite of the GL binaries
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

.PHONY: all clean test test-asan golden-update fuzz-build fuzz-smoke fuzz lint-sim lint

###########################################################################
# Simulator (sim/eqsim), native C++
###########################################################################

# TigerStyle C++ without the C++ standard library: only libc and POSIX, no
# exceptions or RTTI, linked by the C driver so no libc++ comes along.
SIM_WARNINGS := -Wall -Wextra -Wpedantic -Wmissing-prototypes -Wmissing-variable-declarations \
	-Wextra-semi -Wextra-semi-stmt -Wshadow-all -Wimplicit-fallthrough -Wzero-as-null-pointer-constant \
	-Wcomma -Wunreachable-code-aggressive -Wcast-qual -Wundef -Wvla -Wold-style-cast -Wconversion \
	-Wdouble-promotion -Wformat=2 -Wswitch-default -Wmissing-noreturn -Wreserved-identifier \
	-Wunused-macros -Wconditional-uninitialized -Wfloat-equal -Werror
SIM_CXXFLAGS := -std=c++20 -O2 -g -fno-exceptions -fno-rtti -nostdinc++ $(SIM_WARNINGS) -MMD -MP $(NOGCC)
SIM_LDFLAGS  := -nostdlib++ $(NOGCC) -fuse-ld=lld --rtlib=compiler-rt --unwindlib=none
EQSIM_SRCS := main util scenario engine world fuzz
EQSIM_OBJS := $(patsubst %,build/eqsim-obj/%.o,$(EQSIM_SRCS))

build/eqsim-obj/%.o: sim/eqsim/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(SIM_CXXFLAGS) -c $< -o $@

build/eqsim: $(EQSIM_OBJS)
	$(CC) $(SIM_LDFLAGS) -o $@ $^ -lpthread -lm

all: build/eqsim

# Header dependencies generated by -MMD.
-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

###########################################################################
# Simulator link and frame capture (sim/), shared by every engine
###########################################################################

SIMULATOR_LINK_OBJ  := $(BUILD)/sim-c/simulator_link.o
FRAME_CAPTURE_OBJ := $(BUILD)/sim-c/frame_capture.o
# sanitizer builds: libgcc-style __register_frame for Mesa (sim/unwind_shim.cpp)
UNWIND_SHIM  := $(if $(FUZZ)$(ASAN),$(BUILD)/sim-c/unwind_shim.o)

$(BUILD)/sim-c/%.o: sim/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(COMMON_CFLAGS) -c $< -o $@

# libunwind/libgcc symbols (__register_frame, __unw_*) are reserved names by design.
$(BUILD)/sim-c/unwind_shim.o: COMMON_CFLAGS += -Wno-reserved-identifier

###########################################################################
# NetQuake (WinQuake/)
###########################################################################

NQ := WinQuake

NQ_GL := client_demo client_input client_main client_parse client_temporary_entities chase command common console \
	crc console_variable host host_command keys menu math_library network_datagram network_loop network_main \
	network_vcr network_udp network_bsd progs_commands progs_edict progs_execute render_particle status_bar server_main \
	server_physics server_move server_user zone view wad world cd_audio_linux system_linux sound_dma \
	sound_memory sound_mix sound_linux gl_draw gl_mesh gl_model gl_entity_fragments gl_render_light \
	gl_render_main gl_render_miscellaneous gl_render_surface gl_screen gl_test gl_warp gl_video_linux_glx \
	simulator_glue

NQ_GL_OBJS := $(patsubst %,$(BUILD)/nq-gl/%.o,$(NQ_GL)) \
	$(SIMULATOR_LINK_OBJ) $(FRAME_CAPTURE_OBJ)

$(BUILD)/nq-gl/%.o: $(NQ)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(COMMON_CFLAGS) -c $< -o $@

$(BUILD)/glquake.glx: $(NQ_GL_OBJS) $(UNWIND_SHIM) $(if $(STUBGL),$(BUILD)/sim-c/stub_gl.o)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_GLX) $(LDLIBS_BASE)

###########################################################################
# QuakeWorld (QW/)
###########################################################################

QWC := QW/client
QWS := QW/server

QWSV_SV := player_move_test_server command_server common_server console_variable_server network_channel_server simulator_glue_server progs_commands progs_edict progs_execute server_init server_main server_network_channel server_entities server_send \
	server_move server_physics server_user server_console_commands world system_unix model
QWSV_CL := command common crc console_variable math_library md4 zone player_move player_move_test network_channel network_udp simulator_glue

QWCL_GL := player_move_test_client command_client common_client console_variable_client network_channel_client simulator_glue_client client_demo client_entities client_input client_main client_parse client_prediction client_temporary_entities client_camera \
	command common console crc console_variable keys math_library md4 menu network_channel network_udp \
	player_move player_move_test render_particle status_bar skin sound_dma sound_memory sound_mix view wad zone \
	cd_audio_linux system_linux sound_linux gl_draw gl_mesh gl_model gl_network_graph \
	gl_entity_fragments gl_render_light gl_render_main gl_render_miscellaneous gl_render_surface gl_screen gl_warp \
	gl_video_linux_glx simulator_glue

QWSV_OBJS := $(patsubst %,$(BUILD)/qwsv-obj/%.o,$(QWSV_SV)) \
	$(patsubst %,$(BUILD)/qwsv-obj/%.o,$(QWSV_CL)) $(SIMULATOR_LINK_OBJ)
QWCL_GL_OBJS := $(patsubst %,$(BUILD)/qw-gl/%.o,$(QWCL_GL)) \
	$(SIMULATOR_LINK_OBJ) $(FRAME_CAPTURE_OBJ)

QWSV_CFLAGS := $(COMMON_CFLAGS) -I$(QWS) -I$(QWC)

$(BUILD)/qwsv-obj/%.o: $(QWS)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(QWSV_CFLAGS) -c $< -o $@
$(BUILD)/qwsv-obj/%.o: $(QWC)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(QWSV_CFLAGS) -c $< -o $@
$(BUILD)/qw-gl/%.o: $(QWC)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(COMMON_CFLAGS) -c $< -o $@

$(BUILD)/qwsv: $(QWSV_OBJS)
	$(CC) $(ARCHFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS_BASE)
$(BUILD)/glqwcl.glx: $(QWCL_GL_OBJS) $(UNWIND_SHIM) $(if $(STUBGL),$(BUILD)/sim-c/stub_gl.o)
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
HARNESS_CFLAGS := -I$(FUZZ_DIR) -DREPOSITORY_ROOT='"$(CURDIR)"'
# Ubuntu builds compiler-rt's libFuzzer against libstdc++ (its symbols use
# std::__cxx11), so it cannot link with libc++. Take libstdc++ as a runtime
# library by soname (libstdc++6:i386, which Mesa's i386 llvmpipe also needs):
# no GCC headers or dev packages, and clang still sees no GCC installation.
HARNESS_LINK = $(CC) $(ARCHFLAGS) $(LDFLAGS) -fsanitize=fuzzer,address -nostdlib++ -o $@ $^ -ldl -lm \
	-l:libstdc++.so.6
FUZZ_COMMON := $(BUILD)/harness/fuzz.o $(BUILD)/sim-c/stub_gl.o

$(BUILD)/harness/fuzz.o: $(FUZZ_DIR)/fuzz.cpp
	@mkdir -p $(@D)
	$(CXX) $(COMMON_CFLAGS) $(HARNESS_CFLAGS) -c $< -o $@

# Each harness is its own source file; the NetQuake and QuakeWorld client
# families share one support object each (nq_harness, qwcl_harness).
$(patsubst %,$(BUILD)/harness/%.o,$(NQ_HARNESSES) nq_harness): $(BUILD)/harness/%.o: $(FUZZ_DIR)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(COMMON_CFLAGS) -I$(NQ) $(HARNESS_CFLAGS) -c $< -o $@
$(patsubst %,$(BUILD)/harness/%.o,$(QWCL_HARNESSES) qwcl_harness): $(BUILD)/harness/%.o: $(FUZZ_DIR)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(COMMON_CFLAGS) -I$(QWC) $(HARNESS_CFLAGS) -c $< -o $@
$(patsubst %,$(BUILD)/harness/%.o,$(QWSV_HARNESSES)): $(BUILD)/harness/%.o: $(FUZZ_DIR)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(QWSV_CFLAGS) $(HARNESS_CFLAGS) -c $< -o $@

$(patsubst %,$(BUILD)/%,$(NQ_HARNESSES)): $(BUILD)/%: $(BUILD)/harness/%.o $(BUILD)/harness/nq_harness.o $(FUZZ_COMMON) $(NQ_GL_OBJS)
	$(HARNESS_LINK)
$(patsubst %,$(BUILD)/%,$(QWCL_HARNESSES)): $(BUILD)/%: $(BUILD)/harness/%.o $(BUILD)/harness/qwcl_harness.o $(FUZZ_COMMON) $(QWCL_GL_OBJS)
	$(HARNESS_LINK)
$(patsubst %,$(BUILD)/%,$(QWSV_HARNESSES)): $(BUILD)/%: $(BUILD)/harness/%.o $(FUZZ_COMMON) $(QWSV_OBJS)
	$(HARNESS_LINK)

fuzz-harnesses: $(patsubst %,$(BUILD)/%,$(HARNESSES))
.PHONY: fuzz-harnesses
endif

###########################################################################
# make lint-sim: clang-tidy (sim/.clang-tidy, tests/.clang-tidy) and the clang
# static analyzer over the simulator, its engine-side link code and the fuzz
# harnesses. Zero findings is the bar. The analyzer is given a deeper inlining
# depth so that it sees through the nested assertion calls.
###########################################################################

LINT_BASE      := -std=c++20 -fno-exceptions -fno-rtti -nostdinc++ $(NOGCC) -Isim
LINT_ANALYZER  := -Xclang -analyzer-inline-max-stack-depth=30
LINT_EQSIM     := $(wildcard sim/eqsim/*.cpp)
LINT_LINK      := sim/simulator_link.cpp sim/frame_capture.cpp sim/unwind_shim.cpp sim/stub_gl.cpp
LINT_NQ        := $(FUZZ_DIR)/nq_harness.cpp $(patsubst %,$(FUZZ_DIR)/%.cpp,$(NQ_HARNESSES))
LINT_QWCL      := $(FUZZ_DIR)/qwcl_harness.cpp $(patsubst %,$(FUZZ_DIR)/%.cpp,$(QWCL_HARNESSES))
LINT_QWSV      := $(patsubst %,$(FUZZ_DIR)/%.cpp,$(QWSV_HARNESSES))
LINT_HARNESS   := -DREPOSITORY_ROOT='"$(CURDIR)"' -I$(FUZZ_DIR)

# $(1) files, $(2) flags
LINT_RUN = rc=0; for f in $(1); do \
	clang-tidy -quiet --extra-arg=-Xclang --extra-arg=-analyzer-inline-max-stack-depth=30 $$f -- $(2) || rc=1; \
	clang++ --analyze -Xclang -analyzer-werror $(LINT_ANALYZER) $(2) $$f -o /dev/null || rc=1; \
done; exit $$rc

# Engines: clang-tidy (the root .clang-tidy) and the clang static analyzer, zero
# findings. Each file is checked with the flags of the program it builds into.
LINT_ENGINE_JOBS ?= $(shell nproc)
LINT_ENGINE = printf '%s\n' $(1) | xargs -P $(LINT_ENGINE_JOBS) -I{} sh -c \
	'clang-tidy -quiet --extra-arg=-Xclang --extra-arg=-analyzer-inline-max-stack-depth=30 {} -- $(2) 2>/dev/null && clang++ --analyze -Xclang -analyzer-werror $(LINT_ANALYZER) $(2) {} -o /dev/null'

lint:
	$(call LINT_ENGINE,$(patsubst %,$(NQ)/%.cpp,$(NQ_GL)),$(ARCHFLAGS) $(LINT_BASE) -I$(NQ))
	$(call LINT_ENGINE,$(patsubst %,$(QWC)/%.cpp,$(QWCL_GL)),$(ARCHFLAGS) $(LINT_BASE) -I$(QWC))
	$(call LINT_ENGINE,$(patsubst %,$(QWS)/%.cpp,$(QWSV_SV)) $(patsubst %,$(QWC)/%.cpp,$(QWSV_CL)),$(ARCHFLAGS) $(LINT_BASE) -I$(QWS) -I$(QWC))

lint-sim:
	$(call LINT_RUN,$(LINT_EQSIM),$(LINT_BASE))
	$(call LINT_RUN,$(LINT_LINK),$(ARCHFLAGS) $(LINT_BASE))
	$(call LINT_RUN,$(FUZZ_DIR)/fuzz.cpp,$(ARCHFLAGS) $(LINT_BASE) $(LINT_HARNESS))
	$(call LINT_RUN,$(LINT_NQ),$(ARCHFLAGS) $(LINT_BASE) $(LINT_HARNESS) -I$(NQ))
	$(call LINT_RUN,$(LINT_QWCL),$(ARCHFLAGS) $(LINT_BASE) $(LINT_HARNESS) -I$(QWC))
	$(call LINT_RUN,$(LINT_QWSV),$(ARCHFLAGS) $(LINT_BASE) $(LINT_HARNESS) -I$(QWS) -I$(QWC))
