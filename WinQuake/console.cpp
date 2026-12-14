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
// console.cpp

#include <unistd.h>
#include <fcntl.h>
#include "quake_definitions.h"

static int32_t console_line_width;

static float console_cursor_speed = 4;

constexpr int32_t CONSOLE_TEXT_SIZE = 16384;

bool console_forced_up; // because no entities to refresh

int32_t console_lines_total;    // total lines in console scrollback
int32_t console_back_scroll;    // lines up from bottom to display
static int32_t console_current; // where next message will be printed
static int32_t console_x;       // offset in current line for next print
static char *console_text = nullptr;

static console_variable_t console_notify_time = {"con_notifytime", "3"}; //seconds

constexpr int32_t CONSOLE_TIMES_COUNT = 4;
static float console_times[CONSOLE_TIMES_COUNT]; // realtime time the line was generated
                                                 // for transparent notify lines
static bool
    console_timed[CONSOLE_TIMES_COUNT]; // console_times[i] is set: the line is a notify line

static int32_t console_lines_visible;

static bool console_debug_log_enabled;

bool console_initialized;

int32_t console_notify_lines; // scan lines to clear for notify lines

/*
================
console_toggle_command
================
*/
void console_toggle_command(void) {
    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    if (key_destination == KEY_DESTINATION_CONSOLE) {
        if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
            key_destination = KEY_DESTINATION_GAME;
            key_lines[edit_line][1] = 0; // clear any typing
            key_line_position = 1;
        } else {
            menu_main_command();
        }
    } else {
        key_destination = KEY_DESTINATION_CONSOLE;
    }

    screen_loading_plaque_end();
    // the result is the destination pointer
    (void)memset(console_times, 0, sizeof(console_times));
    // the result is the destination pointer
    (void)memset(console_timed, 0, sizeof(console_timed));
}

/*
================
console_clear_command
================
*/
void console_clear_command(void) {
    assert_true(console_lines_total >= 0);
    assert_true(console_current >= -1);
    if (console_text) {
        memory_set(console_text, ' ', CONSOLE_TEXT_SIZE);
    }
}

/*
================
console_notify_clear
================
*/
void console_notify_clear(void) {
    assert_true(console_lines_total >= 0);
    assert_true(console_current >= -1);

    for (int32_t i = 0; i < CONSOLE_TIMES_COUNT; i++) {
        console_times[i] = 0;
        console_timed[i] = false;
    }
}

/*
================
console_message_mode_command
================
*/

void console_message_mode_command(void) {
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(command_argument_count_get() >= 1);
    key_destination = KEY_DESTINATION_MESSAGE;
    team_message = false;
}

/*
================
console_message_mode_2_command
================
*/
void console_message_mode_2_command(void) {
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(command_argument_count_get() >= 1);
    key_destination = KEY_DESTINATION_MESSAGE;
    team_message = true;
}

/*
================
console_resize_check

If the line width has changed, reformat the buffer.
================
*/
void console_resize_check(void) {
    assert_true(video.width <= IMAGE_DIMENSION_MAX);
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);

    int32_t width = static_cast<int32_t>((video.width >> 3) - 2);

    if (width == console_line_width) {
        return;
    }

    if (width < 1) // video hasn't been initialized yet
    {
        width = 38;
        console_line_width = width;
        console_lines_total = CONSOLE_TEXT_SIZE / console_line_width;
        memory_set(console_text, ' ', CONSOLE_TEXT_SIZE);
    } else {
        int32_t old_width = console_line_width;
        console_line_width = width;
        int32_t old_total_lines = console_lines_total;
        console_lines_total = CONSOLE_TEXT_SIZE / console_line_width;
        int32_t lines_count = old_total_lines;

        if (console_lines_total < lines_count) {
            lines_count = console_lines_total;
        }

        int32_t characters_count = old_width;

        if (console_line_width < characters_count) {
            characters_count = console_line_width;
        }

        char text_buffer[CONSOLE_TEXT_SIZE];
        memory_copy(text_buffer, console_text, CONSOLE_TEXT_SIZE);
        memory_set(console_text, ' ', CONSOLE_TEXT_SIZE);

        for (int32_t i = 0; i < loop_bound_check(lines_count, CONSOLE_TEXT_SIZE); i++) {
            for (int32_t j = 0; j < loop_bound_check(characters_count, CONSOLE_TEXT_SIZE); j++) {
                int32_t source_index =
                    ((console_current - i + old_total_lines) % old_total_lines) * old_width + j;
                assert_true(source_index >= 0);
                assert_true(source_index < CONSOLE_TEXT_SIZE);
                console_text[(console_lines_total - 1 - i) * console_line_width + j] =
                    // The index is asserted in range just above; the analyzer loses it through the modulo.
                    // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
                    text_buffer[source_index];
            }
        }

        console_notify_clear();
    }

    console_back_scroll = 0;
    console_current = console_lines_total - 1;
}

/*
================
console_initialize
================
*/
void console_initialize(void) {
    assert_true(console_text == nullptr);
    assert_true(console_lines_total == 0);
    constexpr int32_t GAME_DIRECTORY_LENGTH_MAX = 1000;
    const char *time_2 = "/qconsole.log";

    console_debug_log_enabled = (argument_find("-condebug") != 0);

    if (console_debug_log_enabled) {
        if (strlen(file_game_directory) < (GAME_DIRECTORY_LENGTH_MAX - strlen(time_2))) {
            // the text is cut to the buffer size; the length is not needed
            char temporary[GAME_DIRECTORY_LENGTH_MAX + 1];
            (void)snprintf(temporary, sizeof(temporary), "%s%s", file_game_directory, time_2);
            // a log file that is already gone is fine
            (void)unlink(temporary);
        }
    }

    console_text = static_cast<char *>(hunk_name_allocate(CONSOLE_TEXT_SIZE, "context"));
    memory_set(console_text, ' ', CONSOLE_TEXT_SIZE);
    console_line_width = -1;
    console_resize_check();

    console_printf("Console initialized.\n");

    //
    // register our commands
    //
    console_variable_register(&console_notify_time);

    command_add("toggleconsole", COMMAND_CONSOLE_TOGGLE_COMMAND);
    command_add("messagemode", COMMAND_CONSOLE_MESSAGE_MODE_COMMAND);
    command_add("messagemode2", COMMAND_CONSOLE_MESSAGE_MODE_2_COMMAND);
    command_add("clear", COMMAND_CONSOLE_CLEAR_COMMAND);
    console_initialized = true;
}

/*
===============
console_line_feed
===============
*/
static void console_line_feed(void) {
    assert_true(console_lines_total > 0);
    assert_true(console_line_width > 0);
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);
    console_x = 0;
    console_current++;
    memory_set(
        &console_text[(console_current % console_lines_total) * console_line_width],
        ' ',
        console_line_width
    );
}

// Puts one character on the console: word wraps when the word of the given length does not
// fit on the line, honors carriage returns and starts new lines.
static void console_character_put(int32_t character, int32_t mask, int32_t length) {
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);
    assert_true(length >= 0);

    static int32_t carriage_return;

    // word wrap
    if (length != console_line_width && (console_x + length > console_line_width)) {
        console_x = 0;
    }

    if (carriage_return) {
        console_current--;
        carriage_return = 0;
    }

    if (!console_x) {
        console_line_feed();
        // mark time for transparent overlay
        if (console_current >= 0) {
            console_times[console_current % CONSOLE_TIMES_COUNT] = static_cast<float>(real_time);
            console_timed[console_current % CONSOLE_TIMES_COUNT] = true;
        }
    }

    switch (character) {
        case '\n':
            console_x = 0;
            break;

        case '\r':
            console_x = 0;
            carriage_return = 1;
            break;

        default: // display character and advance
            int32_t y = console_current % console_lines_total;
            console_text[y * console_line_width + console_x] = static_cast<char>(character | mask);
            console_x++;
            if (console_x >= console_line_width) {
                console_x = 0;
            }
            break;
    }
}

/*
================
console_print

Handles cursor positioning, line wrapping, etc
All console printing must go through this in order to be logged to disk
If no console is visible, the notify window will pop up.
================
*/
void console_print(char *text) {
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);
    assert_true(text != nullptr);

    console_back_scroll = 0;

    int32_t mask;
    if (text[0] == 1) {
        mask = 128; // go to colored text
        sound_local_play("misc/talk.wav");
        // play talk wav
        text++;
    } else if (text[0] == 2) {
        mask = 128; // go to colored text
        text++;
    } else {
        mask = 0;
    }

    int32_t character;
    for (int32_t printed = 0;
         // Plain char is signed on this target and the original code relies on the sign extension.
         // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
         loop_iteration_check((character = *text) != 0, printed, TEXT_LENGTH_MAX);
         printed++) {
        // count word length
        int32_t length = 0;
        for (; length < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE); length++) {
            if (text[length] <= ' ') {
                break;
            }
        }

        text++;

        console_character_put(character, mask, length);
    }
}

/*
================
console_debug_log
================
*/
__attribute__((format(printf, 2, 3))) static void
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
console_debug_log(char *file, const char *format, ...) {
    assert_true(file != nullptr);
    assert_true(format != nullptr);
    static char data[1024];

    va_list argument_pointer;
    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    (void)vsnprintf(data, sizeof(data), format, argument_pointer);
    va_end(argument_pointer);
    int32_t file_descriptor = open(file, O_WRONLY | O_CREAT | O_APPEND, 0666);
    // a failed debug log write cannot be reported through the log
    (void)write(file_descriptor, data, strlen(data));
    // nothing is lost if closing the debug log fails
    (void)close(file_descriptor);
}

/*
================
console_printf

Handles cursor positioning, line wrapping, etc
================
*/
constexpr int32_t PRINT_MESSAGE_MAX = 4096;

// FIXME: make a buffer size safe vsprintf?
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void console_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);
    static bool in_update;

    va_list argument_pointer;
    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    char message[PRINT_MESSAGE_MAX];
    (void)vsnprintf(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    // also echo to debugging console
    system_printf("%s", message); // also echo to debugging console

    // log all messages to file
    if (console_debug_log_enabled) {
        console_debug_log(
            string_format_temporary("%s/qconsole.log", file_game_directory), "%s", message
        );
    }

    if (!console_initialized) {
        return;
    }

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return; // no graphics mode
    }

    // write it to the scrollable buffer
    console_print(message);

    // update the screen if the console is displayed
    if (client_static.signon != SIGNONS && !screen_disabled_for_loading) {
        // protect against infinite loop if something in screen_update calls
        // console_debug_printf
        if (!in_update) {
            in_update = true;
            screen_update();
            in_update = false;
        }
    }
}

/*
================
console_debug_printf

A console_printf that only shows up if the "developer" cvar is set
================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void console_debug_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(developer.string != nullptr);

    if (!static_cast<bool>(developer.value)) {
        return; // don't confuse non-developers with techie stuff...
    }

    va_list argument_pointer;
    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    char message[PRINT_MESSAGE_MAX];
    (void)vsnprintf(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    console_printf("%s", message);
}

/*
==================
console_printf_safe

Okay to call even when the screen can't be updated
==================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void console_printf_safe(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);

    va_list argument_pointer;
    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    char message[1024];
    (void)vsnprintf(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    int32_t temporary = static_cast<int32_t>(screen_disabled_for_loading);
    screen_disabled_for_loading = true;
    console_printf("%s", message);
    screen_disabled_for_loading = (temporary != 0);
}

/*
==============================================================================

DRAWING

==============================================================================
*/

/*
================
console_input_draw

The input line scrolls horizontally if typing goes beyond the right edge
================
*/
static void console_input_draw(void) {
    if (key_destination != KEY_DESTINATION_CONSOLE && !console_forced_up) {
        return; // don't draw anything
    }

    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    char *text = key_lines[edit_line];

    // add the cursor frame
    text[key_line_position] = static_cast<char>(
        10 + (static_cast<int32_t>(real_time * static_cast<double>(console_cursor_speed)) & 1)
    );

    // fill out remainder with spaces
    for (int32_t i = key_line_position + 1;
         i < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
         i++) {
        text[i] = ' ';
    }

    //	prestep if horizontally scrolling
    if (key_line_position >= console_line_width) {
        text += 1 + key_line_position - console_line_width;
    }

    // draw it

    for (int32_t i = 0; i < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE); i++) {
        draw_character((i + 1) << 3, console_lines_visible - 16, text[i]);
    }

    // remove cursor
    key_lines[edit_line][key_line_position] = 0;
}

/*
================
console_notify_draw

Draws the last few lines of output transparently over the game top
================
*/
void console_notify_draw(void) {
    int32_t value = 0;
    int32_t x;
    for (int32_t pass = 0; pass < CONSOLE_TIMES_COUNT; pass++) {
        int32_t i = console_current - CONSOLE_TIMES_COUNT + 1 + pass;
        if (i < 0) {
            continue;
        }
        if (!console_timed[i % CONSOLE_TIMES_COUNT]) {
            continue;
        }
        float time = console_times[i % CONSOLE_TIMES_COUNT];
        time = static_cast<float>(real_time - static_cast<double>(time));
        if (time > console_notify_time.value) {
            continue;
        }
        char *text = console_text + (i % console_lines_total) * console_line_width;

        clear_notify = 0;
        screen_copy_top = 1;

        for (x = 0; x < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE); x++) {
            draw_character((x + 1) << 3, value, text[x]);
        }

        value += 8;
    }

    if (key_destination == KEY_DESTINATION_MESSAGE) {
        clear_notify = 0;
        screen_copy_top = 1;

        x = 0;

        draw_string(8, value, "say:");
        for (; x < static_cast<int32_t>(sizeof(chat_buffer)) && chat_buffer[x]; x++) {
            assert_true(x >= 0);
            assert_true(x < array_count(chat_buffer));
            draw_character((x + 5) << 3, value, chat_buffer[x]);
        }
        draw_character(
            (x + 5) << 3,
            value,
            10 + (static_cast<int32_t>(real_time * static_cast<double>(console_cursor_speed)) & 1)
        );
        value += 8;
    }

    if (value > console_notify_lines) {
        console_notify_lines = value;
    }
}

/*
================
console_draw

Draws the console with the solid background
The typing input line at the bottom should only be drawn if typing is allowed
================
*/
void console_draw(int32_t lines, bool draw_input) {
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);
    assert_true(lines >= 0);

    if (lines <= 0) {
        return;
    }

    // draw the background
    draw_console_background(lines);

    // draw the text
    console_lines_visible = lines;

    int32_t rows = (lines - 16) >> 3;     // rows of text to draw
    int32_t y = lines - 16 - (rows << 3); // may start slightly negative

    for (int32_t row = 0; row < loop_bound_check(rows, IMAGE_DIMENSION_MAX / 8); row++, y += 8) {
        int32_t i = console_current - rows + 1 + row;
        int32_t j = i - console_back_scroll;
        if (j < 0) {
            j = 0;
        }
        char *text = console_text + (j % console_lines_total) * console_line_width;

        for (int32_t column = 0; column < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
             column++) {
            draw_character((column + 1) << 3, y, text[column]);
        }
    }

    // draw the input prompt, user text, and cursor if desired
    if (draw_input) {
        console_input_draw();
    }
}

/*
==================
console_notify_box
==================
*/
void console_notify_box(char *text) {
    assert_true(text != nullptr);
    assert_true(console_line_width <= CONSOLE_TEXT_SIZE);

    // during startup for sound / cd warnings
    console_printf(
        "\n\n\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36"
        "\36\36\36\36\36\36\36\36\37\n"
    );

    console_printf("%s", text);

    console_printf("Press a key.\n");
    console_printf(
        "\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36"
        "\36\36\36\36\36\36\37\n"
    );

    key_count = -2; // wait for a key down and up
    key_destination = KEY_DESTINATION_CONSOLE;

    for (int32_t frame = 0; loop_iteration_check(key_count < 0, frame, MODAL_WAIT_FRAMES_MAX);
         frame++) {
        double time_1 = system_float_time();
        screen_update();
        system_key_events_send();
        if (host_error_state.pending) {
            return;
        }
        double time_2 = system_float_time();
        real_time += time_2 - time_1; // make the cursor blink
    }

    console_printf("\n");
    key_destination = KEY_DESTINATION_GAME;
    real_time = 0; // put the cursor back to invisible
}
