/*
nq_cmd.cpp -- libFuzzer harness: console text (see nq_harness.h).
*/

#include <ctype.h>
#include <string.h>

#include "nq_harness.h"

constexpr size_t TEXT_BYTES_MAX = 4096;
constexpr int32_t REFUSED_BYTES_MAX = 16;

/* Commands refused: they end the process, load maps or demos (slow, and
fuzzed elsewhere), or write files every time. */
static const char REFUSED_COMMANDS[][REFUSED_BYTES_MAX] = {
    "quit",        "map",    "changelevel", "restart", "load",       "save", "playdemo",
    "timedemo",    "record", "startdemos",  "connect", "reconnect",  "exec", "screenshot",
    "timerefresh", "demos",  "stuffcmds",   "listen",  "maxplayers", "port"
};

[[nodiscard]] static bool is_refused(const char *text) {
    char lower[TEXT_BYTES_MAX];
    size_t length = 0;

    simulator_assert(text != nullptr);
    simulator_assert(strlen(text) < sizeof(lower));
    for (; text[length] != 0 && length < sizeof(lower) - 1; length++) {
        lower[length] = static_cast<char>(tolower(static_cast<unsigned char>(text[length])));
    }
    lower[length] = 0;
    for (size_t i = 0; i < sizeof(REFUSED_COMMANDS) / sizeof(REFUSED_COMMANDS[0]); i++) {
        if (strstr(lower, REFUSED_COMMANDS[i]) != nullptr) {
            return true;
        }
    }
    return false;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char text[TEXT_BYTES_MAX];

    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    if (size >= sizeof(text) - 1) {
        return -1;
    }
    if (size > 0) {
        memcpy(text, data, size);
    }
    text[size] = '\n';
    text[size + 1] = 0;
    if ((size > 0 && memchr(data, 0, size) != nullptr) || is_refused(text)) {
        return -1;
    }
    (void)nq_execute(text);
    (void)nq_frame(0.02F); /* what the commands left to the next frame */
    command_text.size_current = 0;
    return 0;
}
