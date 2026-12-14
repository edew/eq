/*
nq_harness.cpp -- support shared by the NetQuake libFuzzer harnesses (see
nq_harness.h).
*/

#include "nq_harness.h"

#include <stdio.h>
#include <stdlib.h>

constexpr int32_t MEMORY_BYTES = 32 * 1024 * 1024;
constexpr int32_t GAME_START_FRAMES_MAX = 200;

int32_t nq_textures_at_init;

void fuzz_operation_run(int32_t operation, void *argument) {
    simulator_assert(argument != nullptr || operation >= NQ_OPERATION_HARNESS_FIRST);
    switch (operation) {
        case NQ_OPERATION_FRAME:
            host_frame(*static_cast<float *>(argument));
            break;
        case NQ_OPERATION_EXECUTE:
            command_buffer_text_add(static_cast<const char *>(argument));
            command_buffer_execute();
            break;
        default:
            simulator_assert(operation >= NQ_OPERATION_HARNESS_FIRST);
            nq_harness_operation_run(operation, argument);
            break;
    }
}

/* The default for harnesses without operations of their own: never reached,
since the dispatcher only passes operations a harness has asked for. */
__attribute__((weak)) void nq_harness_operation_run(int32_t operation, void * /* argument */) {
    simulator_assert(operation == 0);
    simulator_assert(simulator_active);
}

int32_t nq_call(int32_t operation, void *argument) {
    simulator_assert(operation > 0);
    simulator_assert(argument != nullptr || operation >= NQ_OPERATION_HARNESS_FIRST);
    if (host_error_state.pending) {
        // Best effort: the process aborts next, stderr is all there is.
        (void)fprintf(
            stderr, "harness: engine error outside fuzz_call: %s\n", host_error_state.message
        );
        abort();
    }
    const bool fatal = fuzz_call(operation, argument);
    if (host_error_state.pending) {
        host_error_state.pending = false;
        return NQ_CALL_ERROR;
    }
    return fatal ? NQ_CALL_FATAL : NQ_CALL_OK;
}

void nq_flush(void) {
    simulator_assert(simulator_active);
    simulator_assert(!fuzz_armed);
    simulator_reply_send(); /* to /dev/null: empties the reply buffer */
}

int32_t nq_frame(float delta_time) {
    simulator_assert(delta_time > 0.0F);
    simulator_assert(delta_time < 10.0F);
    const int32_t result = nq_call(NQ_OPERATION_FRAME, &delta_time);
    nq_flush();
    return result;
}

int32_t nq_execute(const char *text) {
    simulator_assert(text != nullptr);
    simulator_assert(!fuzz_armed);
    const int32_t result = nq_call(NQ_OPERATION_EXECUTE, const_cast<char *>(text));
    if (result != NQ_CALL_OK) {
        command_text.size_current = 0; /* drop the rest of the failed text */
    }
    nq_flush();
    return result;
}

void nq_initialize_once(void) {
    static bool ready;
    static quake_parameters_t parameters;
    static const char *const extra[] = {
        "-nosound",
        "-nocdaudio",
        "-nomouse",
        "-nojoy",
        "-noudp",
        "-width",
        "320",
        "-height",
        "240",
        nullptr
    };

    if (ready) {
        return;
    }
    int32_t argument_count = 0;
    const char **arguments = fuzz_arguments_build("10.0.0.1:26000", extra, &argument_count);
    simulator_assert(argument_count > 0 && arguments != nullptr);
    simulator_initialize(argument_count, arguments);
    argument_initialize(argument_count, arguments);
    parameters.argument_count = command_line_argument_count;
    parameters.memory_size = MEMORY_BYTES;
    // Startup only: the engine's one memory block, as in the real program.
    parameters.memory_base = malloc(static_cast<size_t>(parameters.memory_size));
    simulator_assert(parameters.memory_base != nullptr);
    parameters.base_directory = fuzz_base_directory();
    host_initialize(&parameters);
    ready = true;
    (void)nq_execute("");           /* quake.rc */
    client_static.demo_number = -1; /* no demo loop */
    client_disconnect();
    command_text.size_current = 0;
    nq_flush();
    simulator_assert(gl_textures_count >= 0);
    nq_textures_at_init = gl_textures_count;
}

bool nq_game_start(void) {
    simulator_assert(simulator_active);
    simulator_assert(GAME_START_FRAMES_MAX > 0);
    if (server.active && client_static.state == CLIENT_CONNECTION_STATE_CONNECTED &&
        client_static.signon == SIGNONS) {
        return true;
    }
    (void)nq_execute("map start\n");
    for (int32_t i = 0; i < GAME_START_FRAMES_MAX && client_static.signon != SIGNONS; i++) {
        (void)nq_frame(0.05F);
    }
    return client_static.signon == SIGNONS;
}
