/*
qw_demo.cpp -- libFuzzer harness: a .qwd demo played with timedemo (see
qwcl_harness.h).
*/

#include "qwcl_harness.h"

constexpr int32_t DEMO_FRAMES_MAX = 600;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    qwcl_initialize_once();
    fuzz_file_write("qw/fuzz.qwd", data, size);
    (void)qwcl_execute("timedemo fuzz\n");
    for (int32_t i = 0; i < DEMO_FRAMES_MAX && client_static.demo_playback; i++) {
        (void)qwcl_frame(0.02F);
    }
    if (client_static.demo_playback) {
        client_playback_stop();
    }
    client_disconnect();
    client_static.timedemo = false;
    command_text.size_current = 0;
    qwcl_flush();
    return 0;
}
