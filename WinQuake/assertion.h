// assertion.h -- TigerStyle rule 5: always-on assertions.
//
// assert_true() checks a condition that must hold at the place it is written:
// an argument the caller must have validated, a value a function promises to
// return, an invariant of the engine's data. It is an inline function, not a
// macro, and it stays in release builds. A failed assertion calls
// system_error, naming the file and line: the engine stops with a message
// instead of carrying on with data it cannot trust (or, in the fuzz harnesses,
// the input is rejected as invalid).
//
// The condition must have no side effects and must not be something the
// compiler can already prove.

#ifndef ASSERTION_H
#define ASSERTION_H

#include <stdint.h>

#include "system.h"

inline void
assert_true(bool condition, const char *file = __builtin_FILE(), int32_t line = __builtin_LINE()) {
    if (!condition) {
        system_error("Assertion failed (%s:%d)", file, line);
    }
}

// True unless the operand is a null pointer: a vector operand is either an
// array (always present) or a pointer to its first element, which may be null.
// Checks one operand of the three-component vector helpers: an array must
// have at least three elements (checked at compile time), a pointer must not
// be null (checked at run time).
template <typename element_type, uint32_t element_count>
inline void vector_operand_check(const element_type (& /*unused*/)[element_count]) {
    static_assert(element_count >= 3, "a vector operand has three components");
}

template <typename element_type> inline void vector_operand_check(element_type *const &pointer) {
    assert_true(pointer != nullptr);
}

// The number of elements of an array, for assertions on indices. The array
// must be the array itself, not a pointer to its first element.
template <typename element_type, uint32_t element_count>
[[nodiscard]] constexpr int32_t array_count(const element_type (& /*unused*/)[element_count]) {
    return static_cast<int32_t>(element_count);
}

#endif
