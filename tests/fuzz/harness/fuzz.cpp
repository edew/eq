/*
fuzz.cpp -- shared support for the libFuzzer harnesses (see fuzz.h).

Allocation: none after start-up; every buffer is static. The base directory
is made once, in the first call. The harness is a test tool: a failure of its
own plumbing (a file that cannot be made) aborts with a message.
*/

#include "fuzz.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "simulator_link.h"

#ifndef REPOSITORY_ROOT
// Unavoidable conditional: the repository root is only known to the Makefile.
#error REPOSITORY_ROOT must name the repository root
#endif

constexpr size_t PATH_BYTES_MAX = 1024;
constexpr size_t BASE_DIRECTORY_BYTES_MAX = 512;
constexpr int32_t ARGUMENTS_MAX = 64;
/* The engine is deep and keeps big arrays on the stack. */
constexpr size_t WORKER_STACK_BYTES = 64 * 1024 * 1024;

volatile bool fuzz_armed;
int32_t fuzz_errors;
char fuzz_last_error[256];

static char base_directory[BASE_DIRECTORY_BYTES_MAX];

[[noreturn]] static void fatal(const char *what) {
    simulator_assert(what != nullptr);
    simulator_assert(what[0] != 0);
    // Best effort: the process aborts next, stderr is all there is.
    (void)fprintf(stderr, "harness: %s: %s\n", what, strerror(errno));
    abort();
}

/* out = first + "/" + second, or out = first when second is null. */
static void path_join(char *out, const char *first, const char *second) {
    simulator_assert(out != nullptr);
    simulator_assert(first != nullptr);
    const size_t first_length = strlen(first);
    const size_t second_length = second != nullptr ? strlen(second) + 1 : 0;
    if (first_length + second_length >= PATH_BYTES_MAX) {
        fatal("path too long");
    }
    memcpy(out, first, first_length);
    if (second != nullptr) {
        out[first_length] = '/';
        memcpy(out + first_length + 1, second, second_length);
    } else {
        out[first_length] = 0;
    }
}

static void directories_make(const char *path) {
    char partial[PATH_BYTES_MAX];

    simulator_assert(path != nullptr);
    simulator_assert(path[0] == '/');
    path_join(partial, path, nullptr);
    for (size_t i = 1; partial[i] != 0; i++) {
        if (partial[i] == '/') {
            partial[i] = 0;
            // Existing directories are fine: only the last mkdir's result matters.
            (void)mkdir(partial, 0755);
            partial[i] = '/';
        }
    }
    if (mkdir(partial, 0755) != 0 && errno != EEXIST) {
        fatal(partial);
    }
}

static void link_make(const char *target, const char *name) {
    char path[PATH_BYTES_MAX];

    simulator_assert(target != nullptr);
    simulator_assert(base_directory[0] != 0);
    path_join(path, base_directory, name);
    if (symlink(target, path) != 0 && errno != EEXIST) {
        fatal(path);
    }
}

const char *fuzz_base_directory(void) {
    if (base_directory[0] != 0) {
        return base_directory;
    }
    const char *data = getenv("EQ_DATA"); /* the directory with pak0.pak */
    const char *temporary = getenv("TMPDIR");
    char path[PATH_BYTES_MAX];

    simulator_assert(base_directory[0] == 0);
    if (data == nullptr) {
        data = REPOSITORY_ROOT "/id1";
    }
    if (temporary == nullptr) {
        temporary = "/tmp";
    }
    path_join(base_directory, temporary, "eqfuzz-XXXXXX");
    if (mkdtemp(base_directory) == nullptr) {
        fatal("mkdtemp");
    }
    directories_make(fuzz_base_directory_path("id1"));
    directories_make(fuzz_base_directory_path("qw"));
    path_join(path, data, "pak0.pak");
    link_make(path, "id1/pak0.pak");
    path_join(path, data, "pak1.pak");
    if (access(path, R_OK) == 0) {
        link_make(path, "id1/pak1.pak");
    }
    link_make(REPOSITORY_ROOT "/qw-qc/qwprogs.dat", "qw/qwprogs.dat");
    return base_directory;
}

const char *fuzz_base_directory_path(const char *relative) {
    static char path[PATH_BYTES_MAX];

    simulator_assert(relative != nullptr);
    simulator_assert(base_directory[0] != 0);
    path_join(path, base_directory, relative);
    return path;
}

void fuzz_hook(bool quit, const char *text) {
    simulator_assert(text != nullptr);
    simulator_assert(fuzz_errors >= 0);
    if (!fuzz_armed) {
        // Best effort: the process aborts next, stderr is all there is.
        (void)fprintf(
            stderr, "harness: engine %s outside fuzz_call: %s\n", quit ? "quit" : "error", text
        );
        abort();
    }
    fuzz_errors++;
    // Truncation of a long error text is fine: it is only shown to a person.
    (void)snprintf(fuzz_last_error, sizeof(fuzz_last_error), "%s", text);
    fuzz_armed = false;
    pthread_exit(nullptr); /* the engine call is over; the harness thread goes on */
}

typedef struct {
    int32_t operation;
    void *argument;
} call_t;

/* The thread entry point: pthread_create takes a function pointer, the one
callback this harness cannot avoid; it dispatches by operation number. */
static void *worker(void *parameter) {
    simulator_assert(parameter != nullptr);
    const call_t *call = static_cast<const call_t *>(parameter);
    simulator_assert(call->operation > 0);

    fuzz_operation_run(call->operation, call->argument);
    fuzz_armed = false;
    return nullptr;
}

bool fuzz_call(int32_t operation, void *argument) {
    call_t call = {operation, argument};
    pthread_attr_t attributes;
    pthread_t thread;
    const int32_t errors = fuzz_errors;

    simulator_assert(operation > 0);
    simulator_assert(!fuzz_armed);
    if (pthread_attr_init(&attributes) != 0 ||
        pthread_attr_setstacksize(&attributes, WORKER_STACK_BYTES) != 0) {
        fatal("pthread_attr");
    }
    fuzz_armed = true;
    if (pthread_create(&thread, &attributes, worker, &call) != 0) {
        fatal("pthread_create");
    }
    if (pthread_join(thread, nullptr) != 0) {
        fatal("pthread_join");
    }
    if (pthread_attr_destroy(&attributes) != 0) {
        fatal("pthread_attr_destroy");
    }
    return fuzz_errors != errors; /* fuzz_hook ended the thread */
}

/* Overrides the engines' weak no-op; live once fuzz_arguments_build has run. */
static bool hook_live;

void simulator_error_hook(bool quit, const char *text) {
    simulator_assert(text != nullptr);
    simulator_assert(fuzz_errors >= 0);
    if (hook_live) {
        fuzz_hook(quit, text);
    }
}

const char **fuzz_arguments_build(
    const char *simulator_address, const char *const *extra, int32_t *argument_count
) {
    static const char *arguments[ARGUMENTS_MAX];
    static char descriptor_text[16];
    int32_t count = 0;

    simulator_assert(simulator_address != nullptr);
    simulator_assert(argument_count != nullptr);
    const int32_t descriptor = open("/dev/null", O_RDWR);
    if (descriptor < 0) {
        fatal("/dev/null");
    }
    if (snprintf(descriptor_text, sizeof(descriptor_text), "%d", descriptor) < 0) {
        fatal("descriptor");
    }
    arguments[count++] = "eq-fuzz";
    arguments[count++] = "-basedir";
    arguments[count++] = fuzz_base_directory();
    arguments[count++] = "-simfd";
    arguments[count++] = descriptor_text;
    arguments[count++] = "-simaddr";
    arguments[count++] = simulator_address;
    for (int32_t i = 0; extra != nullptr && extra[i] != nullptr && count < ARGUMENTS_MAX - 1; i++) {
        arguments[count++] = extra[i];
    }
    arguments[count] = nullptr;
    hook_live = true;
    *argument_count = count;
    return arguments;
}

void fuzz_file_write(const char *relative_path, const uint8_t *data, size_t size) {
    char path[PATH_BYTES_MAX];

    simulator_assert(relative_path != nullptr);
    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    path_join(path, fuzz_base_directory(), relative_path);
    char *slash = strrchr(path, '/');
    simulator_assert(slash != nullptr);
    *slash = 0;
    directories_make(path);
    *slash = '/';
    FILE *file = fopen(path, "wb");
    if (file == nullptr) {
        fatal(path);
    }
    if (size > 0 && fwrite(data, 1, size, file) != size) {
        fatal(path);
    }
    if (fclose(file) != 0) {
        fatal(path);
    }
}

void fuzz_file_remove(const char *relative_path) {
    char path[PATH_BYTES_MAX];

    simulator_assert(relative_path != nullptr);
    simulator_assert(base_directory[0] != 0);
    path_join(path, base_directory, relative_path);
    // The file is a cache the engine may not have made: absence is fine.
    (void)unlink(path);
}

int32_t fuzz_reader_byte_read(fuzz_reader_t *reader) {
    simulator_assert(reader != nullptr);
    simulator_assert(reader->position <= reader->size);
    if (reader->position >= reader->size) {
        return -1;
    }
    return reader->data[reader->position++];
}

int32_t fuzz_reader_short_read(fuzz_reader_t *reader) {
    simulator_assert(reader != nullptr);
    simulator_assert(reader->position <= reader->size);
    const int32_t low = fuzz_reader_byte_read(reader);
    const int32_t high = fuzz_reader_byte_read(reader);
    if (low < 0 || high < 0) {
        return -1;
    }
    return low | (high << 8);
}
