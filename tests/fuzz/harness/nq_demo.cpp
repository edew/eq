/*
nq_demo.cpp -- libFuzzer harness: a demo file played with timedemo (see
nq_harness.h).
*/

#include <string.h>

#include "nq_harness.h"

constexpr int32_t DEMO_FRAMES_MAX = 600;
constexpr size_t FIRST_LINE_BYTES = 16;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    /* The first line is the CD track. client_demo_play_command reads it with
    getc until '\n' and never stops at EOF: a known hang (see
    tests/fuzz/known/nq_demo.txt), so such inputs are refused. */
    if (size == 0 ||
        memchr(data, '\n', size < FIRST_LINE_BYTES ? size : FIRST_LINE_BYTES) == nullptr) {
        return -1;
    }
    fuzz_file_write("id1/fuzz.dem", data, size);
    client_static.demo_number = -1;
    (void)nq_execute("timedemo fuzz\n");
    for (int32_t i = 0; i < DEMO_FRAMES_MAX && client_static.demo_playback; i++) {
        (void)nq_frame(0.02F);
    }
    if (client_static.demo_playback) {
        client_playback_stop();
    }
    client_disconnect();
    client_static.timedemo = false;
    nq_flush();
    return 0;
}
