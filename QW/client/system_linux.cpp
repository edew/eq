/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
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
#include "loop_bound.h"
#include "simulator_link.h"

static int32_t no_console_input = 0;
static int32_t no_standard_output = 0;

static const char *base_directory = ".";
[[maybe_unused]] static const char *cache_directory = "/tmp";

[[maybe_unused]] static console_variable_t system_line_refresh = {
    "sys_linerefresh", "0"
}; // set for entity display

// =======================================================================
// General routines
// =======================================================================

/*
void system_printf (const char *fmt, ...)
{
	va_list		argptr;
	char		text[1024];
	
	va_start (argptr,fmt);
	vsnprintf (text, sizeof(text),fmt,argptr);
	va_end (argptr);
	fprintf(stderr, "%s", text);
	
	console_print (text);
}

void system_printf (const char *fmt, ...)
{

    va_list     argptr;
    char        text[1024], *t_p;
    int         l, r;

    if (nostdout)
        return;

    va_start (argptr,fmt);
    vsnprintf (text, sizeof(text),fmt,argptr);
    va_end (argptr);

    l = strlen(text);
    t_p = text;

// make sure everything goes through, even though we are non-blocking
    while (l)
    {
        r = write (1, text, l);
        if (r != l)
            sleep (0);
        if (r > 0)
        {
            t_p += r;
            l -= r;
        }
    }

}
*/

// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void system_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    va_list argument_pointer;
    char text[2048];
    uint8_t *cursor;

    va_start(argument_pointer, format);
    string_format_arguments_truncate(text, sizeof(text), format, argument_pointer);
    va_end(argument_pointer);

    if (strlen(text) > sizeof(text)) {
        system_error("memory overwrite in Sys_Printf");
    }

    if (simulator_active) {
        char output[sizeof(text) * 4];
        int32_t count = 0;

        cursor = reinterpret_cast<uint8_t *>(text);
        for (int32_t iteration = 0; loop_iteration_check(*cursor, iteration, TEXT_LENGTH_MAX);
             iteration++, cursor++) {
            if ((*cursor > 128 || *cursor < 32) && *cursor != 10 && *cursor != 13 && *cursor != 9) {
                count += sprintf(output + count, "[%02x]", *cursor);
            } else {
                output[count++] = static_cast<char>(*cursor);
            }
        }
        assert_true(count >= 0 && static_cast<size_t>(count) < sizeof(output));
        output[count] = 0;
        simulator_log(output);
        return;
    }

    if (no_standard_output) {
        return;
    }

    cursor = reinterpret_cast<uint8_t *>(text);
    for (int32_t iteration = 0; loop_iteration_check(*cursor, iteration, TEXT_LENGTH_MAX);
         iteration++, cursor++) {
        if ((*cursor > 128 || *cursor < 32) && *cursor != 10 && *cursor != 13 && *cursor != 9) {
            // a failed diagnostic print has no recovery: the terminal is gone.
            (void)printf("[%02x]", *cursor);
        } else {
            // a failed diagnostic print has no recovery: the terminal is gone.
            (void)putc(*cursor, stdout);
        }
    }
}

void system_quit(void) {
    assert_true(no_console_input == 0 || no_console_input == 1);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    simulator_error_hook(true, "quit");
    host_shutdown();
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_QUIT, 0, "");
        exit(0);
    }
    // the console stays in its current mode if the flags cannot be changed.
    (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) & ~FNDELAY);
    exit(0);
}

static void system_initialize(void) {
    assert_true(no_console_input == 0 || no_console_input == 1);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
}

// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void system_error(const char *error, ...) {
    // No assertion here, and no string_format_arguments_truncate (which asserts):
    // a failed assertion calls this function, so it must not assert itself.
    va_list argument_pointer;
    char string[1024];

    // change stdin to non blocking
    // the console stays in its current mode if the flags cannot be changed.
    (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) & ~FNDELAY);

    va_start(argument_pointer, error);
    // the text is cut to fit; an encoding failure leaves the buffer as is.
    (void)vsnprintf(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);
    simulator_error_hook(false, string);
    // the fatal error is already being reported; a failed print changes nothing.
    (void)fprintf(stderr, "Error: %s\n", string);
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_SYSTEM_ERROR, 1, string);
    }

    host_shutdown();
    exit(1);
}

// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
[[maybe_unused]] __attribute__((format(printf, 1, 2))) static void system_warn(char *warning, ...) {
    assert_true(warning != nullptr);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    va_list argument_pointer;

    va_start(argument_pointer, warning);
    char string[1024];
    string_format_arguments_truncate(string, sizeof(string), warning, argument_pointer);
    va_end(argument_pointer);
    // a failed diagnostic print has no recovery: the terminal is gone.
    (void)fprintf(stderr, "Warning: %s", string);
}

/*
============
system_file_time

returns -1 if not present
============
*/
int32_t system_file_time(char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    struct stat buffer;

    if (stat(path, &buffer) == -1) {
        return -1;
    }

    assert_true(buffer.st_mtime >= 0);
    return buffer.st_mtime;
}

void system_directory_make(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    // it fails when the directory exists, which is the usual case.
    (void)mkdir(path, 0777);
}

int32_t system_file_open_read(const char *path, int32_t *handle) {
    assert_true(path != nullptr);
    assert_true(handle != nullptr);
    struct stat file_info;

    int32_t file_handle = open(path, O_RDONLY, 0666);
    *handle = file_handle;
    if (file_handle == -1) {
        return -1;
    }

    if (fstat(file_handle, &file_info) == -1) {
        system_error("Error fstating %s", path);
    }

    assert_true(file_info.st_size >= 0);
    return file_info.st_size;
}

int32_t system_file_open_write(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);

    // the previous mask is not needed.
    (void)umask(0);

    int32_t handle = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);

    if (handle == -1) {
        system_error("Error opening %s: %s", path, strerror(errno));
    }

    assert_true(handle >= 0);
    return handle;
}

int32_t system_file_write(int32_t handle, const void *source, int32_t count) {
    assert_true(handle >= 0);
    assert_true(source != nullptr);
    assert_true(count >= 0);
    return write(handle, source, static_cast<size_t>(count));
}

void system_file_close(int32_t handle) {
    assert_true(handle >= 0);
    assert_true(handle != STDIN_FILENO);
    file_descriptor_close(handle);
}

void system_file_seek(int32_t handle, int32_t position) {
    assert_true(handle >= 0);
    assert_true(position >= 0);
    if (lseek(handle, position, SEEK_SET) == -1) {
        system_error("Error seeking file: %s", strerror(errno));
    }
}

int32_t system_file_read(int32_t handle, void *destination, int32_t count) {
    assert_true(handle >= 0);
    assert_true(destination != nullptr);
    assert_true(count >= 0);
    return read(handle, destination, static_cast<size_t>(count));
}

// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 2, 3))) void system_debug_log(char *file, const char *format, ...) {
    assert_true(file != nullptr);
    assert_true(format != nullptr);
    va_list argument_pointer;
    static char data[1024];
    int32_t file_descriptor;

    va_start(argument_pointer, format);
    string_format_arguments_truncate(data, sizeof(data), format, argument_pointer);
    va_end(argument_pointer);
    //    fd = open(file, O_WRONLY | O_BINARY | O_CREAT | O_APPEND, 0666);
    file_descriptor = open(file, O_WRONLY | O_CREAT | O_APPEND, 0666);
    // the debug log is best effort; a failed write is not worth stopping for.
    assert_true(file_descriptor >= 0);
    (void)write(file_descriptor, data, strlen(data));
    file_descriptor_close(file_descriptor);
}

double system_double_time(void) {
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    assert_true(base_directory != nullptr);
    struct timeval time_value;
    struct timezone time_zone_pointer;
    static int32_t seconds_base;

    if (simulator_active) {
        return simulator_time();
    }

    const int32_t time_status = gettimeofday(&time_value, &time_zone_pointer);
    assert_true(time_status == 0);

    if (!seconds_base) {
        seconds_base = time_value.tv_sec;
        return time_value.tv_usec / 1000000.0;
    }

    assert_true(time_value.tv_usec >= 0 && time_value.tv_usec < 1000000);
    return (time_value.tv_sec - seconds_base) + time_value.tv_usec / 1000000.0;
}

// =======================================================================
// Sleeps for microseconds
// =======================================================================

[[maybe_unused]] static void floating_point_exception_handler(int32_t /* whatever */) {
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    assert_true(no_console_input == 0 || no_console_input == 1);
    //	system_warn("floating point exception\n");
    signal_handler_install(SIGFPE, floating_point_exception_handler);
}

char *system_console_input(void) {
    assert_true(no_console_input == 0 || no_console_input == 1);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
    return NULL;
}

void system_float_precision_high(void) {
    assert_true(no_console_input == 0 || no_console_input == 1);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
}

void system_float_precision_low(void) {
    assert_true(no_console_input == 0 || no_console_input == 1);
    assert_true(no_standard_output == 0 || no_standard_output == 1);
}

// Reads the command line, allocates the engine's memory block and sets up the
// console flags.
static void
system_parameters_prepare(int character, char **vector, quake_parameters_t *parameters) {
    assert_true(character >= 1);
    assert_true(vector != nullptr && parameters != nullptr);
    //	static char cwd[1024];

    //	signal(SIGFPE, floating_point_exception_handler);
    signal_handler_install(SIGFPE, SIG_IGN);

    memory_set(parameters, 0, sizeof(*parameters));

    simulator_initialize(character, const_cast<const char **>(vector));
    argument_initialize(character, const_cast<const char **>(vector));
    parameters->argument_count = command_line_argument_count;

    parameters->memory_size = 16 * 1024 * 1024;

    const int32_t j = argument_find("-mem");
    if (j) {
        parameters->memory_size = static_cast<int32_t>(
            string_to_float(command_line_argument_values[j + 1]) * 1024 * 1024
        );
    }
    // Startup only, and the only allocation of the engine: the one block that
    // the hunk, the zone and the cache carve (see zone.cpp). It is never freed.
    assert_true(parameters->memory_size > 0);
    parameters->memory_base = malloc(static_cast<size_t>(parameters->memory_size));
    assert_true(parameters->memory_base != nullptr);

    parameters->base_directory = base_directory;
    // caching is disabled by default, use -cachedir to enable
    //	parms.cachedir = cachedir;

    no_console_input = (argument_find("-noconinput") != 0 || simulator_active) ? 1 : 0;
    if (!no_console_input) {
        // the console stays in its current mode if the flags cannot be changed.
        (void)fcntl(0, F_SETFL, fcntl(0, F_GETFL, 0) | FNDELAY);
    }

    if (argument_find("-nostdout")) {
        no_standard_output = 1;
    }
}

[[nodiscard]] int main(int character, char **vector) {
    assert_true(character >= 1);
    assert_true(vector != nullptr);
    quake_parameters_t parameters;

    system_parameters_prepare(character, vector, &parameters);

    system_initialize();

    host_initialize(&parameters);

    if (simulator_active) {
        simulator_main_loop(); // never returns
    }

    double time_old = system_double_time();
    // unbounded: the process main loop of the client; it ends in system_quit
    // (host_frame never returns once the game is over)
    while (1) {
        // find time spent rendering last frame
        const double time_new = system_double_time();
        const double time = time_new - time_old;

        host_frame(static_cast<float>(time));
        time_old = time_new;
    }
}
