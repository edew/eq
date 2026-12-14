/*
fuzz.h -- shared support for the libFuzzer harnesses.

Each harness links one engine's objects (built with make FUZZ=1) and drives
its real code. Engine state is set up once, in the first call, from a
private base directory of symlinks to the paks (fuzz.cpp). The engines run
under the simulator link with its socket on /dev/null: virtual clock and
network, console output swallowed.

Recoverable engine errors (host_error, host_game_end) do not unwind by
themselves: the engine records them in host_error_state and returns, and a
harness checks and clears that after the call (see nq_harness.cpp,
qwcl_harness.cpp).

system_error and system_quit cannot return, and call fuzz_hook through
simulator_error_hook. fuzz_call runs each engine call on a worker thread of
its own; inside it fuzz_hook ends that thread, so a fatal error is terminal
for that call only, and an input the engine rejects with one is a rejection,
not a crash. Nothing jumps and no frame is resumed. Memory errors are crashes
(ASan).

An engine call is named by an operation number and one argument pointer; the
worker thread runs it through fuzz_operation_run, which each harness binary
defines as a switch over its operations (no callbacks).
*/

#ifndef FUZZ_H
#define FUZZ_H

#include <stddef.h>
#include <stdint.h>

extern volatile bool fuzz_armed;
extern int32_t fuzz_errors; /* system_error/system_quit caught so far */
extern char fuzz_last_error[256];

/* Creates the base directory (once) and returns its path: id1/ holds
symlinks to the paks, qw/ holds qwprogs.dat. */
[[nodiscard]] const char *fuzz_base_directory(void);

/* Engine argv: "-basedir DIR -simfd FD -simaddr ADDR" then the extra words
(a null-terminated list). Installs the hook. Returns the static argv, the
shape the engines' argument parsers take (a pointer to strings: the one place
a pointer to pointers is the interface), and stores its length. */
[[nodiscard]] const char **fuzz_arguments_build(
    const char *simulator_address, const char *const *extra, int32_t *argument_count
);

/* DIR/relative in a static buffer. */
[[nodiscard]] const char *fuzz_base_directory_path(const char *relative);

/* Writes a file under the base directory, making directories. */
void fuzz_file_write(const char *relative_path, const uint8_t *data, size_t size);
void fuzz_file_remove(const char *relative_path);

/* Called by simulator_error_hook. */
[[noreturn]] void fuzz_hook(bool quit, const char *text);

/* Runs one engine operation (defined by each harness binary). */
void fuzz_operation_run(int32_t operation, void *argument);

/* Runs fuzz_operation_run(operation, argument) on a worker thread and waits
for it; returns true if the thread was ended by a system_error or system_quit
inside, else false. */
[[nodiscard]] bool fuzz_call(int32_t operation, void *argument);

/* Little-endian readers for structured inputs. */
typedef struct {
    const uint8_t *data;
    size_t size;
    size_t position;
} fuzz_reader_t;

[[nodiscard]] int32_t fuzz_reader_byte_read(fuzz_reader_t *reader);  /* -1 at the end */
[[nodiscard]] int32_t fuzz_reader_short_read(fuzz_reader_t *reader); /* -1 at the end */

/* The most packets or messages a harness input is split into. */
constexpr int32_t FUZZ_PACKETS_MAX = 64;

/* The largest input a harness expects (libFuzzer's -max_len is far below). */
constexpr size_t FUZZ_INPUT_BYTES_MAX = 1U << 26;

/* The libFuzzer entry point each harness defines. */
// libFuzzer fixes this name.
extern "C" int LLVMFuzzerTestOneInput( // NOLINT(readability-identifier-naming)
    const uint8_t *data, size_t size
);

#endif
