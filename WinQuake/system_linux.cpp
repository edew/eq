#include <unistd.h>
#include <signal.h>
#include <stdlib.h>
#include <limits.h>
#include <sys/time.h>
#include <sys/types.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <string.h>
#include <ctype.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <errno.h>

#include "quake_definitions.h"
#include "simulator_link.h"

bool is_dedicated;

static int32_t no_standard_output = 0;

static const char *base_directory = ".";
[[maybe_unused]] static const char *cache_directory = "/tmp";

static console_variable_t system_line_refresh = {"sys_linerefresh", "0"}; // set for entity display

// =======================================================================
// General routines
// =======================================================================

// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void system_printf(const char *format, ...) {
    assert_true(no_standard_output == 0 || no_standard_output == 1);

    assert_true(format != nullptr);
    va_list argument_pointer;
    va_start(argument_pointer, format);
    char text[1024];
    const int32_t written = vsnprintf(text, sizeof(text), format, argument_pointer);
    va_end(argument_pointer);
    assert_true(written >= 0); // a negative result is a formatting error

    if (strlen(text) > sizeof(text)) {
        system_error("memory overwrite in Sys_Printf");
    }

    uint8_t *cursor;
    if (simulator_active) {
        char output[sizeof(text) * 4];
        int32_t count = 0;

        cursor = reinterpret_cast<uint8_t *>(text);
        for (int32_t scanned = 0; loop_iteration_check(*cursor != 0, scanned, sizeof(text));
             scanned++, cursor++) {
            *cursor &= 0x7f;
            if ((*cursor > 128 || *cursor < 32) && *cursor != 10 && *cursor != 13 && *cursor != 9) {
                count += sprintf(output + count, "[%02x]", *cursor);
            } else {
                output[count++] = static_cast<char>(*cursor);
            }
        }
        output[count] = 0;
        simulator_log(output);
        return;
    }

    if (no_standard_output) {
        return;
    }

    cursor = reinterpret_cast<uint8_t *>(text);
    for (int32_t scanned = 0; loop_iteration_check(*cursor != 0, scanned, sizeof(text));
         scanned++, cursor++) {
        *cursor &= 0x7f;
        if ((*cursor > 128 || *cursor < 32) && *cursor != 10 && *cursor != 13 && *cursor != 9) {
            (void)printf("[%02x]", *cursor); // a failed write to stdout cannot be reported anywhere
        } else {
            (void)putc(*cursor, stdout); // a failed write to stdout cannot be reported anywhere
        }
    }
}

void system_quit(void) {
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    assert_true(base_directory != nullptr);
    simulator_error_hook(true, "quit");
    host_shutdown();
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_QUIT, 0, "");
        exit(0);
    }
    // the process is ending: a terminal that stays non-blocking cannot be repaired
    (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) & ~FNDELAY);
    (void)fflush(stdout); // a failed flush at exit cannot be reported anywhere
    exit(0);
}

static void system_initialize(void) {
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    assert_true(base_directory != nullptr);
}

// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void system_error(const char *error, ...) {
    // change stdin to non blocking; the process is dying, so a failure is not recoverable
    (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) & ~FNDELAY);

    va_list argument_pointer;
    va_start(argument_pointer, error);
    // the error text is cut to the buffer on purpose; asserting here would recurse into this function
    char string[1024];
    (void)vsnprintf(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);
    simulator_error_hook(false, string);
    (void)fprintf(stderr, "Error: %s\n", string); // a failed write to stderr cannot be reported
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_SYSTEM_ERROR, 1, string);
    }

    host_shutdown();
    exit(1);
}

// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
[[maybe_unused]] __attribute__((format(printf, 1, 2))) static void system_warn(char *warning, ...) {
    assert_true(warning != nullptr);
    va_list argument_pointer;
    va_start(argument_pointer, warning);
    char string[1024];
    const int32_t written = vsnprintf(string, sizeof(string), warning, argument_pointer);
    va_end(argument_pointer);
    assert_true(written >= 0);                    // a negative result is a formatting error
    (void)fprintf(stderr, "Warning: %s", string); // a failed write to stderr cannot be reported
}

/*
============
system_file_time

returns -1 if not present
============
*/
[[nodiscard]] int32_t system_file_time(char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    struct stat buffer;

    if (stat(path, &buffer) == -1) {
        return -1;
    }

    return buffer.st_mtime;
}

void system_directory_make(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    // an existing directory is fine; a directory that could not be made shows when a file is written in it
    (void)mkdir(path, 0777);
}

[[nodiscard]] int32_t system_file_open_read(const char *path, int32_t *handle) {
    assert_true(path != nullptr);
    assert_true(handle != nullptr);

    int32_t handle_2 = open(path, O_RDONLY, 0666);
    *handle = handle_2;
    if (handle_2 == -1) {
        return -1;
    }

    struct stat file_info;
    if (fstat(handle_2, &file_info) == -1) {
        system_error("Error fstating %s", path);
    }

    return file_info.st_size;
}

[[nodiscard]] int32_t system_file_open_write(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);

    (void)umask(0); // umask returns the previous mask, which is not needed

    int32_t handle = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);

    if (handle == -1) {
        system_error("Error opening %s: %s", path, strerror(errno));
    }

    return handle;
}

[[nodiscard]] int32_t system_file_write(int32_t handle, const void *source, int32_t count) {
    assert_true(handle >= 0);
    assert_true(source != nullptr);
    assert_true(count >= 0);

    return write(handle, source, static_cast<size_t>(count));
}

void system_file_close(int32_t handle) {
    assert_true(handle >= 0);
    assert_true(handle > 2);
    // nothing can be done about a failed close
    (void)close(handle);
}

void system_file_seek(int32_t handle, int32_t position) {
    assert_true(handle >= 0);
    assert_true(position >= 0);
    if (lseek(handle, position, SEEK_SET) == -1) {
        system_error(
            "Error seeking to %d in file handle %d: %s", position, handle, strerror(errno)
        );
    }
}

[[nodiscard]] int32_t system_file_read(int32_t handle, void *destination, int32_t count) {
    assert_true(handle >= 0);
    assert_true(destination != nullptr);
    assert_true(count >= 0);

    return read(handle, destination, static_cast<size_t>(count));
}

void system_file_read_exact(int32_t handle, void *destination, int32_t count) {
    assert_true(destination != nullptr);
    assert_true(count >= 0);

    const int32_t transferred = system_file_read(handle, destination, count);
    if (transferred != count) {
        system_error("Short read: %d of %d bytes from file handle %d", transferred, count, handle);
    }
}

void system_file_write_exact(int32_t handle, const void *data, int32_t count) {
    assert_true(data != nullptr);
    assert_true(count >= 0);

    const int32_t transferred = system_file_write(handle, data, count);
    if (transferred != count) {
        system_error("Short write: %d of %d bytes to file handle %d", transferred, count, handle);
    }
}

// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 2, 3))) void system_debug_log(char *file, const char *format, ...) {
    assert_true(file != nullptr);
    assert_true(format != nullptr);
    static char data[1024];

    va_list argument_pointer;
    va_start(argument_pointer, format);
    const int32_t written = vsnprintf(data, sizeof(data), format, argument_pointer);
    va_end(argument_pointer);
    assert_true(written >= 0); // a negative result is a formatting error
    //    fd = open(file, O_WRONLY | O_BINARY | O_CREAT | O_APPEND, 0666);
    int32_t file_descriptor = open(file, O_WRONLY | O_CREAT | O_APPEND, 0666);
    // the debug log is best effort: a failed write or close is not reported
    (void)write(file_descriptor, data, strlen(data));
    (void)close(file_descriptor);
}

double system_fixed_frame_time;
static double system_fixed_clock;

[[nodiscard]] double system_float_time(void) {
    assert_true(system_fixed_clock >= 0.0);
    assert_true(system_fixed_frame_time >= 0.0);
    static int32_t second_base;

    if (simulator_active) {
        return simulator_time();
    }

    if (static_cast<bool>(system_fixed_frame_time)) {
        // Advance a little on every call so busy-wait timeouts still
        // expire; the call sequence is deterministic, so this is too.
        system_fixed_clock += 1.0e-6;
        return system_fixed_clock;
    }

    struct timeval time_value;
    struct timezone timezone_pointer;
    const int32_t status = gettimeofday(&time_value, &timezone_pointer);
    assert_true(status == 0);

    if (!second_base) {
        second_base = time_value.tv_sec;
        return time_value.tv_usec / 1000000.0;
    }

    return (time_value.tv_sec - second_base) + time_value.tv_usec / 1000000.0;
}

// =======================================================================
// Sleeps for microseconds
// =======================================================================

static void system_line_refresh_run(void) {
    assert_true(system_line_refresh.name != nullptr);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
}

[[maybe_unused]] static void floating_point_exception_handler(int32_t signal_number) {
    assert_true(signal_number == SIGFPE);
    assert_true(signal_number > 0);
    //	system_warn("floating point exception\n");
    // the previous handler that signal returns is not needed
    (void)signal(SIGFPE, floating_point_exception_handler);
}

[[nodiscard]] char *system_console_input(void) {
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    assert_true(system_fixed_frame_time >= 0.0);
    static char text[256];

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        fd_set file_descriptor_set;
        FD_ZERO(&file_descriptor_set);
        FD_SET(0, &file_descriptor_set); // stdin
        struct timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = 0;
        if (select(1, &file_descriptor_set, NULL, NULL, &timeout) == -1 ||
            !FD_ISSET(0, &file_descriptor_set)) {
            return NULL;
        }

        int32_t length = read(0, text, sizeof(text));
        if (length < 1) {
            return NULL;
        }
        assert_true(length <= array_count(text));
        text[length - 1] = 0; // rip off the /n and terminate

        return text;
    }
    return NULL;
}

void system_float_precision_high(void) {
    assert_true(system_fixed_clock >= 0.0);
    assert_true(system_fixed_frame_time >= 0.0);
}

void system_float_precision_low(void) {
    assert_true(system_fixed_clock >= 0.0);
    assert_true(system_fixed_frame_time >= 0.0);
}

// Fills in the startup parameters from the command line: the memory block and the base directory.
static void system_parameters_build(quake_parameters_t &parameters) {
    assert_true(command_line_argument_count >= 1);
    assert_true(base_directory != nullptr);

    parameters.argument_count = command_line_argument_count;

    parameters.memory_size = 16 * 1024 * 1024;

    int32_t j = argument_find("-mem");
    if (j) {
        parameters.memory_size = static_cast<int32_t>(
            string_to_float(command_line_argument_values[j + 1]) * 1024 * 1024
        );
    }
    // the one allocation of the engine: the block that the hunk, the zone and the
    // cache are carved from, made once here at startup
    if (parameters.memory_size < 0 ||
        static_cast<uint32_t>(parameters.memory_size) > MEMORY_BLOCK_SIZE_MAX) {
        system_error("-mem must not be more than %u bytes", MEMORY_BLOCK_SIZE_MAX);
    }
    parameters.memory_base = malloc(static_cast<size_t>(parameters.memory_size));
    if (parameters.memory_base == nullptr) {
        system_error("Not enough memory free for -mem %d bytes", parameters.memory_size);
    }

    parameters.base_directory = base_directory;

    j = argument_find("-fixedfps");
    if (j && j + 1 < command_line_argument_count) {
        system_fixed_frame_time =
            1.0 / static_cast<double>(string_to_float(command_line_argument_values[j + 1]));
        if (system_fixed_frame_time <= 0 || system_fixed_frame_time > 1) {
            (void)fprintf(stderr, "Error: bad -fixedfps value\n"); // the process exits next
            exit(1);
        }
    }
}

// Runs one pass of the main loop: one frame, when it is time for one. old_time is the time
// the last frame started, kept close behind the clock.
static void system_main_frame(double &old_time) {
    assert_true(system_tick_rate.value >= 0);
    assert_true(system_fixed_frame_time >= 0);

    if (static_cast<bool>(system_fixed_frame_time)) {
        system_fixed_clock += system_fixed_frame_time;
        host_frame(static_cast<float>(system_fixed_frame_time));
        return;
    }

    // find time spent rendering last frame
    double new_time = system_float_time();
    double time = new_time - old_time;

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) { // play vcrfiles at max speed
        if (time < static_cast<double>(system_tick_rate.value) && (vcr_file == -1 || recording)) {
            (void)usleep(1); // an interrupted sleep only makes the loop spin once more
            return;          // not time to run a server only tic yet
        }
        time = static_cast<double>(system_tick_rate.value);
    }

    if (time > static_cast<double>(system_tick_rate.value * 2)) {
        old_time = new_time;
    } else {
        old_time += time;
    }

    host_frame(static_cast<float>(time));

    // graphic debugging aids
    if (static_cast<bool>(system_line_refresh.value)) {
        system_line_refresh_run();
    }
}

int32_t main(int32_t character, char **value) {
    assert_true(character >= 1);
    assert_true(value != nullptr);

    //	static char cwd[1024];

    //	signal(SIGFPE, floating_point_exception_handler);
    // the previous handler that signal returns is not needed
    (void)signal(SIGFPE, SIG_IGN);

    quake_parameters_t parameters;
    (void)memset(&parameters, 0, sizeof(parameters)); // the result is the destination pointer

    simulator_initialize(character, const_cast<const char **>(value));
    argument_initialize(character, const_cast<const char **>(value));
    system_parameters_build(parameters);
    // caching is disabled by default, use -cachedir to enable
    //	parms.cachedir = cachedir;

    // a terminal that cannot be made non-blocking only makes console input wait
    (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) | FNDELAY);

    host_initialize(&parameters);

    system_initialize();

    if (argument_find("-nostdout")) {
        no_standard_output = 1;
    } else if (!simulator_active) {
        // a terminal that cannot be made non-blocking only makes console input wait
        (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) | FNDELAY);
        (void)printf("Linux Quake -- Version %0.3f\n", LINUX_VERSION);
    }

    if (simulator_active) {
        simulator_main_loop(); // never returns
    }

    double old_time = system_float_time() - 0.1;
    // unbounded: the process main loop. It runs one frame per pass for as long
    // as the program lives and leaves through system_quit or system_error.
    while (1) {
        system_main_frame(old_time);
    }
}
