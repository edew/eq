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
// system.h -- non-portable functions

//
// file IO
//

// returns the file size
// return -1 if file is not present
// the file should be in BINARY mode for stupid OSs that care
#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdint.h>

[[nodiscard]] int32_t system_file_open_read(const char *path, int32_t *handle);

[[nodiscard]] int32_t system_file_open_write(const char *path);
void system_file_close(int32_t handle);
void system_file_seek(int32_t handle, int32_t position);
[[nodiscard]] int32_t system_file_read(int32_t handle, void *destination, int32_t count);
[[nodiscard]] int32_t system_file_write(int32_t handle, const void *source, int32_t count);
// Read or write exactly count bytes; a short transfer stops the engine.
void system_file_read_exact(int32_t handle, void *destination, int32_t count);
void system_file_write_exact(int32_t handle, const void *data, int32_t count);
[[nodiscard]] int32_t system_file_time(char *path);
void system_directory_make(const char *path);

//
// system IO
//
__attribute__((format(printf, 2, 3))) void system_debug_log(char *file, const char *format, ...);

[[noreturn]] __attribute__((format(printf, 1, 2))) void system_error(const char *error, ...);
// an error will cause the entire program to exit

__attribute__((format(printf, 1, 2))) void system_printf(const char *format, ...);
// send text to the console

[[noreturn]] void system_quit(void);

[[nodiscard]] double system_float_time(void);

extern double system_fixed_frame_time;

[[noreturn]] void simulator_main_loop(void);
void simulator_input_pump(void);
// Called from system_key_events_send. Under the simulator, a second call within
// one frame comes from a modal loop waiting for a key (screen_modal_message,
// console_notify_box): it ends the frame and takes the next one's input.
// Under the simulator (-simfd): run frames as the simulator dictates.
// Never returns.
// When non-zero (-fixedfps N), time is virtual: every host frame advances
// the clock by exactly this many seconds, so runs are deterministic.

[[nodiscard]] char *system_console_input(void);

void system_sleep(void);
// called to yield for a little bit so as
// not to hog cpu when paused or debugging

void system_key_events_send(void);
// Perform key_event () callbacks until the input que is empty

void system_float_precision_low(void);
void system_float_precision_high(void);
void system_float_control_word_set(void);

#endif
