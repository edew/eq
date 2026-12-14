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
#include "loop_bound.h"
/*

key up events are sent even if in console mode

*/

char key_lines[32][COMMAND_LINE_MAX];
int32_t key_line_position;
static bool shift_down = false;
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

[[nodiscard]] static bool key_command_check(void) {
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(key_line_position >= 1 && key_line_position < COMMAND_LINE_MAX);
    char command[128];
    const char *command_match;
    char *string;
    int32_t i;

    string = key_lines[edit_line] + 1;

    for (i = 0; i < 127; i++) {
        if (string[i] <= ' ') {
            break;
        }
        command[i] = string[i];
    }
    command[i] = 0;

    command_match = command_complete(command);
    if (!command_match || strcmp(command_match, command) != 0) {
        command_match = console_variable_complete(command);
    }
    if (!command_match || strcmp(command_match, command) != 0) {
        return false; // just a chat message
    }
    return true;
}

static void key_command_complete(void) {
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(key_line_position >= 1 && key_line_position < COMMAND_LINE_MAX);
    const char *command;
    char *string;

    string = key_lines[edit_line] + 1;
    if (*string == '\\' || *string == '/') {
        string++;
    }

    command = command_complete(string);
    if (!command) {
        command = console_variable_complete(string);
    }
    if (command) {
        key_lines[edit_line][1] = '/';
        string_copy_bounded(key_lines[edit_line] + 2, sizeof(key_lines[edit_line]) - 2, command);
        key_line_position = string_length(command) + 2;
        key_lines[edit_line][key_line_position] = ' ';
        key_line_position++;
        key_lines[edit_line][key_line_position] = 0;
        return;
    }
}

// Runs or sends the edited console line, then starts a fresh one.
static void key_console_line_submit(void) {
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(key_line_position >= 1);
    if (key_lines[edit_line][1] == '\\' || key_lines[edit_line][1] == '/') {
        command_buffer_text_add(key_lines[edit_line] + 2); // skip the >
    } else if (key_command_check()) {
        command_buffer_text_add(key_lines[edit_line] + 1); // valid command
    } else {                                               // convert to a chat message
        if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED) {
            command_buffer_text_add("say ");
        }
        command_buffer_text_add(key_lines[edit_line] + 1); // skip the >
    }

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

// Recalls the previous non-empty line of the console history.
static void key_console_history_previous(void) {
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(history_line >= 0 && history_line < 32);
    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 || (history_line != edit_line && key_lines[history_line][1] == 0),
             iteration,
             32
         );
         iteration++) {
        history_line = (history_line - 1) & 31;
    }
    if (history_line == edit_line) {
        history_line = (edit_line + 1) & 31;
    }
    string_copy(key_lines[edit_line], key_lines[history_line]);
    key_line_position = string_length(key_lines[edit_line]);
}

// Recalls the next line of the console history, or clears the edit line.
static void key_console_history_next(void) {
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(history_line >= 0 && history_line < 32);
    if (history_line == edit_line) {
        return;
    }
    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 || (history_line != edit_line && key_lines[history_line][1] == 0),
             iteration,
             32
         );
         iteration++) {
        history_line = (history_line + 1) & 31;
    }
    if (history_line == edit_line) {
        key_lines[edit_line][0] = ']';
        key_line_position = 1;
    } else {
        string_copy(key_lines[edit_line], key_lines[history_line]);
        key_line_position = string_length(key_lines[edit_line]);
    }
}

// Scrolls the console back and forth. True when the key was a scroll key.
[[nodiscard]] static bool key_console_scroll(int32_t key) {
    assert_true(key >= 0 && key < 256);
    assert_true(console_active != nullptr);
    if (key == KEY_PAGE_UP || key == KEY_MOUSE_WHEEL_UP) {
        console_active->display -= 2;
        return true;
    }

    if (key == KEY_PAGE_DOWN || key == KEY_MOUSE_WHEEL_DOWN) {
        console_active->display += 2;
        if (console_active->display > console_active->current) {
            console_active->display = console_active->current;
        }
        return true;
    }

    if (key == KEY_HOME) {
        console_active->display = console_active->current - console_lines_total + 10;
        return true;
    }

    if (key == KEY_END) {
        console_active->display = console_active->current;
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
    assert_true(key >= 0 && key < 256);
    assert_true(edit_line >= 0 && edit_line < 32);
    assert_true(history_line >= 0 && history_line < 32);
    if (key == KEY_ENTER) { // backslash text are commands, else chat
        key_console_line_submit();
        return;
    }

    if (key == KEY_TAB) { // command completion
        key_command_complete();
        return;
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

bool chat_team;
char chat_buffer[COMMAND_LINE_MAX];
int32_t chat_buffer_length = 0;

static void key_message_event(int32_t key) {
    assert_true(key >= 0 && key < 256);
    assert_true(
        chat_buffer_length >= 0 && chat_buffer_length < static_cast<int32_t>(sizeof(chat_buffer))
    );
    if (key == KEY_ENTER) {
        if (chat_team) {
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

    if (chat_buffer_length == sizeof(chat_buffer) - 1) {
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
    key_name_t *key_name;

    if (!string || !string[0]) {
        return -1;
    }
    if (!string[1]) {
        return static_cast<uint8_t>(string[0]); // a high character is not a negative index
    }

    key_name = key_names;
    for (int32_t iteration = 0; loop_iteration_check(
             key_name->name,
             iteration,
             static_cast<int32_t>(sizeof(key_names) / sizeof(key_names[0]))
         );
         iteration++, key_name++) {
        if (!string_compare_case_insensitive(string, key_name->name)) {
            assert_true(key_name->key_number >= 0 && key_name->key_number < 256);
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
const char *key_number_to_string(int32_t key_number) {
    assert_true(key_number >= -1 && key_number < 256);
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
    for (int32_t iteration = 0; loop_iteration_check(
             key_name->name,
             iteration,
             static_cast<int32_t>(sizeof(key_names) / sizeof(key_names[0]))
         );
         iteration++, key_name++) {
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
    assert_true(key_number >= -1 && key_number < 256);
    char *item_new;
    int32_t length;

    if (key_number == -1) {
        return;
    }
    assert_true(key_number >= 0 && key_number < 256);

    // free old bindings
    if (key_bindings[key_number]) {
        zone_free(key_bindings[key_number]);
        key_bindings[key_number] = NULL;
    }

    // allocate memory for new binding
    length = string_length(binding);
    item_new = static_cast<char *>(zone_allocate(length + 1));
    string_copy_bounded(item_new, strlen(binding) + 1, binding);
    item_new[length] = 0;
    key_bindings[key_number] = item_new;
}

/*
===================
key_unbind_command
===================
*/
void key_unbind_command(void) {
    assert_true(command_argument_count_get() >= 0);
    int32_t second;

    if (command_argument_count_get() != 2) {
        console_printf("unbind <key> : remove commands from a key\n");
        return;
    }

    second = key_string_to_key_number(command_argument_get(1));
    if (second == -1) {
        console_printf("\"%s\" isn't a valid key\n", command_argument_get(1));
        return;
    }
    assert_true(second >= 0 && second < 256);

    key_binding_set(second, "");
}

void key_unbind_all_command(void) {
    assert_true(key_count >= -2);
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
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    int32_t i;
    int32_t character;
    int32_t second;
    char command[1024];

    character = command_argument_count_get();

    if (character != 2 && character != 3) {
        console_printf("bind <key> [command] : attach a command to a key\n");
        return;
    }
    second = key_string_to_key_number(command_argument_get(1));
    if (second == -1) {
        console_printf("\"%s\" isn't a valid key\n", command_argument_get(1));
        return;
    }

    assert_true(second >= 0 && second < 256);
    if (character == 2) {
        if (key_bindings[second]) {
            console_printf("\"%s\" = \"%s\"\n", command_argument_get(1), key_bindings[second]);
        } else {
            console_printf("\"%s\" is not bound\n", command_argument_get(1));
        }
        return;
    }

    // copy the rest of the command line
    command[0] = 0; // start out with a null string
    for (i = 2; i < loop_bound_check(character, ARGUMENTS_MAX); i++) {
        string_append(command, command_argument_get(i));
        if (i != (character - 1)) {
            string_append(command, " ");
        }
    }

    key_binding_set(second, command);
}

/*
============
key_bindings_write

Writes lines containing "bind key value"
============
*/
void key_bindings_write(FILE *file) {
    assert_true(key_count >= -2);
    assert_true(file != nullptr);
    int32_t i;

    for (i = 0; i < 256; i++) {
        if (key_bindings[i]) {
            file_print(file, "bind %s \"%s\"\n", key_number_to_string(i), key_bindings[i]);
        }
    }
}

// Marks the keys that the console takes instead of the game bindings.
static void key_console_keys_initialize(void) {
    assert_true(key_count == 0);
    assert_true(!console_keys[KEY_ENTER]);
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
    console_keys[KEY_HOME] = true;
    console_keys[KEY_END] = true;
    console_keys[KEY_PAGE_UP] = true;
    console_keys[KEY_PAGE_DOWN] = true;
    console_keys[KEY_SHIFT] = true;
    console_keys[KEY_MOUSE_WHEEL_UP] = true;
    console_keys[KEY_MOUSE_WHEEL_DOWN] = true;
    console_keys['`'] = false;
    console_keys['~'] = false;
}

// Builds the table that maps a key to its shifted character.
static void key_shift_initialize(void) {
    assert_true(key_count == 0);
    assert_true(!shift_down);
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

/*
===================
key_initialize
===================
*/
void key_initialize(void) {
    assert_true(key_count == 0);
    assert_true(edit_line == 0 && history_line == 0);

    for (int32_t i = 0; i < 32; i++) {
        key_lines[i][0] = ']';
        key_lines[i][1] = 0;
    }
    key_line_position = 1;

    key_console_keys_initialize();
    key_shift_initialize();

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

// Records the key state and filters auto-repeats. False when the event is
// not to be processed any further.
[[nodiscard]] static bool key_state_update(int32_t key, bool down) {
    assert_true(key >= 0 && key < 256);
    assert_true(key_repeats[key] >= 0);
    //	console_printf ("%i : %i\n", key, down); //@@@

    key_down[key] = down;

    if (!down) {
        key_repeats[key] = 0;
    }

    key_last_press = key;
    key_count++;
    if (key_count <= 0) {
        return false; // just catching keys for console_notify_box
    }

    // update auto-repeat status
    if (down) {
        key_repeats[key]++;
        if (key != KEY_BACKSPACE && key != KEY_PAUSE && key != KEY_PAGE_UP &&
            key != KEY_PAGE_DOWN && key_repeats[key] > 1) {
            return false; // ignore most autorepeats
        }

        if (key >= 200 && !key_bindings[key]) {
            console_printf("%s is unbound, hit F4 to set.\n", key_number_to_string(key));
        }
    }

    if (key == KEY_SHIFT) {
        shift_down = down;
    }
    return true;
}

// The escape key opens or closes the menu, whatever the bindings say.
static void key_escape_dispatch(int32_t key) {
    assert_true(key == KEY_ESCAPE);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    switch (key_destination) {
        case KEY_DESTINATION_MESSAGE:
            key_message_event(key);
            break;
        case KEY_DESTINATION_MENU:
            menu_key_down(key);
            break;
        case KEY_DESTINATION_GAME:
        case KEY_DESTINATION_CONSOLE:
            menu_toggle_command();
            break;
        default:
            system_error("Bad key_dest");
    }
}

// Sends a key press to the system that owns the keyboard right now.
static void key_destination_dispatch(int32_t key) {
    assert_true(key >= 0 && key < 256);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    switch (key_destination) {
        case KEY_DESTINATION_MESSAGE:
            key_message_event(key);
            break;
        case KEY_DESTINATION_MENU:
            menu_key_down(key);
            break;

        case KEY_DESTINATION_GAME:
        case KEY_DESTINATION_CONSOLE:
            key_console_event(key);
            break;
        default:
            system_error("Bad key_dest");
    }
}

// A key release sends the matching "-" command of a "+" button binding, for
// the key and for its shifted twin.
static void key_up_commands_send(int32_t key) {
    assert_true(key >= 0 && key < 256);
    assert_true(key_shift[key] >= 0 && key_shift[key] < 256);
    char command[1024];
    char *key_binding = key_bindings[key];
    if (key_binding && key_binding[0] == '+') {
        string_format(command, "-%s %i\n", key_binding + 1, key);
        command_buffer_text_add(command);
    }
    if (key_shift[key] != key) {
        key_binding = key_bindings[key_shift[key]];
        if (key_binding && key_binding[0] == '+') {
            string_format(command, "-%s %i\n", key_binding + 1, key);
            command_buffer_text_add(command);
        }
    }
}

// Sends the binding of a key to the command buffer.
static void key_binding_send(int32_t key) {
    assert_true(key >= 0 && key < 256);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    char command[1024];
    const char *key_binding = key_bindings[key];
    if (key_binding) {
        if (key_binding[0] == '+') { // button commands add keynum as a parm
            string_format(command, "%s %i\n", key_binding, key);
            command_buffer_text_add(command);
        } else {
            command_buffer_text_add(key_binding);
            command_buffer_text_add("\n");
        }
    }
}

/*
===================
key_event

Called by the system between frames for both key up and key down events
Should NOT be called during an interrupt!
===================
*/
void key_event(int32_t key, bool down) {
    assert_true(key >= 0 && key < 256);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(edit_line >= 0 && edit_line < 32);
    if (!key_state_update(key, down)) {
        return;
    }

    //
    // handle escape specialy, so the user can never unbind it
    //
    if (key == KEY_ESCAPE) {
        if (!down) {
            return;
        }
        key_escape_dispatch(key);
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
        key_up_commands_send(key);
        return;
    }

    //
    // during demo playback, most keys bring up the main menu
    //
    if (client_static.demo_playback && down && console_keys[key] &&
        key_destination == KEY_DESTINATION_GAME) {
        menu_toggle_command();
        return;
    }

    //
    // if not a consolekey, send to the interpreter no matter what mode is
    //
    if ((key_destination == KEY_DESTINATION_MENU && menu_bound[key]) ||
        (key_destination == KEY_DESTINATION_CONSOLE && !console_keys[key]) ||
        (key_destination == KEY_DESTINATION_GAME &&
         (client_static.state == CLIENT_CONNECTION_STATE_ACTIVE || !console_keys[key]))) {
        key_binding_send(key);
        return;
    }

    // other systems only care about key down events: down is true from here
    if (shift_down) {
        key = key_shift[key];
    }

    key_destination_dispatch(key);
}

/*
===================
key_states_clear
===================
*/
void key_states_clear(void) {
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    assert_true(key_count >= -2);
    int32_t i;

    for (i = 0; i < 256; i++) {
        key_down[i] = false;
        key_repeats[i] = 0;
    }
}
