#ifndef CONVERT_SERVER_H
#define CONVERT_SERVER_H

// Rule 10: conversions the server needs from text and from the random number
// generator, each in one place. The clang-tidy checks that dislike atoi, atof
// and rand are justified once here instead of at every call.

#include <stdint.h>
#include <stdlib.h>

#include "assertion.h"

// What atoi does (strtol in base 10, converted to int), spelled out. Quake
// console and info strings carry numbers typed by players; a malformed number
// reads as zero (or as the digits before the first bad character), which is
// the behavior of the game and of the QuakeC `stoi`, not an error.
[[nodiscard]] inline int32_t server_string_to_integer(const char *text) {
    if (text ==
        nullptr) { // an explicit test, not assert_true: the analyzer then knows the path ends
        system_error("server_string_to_integer: null text");
    }
    return static_cast<int32_t>(strtol(text, nullptr, 10));
}

// What atof does (strtod), spelled out; same reasoning as above.
[[nodiscard]] inline double server_string_to_double(const char *text) {
    if (text == nullptr) { // see server_string_to_integer
        system_error("server_string_to_double: null text");
    }
    return strtod(text, nullptr);
}

// The libc generator, 0 to RAND_MAX. The game's randomness (QuakeC random(),
// monster decisions, the challenge numbers) was never meant to be secure, and
// the sequence must stay the same as the original's so that recorded games
// and the golden tests replay identically; a better generator would change
// every outcome.
[[nodiscard]] inline int32_t server_random_integer(void) {
    return rand(); // NOLINT(cert-msc30-c,cert-msc50-cpp): the original's sequence, see above
}

#endif
