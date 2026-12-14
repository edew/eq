#ifndef ASSERTION_H
#define ASSERTION_H

#include <stdint.h>

// The program's fatal error. Declared here as in system.h, system_server.h and
// loop_bound.h (a repeated declaration is harmless), so that this header is
// self-contained. It is the one function that differs between programs, and it
// is resolved at link time: the client's system_error is in system_linux.cpp,
// the server's in system_unix.cpp, the fuzz harnesses' in fuzz.cpp.
[[noreturn]] __attribute__((format(printf, 1, 2))) void system_error(const char *error, ...);

// Rule 5: an assertion that is always on, in every build (not <cassert>, which
// vanishes with NDEBUG). A failed assertion means the program, or the data it
// was given, is not in a state any code was written for; the only recovery
// action is the fatal error, which stops the program (the server drops to the
// console, the fuzz harnesses reject the input). The condition must have no
// side effects. It is an inline function, not a macro: the caller's file and
// line arrive as default arguments.
inline void
assert_true(bool condition, const char *file = __builtin_FILE(), int32_t line = __builtin_LINE()) {
    if (!condition) {
        system_error("Assertion failed (%s:%d)", file, line);
    }
}

#endif
