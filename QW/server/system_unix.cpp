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
#include <sys/types.h>
#include "quakeworld_server_definitions.h"
#include "loop_bound.h"
#include "simulator_link.h"

#include <sys/stat.h>
#include <unistd.h>
#include <sys/time.h>
#include <errno.h>

console_variable_t system_no_standard_output = {"sys_nostdout", "0"};
static console_variable_t system_extra_sleep = {"sys_extrasleep", "0"};

static bool standard_input_ready;

/*
===============================================================================

				REQUIRED SYS FUNCTIONS

===============================================================================
*/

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

/*
============
system_directory_make

============
*/
void system_directory_make(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    if (mkdir(path, 0777) != -1) {
        return;
    }
    if (errno != EEXIST) {
        system_error("mkdir %s: %s", path, strerror(errno));
    }
}

/*
================
system_double_time
================
*/
double system_double_time(void) {
    static int32_t seconds_base;

    if (simulator_active) {
        return simulator_time();
    }

    struct timeval time_value;
    struct timezone time_zone_pointer;
    const int32_t time_status = gettimeofday(&time_value, &time_zone_pointer);
    assert_true(time_status == 0);
    assert_true(time_value.tv_usec >= 0 && time_value.tv_usec < 1000000);

    if (!seconds_base) {
        seconds_base = time_value.tv_sec;
        return time_value.tv_usec / 1000000.0;
    }

    const double seconds = (time_value.tv_sec - seconds_base) + time_value.tv_usec / 1000000.0;
    assert_true(seconds >= 0.0);
    return seconds;
}

/*
================
system_error
================
*/
// printf-style API (a parameter pack needs the C++ library).
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void system_error(const char *error, ...) {
    // No assertion here, and no string_format_arguments_truncate (which asserts):
    // a failed assertion calls this function, so it must not assert itself.
    va_list argument_pointer;
    va_start(argument_pointer, error);
    char string[1024];
    // the text is cut to fit; an encoding failure leaves the buffer as is.
    (void)vsnprintf(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);
    simulator_error_hook(false, string);
    // the fatal error is already being reported; a failed print changes nothing.
    (void)printf("Fatal error: %s\n", string);
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_SYSTEM_ERROR, 1, string);
    }

    exit(1);
}

/*
================
system_printf
================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
__attribute__((format(printf, 1, 2))) void system_printf(const char *format, ...) {
    assert_true(format != nullptr);
    static char text[2048];

    va_list argument_pointer;
    va_start(argument_pointer, format);
    string_format_arguments_truncate(text, sizeof(text), format, argument_pointer);
    va_end(argument_pointer);

    assert_true(strlen(text) < sizeof(text));
    if (strlen(text) > sizeof(text)) {
        system_error("memory overwrite in Sys_Printf");
    }

    uint8_t *cursor;
    if (simulator_active) {
        char output[sizeof(text) * 4];
        int32_t count = 0;

        cursor = reinterpret_cast<uint8_t *>(text);
        for (int32_t iteration = 0; loop_iteration_check(*cursor != 0, iteration, TEXT_LENGTH_MAX);
             iteration++, cursor++) {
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

    if (static_cast<bool>(system_no_standard_output.value)) {
        return;
    }

    cursor = reinterpret_cast<uint8_t *>(text);
    for (int32_t iteration = 0; loop_iteration_check(*cursor != 0, iteration, TEXT_LENGTH_MAX);
         iteration++, cursor++) {
        *cursor &= 0x7f;
        if ((*cursor > 128 || *cursor < 32) && *cursor != 10 && *cursor != 13 && *cursor != 9) {
            // a failed diagnostic print has no recovery: the terminal is gone.
            (void)printf("[%02x]", *cursor);
        } else {
            // a failed diagnostic print has no recovery: the terminal is gone.
            (void)putc(*cursor, stdout);
        }
    }
    file_flush(stdout);
}

/*
================
system_quit
================
*/
void system_quit(void) {
    simulator_error_hook(true, "quit");
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_QUIT, 0, "");
    }
    exit(0); // appkit isn't running
}

static int32_t do_standard_input = 1;

/*
================
system_console_input

Checks for a complete line of text typed in at the console, then forwards
it to the host command processor
================
*/
char *system_console_input(void) {
    assert_true(do_standard_input == 0 || do_standard_input == 1);
    static char text[256];

    if (!standard_input_ready || !do_standard_input) {
        return NULL; // the select didn't say it was ready
    }
    standard_input_ready = false;

    int32_t length = read(0, text, sizeof(text));
    assert_true(length <= static_cast<int32_t>(sizeof(text)));
    if (length == 0) {
        // end of file
        do_standard_input = 0;
        return NULL;
    }
    if (length < 1) {
        return NULL;
    }
    text[length - 1] = 0; // rip off the /n and terminate

    return text;
}

/*
=============
system_initialize

Quake calls this so the system can register variables before host_hunk_level
is marked
=============
*/
void system_initialize(void) {
    assert_true(system_no_standard_output.name != nullptr);
    assert_true(system_extra_sleep.name != nullptr);
    console_variable_register(&system_no_standard_output);
    console_variable_register(&system_extra_sleep);
}

/*
=============
main
=============
*/
static void system_parameters_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(command_line_argument_count >= 1);
    parameters->argument_count = command_line_argument_count;

    parameters->memory_size = 16 * 1024 * 1024;

    int32_t j = argument_find("-mem");
    if (j) {
        parameters->memory_size = static_cast<int32_t>(
            string_to_float(command_line_argument_values[j + 1]) * 1024 * 1024
        );
    }
    // Startup only, and the only allocation of the engine: the one block that
    // the hunk, the zone and the cache carve (see zone.cpp). It is never freed.
    parameters->memory_base = malloc(static_cast<size_t>(parameters->memory_size));
    if (parameters->memory_base == nullptr) {
        system_error("Can't allocate %d\n", parameters->memory_size);
    }

    assert_true(parameters->memory_size > 0);
    parameters->base_directory = ".";

    /*
	if (system_file_time ("id1/pak0.pak") != -1)
	else
		parms.basedir = "/raid/quake/v2";
*/
}

// One pass of the main loop: waits for the network or stdin, then runs a frame.
static void system_frame_run(double *time_old) {
    assert_true(time_old != nullptr);
    assert_true(network_socket >= 0);
    fd_set file_descriptor_set;
    // select on the net socket and stdin
    // the only reason we have a timeout at all is so that if the last
    // connected client times out, the message would not otherwise
    // be printed until the next event.
    FD_ZERO(&file_descriptor_set);
    if (do_standard_input) {
        FD_SET(0, &file_descriptor_set);
    }
    FD_SET(network_socket, &file_descriptor_set);
    struct timeval timeout;
    timeout.tv_sec = 1;
    timeout.tv_usec = 0;
    if (select(network_socket + 1, &file_descriptor_set, NULL, NULL, &timeout) == -1) {
        return;
    }
    standard_input_ready = FD_ISSET(0, &file_descriptor_set);

    // find time passed since last cycle
    double time_new = system_double_time();
    double time = time_new - *time_old;
    *time_old = time_new;

    server_frame(static_cast<float>(time));

    // extrasleep is just a way to generate a fucked up connection on purpose
    if (static_cast<bool>(system_extra_sleep.value)) {
        // an interrupted sleep returns early, which only shortens the pause.
        (void)usleep(static_cast<__useconds_t>(system_extra_sleep.value));
    }
}

[[nodiscard]] int main(int argument_count, char *argument_values[]) {
    assert_true(argument_count >= 1);
    assert_true(argument_values != nullptr);
    quake_parameters_t parameters;
    memory_set(&parameters, 0, sizeof(parameters));

    simulator_initialize(argument_count, const_cast<const char **>(argument_values));
    argument_initialize(argument_count, const_cast<const char **>(argument_values));
    system_parameters_initialize(&parameters);

    server_initialize(&parameters);

    if (simulator_active) {
        simulator_main_loop(); // never returns
    }

    // run one frame immediately for first heartbeat
    server_frame(static_cast<float>(0.1));

    //
    // main loop
    //
    double time_old = system_double_time() - 0.1;
    // unbounded: the process main loop of the server; it serves until the
    // process is killed or system_quit runs
    while (1) {
        system_frame_run(&time_old);
    }
}
