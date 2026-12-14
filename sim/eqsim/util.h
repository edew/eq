// util.h -- small helpers shared by the simulator: assertions, bounded
// strings, PRNG, hashing and file-system operations.
//
// The simulator uses no C++ standard library: only the C library and POSIX.
// Every buffer has an explicit capacity and overflowing one is a bug that
// stops the program (assert_true) or, for user input, an error (die).

#ifndef UTIL_H
#define UTIL_H

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Assertions stay on in every build: the simulator is a test tool. A failed
// assertion is a bug in the simulator itself: it reports the place and aborts,
// which is the recovery action (there is no state worth saving).
[[noreturn]] void assertion_failed(const char *file, int32_t line);

inline void
assert_true(bool condition, const char *file = __builtin_FILE(), int32_t line = __builtin_LINE()) {
    if (!condition) {
        assertion_failed(file, line);
    }
}

// Paths given on the command line or built from them.
constexpr uint32_t PATH_LENGTH_MAX = 1024;

// The largest block allocate_zeroed hands out: the simulator's biggest
// structure (a world, tens of MiB) with a wide margin.
constexpr uint64_t ALLOCATION_BYTES_MAX = 1ULL << 30;

// Prints "eqsim: <message>" and exits with status 2 (usage or setup error).
[[noreturn]] void die(const char *format, ...) __attribute__((format(printf, 1, 2)));

// Zero-filled memory for a large structure, at startup only; dies if there
// is not enough.
[[nodiscard]] void *allocate_zeroed(uint64_t size);

// A string of at most `capacity` bytes, always NUL-terminated after `length`
// bytes. It may hold NUL bytes itself (engine output can), so `length` and
// not the terminator is its size. Zero-filled memory is a valid empty string.
template <uint32_t capacity> struct bounded_string_t {
    uint32_t length;
    char bytes[capacity + 1];

    bounded_string_t() : length(0) {
        bytes[0] = 0;
    }

    void clear() {
        assert_true(length <= capacity);
        length = 0;
        bytes[0] = 0;
    }

    [[nodiscard]] const char *chars() const {
        assert_true(length <= capacity);
        // The analyzer stops inlining assert_true deep in a call chain and
        // then forgets the bound asserted on the line above.
        // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
        assert_true(bytes[length] == 0);
        return bytes;
    }

    [[nodiscard]] bool fits(uint32_t count) const {
        assert_true(length <= capacity);
        return count <= capacity - length;
    }

    void append(const char *data, uint32_t count) {
        assert_true(length <= capacity);
        assert_true(fits(count));
        assert_true(data != nullptr || count == 0);
        if (count > 0) {
            memcpy(bytes + length, data, count);
        }
        length += count;
        bytes[length] = 0;
    }

    void append_text(const char *text) {
        assert_true(text != nullptr);
        assert_true(length <= capacity);
        append(text, static_cast<uint32_t>(strlen(text)));
    }

    void append_char(char character) {
        assert_true(length < capacity);
        assert_true(bytes[length] == 0);
        append(&character, 1);
    }

    // NOLINTNEXTLINE(cert-dcl50-cpp): printf-style, checked by the format attribute
    void append_format(const char *format, ...) __attribute__((format(printf, 2, 3))) {
        assert_true(format != nullptr);
        assert_true(length <= capacity);
        va_list arguments;
        va_start(arguments, format);
        int32_t written = vsnprintf(bytes + length, capacity + 1 - length, format, arguments);
        va_end(arguments);
        assert_true(written >= 0);
        assert_true(fits(static_cast<uint32_t>(written)));
        length += static_cast<uint32_t>(written);
    }

    void assign(const char *data, uint32_t count) {
        assert_true(count <= capacity);
        assert_true(data != nullptr || count == 0);
        clear();
        append(data, count);
    }

    void assign_text(const char *text) {
        assert_true(text != nullptr);
        assert_true(length <= capacity);
        clear();
        append_text(text);
    }

    // Keeps the first `count` bytes.
    void truncate(uint32_t count) {
        assert_true(count <= length);
        assert_true(length <= capacity);
        length = count;
        bytes[length] = 0;
    }

    [[nodiscard]] bool equals(const char *data, uint32_t count) const {
        assert_true(data != nullptr || count == 0);
        assert_true(length <= capacity);
        return length == count && (count == 0 || memcmp(bytes, data, count) == 0);
    }

    [[nodiscard]] bool equals_text(const char *text) const {
        assert_true(text != nullptr);
        assert_true(length <= capacity);
        return equals(text, static_cast<uint32_t>(strlen(text)));
    }

    template <uint32_t other_capacity>
    [[nodiscard]] bool equals(const bounded_string_t<other_capacity> &other) const {
        assert_true(other.length <= other_capacity);
        assert_true(length <= capacity);
        return equals(other.bytes, other.length);
    }

    [[nodiscard]] bool starts_with(const char *text) const {
        assert_true(text != nullptr);
        assert_true(length <= capacity);
        uint32_t count = static_cast<uint32_t>(strlen(text));
        return length >= count && memcmp(bytes, text, count) == 0;
    }

    [[nodiscard]] bool empty() const {
        assert_true(length <= capacity);
        assert_true(bytes[length] == 0);
        return length == 0;
    }
};

using path_string_t = bounded_string_t<PATH_LENGTH_MAX>;

// Index of the first `count` bytes of needle in haystack at or after `from`,
// or -1. An empty needle is found at `from`.
[[nodiscard]] int64_t text_find(
    const char *haystack,
    uint32_t haystack_length,
    uint32_t from,
    const char *needle,
    uint32_t needle_length
);

// xoshiro256** seeded through splitmix64: fast, and identical everywhere.
struct random_generator_t {
    uint64_t state[4];

    void init(uint64_t seed);
    [[nodiscard]] uint64_t next();
    // Uniform in [0, bound). bound > 0.
    [[nodiscard]] uint64_t below(uint64_t bound);
    // Uniform in [minimum, maximum]. minimum <= maximum.
    [[nodiscard]] int64_t range(int64_t minimum, int64_t maximum);
    // True with probability `probability`.
    [[nodiscard]] bool chance(double probability);
    [[nodiscard]] double unit(); // [0, 1)
};

// FNV-1a, 64-bit, streaming.
struct fnv64_t {
    uint64_t hash;

    void init() {
        hash = 0xcbf29ce484222325ULL;
    }

    void add(const void *data, uint64_t length);
};

// The absolute form of path, as std::filesystem::absolute makes it: path
// itself if it starts with '/', else the working directory, '/' and path.
void path_absolute(path_string_t *out, const char *path);

// Like `mkdir -p`: creates path and its missing parents. Dies on failure.
void directories_create(const char *path);

// Like `rm -rf`, never following symbolic links. A missing path is not an
// error; any other failure dies.
void tree_remove(const char *path);

// True if path names an existing file (following symbolic links).
[[nodiscard]] bool path_exists(const char *path);

// Closes the descriptor. A failure is not reported: close leaves the
// descriptor released even when interrupted, so there is nothing to retry.
void descriptor_close(int32_t descriptor);

#endif // UTIL_H
