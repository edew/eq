#ifndef LOOP_BOUND_H
#define LOOP_BOUND_H

#include <stdint.h>

#include "assertion.h"

// The same declaration as system.h and system_server.h; a repeated
// declaration is harmless and keeps this header self-contained.

// Largest image the engine will process, per side and in pixels: screenshots,
// textures, pictures and sound resampling counts are all bounded by these.
constexpr int32_t IMAGE_DIMENSION_MAX = 8192;
constexpr int32_t IMAGE_PIXELS_MAX = IMAGE_DIMENSION_MAX * IMAGE_DIMENSION_MAX;

// The longest string the engine scans in one pass: a text file parsed
// token by token, a console line, an info string, a message. Scans of
// strings of unknown capacity (a `const char *`) use this limit.
constexpr int32_t TEXT_LENGTH_MAX = 1 << 20;

// Mip levels of an image: 8192 halves to 1 in 13 steps.
constexpr int32_t IMAGE_MIPMAP_LEVELS_MAX = 14;

// Bytes of one file the engine processes in one pass (a checksum over a model
// or a map, a hash over a download).
constexpr int32_t FILE_LENGTH_MAX = 1 << 30;

// A modal prompt (confirmation, "press a key") polls the keyboard until the
// player answers. A human answers within hours; a limit reached first means
// the input never arrives.
constexpr int32_t MODAL_POLLS_MAX = 1 << 30;

// Window system events handled in one pass of the input pump.
constexpr int32_t X_EVENTS_PER_PASS_MAX = 65536;

// Rule 2 (every loop has a fixed upper bound): a loop whose trip count is
// data-driven (a count read from a file or a packet, a length stored in a
// pool) takes its bound through loop_bound_check, so that the static upper
// bound is the second argument, a constant naming the real capacity.
// Reaching it is fatal. The value is returned unchanged, so
//   for (i = 0; i < loop_bound_check(count, THINGS_MAX); i++)
// iterates exactly as `i < count` would.
[[nodiscard]] inline int32_t loop_bound_check(
    int32_t count,
    int32_t maximum,
    const char *file = __builtin_FILE(),
    int32_t line = __builtin_LINE()
) {
    assert_true(maximum >= 0, file, line);
    assert_true(file != nullptr, file, line);
    if (count > maximum) {
        system_error("Loop bound exceeded: %d is more than %d (%s:%d)", count, maximum, file, line);
    }
    return count;
}

// The condition of a `while` style loop (a message parser, a string scan, a
// list walk) goes through loop_iteration_check, whose second and third
// arguments give the iteration counter and its constant limit:
//   for (int32_t iteration = 0; loop_iteration_check(*cursor != 0, iteration, LIMIT); iteration++)
// The condition is returned unchanged, so a loop that stops by itself within
// LIMIT iterations behaves exactly as before. If the condition still holds
// after LIMIT iterations the input cannot be valid and the error is fatal.
// The condition may be any scalar (a pointer, a character, an integer): it is
// converted explicitly, once, here.
template <typename condition_t>
[[nodiscard]] inline bool loop_iteration_check(
    condition_t condition,
    int32_t iteration,
    int32_t limit,
    const char *file = __builtin_FILE(),
    int32_t line = __builtin_LINE()
) {
    assert_true(iteration >= 0, file, line);
    assert_true(limit > 0, file, line);
    const bool holds = static_cast<bool>(condition);
    if (holds && iteration >= limit) {
        system_error("Loop iterations exceeded: more than %d (%s:%d)", limit, file, line);
    }
    return holds;
}

#endif
