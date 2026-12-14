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
// command.cpp -- Quake script command processing module

#include "quake_definitions.h"

constexpr int32_t ALIAS_NAME_MAX = 32;

typedef struct command_alias_t {
    struct command_alias_t *next;
    char name[ALIAS_NAME_MAX];
    char *value;
} command_alias_t;

static command_alias_t *command_alias;

static bool command_wait;

//=============================================================================

/*
============
command_wait_command

Causes execution of the remainder of the command buffer to be delayed until
next frame.  This allows commands like:
bind g "impulse 5 ; +attack ; wait ; -attack ; impulse 2"
============
*/
void command_wait_command(void) {
    assert_true(!host_error_state.pending);
    assert_true(command_text.data != nullptr);

    command_wait = true;
}

/*
=============================================================================

						COMMAND BUFFER

=============================================================================
*/

constexpr int32_t ARGUMENTS_MAX = 80;

static int32_t command_argument_count;

sized_buffer_t command_text;

/*
============
command_buffer_initialize
============
*/
void command_buffer_initialize(void) {
    // runs once: the buffer has no storage yet
    assert_true(command_text.data == nullptr);
    assert_true(command_text.size_current == 0);

    sized_buffer_allocate(&command_text, 8192); // space for commands and script files
    assert_true(command_text.data != nullptr);
    assert_true(command_text.size_max >= 8192);
}

/*
============
command_buffer_text_add

Adds command text at the end of the buffer
============
*/
void command_buffer_text_add(const char *text) {
    assert_true(text != nullptr);
    assert_true(command_text.data != nullptr);

    int32_t length;

    length = string_length(text);

    if (command_text.size_current + length >= command_text.size_max) {
        console_printf("Cbuf_AddText: overflow\n");
        return;
    }

    sized_buffer_write(&command_text, text, string_length(text));
    assert_true(command_text.size_current < command_text.size_max);
}

/*
============
command_buffer_text_insert

Adds command text immediately after the current command
Adds a \n to the text
FIXME: actually change the command buffer to do less copying
============
*/
void command_buffer_text_insert(const char *text) {
    assert_true(text != nullptr);
    assert_true(command_text.data != nullptr);

    char *temporary;
    int32_t temporary_length;

    // copy off any commands still remaining in the exec buffer
    temporary_length = command_text.size_current;
    if (temporary_length) {
        temporary = static_cast<char *>(zone_allocate(temporary_length));
        memory_copy(temporary, command_text.data, temporary_length);
        sized_buffer_clear(&command_text);
    } else {
        temporary = NULL; // shut up compiler
    }

    // add the entire text of the file
    command_buffer_text_add(text);

    // add the copied off data
    if (temporary_length) {
        sized_buffer_write(&command_text, temporary, temporary_length);
        zone_free(temporary);
    }
    assert_true(command_text.size_current <= command_text.size_max);
}

/*
============
command_buffer_execute
============
*/
// Commands one command_buffer_execute may run.  An alias that expands to itself puts the
// same text back at the head of the buffer each time, so without a bound it
// would never come back.  Ordinary scripts run a few thousand at most.
enum {
    COMMAND_BUFFER_COMMANDS_MAX = 1 << 16
};

// Cuts the first command line off the head of the command buffer into line.
static void command_buffer_line_take(char *line, int32_t line_capacity) {
    assert_true(line != nullptr);
    assert_true(command_text.size_current > 0);
    assert_true(command_text.size_current <= command_text.size_max);

    // find a \n or ; line break
    char *text = reinterpret_cast<char *>(command_text.data);

    int32_t quotes = 0;
    int32_t i;
    // a command line is cut from the buffer into a line array of this size
    for (i = 0; i < command_text.size_current; i++) {
        if (text[i] == '"') {
            quotes++;
        }
        if (!(quotes & 1) && text[i] == ';') {
            break; // don't break if inside a quoted string
        }
        if (text[i] == '\n') {
            break;
        }
    }

    assert_true(i < line_capacity);
    // the result is the destination pointer
    (void)memcpy(line, text, static_cast<size_t>(i));
    line[i] = 0;

    // delete the text from the command buffer and move remaining commands down
    // this is necessary because commands (exec, alias) can insert data at the
    // beginning of the text buffer

    if (i == command_text.size_current) {
        command_text.size_current = 0;
    } else {
        i++;
        command_text.size_current -= i;
        memory_copy(text, text + i, command_text.size_current);
    }
}

void command_buffer_execute(void) {
    char line[1024];

    assert_true(command_text.data != nullptr);

    int32_t executed = 0;
    for (; executed < COMMAND_BUFFER_COMMANDS_MAX; executed++) {
        if (command_text.size_current == 0) {
            break;
        }
        assert_true(command_text.size_current > 0);
        assert_true(command_text.size_current <= command_text.size_max);

        command_buffer_line_take(line, array_count(line));

        // execute the command line
        command_string_execute(line, COMMAND_SOURCE_COMMAND);
        if (host_error_state.pending) {
            return;
        }

        if (command_wait) { // skip out while text still remains in buffer, leaving it
            // for next frame
            command_wait = false;
            return;
        }
    }
    if (command_text.size_current != 0) {
        console_printf(
            "Cbuf_Execute: more than %i commands, alias loop?\n", COMMAND_BUFFER_COMMANDS_MAX
        );
        command_text.size_current = 0; // drop the rest: it would only loop again
    }
}

/*
==============================================================================

						SCRIPT COMMANDS

==============================================================================
*/

// Copies every +command of the combined command line into build, one per line.
static void command_line_plus_commands_extract(char *text, int32_t index, char *build) {
    assert_true(text != nullptr && build != nullptr);
    assert_true(index > 0 && index <= TEXT_LENGTH_MAX);
    // every pass moves i forward by at least one, so index - 1 passes are enough
    int32_t i = 0;
    for (int32_t pass = 0; pass < index - 1; pass++, i++) {
        if (i >= index - 1) {
            break;
        }
        if (text[i] == '+') {
            i++;

            int32_t j;
            for (j = i; j < loop_bound_check(index, TEXT_LENGTH_MAX) && (text[j] != '+') &&
                        (text[j] != '-') && (text[j] != 0);
                 j++) {
            }

            char character = text[j];
            text[j] = 0;

            string_concatenate(build, text + i);
            string_concatenate(build, "\n");
            text[j] = character;
            i = j - 1;
        }
    }
}

/*
===============
command_stuff_commands_command

Adds command line parameters as script statements
Commands lead with a +, and continue until a - or another +
quake +prog jctest.qp +cmd amlev1
quake -nosound +cmd amlev1
===============
*/
void command_stuff_commands_command(void) {
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);

    if (command_argument_count_get() != 1) {
        console_printf("stuffcmds : execute command line parameters\n");
        return;
    }

    // build the combined string to parse from
    int32_t index = 0;
    for (int32_t i = 1; i < command_line_argument_count; i++) {
        if (!command_line_argument_values[i]) {
            continue; // NEXTSTEP nulls out -NXHost
        }
        index += string_length(command_line_argument_values[i]) + 1;
    }
    if (!index) {
        return;
    }
    assert_true(index > 0);
    assert_true(index <= TEXT_LENGTH_MAX);

    char *text = static_cast<char *>(zone_allocate(index + 1));
    text[0] = 0;
    for (int32_t i = 1; i < command_line_argument_count; i++) {
        if (!command_line_argument_values[i]) {
            continue; // NEXTSTEP nulls out -NXHost
        }
        string_concatenate(text, command_line_argument_values[i]);
        if (i != command_line_argument_count - 1) {
            string_concatenate(text, " ");
        }
    }

    // pull out the commands
    char *build = static_cast<char *>(zone_allocate(index + 1));
    build[0] = 0;

    command_line_plus_commands_extract(text, index, build);

    if (build[0]) {
        command_buffer_text_insert(build);
    }

    zone_free(text);
    zone_free(build);
}

/*
===============
command_exec_command
===============
*/
void command_exec_command(void) {
    assert_true(command_argument_count >= 0);
    assert_true(command_argument_count <= ARGUMENTS_MAX);

    char *contents;
    int32_t mark;

    if (command_argument_count_get() != 2) {
        console_printf("exec <filename> : execute a script file\n");
        return;
    }

    mark = hunk_low_mark();
    contents = reinterpret_cast<char *>(file_hunk_load(command_argument_get(1)));
    if (!contents) {
        console_printf("couldn't exec %s\n", command_argument_get(1));
        return;
    }
    console_printf("execing %s\n", command_argument_get(1));

    command_buffer_text_insert(contents);
    hunk_low_mark_free_to(mark);
    assert_true(hunk_low_mark() == mark);
}

/*
===============
command_echo_command

Just prints the rest of the line to the console
===============
*/
void command_echo_command(void) {
    int32_t i;

    assert_true(command_argument_count_get() >= 0);
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);

    for (i = 1; i < command_argument_count_get(); i++) {
        console_printf("%s ", command_argument_get(i));
    }
    console_printf("\n");
}

/*
===============
command_alias_command

Creates a new command that executes a command string (possibly ; seperated)
===============
*/

[[nodiscard]] static char *string_duplicate(char *input) {
    assert_true(input != nullptr);

    char *output;

    output = static_cast<char *>(zone_allocate(static_cast<int32_t>(strlen(input) + 1)));
    string_copy(output, input);
    assert_true(output != nullptr);
    assert_true(output != input);
    return output;
}

// Finds the alias with this name and frees its value, or makes a new one.
[[nodiscard]] static command_alias_t *command_alias_find_or_create(const char *name) {
    assert_true(name != nullptr);
    assert_true(strlen(name) < ALIAS_NAME_MAX);
    // if the alias allready exists, reuse it
    command_alias_t *alias = command_alias;
    for (int32_t walked = 0; loop_iteration_check(alias != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, alias = alias->next) {
        if (!strcmp(name, alias->name)) {
            zone_free(alias->value);
            break;
        }
    }

    if (!alias) {
        alias = static_cast<command_alias_t *>(zone_allocate(sizeof(command_alias_t)));
        alias->next = command_alias;
        command_alias = alias;
    }
    string_copy(alias->name, name);
    return alias;
}

void command_alias_command(void) {
    assert_true(command_argument_count >= 0);
    assert_true(command_argument_count <= ARGUMENTS_MAX);

    if (command_argument_count_get() == 1) {
        console_printf("Current alias commands:\n");
        command_alias_t *alias = command_alias;
        for (int32_t walked = 0;
             loop_iteration_check(alias != nullptr, walked, LINKED_LIST_LENGTH_MAX);
             walked++, alias = alias->next) {
            console_printf("%s : %s\n", alias->name, alias->value);
        }
        return;
    }

    char *string = command_argument_get(1);
    if (strlen(string) >= ALIAS_NAME_MAX) {
        console_printf("Alias name is too long\n");
        return;
    }

    command_alias_t *alias = command_alias_find_or_create(string);

    // copy the rest of the command line
    char command[1024];
    command[0] = 0; // start out with a null string
    int32_t character = command_argument_count_get();
    assert_true(character <= ARGUMENTS_MAX);
    for (int32_t i = 2; i < character; i++) {
        string_concatenate(command, command_argument_get(i));
        if (i != character) {
            string_concatenate(command, " ");
        }
    }
    string_concatenate(command, "\n");

    alias->value = string_duplicate(command);
    assert_true(alias->value != nullptr);
    assert_true(command_alias != nullptr);
}

/*
=============================================================================

					COMMAND EXECUTION

=============================================================================
*/

typedef struct command_function_t {
    struct command_function_t *next;
    const char *name;
    command_identifier_t identifier;
} command_function_t;

static char *command_argument_values[ARGUMENTS_MAX];
static char command_null_string[1] = "";
// command_arguments_get() returns this copy of the arguments, which callers may edit in
// place (to strip quotes, say) without writing into the tokenized text.
static char command_arguments_buffer[8192];
static char *command_arguments = NULL;

command_source_t command_source;

static command_function_t *command_functions; // possible commands to execute

/*
============
command_initialize
============
*/
void command_initialize(void) {
    // commands are registered while the host starts, and the buffer is already set up
    assert_true(!host_initialized);
    assert_true(command_text.data != nullptr);

    //
    // register our commands
    //
    command_add("stuffcmds", COMMAND_STUFF_COMMANDS_COMMAND);
    command_add("exec", COMMAND_EXEC_COMMAND);
    command_add("echo", COMMAND_ECHO_COMMAND);
    command_add("alias", COMMAND_ALIAS_COMMAND);
    command_add("cmd", COMMAND_FORWARD_TO_SERVER);
    command_add("wait", COMMAND_WAIT_COMMAND);
    assert_true(command_functions != nullptr);
}

/*
============
command_argument_count_get
============
*/
[[nodiscard]] int32_t command_argument_count_get(void) {
    assert_true(command_argument_count >= 0);
    assert_true(command_argument_count <= ARGUMENTS_MAX);

    return command_argument_count;
}

/*
============
command_argument_get
============
*/
[[nodiscard]] char *command_argument_get(int32_t argument) {
    if (static_cast<uint32_t>(argument) >= static_cast<uint32_t>(command_argument_count)) {
        return command_null_string;
    }
    assert_true(argument >= 0);
    assert_true(argument < array_count(command_argument_values));
    return command_argument_values[argument];
}

/*
============
command_arguments_get
============
*/
[[nodiscard]] char *command_arguments_get(void) {
    // the arguments are NULL, or the copy of the text in the buffer
    assert_true(command_arguments == nullptr || command_arguments == command_arguments_buffer);
    assert_true(command_argument_count >= 0);

    return command_arguments;
}

// Keeps the text after the command name, for commands that want the raw line.
static void command_arguments_save(const char *text) {
    assert_true(text != nullptr);
    assert_true(command_argument_count == 1);
    size_t length = strlen(text);
    if (length >= sizeof(command_arguments_buffer)) {
        system_error(
            "Cmd_TokenizeString: arguments longer than %d bytes",
            static_cast<int32_t>(sizeof(command_arguments_buffer)) - 1
        );
    }
    // the result is the destination pointer
    (void)memcpy(command_arguments_buffer, text, length + 1);
    command_arguments = command_arguments_buffer;
}

/*
============
command_string_tokenize

Parses the given string into command line tokens.
============
*/
void command_string_tokenize(const char *text) {
    assert_true(text != nullptr);
    assert_true(command_argument_count >= 0);
    assert_true(command_argument_count <= ARGUMENTS_MAX);

    // clear the args from the last string
    for (int32_t i = 0; i < command_argument_count; i++) {
        zone_free(command_argument_values[i]);
    }

    command_argument_count = 0;
    command_arguments = NULL;

    // every pass consumes at least one character of the text
    const int32_t text_length = static_cast<int32_t>(strlen(text));
    for (int32_t pass = 0; loop_iteration_check(true, pass, TEXT_LENGTH_MAX + 1); pass++) {
        assert_true(pass < text_length + 1);
        // skip whitespace up to a /n
        for (int32_t skipped = 0; loop_iteration_check(
                 (*text != 0) && *text <= ' ' && *text != '\n', skipped, TEXT_LENGTH_MAX
             );
             skipped++, text++) {
            assert_true(skipped < text_length);
        }

        if (*text == '\n') { // a newline seperates commands in the buffer
            text++;
            break;
        }

        if (!*text) {
            return;
        }

        if (command_argument_count == 1) {
            command_arguments_save(text);
        }

        text = token_parse(text);
        if (!text) {
            return;
        }

        if (command_argument_count < ARGUMENTS_MAX) {
            command_argument_values[command_argument_count] =
                static_cast<char *>(zone_allocate(string_length(token_buffer) + 1));
            assert_true(command_argument_count >= 0);
            assert_true(command_argument_count < array_count(command_argument_values));
            string_copy(command_argument_values[command_argument_count], token_buffer);
            command_argument_count++;
        }
    }
}

/*
============
command_add
============
*/
void command_add(const char *command_name, command_identifier_t command_id) {
    assert_true(command_name != nullptr);
    assert_true(command_name[0] != 0);

    command_function_t *command;

    if (host_initialized) { // because hunk allocation would get stomped
        system_error("Cmd_AddCommand after host_initialized");
    }

    // fail if the command is a variable name
    if (console_variable_string(command_name)[0]) {
        console_printf("Cmd_AddCommand: %s already defined as a var\n", command_name);
        return;
    }

    // fail if the command already exists
    command = command_functions;
    for (int32_t walked = 0;
         loop_iteration_check(command != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, command = command->next) {
        if (!string_compare(command_name, command->name)) {
            console_printf("Cmd_AddCommand: %s already defined\n", command_name);
            return;
        }
    }

    command = static_cast<command_function_t *>(hunk_allocate(sizeof(command_function_t)));
    command->name = command_name;
    command->identifier = command_id;
    command->next = command_functions;
    command_functions = command;
    assert_true(command_functions->identifier == command_id);
}

/*
============
command_exists
============
*/
[[nodiscard]] bool command_exists(const char *command_name) {
    assert_true(command_name != nullptr);
    assert_true(command_name[0] != 0 || command_functions != nullptr);

    command_function_t *command;

    command = command_functions;
    for (int32_t walked = 0;
         loop_iteration_check(command != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, command = command->next) {
        if (!string_compare(command_name, command->name)) {
            return true;
        }
    }

    return false;
}

/*
============
command_complete
============
*/
[[nodiscard]] const char *command_complete(char *partial) {
    assert_true(partial != nullptr);

    command_function_t *command;
    int32_t length;

    length = string_length(partial);
    assert_true(length >= 0);

    if (!length) {
        return NULL;
    }

    // check functions
    command = command_functions;
    for (int32_t walked = 0;
         loop_iteration_check(command != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, command = command->next) {
        if (!string_compare_limited(partial, command->name, length)) {
            return command->name;
        }
    }

    return NULL;
}

[[nodiscard]] static bool command_dispatch_input_movement(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_INPUT_UP_DOWN:
            input_up_down();
            return true;
        case COMMAND_INPUT_UP_UP:
            input_up_up();
            return true;
        case COMMAND_INPUT_DOWN_DOWN:
            input_down_down();
            return true;
        case COMMAND_INPUT_DOWN_UP:
            input_down_up();
            return true;
        case COMMAND_INPUT_LEFT_DOWN:
            input_left_down();
            return true;
        case COMMAND_INPUT_LEFT_UP:
            input_left_up();
            return true;
        case COMMAND_INPUT_RIGHT_DOWN:
            input_right_down();
            return true;
        case COMMAND_INPUT_RIGHT_UP:
            input_right_up();
            return true;
        case COMMAND_INPUT_FORWARD_DOWN:
            input_forward_down();
            return true;
        case COMMAND_INPUT_FORWARD_UP:
            input_forward_up();
            return true;
        case COMMAND_INPUT_BACK_DOWN:
            input_back_down();
            return true;
        case COMMAND_INPUT_BACK_UP:
            input_back_up();
            return true;
        case COMMAND_INPUT_LOOK_UP_DOWN:
            input_look_up_down();
            return true;
        case COMMAND_INPUT_LOOK_UP_UP:
            input_look_up_up();
            return true;
        case COMMAND_INPUT_LOOK_DOWN_DOWN:
            input_look_down_down();
            return true;
        case COMMAND_INPUT_LOOK_DOWN_UP:
            input_look_down_up();
            return true;
        case COMMAND_INPUT_STRAFE_DOWN:
            input_strafe_down();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_input_action(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_INPUT_STRAFE_UP:
            input_strafe_up();
            return true;
        case COMMAND_INPUT_MOVE_LEFT_DOWN:
            input_move_left_down();
            return true;
        case COMMAND_INPUT_MOVE_LEFT_UP:
            input_move_left_up();
            return true;
        case COMMAND_INPUT_MOVE_RIGHT_DOWN:
            input_move_right_down();
            return true;
        case COMMAND_INPUT_MOVE_RIGHT_UP:
            input_move_right_up();
            return true;
        case COMMAND_INPUT_SPEED_DOWN:
            input_speed_down();
            return true;
        case COMMAND_INPUT_SPEED_UP:
            input_speed_up();
            return true;
        case COMMAND_INPUT_ATTACK_DOWN:
            input_attack_down();
            return true;
        case COMMAND_INPUT_ATTACK_UP:
            input_attack_up();
            return true;
        case COMMAND_INPUT_USE_DOWN:
            input_use_down();
            return true;
        case COMMAND_INPUT_USE_UP:
            input_use_up();
            return true;
        case COMMAND_INPUT_JUMP_DOWN:
            input_jump_down();
            return true;
        case COMMAND_INPUT_JUMP_UP:
            input_jump_up();
            return true;
        case COMMAND_INPUT_IMPULSE_COMMAND:
            input_impulse_command();
            return true;
        case COMMAND_INPUT_KEYBOARD_LOOK_DOWN:
            input_keyboard_look_down();
            return true;
        case COMMAND_INPUT_KEYBOARD_LOOK_UP:
            input_keyboard_look_up();
            return true;
        case COMMAND_INPUT_MOUSE_LOOK_DOWN:
            input_mouse_look_down();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_client(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_INPUT_MOUSE_LOOK_UP:
            input_mouse_look_up();
            return true;
        case COMMAND_KEY_BIND_COMMAND:
            key_bind_command();
            return true;
        case COMMAND_KEY_UNBIND_COMMAND:
            key_unbind_command();
            return true;
        case COMMAND_KEY_UNBIND_ALL_COMMAND:
            key_unbind_all_command();
            return true;
        case COMMAND_CLIENT_ENTITIES_PRINT_COMMAND:
            client_entities_print_command();
            return true;
        case COMMAND_CLIENT_DISCONNECT_COMMAND:
            client_disconnect_command();
            return true;
        case COMMAND_CLIENT_RECORD_COMMAND:
            client_record_command();
            return true;
        case COMMAND_CLIENT_STOP_COMMAND:
            client_stop_command();
            return true;
        case COMMAND_CLIENT_DEMO_PLAY_COMMAND:
            client_demo_play_command();
            return true;
        case COMMAND_CLIENT_TIMEDEMO_COMMAND:
            client_timedemo_command();
            return true;
        case COMMAND_CD_COMMAND:
            cd_command();
            return true;
        case COMMAND_RENDER_TIME_REFRESH_COMMAND:
            render_time_refresh_command();
            return true;
        case COMMAND_RENDER_ENVIRONMENT_MAP_COMMAND:
            render_environment_map_command();
            return true;
        case COMMAND_RENDER_POINT_FILE_READ_COMMAND:
            render_point_file_read_command();
            return true;
        case COMMAND_STUFF_COMMANDS_COMMAND:
            command_stuff_commands_command();
            return true;
        case COMMAND_EXEC_COMMAND:
            command_exec_command();
            return true;
        case COMMAND_ECHO_COMMAND:
            command_echo_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_script(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_ALIAS_COMMAND:
            command_alias_command();
            return true;
        case COMMAND_FORWARD_TO_SERVER:
            command_forward_to_server();
            return true;
        case COMMAND_WAIT_COMMAND:
            command_wait_command();
            return true;
        case COMMAND_VIEW_COLOR_SHIFT_COMMAND:
            view_color_shift_command();
            return true;
        case COMMAND_VIEW_BONUS_FLASH_COMMAND:
            view_bonus_flash_command();
            return true;
        case COMMAND_VIEW_PITCH_DRIFT_START:
            view_pitch_drift_start();
            return true;
        case COMMAND_CONSOLE_TOGGLE_COMMAND:
            console_toggle_command();
            return true;
        case COMMAND_CONSOLE_MESSAGE_MODE_COMMAND:
            console_message_mode_command();
            return true;
        case COMMAND_CONSOLE_MESSAGE_MODE_2_COMMAND:
            console_message_mode_2_command();
            return true;
        case COMMAND_CONSOLE_CLEAR_COMMAND:
            console_clear_command();
            return true;
        case COMMAND_NETWORK_STATS_COMMAND:
            network_stats_command();
            return true;
        case COMMAND_NETWORK_BAN_COMMAND:
            network_ban_command();
            return true;
        case COMMAND_TEST_COMMAND:
            test_command();
            return true;
        case COMMAND_TEST_2_COMMAND:
            test_2_command();
            return true;
        case COMMAND_DRAW_TEXTURE_MODE_COMMAND:
            draw_texture_mode_command();
            return true;
        case COMMAND_SCREEN_SCREENSHOT_COMMAND:
            screen_screenshot_command();
            return true;
        case COMMAND_SCREEN_SIZE_UP_COMMAND:
            screen_size_up_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_host_message(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_SCREEN_SIZE_DOWN_COMMAND:
            screen_size_down_command();
            return true;
        case COMMAND_HOST_STATUS_COMMAND:
            host_status_command();
            return true;
        case COMMAND_HOST_QUIT_COMMAND:
            host_quit_command();
            return true;
        case COMMAND_HOST_GOD_COMMAND:
            host_god_command();
            return true;
        case COMMAND_HOST_NO_TARGET_COMMAND:
            host_no_target_command();
            return true;
        case COMMAND_HOST_FLY_COMMAND:
            host_fly_command();
            return true;
        case COMMAND_HOST_MAP_COMMAND:
            host_map_command();
            return true;
        case COMMAND_HOST_RESTART_COMMAND:
            host_restart_command();
            return true;
        case COMMAND_HOST_LEVEL_CHANGE_COMMAND:
            host_level_change_command();
            return true;
        case COMMAND_HOST_CONNECT_COMMAND:
            host_connect_command();
            return true;
        case COMMAND_HOST_RECONNECT_COMMAND:
            host_reconnect_command();
            return true;
        case COMMAND_HOST_NAME_COMMAND:
            host_name_command();
            return true;
        case COMMAND_HOST_NOCLIP_COMMAND:
            host_noclip_command();
            return true;
        case COMMAND_HOST_VERSION_COMMAND:
            host_version_command();
            return true;
        case COMMAND_HOST_SAY_COMMAND:
            host_say_command();
            return true;
        case COMMAND_HOST_SAY_TEAM_COMMAND:
            host_say_team_command();
            return true;
        case COMMAND_HOST_TELL_COMMAND:
            host_tell_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_host_demo(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_HOST_COLOR_COMMAND:
            host_color_command();
            return true;
        case COMMAND_HOST_KILL_COMMAND:
            host_kill_command();
            return true;
        case COMMAND_HOST_PAUSE_COMMAND:
            host_pause_command();
            return true;
        case COMMAND_HOST_SPAWN_COMMAND:
            host_spawn_command();
            return true;
        case COMMAND_HOST_BEGIN_COMMAND:
            host_begin_command();
            return true;
        case COMMAND_HOST_SPAWN_PREPARE_COMMAND:
            host_spawn_prepare_command();
            return true;
        case COMMAND_HOST_KICK_COMMAND:
            host_kick_command();
            return true;
        case COMMAND_HOST_PING_COMMAND:
            host_ping_command();
            return true;
        case COMMAND_HOST_GAME_LOAD_COMMAND:
            host_game_load_command();
            return true;
        case COMMAND_HOST_SAVE_GAME_COMMAND:
            host_save_game_command();
            return true;
        case COMMAND_HOST_GIVE_COMMAND:
            host_give_command();
            return true;
        case COMMAND_HOST_DEMOS_START_COMMAND:
            host_demos_start_command();
            return true;
        case COMMAND_HOST_DEMOS_COMMAND:
            host_demos_command();
            return true;
        case COMMAND_HOST_DEMO_STOP_COMMAND:
            host_demo_stop_command();
            return true;
        case COMMAND_HOST_VIEW_MODEL_COMMAND:
            host_view_model_command();
            return true;
        case COMMAND_HOST_VIEW_FRAME_COMMAND:
            host_view_frame_command();
            return true;
        case COMMAND_HOST_VIEW_NEXT_COMMAND:
            host_view_next_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_menu(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_HOST_VIEW_PREVIOUS_COMMAND:
            host_view_previous_command();
            return true;
        case COMMAND_MODEL_PRINT:
            model_print();
            return true;
        case COMMAND_STATUS_BAR_SCORES_SHOW:
            status_bar_scores_show();
            return true;
        case COMMAND_STATUS_BAR_SCORES_HIDE:
            status_bar_scores_hide();
            return true;
        case COMMAND_SOUND_PLAY:
            sound_play();
            return true;
        case COMMAND_SOUND_PLAY_VOLUME:
            sound_play_volume();
            return true;
        case COMMAND_SOUND_ALL_STOP_COMMAND:
            sound_all_stop_command();
            return true;
        case COMMAND_SOUND_LIST_COMMAND:
            sound_list_command();
            return true;
        case COMMAND_SOUND_INFO_COMMAND:
            sound_info_command();
            return true;
        case COMMAND_EDICT_PRINT_COMMAND:
            edict_print_command();
            return true;
        case COMMAND_EDICT_PRINT_ALL:
            edict_print_all();
            return true;
        case COMMAND_EDICT_COUNT:
            edict_count();
            return true;
        case COMMAND_PROGS_PROFILE_COMMAND:
            progs_profile_command();
            return true;
        case COMMAND_PATH_PRINT_COMMAND:
            path_print_command();
            return true;
        case COMMAND_MENU_TOGGLE_COMMAND:
            menu_toggle_command();
            return true;
        case COMMAND_MENU_MAIN_COMMAND:
            menu_main_command();
            return true;
        case COMMAND_MENU_SINGLE_PLAYER_COMMAND:
            menu_single_player_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_network(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);
    switch (command_id) {
        case COMMAND_MENU_LOAD_COMMAND:
            menu_load_command();
            return true;
        case COMMAND_MENU_SAVE_COMMAND:
            menu_save_command();
            return true;
        case COMMAND_MENU_MULTI_PLAYER_COMMAND:
            menu_multi_player_command();
            return true;
        case COMMAND_MENU_SETUP_COMMAND:
            menu_setup_command();
            return true;
        case COMMAND_MENU_OPTIONS_COMMAND:
            menu_options_command();
            return true;
        case COMMAND_MENU_KEYS_COMMAND:
            menu_keys_command();
            return true;
        case COMMAND_MENU_VIDEO_COMMAND:
            menu_video_command();
            return true;
        case COMMAND_MENU_HELP_COMMAND:
            menu_help_command();
            return true;
        case COMMAND_MENU_QUIT_COMMAND:
            menu_quit_command();
            return true;
        case COMMAND_NETWORK_SLIST_COMMAND:
            network_slist_command();
            return true;
        case COMMAND_NETWORK_LISTEN_COMMAND:
            network_listen_command();
            return true;
        case COMMAND_HOST_MAX_PLAYERS_COMMAND:
            host_max_players_command();
            return true;
        case COMMAND_NETWORK_PORT_COMMAND:
            network_port_command();
            return true;
        case COMMAND_CACHE_FLUSH:
            cache_flush();
            return true;
        default:
            return false;
    }
}

/*
============
command_dispatch

Runs the handler of a registered console command.
============
*/
static void command_dispatch(command_identifier_t command_id) {
    assert_true(static_cast<int32_t>(command_id) >= 0);
    assert_true(command_argument_count > 0);

    if (command_dispatch_input_movement(command_id) || command_dispatch_input_action(command_id) ||
        command_dispatch_client(command_id) || command_dispatch_script(command_id) ||
        command_dispatch_host_message(command_id) || command_dispatch_host_demo(command_id) ||
        command_dispatch_menu(command_id) || command_dispatch_network(command_id)) {
        return;
    }
    system_error("Cmd_Dispatch: bad command id %d", static_cast<int32_t>(command_id));
}

/*
============
command_string_execute

A complete command line has been parsed, so try to execute it
FIXME: lookupnoadd the token to speed search?
============
*/
void command_string_execute(const char *text, command_source_t source) {
    assert_true(text != nullptr);
    assert_true(source == COMMAND_SOURCE_CLIENT || source == COMMAND_SOURCE_COMMAND);

    command_function_t *command;
    command_alias_t *alias;

    command_source = source;
    command_string_tokenize(text);

    // execute the command line
    if (!command_argument_count_get()) {
        return; // no tokens
    }

    // check functions
    command = command_functions;
    for (int32_t walked = 0;
         loop_iteration_check(command != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, command = command->next) {
        if (!string_compare_case_insensitive(command_argument_values[0], command->name)) {
            command_dispatch(command->identifier);
            return;
        }
    }

    // check alias
    alias = command_alias;
    for (int32_t walked = 0; loop_iteration_check(alias != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, alias = alias->next) {
        if (!string_compare_case_insensitive(command_argument_values[0], alias->name)) {
            command_buffer_text_insert(alias->value);
            return;
        }
    }

    // check cvars
    if (!console_variable_command_execute()) {
        console_printf("Unknown command \"%s\"\n", command_argument_get(0));
    }
}

/*
===================
command_forward_to_server

Sends the entire command line over to the server
===================
*/
void command_forward_to_server(void) {
    assert_true(command_argument_count > 0);
    assert_true(command_argument_count <= ARGUMENTS_MAX);

    if (client_static.state != CLIENT_CONNECTION_STATE_CONNECTED) {
        console_printf("Can't \"%s\", not connected\n", command_argument_get(0));
        return;
    }

    if (client_static.demo_playback) {
        return; // not really connected
    }

    message_byte_write(&client_static.message, CLIENT_TO_SERVER_STRING_COMMAND);
    if (string_compare_case_insensitive(command_argument_get(0), "cmd") != 0) {
        sized_buffer_print(&client_static.message, command_argument_get(0));
        sized_buffer_print(&client_static.message, " ");
    }
    if (command_argument_count_get() > 1) {
        sized_buffer_print(&client_static.message, command_arguments_get());
    } else {
        sized_buffer_print(&client_static.message, "\n");
    }
}

/*
================
command_argument_find

Returns the position (1 to argc-1) in the command's argument list
where the given parameter apears, or 0 if not present
================
*/

[[nodiscard]] int32_t command_argument_find(char *parameter) {
    int32_t i;

    if (!parameter) {
        system_error("Cmd_CheckParm: NULL");
    }
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(parameter[0] != 0);

    for (i = 1; i < command_argument_count_get(); i++) {
        if (!string_compare_case_insensitive(parameter, command_argument_get(i))) {
            return i;
        }
    }

    return 0;
}
