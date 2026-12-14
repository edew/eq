/*
qwcl_harness.cpp -- support shared by the QuakeWorld client libFuzzer
harnesses (see qwcl_harness.h).
*/

#include "qwcl_harness.h"

#include <stdio.h>
#include <stdlib.h>

constexpr int32_t MEMORY_BYTES = 32 * 1024 * 1024;

void fuzz_operation_run(int32_t operation, void *argument) {
    simulator_assert(argument != nullptr || operation >= QWCL_OPERATION_HARNESS_FIRST);
    switch (operation) {
        case QWCL_OPERATION_FRAME:
            host_frame(*static_cast<float *>(argument));
            break;
        case QWCL_OPERATION_EXECUTE:
            command_buffer_text_add(static_cast<const char *>(argument));
            command_buffer_execute();
            break;
        default:
            simulator_assert(operation >= QWCL_OPERATION_HARNESS_FIRST);
            qwcl_harness_operation_run(operation, argument);
            break;
    }
}

/* The default for harnesses without operations of their own: never reached,
since the dispatcher only passes operations a harness has asked for. */
__attribute__((weak)) void qwcl_harness_operation_run(int32_t operation, void * /* argument */) {
    simulator_assert(operation == 0);
    simulator_assert(simulator_active);
}

int32_t qwcl_call(int32_t operation, void *argument) {
    simulator_assert(operation > 0);
    simulator_assert(argument != nullptr || operation >= QWCL_OPERATION_HARNESS_FIRST);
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
        return QWCL_CALL_ERROR;
    }
    return fatal ? QWCL_CALL_FATAL : QWCL_CALL_OK;
}

void qwcl_flush(void) {
    simulator_assert(simulator_active);
    simulator_assert(!fuzz_armed);
    simulator_reply_send();
}

int32_t qwcl_frame(float delta_time) {
    simulator_assert(delta_time > 0.0F);
    simulator_assert(delta_time < 10.0F);
    const int32_t result = qwcl_call(QWCL_OPERATION_FRAME, &delta_time);
    qwcl_flush();
    return result;
}

int32_t qwcl_execute(const char *text) {
    simulator_assert(text != nullptr);
    simulator_assert(!fuzz_armed);
    const int32_t result = qwcl_call(QWCL_OPERATION_EXECUTE, const_cast<char *>(text));
    if (result != QWCL_CALL_OK) {
        command_text.size_current = 0;
    }
    qwcl_flush();
    return result;
}

void qwcl_initialize_once(void) {
    static bool ready;
    static quake_parameters_t parameters;
    static const char *const extra[] = {
        "-nosound", "-nocdaudio", "-nomouse", "-nojoy", "-width", "320", "-height", "240", nullptr
    };

    if (ready) {
        return;
    }
    int32_t argument_count = 0;
    const char **arguments = fuzz_arguments_build("10.0.0.2:27001", extra, &argument_count);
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
    (void)qwcl_execute("");
    command_text.size_current = 0;
    qwcl_flush();
}
