#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>

void assertion_failed(const char *file, int32_t line) {
    // Nothing can be done if stderr is broken: the abort follows anyway.
    (void)fprintf(stderr, "eqsim: assertion failed (%s:%d)\n", file, line);
    abort();
}

// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style, checked by the format attribute
void die(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(format[0] != 0);
    va_list arguments;
    va_start(arguments, format);
    // Nothing can be done if stderr is broken: the exit follows anyway.
    (void)fputs("eqsim: ", stderr);
    (void)vfprintf(stderr, format, arguments);
    (void)fputc('\n', stderr);
    va_end(arguments);
    exit(2);
}

void *allocate_zeroed(uint64_t size) {
    assert_true(size > 0);
    assert_true(size <= ALLOCATION_BYTES_MAX);
    void *memory = calloc(1, size);
    if (memory == nullptr) {
        die("out of memory");
    }
    return memory;
}

int64_t text_find(
    const char *haystack,
    uint32_t haystack_length,
    uint32_t from,
    const char *needle,
    uint32_t needle_length
) {
    assert_true(haystack != nullptr || haystack_length == 0);
    assert_true(needle != nullptr || needle_length == 0);
    if (from > haystack_length || needle_length > haystack_length - from) {
        return -1;
    }
    if (needle_length == 0) {
        return from;
    }
    assert_true(haystack != nullptr);
    assert_true(needle != nullptr);
    for (uint32_t i = from; i + needle_length <= haystack_length; i++) {
        if (memcmp(haystack + i, needle, needle_length) == 0) {
            return i;
        }
    }
    return -1;
}

static uint64_t split_mix(uint64_t *state) {
    assert_true(state != nullptr);
    uint64_t before = *state;
    *state += 0x9e3779b97f4a7c15ULL;
    assert_true(*state != before);
    uint64_t mixed = *state;
    mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
    mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
    return mixed ^ (mixed >> 31);
}

void random_generator_t::init(uint64_t seed) {
    for (uint32_t i = 0; i < 4; i++) {
        state[i] = split_mix(&seed);
    }
    // xoshiro's all-zero state is a fixed point that never leaves zero.
    assert_true(state[0] != 0 || state[1] != 0 || state[2] != 0 || state[3] != 0);
}

static uint64_t rotate_left(uint64_t value, int32_t shift) {
    assert_true(shift > 0);
    assert_true(shift < 64);
    return (value << shift) | (value >> (64 - shift));
}

uint64_t random_generator_t::next() {
    assert_true(state[0] != 0 || state[1] != 0 || state[2] != 0 || state[3] != 0);
    uint64_t result = rotate_left(state[1] * 5, 7) * 9;
    uint64_t shifted = state[1] << 17;
    state[2] ^= state[0];
    state[3] ^= state[1];
    state[1] ^= state[2];
    state[0] ^= state[3];
    state[2] ^= shifted;
    state[3] = rotate_left(state[3], 45);
    assert_true(state[0] != 0 || state[1] != 0 || state[2] != 0 || state[3] != 0);
    return result;
}

uint64_t random_generator_t::below(uint64_t bound) {
    assert_true(bound > 0);
    // Lemire's multiply-shift is overkill here; modulo bias is irrelevant
    // for test generation but must be deterministic, which this is.
    uint64_t value = next() % bound;
    assert_true(value < bound);
    return value;
}

int64_t random_generator_t::range(int64_t minimum, int64_t maximum) {
    assert_true(minimum <= maximum);
    assert_true(static_cast<uint64_t>(maximum - minimum) < UINT64_MAX);
    int64_t value =
        minimum + static_cast<int64_t>(below(static_cast<uint64_t>(maximum - minimum) + 1));
    assert_true(value >= minimum);
    assert_true(value <= maximum);
    return value;
}

double random_generator_t::unit() {
    double value = static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    assert_true(value >= 0);
    assert_true(value < 1);
    return value;
}

bool random_generator_t::chance(double probability) {
    assert_true(!isnan(probability));
    assert_true(state[0] != 0 || state[1] != 0 || state[2] != 0 || state[3] != 0);
    return probability > 0 && unit() < probability;
}

void fnv64_t::add(const void *data, uint64_t length) {
    assert_true(data != nullptr || length == 0);
    assert_true(length <= ALLOCATION_BYTES_MAX);
    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    for (uint64_t i = 0; i < length; i++) {
        hash ^= bytes[i];
        hash *= 0x100000001b3ULL;
    }
}

void path_absolute(path_string_t *out, const char *path) {
    assert_true(out != nullptr);
    assert_true(path != nullptr);
    out->clear();
    if (path[0] == '/') {
        out->append_text(path);
        return;
    }
    char working_directory[PATH_LENGTH_MAX + 1];
    if (getcwd(working_directory, sizeof(working_directory)) == nullptr) {
        die("getcwd: %s", strerror(errno));
    }
    out->append_text(working_directory);
    if (out->length == 0 || out->bytes[out->length - 1] != '/') {
        out->append_char('/');
    }
    out->append_text(path);
    assert_true(out->length > 0);
    assert_true(out->bytes[0] == '/');
}

static void directory_create(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    assert_true(strlen(path) <= PATH_LENGTH_MAX);
    if (mkdir(path, 0777) == 0) {
        return;
    }
    struct stat status;
    if (errno == EEXIST && stat(path, &status) == 0 && S_ISDIR(status.st_mode)) {
        return;
    }
    die("can't create directory %s: %s", path, strerror(errno));
}

void directories_create(const char *path) {
    assert_true(path != nullptr);
    uint32_t length = static_cast<uint32_t>(strlen(path));
    assert_true(length <= PATH_LENGTH_MAX);
    if (length == 0) {
        return;
    }
    char prefix[PATH_LENGTH_MAX + 1];
    for (uint32_t i = 1; i < length; i++) {
        if (path[i] == '/' && path[i - 1] != '/') {
            memcpy(prefix, path, i);
            prefix[i] = 0;
            directory_create(prefix);
        }
    }
    directory_create(path);
}

bool path_exists(const char *path) {
    assert_true(path != nullptr);
    assert_true(strlen(path) <= PATH_LENGTH_MAX);
    struct stat status;
    return stat(path, &status) == 0;
}

void descriptor_close(int32_t descriptor) {
    assert_true(descriptor >= 0);
    assert_true(descriptor < 1 << 20);
    // The result is not used: see the header, a failed close has no recovery.
    (void)close(descriptor);
}

// Directories nest at most this deep under a removed tree, and a tree holds
// at most this many entries: the simulator's output trees are a few levels
// and a few thousand files.
constexpr uint32_t TREE_DEPTH_MAX = 64;
constexpr uint32_t TREE_ENTRIES_MAX = 1 << 22;

// Removes every non-directory entry of the directory `path`. Returns true and
// leaves `path` naming the first subdirectory seen (its length in
// `child_length`), or returns false with `path` unchanged if there is none.
static bool directory_clear_files(path_string_t *path, uint32_t *child_length) {
    assert_true(path != nullptr);
    assert_true(child_length != nullptr);
    assert_true(path->length > 0);
    DIR *directory = opendir(path->chars());
    if (directory == nullptr) {
        die("can't read directory %s: %s", path->chars(), strerror(errno));
    }
    uint32_t base_length = path->length;
    bool found = false;
    for (uint32_t i = 0; i < TREE_ENTRIES_MAX && !found; i++) {
        struct dirent *entry = readdir(directory);
        if (entry == nullptr) {
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        path->truncate(base_length);
        path->append_char('/');
        path->append_text(entry->d_name);
        struct stat status;
        if (lstat(path->chars(), &status) != 0) {
            die("can't stat %s: %s", path->chars(), strerror(errno));
        }
        if (S_ISDIR(status.st_mode)) {
            found = true; // descend into it; path stays the child's
            *child_length = path->length;
        } else if (unlink(path->chars()) != 0) {
            die("can't remove %s: %s", path->chars(), strerror(errno));
        }
    }
    // The directory was only read: a failed close loses nothing.
    (void)closedir(directory);
    if (!found) {
        path->truncate(base_length);
    }
    return found;
}

// Cuts the last component off `path`: the parent directory of a tree entry.
static void path_parent(path_string_t *path) {
    assert_true(path != nullptr);
    assert_true(path->length > 1);
    uint32_t slash = 0;
    for (uint32_t i = 0; i < path->length; i++) {
        if (path->bytes[i] == '/') {
            slash = i;
        }
    }
    assert_true(slash > 0);
    path->truncate(slash);
}

void tree_remove(const char *path) {
    assert_true(path != nullptr);
    assert_true(strlen(path) <= PATH_LENGTH_MAX);
    struct stat status;
    if (lstat(path, &status) != 0) {
        if (errno == ENOENT) {
            return;
        }
        die("can't stat %s: %s", path, strerror(errno));
    }
    if (!S_ISDIR(status.st_mode)) {
        if (unlink(path) != 0) {
            die("can't remove %s: %s", path, strerror(errno));
        }
        return;
    }
    // Depth-first without recursion: `current` is the directory being
    // cleared, `depth` how far below the root it is.
    path_string_t current;
    uint32_t depth = 0;
    current.assign_text(path);
    for (uint32_t step = 0; step < TREE_ENTRIES_MAX; step++) {
        uint32_t child_length = 0;
        if (directory_clear_files(&current, &child_length)) {
            assert_true(depth < TREE_DEPTH_MAX);
            assert_true(child_length == current.length);
            depth++;
            continue;
        }
        if (rmdir(current.chars()) != 0) {
            die("can't remove %s: %s", current.chars(), strerror(errno));
        }
        if (depth == 0) {
            return;
        }
        depth--;
        path_parent(&current);
    }
    die("can't remove %s: too many entries", path);
}
