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
// console.c

#include "quake_definitions.h"
#include "loop_bound.h"

int32_t console_or_mask;
console_t console_main;
console_t console_chat;
console_t *console_active; // point to either console_main or console_chat

static int32_t console_line_width; // characters across screen
int32_t console_lines_total;       // total lines in console scrollback

static float console_cursor_speed = 4;

static console_variable_t console_notify_time = {"con_notifytime", "3"}; //seconds

constexpr int32_t CONSOLE_TIMES_COUNT = 4;
static float console_times[CONSOLE_TIMES_COUNT]; // realtime time the line was generated
                                                 // for transparent notify lines
static bool
    console_timed[CONSOLE_TIMES_COUNT]; // console_times[i] is set: the line is a notify line

static int32_t console_lines_visible;
int32_t console_notify_lines; // scan lines to clear for notify lines

static bool console_debug_log_enabled;

bool console_initialized;

static void key_typing_clear(void) {
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(key_line_position >= 0 && key_line_position < COMMAND_LINE_MAX);
    key_lines[edit_line][1] = 0; // clear any typing
    key_line_position = 1;
}

/*
================
console_toggle_command
================
*/
void console_toggle_command(void) {
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    key_typing_clear();

    if (key_destination == KEY_DESTINATION_CONSOLE) {
        if (client_static.state == CLIENT_CONNECTION_STATE_ACTIVE) {
            key_destination = KEY_DESTINATION_GAME;
        }
    } else {
        key_destination = KEY_DESTINATION_CONSOLE;
    }

    console_notify_clear();
}

/*
================
console_chat_toggle_command
================
*/
void console_chat_toggle_command(void) {
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    key_typing_clear();

    if (key_destination == KEY_DESTINATION_CONSOLE) {
        if (client_static.state == CLIENT_CONNECTION_STATE_ACTIVE) {
            key_destination = KEY_DESTINATION_GAME;
        }
    } else {
        key_destination = KEY_DESTINATION_CONSOLE;
    }

    console_notify_clear();
}

/*
================
console_clear_command
================
*/
void console_clear_command(void) {
    assert_true(console_main.current >= 0 && console_chat.current >= 0);
    assert_true(console_active == &console_main || console_active == &console_chat);
    memory_set(console_main.text, ' ', CONSOLE_TEXT_SIZE);
    memory_set(console_chat.text, ' ', CONSOLE_TEXT_SIZE);
}

/*
================
console_notify_clear
================
*/
void console_notify_clear(void) {
    assert_true(console_notify_lines >= 0);
    assert_true(console_lines_total >= 0);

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
    assert_true(chat_buffer_length >= 0);
    chat_team = false;
    key_destination = KEY_DESTINATION_MESSAGE;
}

/*
================
console_message_mode_2_command
================
*/
void console_message_mode_2_command(void) {
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(chat_buffer_length >= 0);
    chat_team = true;
    key_destination = KEY_DESTINATION_MESSAGE;
}

/*
================
console_resize

================
*/
static void console_resize(console_t *console) {
    assert_true(console != nullptr);
    assert_true(console == &console_main || console == &console_chat);
    assert_true(video.width >= 0);
    char text_buffer[CONSOLE_TEXT_SIZE];

    int32_t width = static_cast<int32_t>((video.width >> 3) - 2);

    if (width == console_line_width) {
        return;
    }

    if (width < 1) // video hasn't been initialized yet
    {
        width = 38;
        console_line_width = width;
        console_lines_total = CONSOLE_TEXT_SIZE / console_line_width;
        memory_set(console->text, ' ', CONSOLE_TEXT_SIZE);
    } else {
        int32_t width_old = console_line_width;
        console_line_width = width;
        int32_t lines_total_old = console_lines_total;
        console_lines_total = CONSOLE_TEXT_SIZE / console_line_width;
        int32_t lines_count = lines_total_old;
        assert_true(lines_total_old >= 0 && width_old >= 0);
        assert_true(lines_total_old * width_old <= CONSOLE_TEXT_SIZE);
        assert_true(console_lines_total * console_line_width <= CONSOLE_TEXT_SIZE);

        if (console_lines_total < lines_count) {
            lines_count = console_lines_total;
        }

        int32_t chars_count = width_old;

        if (console_line_width < chars_count) {
            chars_count = console_line_width;
        }

        memory_copy(text_buffer, console->text, CONSOLE_TEXT_SIZE);
        memory_set(console->text, ' ', CONSOLE_TEXT_SIZE);

        for (int32_t i = 0; i < loop_bound_check(lines_count, CONSOLE_TEXT_SIZE); i++) {
            for (int32_t j = 0; j < loop_bound_check(chars_count, CONSOLE_TEXT_SIZE); j++) {
                console->text[(console_lines_total - 1 - i) * console_line_width + j] = text_buffer
                    [((console->current - i + lines_total_old) % lines_total_old) * width_old + j];
            }
        }

        console_notify_clear();
    }

    console->current = console_lines_total - 1;
    console->display = console->current;
}

/*
================
console_resize_check

If the line width has changed, reformat the buffer.
================
*/
void console_resize_check(void) {
    assert_true(console_line_width != 0);
    assert_true(console_lines_total >= 0 && console_lines_total <= CONSOLE_TEXT_SIZE);
    console_resize(&console_main);
    console_resize(&console_chat);
}

/*
================
console_initialize
================
*/
void console_initialize(void) {
    assert_true(!console_initialized);
    assert_true(command_line_argument_count >= 0);
    console_debug_log_enabled = argument_find("-condebug") != 0;

    console_active = &console_main;
    console_line_width = -1;
    console_resize_check();

    console_printf("Console initialized.\n");

    //
    // register our commands
    //
    console_variable_register(&console_notify_time);

    command_add("toggleconsole", COMMAND_CONSOLE_TOGGLE_COMMAND);
    command_add("togglechat", COMMAND_CONSOLE_CHAT_TOGGLE_COMMAND);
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
    assert_true(console_active != nullptr);
    assert_true(console_line_width > 0 && console_line_width <= CONSOLE_TEXT_SIZE);
    assert_true(console_lines_total > 0);
    console_active->x = 0;
    if (console_active->display == console_active->current) {
        console_active->display++;
    }
    console_active->current++;
    assert_true(console_active->current >= 0);
    assert_true(
        (console_active->current % console_lines_total + 1) * console_line_width <=
        CONSOLE_TEXT_SIZE
    );
    memory_set(
        &console_active->text[(console_active->current % console_lines_total) * console_line_width],
        ' ',
        console_line_width
    );
}

/*
================
console_print

Handles cursor positioning, line wrapping, etc
All console printing must go through this in order to be logged to disk
If no console is visible, the notify window will pop up.
================
*/
// Wraps and stores one character of printed text.  length is the length of
// the word that starts at the character.
static void console_character_emit(int32_t character, int32_t length, int32_t mask) {
    assert_true(console_active != nullptr);
    assert_true(length >= 0 && length <= console_line_width);
    static bool carriage_return;

    // word wrap
    if (length != console_line_width && (console_active->x + length > console_line_width)) {
        console_active->x = 0;
    }

    if (carriage_return) {
        console_active->current--;
        carriage_return = false;
    }

    if (!console_active->x) {
        console_line_feed();
        // mark time for transparent overlay
        if (console_active->current >= 0) {
            console_times[console_active->current % CONSOLE_TIMES_COUNT] =
                static_cast<float>(real_time);
            console_timed[console_active->current % CONSOLE_TIMES_COUNT] = true;
        }
    }

    switch (character) {
        case '\n':
            console_active->x = 0;
            break;

        case '\r':
            console_active->x = 0;
            carriage_return = true;
            break;

        default: // display character and advance
            assert_true(console_active->x >= 0 && console_active->x < console_line_width);
            const int32_t y = console_active->current % console_lines_total;
            console_active->text[y * console_line_width + console_active->x] =
                static_cast<char>(character | mask | console_or_mask);
            console_active->x++;
            if (console_active->x >= console_line_width) {
                console_active->x = 0;
            }
            break;
    }
}

void console_print(char *text) {
    assert_true(text != nullptr);
    assert_true(console_active != nullptr);
    assert_true(console_line_width > 0 && console_lines_total > 0);
    int32_t mask;

    if (text[0] == 1 || text[0] == 2) {
        mask = 128; // go to colored text
        text++;
    } else {
        mask = 0;
    }

    for (int32_t iteration = 0; loop_iteration_check(*text != 0, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        const int32_t character = character_sign_extend(*text);
        // count word length
        int32_t length;
        for (length = 0; length < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
             length++) {
            if (text[length] <= ' ') {
                break;
            }
        }

        text++;
        console_character_emit(character, length, mask);
    }
}

/*
================
console_printf

Handles cursor positioning, line wrapping, etc
================
*/
constexpr int32_t PRINT_MESSAGE_MAX = 4096;

// FIXME: make a buffer size safe vsprintf?
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void console_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(console_notify_lines >= 0);
    va_list argument_pointer;
    char message[PRINT_MESSAGE_MAX];
    static bool in_update;

    va_start(argument_pointer, format);
    string_format_arguments_truncate(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    // also echo to debugging console
    system_printf("%s", message); // also echo to debugging console

    // log all messages to file
    if (console_debug_log_enabled) {
        system_debug_log(
            string_format_temporary("%s/qconsole.log", file_game_directory), "%s", message
        );
    }

    if (!console_initialized) {
        return;
    }

    // write it to the scrollable buffer
    console_print(message);

    // update the screen immediately if the console is displayed
    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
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

A console_printf that only shows up if the "developer" console_variable is set
================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void console_debug_printf(const char *format, ...) {
    assert_true(format != nullptr);
    va_list argument_pointer;
    char message[PRINT_MESSAGE_MAX];

    if (!static_cast<bool>(developer.value)) {
        return; // don't confuse non-developers with techie stuff...
    }

    va_start(argument_pointer, format);
    string_format_arguments_truncate(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    console_printf("%s", message);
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
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(key_line_position >= 0 && key_line_position < COMMAND_LINE_MAX);

    if (key_destination != KEY_DESTINATION_CONSOLE &&
        client_static.state == CLIENT_CONNECTION_STATE_ACTIVE) {
        return; // don't draw anything (allways draw if not active)
    }

    assert_true(console_line_width > 0 && console_line_width <= COMMAND_LINE_MAX);
    char *text = key_lines[edit_line];

    // add the cursor frame
    text[key_line_position] = static_cast<char>(
        10 + (static_cast<int32_t>(real_time * static_cast<double>(console_cursor_speed)) & 1)
    );

    // fill out remainder with spaces
    int32_t i;
    for (i = key_line_position + 1; i < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
         i++) {
        text[i] = ' ';
    }

    //	prestep if horizontally scrolling
    if (key_line_position >= console_line_width) {
        text += 1 + key_line_position - console_line_width;
    }

    // draw it

    for (i = 0; i < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE); i++) {
        draw_character((i + 1) << 3, console_lines_visible - 22, text[i]);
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
// Draws the say / say_team prompt at row value.  Returns the row advance.
[[nodiscard]] static int32_t console_chat_prompt_draw(int32_t value) {
    assert_true(chat_buffer_length >= 0);
    assert_true(value >= 0);
    clear_notify = 0;
    screen_copy_top = 1;

    int32_t skip;
    if (chat_team) {
        draw_string(8, value, "say_team:");
        skip = 11;
    } else {
        draw_string(8, value, "say:");
        skip = 5;
    }

    char *string = chat_buffer;
    if (static_cast<uint32_t>(chat_buffer_length) >
        (video.width >> 3) - (static_cast<uint32_t>(skip + 1))) {
        string += static_cast<uint32_t>(chat_buffer_length) -
                  ((video.width >> 3) - (static_cast<uint32_t>(skip + 1)));
    }
    int32_t x = 0;
    for (int32_t iteration = 0; loop_iteration_check(string[x], iteration, TEXT_LENGTH_MAX);
         iteration++) {
        draw_character((x + skip) << 3, value, string[x]);
        x++;
    }
    draw_character(
        (x + skip) << 3,
        value,
        10 + (static_cast<int32_t>(real_time * static_cast<double>(console_cursor_speed)) & 1)
    );
    return 8;
}

void console_notify_draw(void) {
    assert_true(console_active != nullptr);
    assert_true(console_lines_total > 0);
    assert_true(chat_buffer_length >= 0);

    int32_t value = 0;
    for (int32_t step = 0; step < CONSOLE_TIMES_COUNT; step++) {
        const int32_t i = console_active->current - CONSOLE_TIMES_COUNT + 1 + step;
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
        const char *text = console_active->text + (i % console_lines_total) * console_line_width;

        clear_notify = 0;
        screen_copy_top = 1;

        for (int32_t column = 0; column < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
             column++) {
            draw_character((column + 1) << 3, value, text[column]);
        }

        value += 8;
    }

    if (key_destination == KEY_DESTINATION_MESSAGE) {
        value += console_chat_prompt_draw(value);
    }

    if (value > console_notify_lines) {
        console_notify_lines = value;
    }
}

/*
================
console_draw

Draws the console with the solid background
================
*/
// Draws the download progress bar line at the bottom of the console.
static void console_download_bar_draw(void) {
    assert_true(client_static.download != nullptr);
    assert_true(console_line_width > 0 && console_line_width <= CONSOLE_TEXT_SIZE);
    char *text = strrchr(client_static.download_name, '/');
    if (text != NULL) {
        text++;
    } else {
        text = client_static.download_name;
    }

    const int32_t x = console_line_width - ((console_line_width * 7) / 40);
    int32_t y = static_cast<int32_t>(static_cast<size_t>(x) - strlen(text) - 8);
    int32_t i = console_line_width / 3;
    char download_bar[1024];
    if (strlen(text) > static_cast<size_t>(i)) {
        y = x - i - 11;
        string_copy_count(download_bar, text, static_cast<size_t>(i));
        download_bar[i] = 0;
        string_append(download_bar, "...");
    } else {
        string_copy(download_bar, text);
    }
    string_append(download_bar, ": ");
    i = static_cast<int32_t>(strlen(download_bar));
    download_bar[i++] = '\x80';
    // where's the dot go?
    int32_t count;
    if (client_static.download_percent == 0) {
        count = 0;
    } else {
        count = y * client_static.download_percent / 100;
    }

    assert_true(i + y + 8 < static_cast<int32_t>(sizeof(download_bar)));
    for (int32_t j = 0; j < loop_bound_check(y, CONSOLE_TEXT_SIZE); j++) {
        if (j == count) {
            download_bar[i++] = '\x83';
        } else {
            download_bar[i++] = '\x81';
        }
    }
    download_bar[i++] = '\x82';
    download_bar[i] = 0;

    string_format_bounded(
        download_bar + strlen(download_bar),
        sizeof(download_bar) - strlen(download_bar),
        " %02d%%",
        client_static.download_percent
    );

    // draw it
    y = console_lines_visible - 22 + 8;
    const int32_t download_bar_length = static_cast<int32_t>(strlen(download_bar));
    for (i = 0;
         i < loop_bound_check(download_bar_length, static_cast<int32_t>(sizeof(download_bar)));
         i++) {
        draw_character((i + 1) << 3, y, download_bar[i]);
    }
}

void console_draw(int32_t lines) {
    if (lines <= 0) {
        return;
    }
    assert_true(console_line_width > 0 && console_line_width <= CONSOLE_TEXT_SIZE);
    assert_true(console_active != nullptr && console_active->current >= 0);

    // draw the background
    draw_console_background(lines);

    // draw the text
    console_lines_visible = lines;

    // changed to line things up better
    int32_t rows = (lines - 22) >> 3; // rows of text to draw

    int32_t y = lines - 30;

    // draw from the bottom up
    if (console_active->display != console_active->current) {
        // draw arrows to show the buffer is backscrolled
        for (int32_t column = 0; column < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
             column += 4) {
            draw_character((column + 1) << 3, y, '^');
        }

        y -= 8;
        rows--;
    }

    int32_t row = console_active->display;
    for (int32_t i = 0; i < loop_bound_check(rows, CONSOLE_TEXT_SIZE); i++, y -= 8, row--) {
        if (row < 0) {
            break;
        }
        if (console_active->current - row >= console_lines_total) {
            break; // past scrollback wrap point
        }

        const char *text = console_active->text + (row % console_lines_total) * console_line_width;

        for (int32_t column = 0; column < loop_bound_check(console_line_width, CONSOLE_TEXT_SIZE);
             column++) {
            draw_character((column + 1) << 3, y, text[column]);
        }
    }

    // draw the download bar
    // figure out width
    if (client_static.download) {
        console_download_bar_draw();
    }

    // draw the input prompt, user text, and cursor if desired
    console_input_draw();
}

/*
==================
console_notify_box
==================
*/
void console_notify_box(char *text) {
    assert_true(text != nullptr);
    assert_true(key_destination <= KEY_DESTINATION_MENU);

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

    for (int32_t iteration = 0;
         loop_iteration_check(iteration == 0 || (key_count < 0), iteration, MODAL_POLLS_MAX);
         iteration++) {
        double time_first = system_double_time();
        screen_update();
        system_key_events_send();
        double time_second = system_double_time();
        real_time += time_second - time_first; // make the cursor blink
    }

    console_printf("\n");
    key_destination = KEY_DESTINATION_GAME;
    real_time = 0; // put the cursor back to invisible
}

/*
==================
console_printf_safe

Okay to call even when the screen can't be updated
==================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void console_printf_safe(const char *format, ...) {
    assert_true(format != nullptr);
    va_list argument_pointer;
    char message[1024];
    bool temporary;

    va_start(argument_pointer, format);
    string_format_arguments_truncate(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    temporary = screen_disabled_for_loading;
    screen_disabled_for_loading = true;
    console_printf("%s", message);
    screen_disabled_for_loading = temporary;
}
