/*
qwcl_harness.h -- support shared by the QuakeWorld client libFuzzer
harnesses (qw_demo.cpp, qw_skin.cpp).

  qw_demo   a .qwd demo, played with timedemo: client_demo_message_get, the
            server message parser (client_server_message_parse), delta-compressed
            entities and players, prediction and the renderer on stub GL
  qw_skin   a PCX file, loaded as a player skin by skin_cache

See fuzz.h for how errors are handled.
*/

#ifndef QWCL_HARNESS_H
#define QWCL_HARNESS_H

#include "fuzz.h"
#include "quake_definitions.h"
#include "simulator_link.h"

/* Operations run on the worker thread (see fuzz_call); the harness's own
start at QWCL_OPERATION_HARNESS_FIRST (see qw_skin.cpp). */
constexpr int32_t QWCL_OPERATION_FRAME = 1;
constexpr int32_t QWCL_OPERATION_EXECUTE = 2;
constexpr int32_t QWCL_OPERATION_HARNESS_FIRST = 16;

constexpr int32_t QWCL_CALL_OK = 0;
constexpr int32_t QWCL_CALL_FATAL = 1; /* system_error or system_quit ended the call */
constexpr int32_t QWCL_CALL_ERROR = 2; /* host_game_end was raised */

/* Defined by a harness that has operations of its own (a weak default in
qwcl_harness.cpp stands in for the others). */
void qwcl_harness_operation_run(int32_t operation, void *argument);

/* fuzz_call plus host_game_end, which records a pending error and returns.
One raised outside a call is reported like a system_error outside one; one
left by the call is cleared here (host_frame clears its own). */
[[nodiscard]] int32_t qwcl_call(int32_t operation, void *argument);

/* Empties the reply buffer (the link's socket is /dev/null). */
void qwcl_flush(void);

[[nodiscard]] int32_t qwcl_frame(float delta_time);
[[nodiscard]] int32_t qwcl_execute(const char *text);

/* Starts the engine on the first call. */
void qwcl_initialize_once(void);

#endif
