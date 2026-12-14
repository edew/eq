/*
nq_harness.h -- support shared by the NetQuake libFuzzer harnesses (nq_*.cpp).

  nq_demo        a demo file, played with timedemo: the client's server
                 message parser (client_server_message_parse), entity relinking
                 and the renderer, on stub GL
  nq_sv_message  client-to-server messages (u8 flags, u16 length, bytes)*
                 sent over the loopback connection of a local game on
                 start.bsp, a frame after each: server_client_message_read and
                 the commands clients may run
  nq_cmd         console text: command buffer, aliases, console variables,
                 token_parse, most commands (the slow or process-ending ones
                 are refused)
  nq_model       a model file (.mdl, .spr or .bsp: the loader goes by its
                 magic number), loaded by model_for_name
  nq_wad         a WAD2 file, loaded by wad_file_load, every lump looked up
  nq_pak         a pack file, loaded by pack_file_load, files read back
  nq_progs       a progs.dat: a server spawns on start.bsp with it, then
                 runs physics frames (QuakeC execution and the builtins)

See fuzz.h for how errors are handled.
*/

#ifndef NQ_HARNESS_H
#define NQ_HARNESS_H

#include "fuzz.h"
#include "quake_definitions.h"
#include "simulator_link.h"

/* Operations run on the worker thread (see fuzz_call). The ones a single
harness needs start at NQ_OPERATION_HARNESS_FIRST and are handled by that
harness's nq_harness_operation_run. */
constexpr int32_t NQ_OPERATION_FRAME = 1;
constexpr int32_t NQ_OPERATION_EXECUTE = 2;
constexpr int32_t NQ_OPERATION_HARNESS_FIRST = 16;

/* Result of nq_call and what is built on it. */
constexpr int32_t NQ_CALL_OK = 0;
constexpr int32_t NQ_CALL_FATAL = 1; /* system_error or system_quit ended the call */
constexpr int32_t NQ_CALL_ERROR = 2; /* host_error or host_game_end was raised */

/* private to common.cpp: copied (the layout must match) */
typedef struct {
    char name[QUAKE_PATH_MAX];
    int file_position, file_length;
} pack_file_t;

typedef struct pack_archive_t {
    char file_name[OPERATING_SYSTEM_PATH_MAX];
    int handle;
    int files_count;
    pack_file_t *files;
} pack_archive_t;

typedef struct search_path_t {
    char file_name[OPERATING_SYSTEM_PATH_MAX];
    pack_archive_t *pack;
    struct search_path_t *next;
} search_path_t;

extern int32_t nq_textures_at_init;

/* Defined by each harness that has operations of its own (a weak default in
nq_harness.cpp stands in for the others). */
void nq_harness_operation_run(int32_t operation, void *argument);

/* fuzz_call plus host_error and host_game_end, which record a pending error
and return. One raised outside a call is reported like a system_error outside
one; one left by the call is cleared here (host_frame clears its own). */
[[nodiscard]] int32_t nq_call(int32_t operation, void *argument);

/* Empties the reply buffer (the link's socket is /dev/null). */
void nq_flush(void);

[[nodiscard]] int32_t nq_frame(float delta_time);
[[nodiscard]] int32_t nq_execute(const char *text);

/* Starts the engine on the first call. */
void nq_initialize_once(void);

/* A local game on start.bsp with the client fully signed on. */
[[nodiscard]] bool nq_game_start(void);

#endif
