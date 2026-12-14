#ifndef LIBC_CHECKED_H
#define LIBC_CHECKED_H

// Rule 7: the engine checks every libc result. These inline functions are the
// one place where libc results are examined or dropped. Each one either
// verifies the outcome (a failure is fatal through system_error, whose
// definition is the program's own, resolved at link time) or drops a result
// that carries nothing the caller could use, with the reason given once, here,
// rather than at every call.

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include "assertion.h"

// -- memory ------------------------------------------------------------------

// memcpy returns its destination, which the caller already holds. An empty
// copy may come with a null source (an empty message). The regions must not overlap (memcpy's contract); the check makes a violation fatal
// instead of silently corrupting data.
inline void memory_copy(
    void *destination,
    const void *source,
    size_t count,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(count == 0 || source != nullptr, location_file, location_line);
    const uintptr_t destination_address = reinterpret_cast<uintptr_t>(destination);
    const uintptr_t source_address = reinterpret_cast<uintptr_t>(source);
    assert_true(
        destination_address + count <= source_address ||
            source_address + count <= destination_address,
        location_file,
        location_line
    );
    if (count > 0) {
        (void)memcpy(destination, source, count);
    }
}

// memmove returns its destination, which the caller already holds.
inline void memory_move(
    void *destination,
    const void *source,
    size_t count,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(source != nullptr, location_file, location_line);
    (void)memmove(destination, source, count);
}

// memset returns its destination, which the caller already holds.
inline void memory_set(
    void *destination,
    int32_t value,
    size_t count,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(value >= 0 && value <= 255, location_file, location_line);
    (void)memset(destination, value, count);
}

// -- strings -----------------------------------------------------------------

// strcpy into an array: the source and its terminator must fit. strcpy returns
// its destination, which the caller already holds.
template <size_t capacity>
inline void string_copy(
    char (&destination)[capacity],
    const char *source,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(source != nullptr, location_file, location_line);
    const size_t length = strlen(source);
    assert_true(length < capacity, location_file, location_line);
    (void)memcpy(destination, source, length + 1);
}

// strcpy into a buffer known only by its capacity.
inline void string_copy_bounded(
    char *destination,
    size_t capacity,
    const char *source,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(source != nullptr, location_file, location_line);
    const size_t length = strlen(source);
    assert_true(length < capacity, location_file, location_line);
    (void)memcpy(destination, source, length + 1);
}

// strncpy: at most count characters are copied and a longer source is
// truncated, which the callers rely on; the destination is zero padded. It
// returns its destination, which the caller already holds.
inline void string_copy_count(
    char *destination,
    const char *source,
    size_t count,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(source != nullptr, location_file, location_line);
    (void)strncpy(destination, source, count);
}

// strcat onto an array: the joined string and its terminator must fit. strcat
// returns its destination, which the caller already holds.
template <size_t capacity>
inline void string_append(
    char (&destination)[capacity],
    const char *source,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(source != nullptr, location_file, location_line);
    const size_t used = strlen(destination);
    const size_t length = strlen(source);
    assert_true(used + length < capacity, location_file, location_line);
    (void)memcpy(destination + used, source, length + 1);
}

// strcat onto a buffer known only by its capacity.
inline void string_append_bounded(
    char *destination,
    size_t capacity,
    const char *source,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(source != nullptr, location_file, location_line);
    const size_t used = strlen(destination);
    const size_t length = strlen(source);
    assert_true(used + length < capacity, location_file, location_line);
    (void)memcpy(destination + used, source, length + 1);
}

// sprintf into an array: the text and its terminator must fit; the length
// written is not needed (strlen gives it when it is).
template <size_t capacity>
__attribute__((format(printf, 2, 3))) inline void
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
string_format(char (&destination)[capacity], const char *format, ...) {
    assert_true(format != nullptr);
    va_list arguments;
    va_start(arguments, format);
    const int32_t length = vsnprintf(destination, capacity, format, arguments);
    va_end(arguments);
    assert_true(length >= 0);
    assert_true(static_cast<size_t>(length) < capacity);
}

// sprintf into a buffer known only by its capacity.
__attribute__((format(printf, 3, 4))) inline void
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
string_format_bounded(char *destination, size_t capacity, const char *format, ...) {
    assert_true(destination != nullptr);
    assert_true(format != nullptr);
    assert_true(capacity > 0);
    va_list arguments;
    va_start(arguments, format);
    const int32_t length = vsnprintf(destination, capacity, format, arguments);
    va_end(arguments);
    assert_true(length >= 0);
    assert_true(static_cast<size_t>(length) < capacity);
}

// vsnprintf for messages whose text may be longer than the buffer: the console
// and the log keep the head of an over-long line, so truncation is the
// defined behaviour here, not an error. Only an encoding failure (a negative
// result) is one. The length that would have been written is not needed.
__attribute__((format(printf, 3, 0))) inline void string_format_arguments_truncate(
    char *destination,
    size_t capacity,
    const char *format,
    va_list arguments,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(format != nullptr, location_file, location_line);
    assert_true(capacity > 0, location_file, location_line);
    const int32_t length = vsnprintf(destination, capacity, format, arguments);
    assert_true(length >= 0, location_file, location_line);
}

// -- numbers -----------------------------------------------------------------

// atoi: console arguments, cvar values and protocol text are read leniently by
// design; text that is not a number reads as 0, and the engine's behaviour
// (and the golden output) depends on exactly that. strtol would change the
// result for text like "12abc" or an overflow.
[[nodiscard]] inline int32_t string_integer_parse(const char *text) {
    assert_true(text != nullptr);
    return atoi(text); // NOLINT(cert-err34-c): lenient parse, see above
}

// rand: the particle effects and sound dither draw from libc's generator, as
// the original did. It is not used for anything that needs good randomness.
[[nodiscard]] inline int32_t random_next(void) {
    return rand(); // NOLINT(cert-msc30-c,cert-msc50-cpp): visual effects only
}

// A char read as an int. char is signed on this target and the engine's text
// code has always taken high characters as negative values (the console, the
// token parser and the wad name hash depend on it), so this is the sign
// extension, kept explicit and in one place.
[[nodiscard]] inline int32_t character_sign_extend(char character) {
    return character; // NOLINT(bugprone-signed-char-misuse,cert-str34-c): see above
}

// -- files -------------------------------------------------------------------

// The engine's files are small and local; a failed write, flush, seek or close
// means the disk is full or gone, and nothing the engine can do repairs that,
// so each of these is fatal with the reason from errno.

inline void file_close(
    FILE *file,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(file != nullptr, location_file, location_line);
    assert_true(fileno(file) >= 0, location_file, location_line);
    if (fclose(file) != 0) {
        system_error("Error closing file: %s", strerror(errno));
    }
}

inline void file_write(
    const void *data,
    size_t size,
    size_t count,
    FILE *file,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(data != nullptr, location_file, location_line);
    assert_true(file != nullptr, location_file, location_line);
    if (size == 0 || count == 0) {
        return; // fwrite returns 0 for an empty write, which is not a failure
    }
    if (fwrite(data, size, count, file) != count) {
        system_error("Error writing file: %s", strerror(errno));
    }
}

// fread: true when all count items of the given size were read. An empty read
// (size or count of zero) succeeds. A short read is the caller's to handle,
// since a truncated file is bad input, not a program error.
[[nodiscard]] inline bool file_read(
    void *data,
    size_t size,
    size_t count,
    FILE *file,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(data != nullptr, location_file, location_line);
    assert_true(file != nullptr, location_file, location_line);
    if (size == 0 || count == 0) {
        return true;
    }
    return fread(data, size, count, file) == count;
}

inline void file_flush(
    FILE *file,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(file != nullptr, location_file, location_line);
    assert_true(fileno(file) >= 0, location_file, location_line);
    if (fflush(file) != 0) {
        system_error("Error flushing file: %s", strerror(errno));
    }
}

inline void file_seek(
    FILE *file,
    int32_t offset,
    int32_t origin,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(file != nullptr, location_file, location_line);
    assert_true(
        origin == SEEK_SET || origin == SEEK_CUR || origin == SEEK_END, location_file, location_line
    );
    if (fseek(file, offset, origin) != 0) {
        system_error("Error seeking in file: %s", strerror(errno));
    }
}

// fprintf to a text file (a config, a save game, a log).
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 2, 3))) inline void file_print(FILE *file, const char *format, ...) {
    assert_true(file != nullptr);
    assert_true(format != nullptr);
    va_list arguments;
    va_start(arguments, format);
    const int32_t length = vfprintf(file, format, arguments);
    va_end(arguments);
    if (length < 0) {
        system_error("Error writing file: %s", strerror(errno));
    }
}

// close of a descriptor on a path that is already failing or shutting down:
// the failure that brought the caller here is the one reported, and a close
// error on top of it carries nothing further to act on.
inline void file_descriptor_close(
    int32_t file_descriptor,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(file_descriptor >= 0, location_file, location_line);
    assert_true(fcntl(file_descriptor, F_GETFD) != -1, location_file, location_line);
    (void)close(file_descriptor);
}

// signal: installs a handler, or ignores the signal with SIG_IGN. Failure (an
// invalid signal number) is a program error. signal returns the previous
// handler, which no caller needs.
inline void signal_handler_install(
    int32_t signal_number,
    __sighandler_t handler,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(signal_number > 0, location_file, location_line);
    assert_true(handler != SIG_ERR, location_file, location_line);
    if (signal(signal_number, handler) == SIG_ERR) {
        system_error(
            "Error installing the handler for signal %d: %s", signal_number, strerror(errno)
        );
    }
}

#endif
