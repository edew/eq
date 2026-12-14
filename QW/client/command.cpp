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

#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"

constexpr int32_t ALIAS_NAME_MAX = 32;

typedef struct command_alias_t {
    struct command_alias_t *next;
    char name[ALIAS_NAME_MAX];
    char *value;
} command_alias_t;

static command_alias_t *command_alias;
static int32_t command_alias_count;

static bool command_wait;

console_variable_t client_warn_command = {"cl_warncmd", "0"};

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
    assert_true(command_text.data != nullptr || command_text.size_current == 0);
    assert_true(
        command_text.size_current >= 0 && command_text.size_current <= command_text.size_max
    );
    command_wait = true;
}

/*
=============================================================================

						COMMAND BUFFER

=============================================================================
*/

sized_buffer_t command_text;
constexpr int32_t COMMAND_TEXT_SIZE = 8192;
constexpr int32_t COMMAND_FUNCTIONS_MAX = 1024; // registered at startup, from the hunk
constexpr int32_t ALIASES_MAX = 1024;           // made by the player, from the zone
// total length of the command line text; arguments are few but may be long
constexpr int32_t COMMAND_LINE_TEXT_MAX = 65536;
static uint8_t command_text_buffer[COMMAND_TEXT_SIZE];

/*
============
command_buffer_initialize
============
*/
void command_buffer_initialize(void) {
    assert_true(command_text.data == nullptr);
    assert_true(command_text.size_current == 0);
    command_text.data = command_text_buffer;
    command_text.size_max = sizeof(command_text_buffer);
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
    assert_true(
        command_text.size_current >= 0 && command_text.size_current <= command_text.size_max
    );

    int32_t length = string_length(text);

    if (command_text.size_current + length >= command_text.size_max) {
        console_printf("Cbuf_AddText: overflow\n");
        return;
    }
    sized_buffer_write(&command_text, text, string_length(text));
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
    assert_true(
        command_text.size_current >= 0 && command_text.size_current <= command_text.size_max
    );

    // copy off any commands still remaining in the exec buffer
    int32_t temporary_length = command_text.size_current;
    char *temporary;
    if (temporary_length) {
        temporary = static_cast<char *>(zone_allocate(temporary_length));
        memory_copy(temporary, command_text.data, temporary_length);
        sized_buffer_clear(&command_text);
    } else {
        temporary = NULL; // shut up compiler
    }

    // add the entire text of the file
    command_buffer_text_add(text);
    sized_buffer_write(&command_text, "\n", 1);
    // add the copied off data
    if (temporary_length) {
        sized_buffer_write(&command_text, temporary, temporary_length);
        zone_free(temporary);
    }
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

// Moves the first line of the command buffer into line and deletes it from the buffer.
static void command_buffer_line_take(char *line, int32_t line_capacity) {
    assert_true(line != nullptr);
    assert_true(line_capacity == 1024);
    // find a \n or ; line break
    char *text = reinterpret_cast<char *>(command_text.data);

    int32_t quotes = 0;
    int32_t i;
    for (i = 0; i < loop_bound_check(command_text.size_current, COMMAND_TEXT_SIZE); i++) {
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

    assert_true(i >= 0 && i < line_capacity);
    memory_copy(line, text, static_cast<size_t>(i));
    line[i] = 0;

    // delete the text from the command buffer and move remaining commands down
    // this is necessary because commands (exec, alias) can insert data at the
    // beginning of the text buffer

    if (i == command_text.size_current) {
        command_text.size_current = 0;
    } else {
        i++;
        command_text.size_current -= i;
        // the ranges overlap: memmove, not memory_copy (which is memcpy here)
        memory_move(text, text + i, static_cast<size_t>(command_text.size_current));
    }
}

void command_buffer_execute(void) {
    assert_true(command_text.data != nullptr);
    assert_true(
        command_text.size_current >= 0 && command_text.size_current <= command_text.size_max
    );
    char line[1024];

    for (int32_t executed = 0; executed <= COMMAND_BUFFER_COMMANDS_MAX && command_text.size_current;
         executed++) {
        if (executed >= COMMAND_BUFFER_COMMANDS_MAX) {
            console_printf(
                "Cbuf_Execute: more than %i commands, alias loop?\n", COMMAND_BUFFER_COMMANDS_MAX
            );
            command_text.size_current = 0; // drop the rest: it would only loop again
            break;
        }

        command_buffer_line_take(line, static_cast<int32_t>(sizeof(line)));

        // execute the command line
        command_string_execute(line);

        if (command_wait) { // skip out while text still remains in buffer, leaving it
            // for next frame
            command_wait = false;
            break;
        }
    }
}

/*
==============================================================================

						SCRIPT COMMANDS

==============================================================================
*/

/*
===============
command_stuff_commands_command

Adds command line parameters as script statements
Commands lead with a +, and continue until a - or another +
quake +prog jctest.qp +cmd amlev1
quake -nosound +cmd amlev1
===============
*/
// Total length of the command line arguments, each followed by a separator.
[[nodiscard]] static int32_t command_line_arguments_size_get(void) {
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);
    int32_t size = 0;
    for (int32_t i = 1;
         i < loop_bound_check(command_line_argument_count, COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);
         i++) {
        if (!command_line_argument_values[i]) {
            continue; // NEXTSTEP nulls out -NXHost
        }
        size += string_length(command_line_argument_values[i]) + 1;
    }
    return size;
}

// Joins the command line arguments with spaces into text (size + 1 bytes).
static void command_line_arguments_join(char *text, int32_t size) {
    assert_true(text != nullptr);
    assert_true(size > 0 && size <= COMMAND_LINE_TEXT_MAX);
    text[0] = 0;
    for (int32_t i = 1;
         i < loop_bound_check(command_line_argument_count, COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);
         i++) {
        if (!command_line_argument_values[i]) {
            continue; // NEXTSTEP nulls out -NXHost
        }
        string_append_bounded(text, static_cast<size_t>(size) + 1, command_line_argument_values[i]);
        if (i != command_line_argument_count - 1) {
            string_append_bounded(text, static_cast<size_t>(size) + 1, " ");
        }
    }
}

void command_stuff_commands_command(void) {
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);

    // build the combined string to parse from
    const int32_t size = command_line_arguments_size_get();
    if (!size) {
        return;
    }
    assert_true(size <= COMMAND_LINE_TEXT_MAX);

    char *text = static_cast<char *>(zone_allocate(size + 1));
    command_line_arguments_join(text, size);

    // pull out the commands
    char *build = static_cast<char *>(zone_allocate(size + 1));
    build[0] = 0;

    for (int32_t i = 0; i < loop_bound_check(size - 1, COMMAND_LINE_TEXT_MAX); i++) {
        if (text[i] == '+') {
            i++;

            int32_t j;
            for (j = i; j < COMMAND_LINE_TEXT_MAX && (text[j] != '+') && (text[j] != '-') &&
                        (text[j] != 0);
                 j++) {
            }

            const char character = text[j];
            text[j] = 0;

            string_append_bounded(build, static_cast<size_t>(size) + 1, text + i);
            string_append_bounded(build, static_cast<size_t>(size) + 1, "\n");
            text[j] = character;
            i = j - 1;
        }
    }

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
    assert_true(command_argument_count_get() >= 0);
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);

    if (command_argument_count_get() != 2) {
        console_printf("exec <filename> : execute a script file\n");
        return;
    }

    // FIXME: is this safe freeing the hunk here???
    int32_t mark = hunk_low_mark();
    char *contents = reinterpret_cast<char *>(file_hunk_load(command_argument_get(1)));
    if (!contents) {
        console_printf("couldn't exec %s\n", command_argument_get(1));
        return;
    }
    if (!console_variable_command_execute() &&
        (static_cast<bool>(client_warn_command.value) || static_cast<bool>(developer.value))) {
        console_printf("execing %s\n", command_argument_get(1));
    }

    command_buffer_text_insert(contents);
    hunk_low_mark_free_to(mark);
}

/*
===============
command_echo_command

Just prints the rest of the line to the console
===============
*/
void command_echo_command(void) {
    assert_true(command_argument_count_get() >= 0);
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);

    for (int32_t i = 1; i < loop_bound_check(command_argument_count_get(), ARGUMENTS_MAX); i++) {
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

char *string_duplicate(char *input) {
    assert_true(input != nullptr);

    char *output = static_cast<char *>(zone_allocate(static_cast<int32_t>(strlen(input) + 1)));
    assert_true(output != nullptr);
    string_copy_bounded(output, strlen(input) + 1, input);
    return output;
}

void command_alias_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_alias_count >= 0 && command_alias_count <= ALIASES_MAX);
    command_alias_t *first;

    if (command_argument_count_get() == 1) {
        console_printf("Current alias commands:\n");
        first = command_alias;
        for (int32_t iteration = 0; loop_iteration_check(first, iteration, ALIASES_MAX);
             iteration++, first = first->next) {
            console_printf("%s : %s\n", first->name, first->value);
        }
        return;
    }

    char *string = command_argument_get(1);
    if (strlen(string) >= ALIAS_NAME_MAX) {
        console_printf("Alias name is too long\n");
        return;
    }

    // if the alias allready exists, reuse it
    first = command_alias;
    for (int32_t iteration = 0; loop_iteration_check(first, iteration, ALIASES_MAX);
         iteration++, first = first->next) {
        if (!strcmp(string, first->name)) {
            zone_free(first->value);
            break;
        }
    }

    if (!first) {
        if (command_alias_count >= ALIASES_MAX) {
            console_printf("Too many aliases\n");
            return;
        }
        command_alias_count++;
        first = static_cast<command_alias_t *>(zone_allocate(sizeof(command_alias_t)));
        first->next = command_alias;
        command_alias = first;
    }
    string_copy(first->name, string);

    // copy the rest of the command line
    char command[1024];
    command[0] = 0; // start out with a null string
    int32_t character = command_argument_count_get();
    for (int32_t i = 2; i < loop_bound_check(character, ARGUMENTS_MAX); i++) {
        string_append(command, command_argument_get(i));
        if (i != character) {
            string_append(command, " ");
        }
    }
    string_append(command, "\n");

    first->value = string_duplicate(command);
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

static int32_t command_argument_count;
static char *command_argument_values[ARGUMENTS_MAX];
static char command_null_string[1] = "";
// command_arguments_get() returns this copy of the arguments, which callers may edit in
// place (to strip quotes, say) without writing into the tokenized text.
static char command_arguments_buffer[8192];
static char *command_arguments = NULL;

static command_function_t *command_functions; // possible commands to execute

/*
============
command_argument_count_get
============
*/
int32_t command_argument_count_get(void) {
    assert_true(command_argument_count >= 0 && command_argument_count <= ARGUMENTS_MAX);
    return command_argument_count;
}

/*
============
command_argument_get
============
*/
char *command_argument_get(int32_t argument) {
    assert_true(argument >= 0);
    assert_true(command_argument_count >= 0 && command_argument_count <= ARGUMENTS_MAX);
    if (argument >= command_argument_count) {
        return command_null_string;
    }
    return command_argument_values[argument];
}

/*
============
command_arguments_get

Returns a single string containing argv(1) to argv(argc()-1)
============
*/
char *command_arguments_get(void) {
    assert_true(command_arguments == nullptr || command_arguments == command_arguments_buffer);
    assert_true(command_argument_count >= 0 && command_argument_count <= ARGUMENTS_MAX);
    if (!command_arguments) {
        return command_null_string;
    }
    return command_arguments;
}

/*
============
command_string_tokenize

Parses the given string into command line tokens.
============
*/
void command_string_tokenize(const char *text) {
    assert_true(text != nullptr);
    assert_true(command_argument_count >= 0 && command_argument_count <= ARGUMENTS_MAX);

    // clear the args from the last string
    for (int32_t i = 0; i < loop_bound_check(command_argument_count, ARGUMENTS_MAX); i++) {
        zone_free(command_argument_values[i]);
    }

    command_argument_count = 0;
    command_arguments = NULL;

    for (int32_t token = 0; loop_iteration_check(true, token, COMMAND_LINE_TEXT_MAX); token++) {
        // skip whitespace up to a /n
        for (int32_t skipped = 0; loop_iteration_check(
                 *text != 0 && *text <= ' ' && *text != '\n', skipped, COMMAND_LINE_TEXT_MAX
             );
             skipped++) {
            text++;
        }

        if (*text == '\n') { // a newline seperates commands in the buffer
            text++;
            break;
        }

        if (!*text) {
            return;
        }

        if (command_argument_count == 1) {
            size_t length = strlen(text);
            if (length >= sizeof(command_arguments_buffer)) {
                system_error(
                    "Cmd_TokenizeString: arguments longer than %d bytes",
                    static_cast<int32_t>(sizeof(command_arguments_buffer)) - 1
                );
            }
            memory_copy(command_arguments_buffer, text, length + 1);
            command_arguments = command_arguments_buffer;
        }

        text = token_parse(text);
        if (!text) {
            return;
        }

        if (command_argument_count < ARGUMENTS_MAX) {
            command_argument_values[command_argument_count] =
                static_cast<char *>(zone_allocate(string_length(token_buffer) + 1));
            string_copy_bounded(
                command_argument_values[command_argument_count],
                strlen(token_buffer) + 1,
                token_buffer
            );
            command_argument_count++;
        }
    }
}

/*
============
command_add
============
*/
void command_add(const char *command_name, command_identifier_t identifier) {
    assert_true(command_name != nullptr);
    assert_true(command_name[0] != 0);

    if (host_initialized) { // because hunk allocation would get stomped
        system_error("Cmd_AddCommand after host_initialized");
    }

    // fail if the command is a variable name
    if (console_variable_string(command_name)[0]) {
        console_printf("Cmd_AddCommand: %s already defined as a var\n", command_name);
        return;
    }

    // fail if the command already exists
    command_function_t *command = command_functions;
    for (int32_t iteration = 0; loop_iteration_check(command, iteration, COMMAND_FUNCTIONS_MAX);
         iteration++, command = command->next) {
        if (!string_compare(command_name, command->name)) {
            console_printf("Cmd_AddCommand: %s already defined\n", command_name);
            return;
        }
    }

    command = static_cast<command_function_t *>(hunk_allocate(sizeof(command_function_t)));
    command->name = command_name;
    command->identifier = identifier;
    command->next = command_functions;
    command_functions = command;
}

/*
============
command_exists
============
*/
bool command_exists(const char *command_name) {
    assert_true(command_name != nullptr);
    assert_true(command_name[0] != 0);

    command_function_t *command = command_functions;
    for (int32_t iteration = 0; loop_iteration_check(command, iteration, COMMAND_FUNCTIONS_MAX);
         iteration++, command = command->next) {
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
const char *command_complete(char *partial) {
    assert_true(command_functions != nullptr);
    assert_true(partial != nullptr);

    int32_t length = string_length(partial);

    if (!length) {
        return NULL;
    }

    // check for exact match
    command_function_t *command = command_functions;
    for (int32_t iteration = 0; loop_iteration_check(command, iteration, COMMAND_FUNCTIONS_MAX);
         iteration++, command = command->next) {
        if (!strcmp(partial, command->name)) {
            return command->name;
        }
    }
    command_alias_t *first = command_alias;
    for (int32_t iteration = 0; loop_iteration_check(first, iteration, ALIASES_MAX);
         iteration++, first = first->next) {
        if (!strcmp(partial, first->name)) {
            return first->name;
        }
    }

    // check for partial match
    command = command_functions;
    for (int32_t iteration = 0; loop_iteration_check(command, iteration, COMMAND_FUNCTIONS_MAX);
         iteration++, command = command->next) {
        if (!strncmp(partial, command->name, static_cast<size_t>(length))) {
            return command->name;
        }
    }
    first = command_alias;
    for (int32_t iteration = 0; loop_iteration_check(first, iteration, ALIASES_MAX);
         iteration++, first = first->next) {
        if (!strncmp(partial, first->name, static_cast<size_t>(length))) {
            return first->name;
        }
    }

    return NULL;
}

/*
============
command_dispatch

Runs the handler of a registered console command. The server binary only
registers its own and the shared commands; the client binary registers the
rest.
============
*/
static void command_dispatch(command_identifier_t identifier) {
    assert_true(command_functions != nullptr);
    assert_true(command_argument_count >= 0 && command_argument_count <= ARGUMENTS_MAX);
    switch (identifier) {
        case COMMAND_STUFF_COMMANDS_COMMAND:
            command_stuff_commands_command();
            break;
        case COMMAND_EXEC_COMMAND:
            command_exec_command();
            break;
        case COMMAND_ECHO_COMMAND:
            command_echo_command();
            break;
        case COMMAND_ALIAS_COMMAND:
            command_alias_command();
            break;
        case COMMAND_WAIT_COMMAND:
            command_wait_command();
            break;
        case COMMAND_PATH_PRINT_COMMAND:
            path_print_command();
            break;
        case COMMAND_CACHE_FLUSH:
            cache_flush();
            break;
        default:
            command_dispatch_program(identifier);
            break;
    }
}

/*
============
command_string_execute

A complete command line has been parsed, so try to execute it
FIXME: lookupnoadd the token to speed search?
============
*/
void command_string_execute(const char *text) {
    assert_true(text != nullptr);

    command_string_tokenize(text);

    // execute the command line
    if (!command_argument_count_get()) {
        return; // no tokens
    }
    assert_true(command_argument_values[0] != nullptr);

    // check functions
    command_function_t *command = command_functions;
    for (int32_t iteration = 0; loop_iteration_check(command, iteration, COMMAND_FUNCTIONS_MAX);
         iteration++, command = command->next) {
        if (!string_compare_case_insensitive(command_argument_values[0], command->name)) {
            if (command->identifier == COMMAND_FORWARD) {
                command_forward_to_server();
            } else {
                command_dispatch(command->identifier);
            }
            return;
        }
    }

    // check alias
    command_alias_t *first = command_alias;
    for (int32_t iteration = 0; loop_iteration_check(first, iteration, ALIASES_MAX);
         iteration++, first = first->next) {
        if (!string_compare_case_insensitive(command_argument_values[0], first->name)) {
            command_buffer_text_insert(first->value);
            return;
        }
    }

    // check console_variables
    if (!console_variable_command_execute() &&
        (static_cast<bool>(client_warn_command.value) || static_cast<bool>(developer.value))) {
        console_printf("Unknown command \"%s\"\n", command_argument_get(0));
    }
}

/*
================
command_argument_find

Returns the position (1 to argc-1) in the command's argument list
where the given parameter apears, or 0 if not present
================
*/
int32_t command_argument_find(char *parameter) {
    assert_true(command_argument_values[0] != nullptr || command_argument_count == 0);
    assert_true(command_argument_count >= 0 && command_argument_count <= ARGUMENTS_MAX);

    if (!parameter) {
        system_error("Cmd_CheckParm: NULL");
    }

    for (int32_t i = 1; i < loop_bound_check(command_argument_count_get(), ARGUMENTS_MAX); i++) {
        if (!string_compare_case_insensitive(parameter, command_argument_get(i))) {
            return i;
        }
    }

    return 0;
}

/*
============
command_initialize
============
*/
void command_initialize(void) {
    assert_true(!host_initialized);
    //
    // register our commands
    //
    command_add("stuffcmds", COMMAND_STUFF_COMMANDS_COMMAND);
    command_add("exec", COMMAND_EXEC_COMMAND);
    command_add("echo", COMMAND_ECHO_COMMAND);
    command_add("alias", COMMAND_ALIAS_COMMAND);
    command_add("wait", COMMAND_WAIT_COMMAND);
    assert_true(command_functions != nullptr);
    command_program_initialize();
}
