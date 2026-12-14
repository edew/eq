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
#include "quake_definitions.h"

/*

key up events are sent even if in console mode

*/

char key_lines[32][COMMAND_LINE_MAX];
int32_t key_line_position;
static int32_t shift_down = 0;
int32_t key_last_press;

int32_t edit_line = 0;
static int32_t history_line = 0;

key_destination_t key_destination;

int32_t key_count; // incremented every key event

char *key_bindings[256];
static bool console_keys[256]; // if true, can't be rebound while in console
static bool menu_bound[256];   // if true, can't be rebound while in menu
static int32_t key_shift[256]; // key to map to if shift held down in console
int32_t key_repeats[256];      // if > 1, it is autorepeating
static bool key_down[256];

typedef struct {
    const char *name;
    int32_t key_number;
} key_name_t;

static key_name_t key_names[] = {
    {"TAB", KEY_TAB},
    {"ENTER", KEY_ENTER},
    {"ESCAPE", KEY_ESCAPE},
    {"SPACE", KEY_SPACE},
    {"BACKSPACE", KEY_BACKSPACE},
    {"UPARROW", KEY_UP_ARROW},
    {"DOWNARROW", KEY_DOWN_ARROW},
    {"LEFTARROW", KEY_LEFT_ARROW},
    {"RIGHTARROW", KEY_RIGHT_ARROW},

    {"ALT", KEY_ALT},
    {"CTRL", KEY_CONTROL},
    {"SHIFT", KEY_SHIFT},

    {"F1", KEY_F1},
    {"F2", KEY_F2},
    {"F3", KEY_F3},
    {"F4", KEY_F4},
    {"F5", KEY_F5},
    {"F6", KEY_F6},
    {"F7", KEY_F7},
    {"F8", KEY_F8},
    {"F9", KEY_F9},
    {"F10", KEY_F10},
    {"F11", KEY_F11},
    {"F12", KEY_F12},

    {"INS", KEY_INSERT},
    {"DEL", KEY_DELETE},
    {"PGDN", KEY_PAGE_DOWN},
    {"PGUP", KEY_PAGE_UP},
    {"HOME", KEY_HOME},
    {"END", KEY_END},

    {"MOUSE1", KEY_MOUSE_1},
    {"MOUSE2", KEY_MOUSE_2},
    {"MOUSE3", KEY_MOUSE_3},

    {"JOY1", KEY_JOYSTICK_1},
    {"JOY2", KEY_JOYSTICK_2},
    {"JOY3", KEY_JOYSTICK_3},
    {"JOY4", KEY_JOYSTICK_4},

    {"AUX1", KEY_AUXILIARY_1},
    {"AUX2", KEY_AUXILIARY_2},
    {"AUX3", KEY_AUXILIARY_3},
    {"AUX4", KEY_AUXILIARY_4},
    {"AUX5", KEY_AUXILIARY_5},
    {"AUX6", KEY_AUXILIARY_6},
    {"AUX7", KEY_AUXILIARY_7},
    {"AUX8", KEY_AUXILIARY_8},
    {"AUX9", KEY_AUXILIARY_9},
    {"AUX10", KEY_AUXILIARY_10},
    {"AUX11", KEY_AUXILIARY_11},
    {"AUX12", KEY_AUXILIARY_12},
    {"AUX13", KEY_AUXILIARY_13},
    {"AUX14", KEY_AUXILIARY_14},
    {"AUX15", KEY_AUXILIARY_15},
    {"AUX16", KEY_AUXILIARY_16},
    {"AUX17", KEY_AUXILIARY_17},
    {"AUX18", KEY_AUXILIARY_18},
    {"AUX19", KEY_AUXILIARY_19},
    {"AUX20", KEY_AUXILIARY_20},
    {"AUX21", KEY_AUXILIARY_21},
    {"AUX22", KEY_AUXILIARY_22},
    {"AUX23", KEY_AUXILIARY_23},
    {"AUX24", KEY_AUXILIARY_24},
    {"AUX25", KEY_AUXILIARY_25},
    {"AUX26", KEY_AUXILIARY_26},
    {"AUX27", KEY_AUXILIARY_27},
    {"AUX28", KEY_AUXILIARY_28},
    {"AUX29", KEY_AUXILIARY_29},
    {"AUX30", KEY_AUXILIARY_30},
    {"AUX31", KEY_AUXILIARY_31},
    {"AUX32", KEY_AUXILIARY_32},

    {"PAUSE", KEY_PAUSE},

    {"MWHEELUP", KEY_MOUSE_WHEEL_UP},
    {"MWHEELDOWN", KEY_MOUSE_WHEEL_DOWN},

    {"SEMICOLON", ';'}, // because a raw semicolon seperates commands

    {NULL, 0}
};

/*
==============================================================================

			LINE TYPING INTO THE CONSOLE

==============================================================================
*/

// Sends the edit line to the command buffer and starts a new one.
static void key_console_line_enter(void) {
    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    command_buffer_text_add(key_lines[edit_line] + 1); // skip the >
    command_buffer_text_add("\n");
    console_printf("%s\n", key_lines[edit_line]);
    edit_line = (edit_line + 1) & 31;
    history_line = edit_line;
    key_lines[edit_line][0] = ']';
    key_line_position = 1;
    if (client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED) {
        screen_update(); // force an update, because the command
    }
    // may take some time
}

// Completes the word in the edit line.  Returns false if nothing completes it.
[[nodiscard]] static bool key_console_line_complete(void) {
    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    const char *command = command_complete(key_lines[edit_line] + 1);
    if (!command) {
        command = console_variable_complete(key_lines[edit_line] + 1);
    }
    if (!command) {
        return false;
    }
    string_copy(key_lines[edit_line] + 1, command);
    key_line_position = string_length(command) + 1;
    key_lines[edit_line][key_line_position] = ' ';
    key_line_position++;
    key_lines[edit_line][key_line_position] = 0;
    return true;
}

// Moves back through the history of the ring of 32 lines, which ends at the edit line.
static void key_console_history_previous(void) {
    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    // the history is a ring of 32 lines, which ends at the edit line
    for (uint32_t step = 0; step < 32; step++) {
        history_line = (history_line - 1) & 31;
        if (history_line == edit_line || key_lines[history_line][1]) {
            break;
        }
    }
    if (history_line == edit_line) {
        history_line = (edit_line + 1) & 31;
    }
    assert_true(history_line >= 0);
    assert_true(history_line < array_count(key_lines));
    string_copy(key_lines[edit_line], key_lines[history_line]);
    key_line_position = string_length(key_lines[edit_line]);
}

static void key_console_history_next(void) {
    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    if (history_line == edit_line) {
        return;
    }
    for (uint32_t step = 0; step < 32; step++) {
        history_line = (history_line + 1) & 31;
        if (history_line == edit_line || key_lines[history_line][1]) {
            break;
        }
    }
    if (history_line == edit_line) {
        key_lines[edit_line][0] = ']';
        key_line_position = 1;
    } else {
        string_copy(key_lines[edit_line], key_lines[history_line]);
        key_line_position = string_length(key_lines[edit_line]);
    }
}

// Scrolls the console back for the paging keys.  Returns false for any other key.
[[nodiscard]] static bool key_console_scroll(int32_t key) {
    assert_true(key >= 0);
    assert_true(console_lines_total >= 0);
    if (key == KEY_PAGE_UP || key == KEY_MOUSE_WHEEL_UP) {
        console_back_scroll += 2;
        if (static_cast<uint32_t>(console_back_scroll) >
            static_cast<uint32_t>(console_lines_total) - (video.height >> 3) - 1) {
            console_back_scroll = static_cast<int32_t>(
                static_cast<uint32_t>(console_lines_total) - (video.height >> 3) - 1
            );
        }
        return true;
    }

    if (key == KEY_PAGE_DOWN || key == KEY_MOUSE_WHEEL_DOWN) {
        console_back_scroll -= 2;
        if (console_back_scroll < 0) {
            console_back_scroll = 0;
        }
        return true;
    }

    if (key == KEY_HOME) {
        console_back_scroll = static_cast<int32_t>(
            static_cast<uint32_t>(console_lines_total) - (video.height >> 3) - 1
        );
        return true;
    }

    if (key == KEY_END) {
        console_back_scroll = 0;
        return true;
    }
    return false;
}

/*
====================
key_console_event

Interactive line editing and console scrollback
====================
*/
static void key_console_event(int32_t key) {
    assert_true(key >= 0);
    assert_true(key_line_position >= 0);
    if (key == KEY_ENTER) {
        key_console_line_enter();
        return;
    }

    if (key == KEY_TAB) { // command completion
        if (key_console_line_complete()) {
            return;
        }
    }

    if (key == KEY_BACKSPACE || key == KEY_LEFT_ARROW) {
        if (key_line_position > 1) {
            key_line_position--;
        }
        return;
    }

    if (key == KEY_UP_ARROW) {
        key_console_history_previous();
        return;
    }

    if (key == KEY_DOWN_ARROW) {
        key_console_history_next();
        return;
    }

    if (key_console_scroll(key)) {
        return;
    }

    if (key < 32 || key > 127) {
        return; // non printable
    }

    if (key_line_position < COMMAND_LINE_MAX - 1) {
        key_lines[edit_line][key_line_position] = static_cast<char>(key);
        key_line_position++;
        key_lines[edit_line][key_line_position] = 0;
    }
}

//============================================================================

char chat_buffer[32];
bool team_message = false;

static void key_message_event(int32_t key) {
    assert_true(key >= 0);
    assert_true(key_destination == KEY_DESTINATION_MESSAGE);
    static int32_t chat_buffer_length = 0;

    if (key == KEY_ENTER) {
        if (team_message) {
            command_buffer_text_add("say_team \"");
        } else {
            command_buffer_text_add("say \"");
        }
        command_buffer_text_add(chat_buffer);
        command_buffer_text_add("\"\n");

        key_destination = KEY_DESTINATION_GAME;
        chat_buffer_length = 0;
        chat_buffer[0] = 0;
        return;
    }

    if (key == KEY_ESCAPE) {
        key_destination = KEY_DESTINATION_GAME;
        chat_buffer_length = 0;
        chat_buffer[0] = 0;
        return;
    }

    if (key < 32 || key > 127) {
        return; // non printable
    }

    if (key == KEY_BACKSPACE) {
        if (chat_buffer_length) {
            chat_buffer_length--;
            chat_buffer[chat_buffer_length] = 0;
        }
        return;
    }

    if (chat_buffer_length == 31) {
        return; // all full
    }

    chat_buffer[chat_buffer_length++] = static_cast<char>(key);
    chat_buffer[chat_buffer_length] = 0;
}

//============================================================================

/*
===================
key_string_to_key_number

Returns a key number to be used to index keybindings[] by looking at
the given string.  Single ascii characters return themselves, while
the K_* names are matched up.
===================
*/
[[nodiscard]] static int32_t key_string_to_key_number(char *string) {
    assert_true(string == nullptr || string_length(string) <= COMMAND_LINE_MAX);
    assert_true(key_names[0].name != nullptr);
    key_name_t *key_name;

    if (!string || !string[0]) {
        return -1;
    }
    if (!string[1]) {
        return string[0];
    }

    key_name = key_names;
    for (int32_t index = 0; loop_iteration_check(
             key_name->name != nullptr, index, sizeof(key_names) / sizeof(key_names[0])
         );
         index++, key_name++) {
        if (!string_compare_case_insensitive(string, key_name->name)) {
            return key_name->key_number;
        }
    }
    return -1;
}

/*
===================
key_number_to_string

Returns a string (either a single ascii char, or a K_* name) for the
given keynum.
FIXME: handle quote special (general escape sequence?)
===================
*/
[[nodiscard]] const char *key_number_to_string(int32_t key_number) {
    assert_true(key_number >= -1);
    assert_true(key_number < 256);
    key_name_t *key_name;
    static char tiny_string[2];

    if (key_number == -1) {
        return "<KEY NOT FOUND>";
    }
    if (key_number > 32 && key_number < 127) { // printable ascii
        tiny_string[0] = static_cast<char>(key_number);
        tiny_string[1] = 0;
        return tiny_string;
    }

    key_name = key_names;
    for (int32_t index = 0; loop_iteration_check(
             key_name->name != nullptr, index, sizeof(key_names) / sizeof(key_names[0])
         );
         index++, key_name++) {
        if (key_number == key_name->key_number) {
            return key_name->name;
        }
    }

    return "<UNKNOWN KEYNUM>";
}

/*
===================
key_binding_set
===================
*/
void key_binding_set(int32_t key_number, const char *binding) {
    assert_true(binding != nullptr);

    char *new_item;
    int32_t length;

    if (key_number == -1) {
        return;
    }

    // free old bindings
    if (key_bindings[key_number]) {
        assert_true(key_number >= 0);
        assert_true(key_number < array_count(key_bindings));
        zone_free(key_bindings[key_number]);
        key_bindings[key_number] = NULL;
    }

    // allocate memory for new binding
    length = string_length(binding);
    new_item = static_cast<char *>(zone_allocate(length + 1));
    string_copy(new_item, binding);
    new_item[length] = 0;
    key_bindings[key_number] = new_item;
}

/*
===================
key_unbind_command
===================
*/
void key_unbind_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(0) != nullptr);
    int32_t value;

    if (command_argument_count_get() != 2) {
        console_printf("unbind <key> : remove commands from a key\n");
        return;
    }

    value = key_string_to_key_number(command_argument_get(1));
    if (value == -1) {
        console_printf("\"%s\" isn't a valid key\n", command_argument_get(1));
        return;
    }

    key_binding_set(value, "");
}

void key_unbind_all_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(0) != nullptr);
    int32_t i;

    for (i = 0; i < 256; i++) {
        if (key_bindings[i]) {
            key_binding_set(i, "");
        }
    }
}

/*
===================
key_bind_command
===================
*/
void key_bind_command(void) {
    int32_t i;
    int32_t character;
    int32_t value;
    char command[1024];

    character = command_argument_count_get();

    if (character != 2 && character != 3) {
        console_printf("bind <key> [command] : attach a command to a key\n");
        return;
    }
    value = key_string_to_key_number(command_argument_get(1));
    if (value == -1) {
        console_printf("\"%s\" isn't a valid key\n", command_argument_get(1));
        return;
    }

    if (character == 2) {
        if (key_bindings[value]) {
            assert_true(value >= 0);
            assert_true(value < array_count(key_bindings));
            console_printf("\"%s\" = \"%s\"\n", command_argument_get(1), key_bindings[value]);
        } else {
            console_printf("\"%s\" is not bound\n", command_argument_get(1));
        }
        return;
    }

    // copy the rest of the command line
    command[0] = 0; // start out with a null string
    for (i = 2; i < character; i++) {
        if (i > 2) {
            string_concatenate(command, " ");
        }
        string_concatenate(command, command_argument_get(i));
    }

    key_binding_set(value, command);
}

/*
============
key_bindings_write

Writes lines containing "bind key value"
============
*/
void key_bindings_write(FILE *file) {
    assert_true(file != nullptr);
    assert_true(ferror(file) == 0);

    int32_t i;

    for (i = 0; i < 256; i++) {
        if (key_bindings[i]) {
            if (*key_bindings[i]) {
                // a failed write to the config file cannot be recovered here
                (void)fprintf(
                    file, "bind \"%s\" \"%s\"\n", key_number_to_string(i), key_bindings[i]
                );
            }
        }
    }
}

// Fills the table that maps a key to the character typed with shift held.
static void key_shift_table_initialize(void) {
    assert_true(key_line_position == 1);
    assert_true(edit_line == 0);
    for (int32_t i = 0; i < 256; i++) {
        key_shift[i] = i;
    }
    for (int32_t i = 'a'; i <= 'z'; i++) {
        key_shift[i] = i - 'a' + 'A';
    }
    key_shift['1'] = '!';
    key_shift['2'] = '@';
    key_shift['3'] = '#';
    key_shift['4'] = '$';
    key_shift['5'] = '%';
    key_shift['6'] = '^';
    key_shift['7'] = '&';
    key_shift['8'] = '*';
    key_shift['9'] = '(';
    key_shift['0'] = ')';
    key_shift['-'] = '_';
    key_shift['='] = '+';
    key_shift[','] = '<';
    key_shift['.'] = '>';
    key_shift['/'] = '?';
    key_shift[';'] = ':';
    key_shift['\''] = '"';
    key_shift['['] = '{';
    key_shift[']'] = '}';
    key_shift['`'] = '~';
    key_shift['\\'] = '|';
}

// Marks the keys that the console handles itself.
static void key_console_keys_initialize(void) {
    assert_true(key_line_position == 1);
    assert_true(!console_keys[KEY_ENTER]); // not yet set
    //
    // init ascii characters in console mode
    //
    for (int32_t i = 32; i < 128; i++) {
        console_keys[i] = true;
    }
    console_keys[KEY_ENTER] = true;
    console_keys[KEY_TAB] = true;
    console_keys[KEY_LEFT_ARROW] = true;
    console_keys[KEY_RIGHT_ARROW] = true;
    console_keys[KEY_UP_ARROW] = true;
    console_keys[KEY_DOWN_ARROW] = true;
    console_keys[KEY_BACKSPACE] = true;
    console_keys[KEY_PAGE_UP] = true;
    console_keys[KEY_PAGE_DOWN] = true;
    console_keys[KEY_SHIFT] = true;
    console_keys[KEY_MOUSE_WHEEL_UP] = true;
    console_keys[KEY_MOUSE_WHEEL_DOWN] = true;
    console_keys['`'] = false;
    console_keys['~'] = false;
}

/*
===================
key_initialize
===================
*/
void key_initialize(void) {
    assert_true(edit_line == 0);
    assert_true(key_line_position == 0);

    for (int32_t i = 0; i < 32; i++) {
        key_lines[i][0] = ']';
        key_lines[i][1] = 0;
    }
    key_line_position = 1;

    key_console_keys_initialize();

    key_shift_table_initialize();

    menu_bound[KEY_ESCAPE] = true;
    for (int32_t i = 0; i < 12; i++) {
        menu_bound[KEY_F1 + i] = true;
    }

    //
    // register our functions
    //
    command_add("bind", COMMAND_KEY_BIND_COMMAND);
    command_add("unbind", COMMAND_KEY_UNBIND_COMMAND);
    command_add("unbindall", COMMAND_KEY_UNBIND_ALL_COMMAND);
}

// Sends a key event to the part of the game that has the keyboard.
static void key_destination_event(int32_t key, bool escape) {
    assert_true(key >= 0);
    assert_true(key < 256);
    switch (key_destination) {
        case KEY_DESTINATION_MESSAGE:
            key_message_event(key);
            break;
        case KEY_DESTINATION_MENU:
            menu_key_down(key);
            break;
        case KEY_DESTINATION_GAME:
        case KEY_DESTINATION_CONSOLE:
            if (escape) {
                menu_toggle_command();
            } else {
                key_console_event(key);
            }
            break;
        default:
            system_error("Bad key_dest");
    }
}

// Sends the "-button" command for a binding that starts with a plus.
static void key_binding_release_send(const char *key_binding, int32_t key) {
    assert_true(key >= 0);
    assert_true(key < 256);
    if (key_binding && key_binding[0] == '+') {
        char command[1024];
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(command, sizeof(command), "-%s %i\n", key_binding + 1, key);
        command_buffer_text_add(command);
    }
}

// Key up events only generate commands for button bindings.
static void key_up_event(int32_t key) {
    assert_true(key >= 0);
    assert_true(key < array_count(key_bindings));
    key_binding_release_send(key_bindings[key], key);
    if (key_shift[key] != key) {
        assert_true(key < array_count(key_shift));
        assert_true(key_shift[key] >= 0);
        assert_true(key_shift[key] < array_count(key_bindings));
        key_binding_release_send(key_bindings[key_shift[key]], key);
    }
}

// Sends the command a key is bound to.
static void key_binding_send(int32_t key) {
    assert_true(key >= 0);
    assert_true(key < array_count(key_bindings));
    const char *key_binding = key_bindings[key];
    if (key_binding) {
        if (key_binding[0] == '+') { // button commands add keynum as a parm
            char command[1024];
            // the text is cut to the buffer size; the length is not needed
            (void)snprintf(command, sizeof(command), "%s %i\n", key_binding, key);
            command_buffer_text_add(command);
        } else {
            command_buffer_text_add(key_binding);
            command_buffer_text_add("\n");
        }
    }
}

// Updates the auto-repeat status.  Returns false for a repeat to be ignored.
[[nodiscard]] static bool key_repeat_accept(int32_t key, bool down) {
    assert_true(key >= 0);
    assert_true(key < 256);
    // update auto-repeat status
    if (down) {
        key_repeats[key]++;
        if (key != KEY_BACKSPACE && key != KEY_PAUSE && key_repeats[key] > 1) {
            return false; // ignore most autorepeats
        }

        if (key >= 200 && !key_bindings[key]) {
            console_printf("%s is unbound, hit F4 to set.\n", key_number_to_string(key));
        }
    }
    return true;
}

// Whether the key goes to its binding, whatever the mode: it is not a console key.
[[nodiscard]] static bool key_binding_routed(int32_t key) {
    assert_true(key >= 0);
    assert_true(key < 256);
    return (key_destination == KEY_DESTINATION_MENU && menu_bound[key]) ||
           (key_destination == KEY_DESTINATION_CONSOLE && !console_keys[key]) ||
           (key_destination == KEY_DESTINATION_GAME && (!console_forced_up || !console_keys[key]));
}

// Records the key state.  Returns false if the event is not to be handled.
[[nodiscard]] static bool key_state_update(int32_t key, bool down) {
    assert_true(key >= 0);
    assert_true(key < 256);
    key_down[key] = down;

    if (!down) {
        key_repeats[key] = 0;
    }

    key_last_press = key;
    key_count++;
    if (key_count <= 0) {
        return false; // just catching keys for console_notify_box
    }

    if (!key_repeat_accept(key, down)) {
        return false;
    }

    if (key == KEY_SHIFT) {
        shift_down = static_cast<int32_t>(down);
    }
    return true;
}

/*
===================
key_event

Called by the system between frames for both key up and key down events
Should NOT be called during an interrupt!
===================
*/
void key_event(int32_t key, bool down) {
    assert_true(key >= 0);
    assert_true(key < 256);
    if (!key_state_update(key, down)) {
        return;
    }

    //
    // handle escape specialy, so the user can never unbind it
    //
    if (key == KEY_ESCAPE) {
        if (down) {
            key_destination_event(key, true);
        }
        return;
    }

    //
    // key up events only generate commands if the game key binding is
    // a button command (leading + sign).  These will occur even in console mode,
    // to keep the character from continuing an action started before a console
    // switch.  Button commands include the kenum as a parameter, so multiple
    // downs can be matched with ups
    //
    if (!down) {
        key_up_event(key);
        return;
    }

    //
    // during demo playback, most keys bring up the main menu
    //
    if (client_static.demo_playback && console_keys[key] &&
        key_destination == KEY_DESTINATION_GAME) {
        menu_toggle_command();
        return;
    }

    //
    // if not a consolekey, send to the interpreter no matter what mode is
    //
    if (key_binding_routed(key)) {
        key_binding_send(key);
        return;
    }

    if (shift_down) {
        key = key_shift[key];
    }

    key_destination_event(key, false);
}

/*
===================
key_states_clear
===================
*/
void key_states_clear(void) {
    assert_true(edit_line >= 0);
    assert_true(edit_line < array_count(key_lines));
    int32_t i;

    for (i = 0; i < 256; i++) {
        key_down[i] = false;
        key_repeats[i] = 0;
    }
}
