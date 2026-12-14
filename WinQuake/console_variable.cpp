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
// console_variable.cpp -- dynamic variable tracking

#include "quake_definitions.h"

console_variable_t *console_variable_variables;
static const char *console_variable_null_string = "";

/*
============
console_variable_find
============
*/
[[nodiscard]] console_variable_t *console_variable_find(const char *variable_name) {
    assert_true(
        console_variable_variables == nullptr || console_variable_variables->name != nullptr
    );
    assert_true(variable_name != nullptr);

    console_variable_t *variable;

    variable = console_variable_variables;
    for (int32_t walked = 0;
         loop_iteration_check(variable != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, variable = variable->next) {
        if (!string_compare(variable_name, variable->name)) {
            return variable;
        }
    }

    return NULL;
}

/*
============
console_variable_value
============
*/
[[nodiscard]] float console_variable_value(const char *variable_name) {
    assert_true(variable_name != nullptr);
    assert_true(
        console_variable_variables == nullptr || console_variable_variables->name != nullptr
    );
    console_variable_t *variable;

    variable = console_variable_find(variable_name);
    if (!variable) {
        return 0;
    }
    return string_to_float(variable->string);
}

/*
============
console_variable_string
============
*/
[[nodiscard]] const char *console_variable_string(const char *variable_name) {
    assert_true(variable_name != nullptr);
    assert_true(
        console_variable_variables == nullptr || console_variable_variables->name != nullptr
    );
    console_variable_t *variable;

    variable = console_variable_find(variable_name);
    if (!variable) {
        return console_variable_null_string;
    }
    return variable->string;
}

/*
============
console_variable_complete
============
*/
[[nodiscard]] const char *console_variable_complete(char *partial) {
    assert_true(
        console_variable_variables == nullptr || console_variable_variables->name != nullptr
    );
    assert_true(partial != nullptr);

    console_variable_t *console_variable;
    int32_t length;

    length = string_length(partial);

    if (!length) {
        return NULL;
    }

    // check functions
    console_variable = console_variable_variables;
    for (int32_t walked = 0;
         loop_iteration_check(console_variable != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, console_variable = console_variable->next) {
        if (!string_compare_limited(partial, console_variable->name, length)) {
            return console_variable->name;
        }
    }

    return NULL;
}

[[nodiscard]] int32_t console_variable_integer(float value) {
    int32_t result = CONSOLE_VARIABLE_NOT_INTEGER;
    // outside the int range the cast is undefined; never integral here
    if (value > -2147483648.0F && value < 2147483648.0F) {
        const int32_t i = static_cast<int32_t>(value);
        if (float_is_exactly(static_cast<float>(i), value)) {
            result = i;
        }
    }
    // an integral result is exactly the value; and only in-range values are integral
    assert_true(
        result == CONSOLE_VARIABLE_NOT_INTEGER ||
        float_is_exactly(static_cast<float>(result), value)
    );
    assert_true(
        result == CONSOLE_VARIABLE_NOT_INTEGER || (value > -2147483648.0F && value < 2147483648.0F)
    );
    return result;
}

void console_variable_float_set(console_variable_t *variable, float value) {
    assert_true(variable != nullptr);
    assert_true(variable->name != nullptr);

    variable->value = value;
    variable->integer = console_variable_integer(value);
}

/*
============
console_variable_set
============
*/
void console_variable_set(const char *variable_name, const char *value) {
    assert_true(variable_name != nullptr);
    assert_true(value != nullptr);

    console_variable_t *variable;
    bool changed;

    variable = console_variable_find(variable_name);
    if (!variable) { // there is an error in C code if this happens
        console_printf("Cvar_Set: variable %s not found\n", variable_name);
        return;
    }

    changed = (string_compare(variable->string, value) != 0);

    zone_free(variable->string); // free the old value string

    char *copy = static_cast<char *>(zone_allocate(string_length(value) + 1));
    string_copy(copy, value);
    variable->string = copy;
    console_variable_float_set(variable, string_to_float(variable->string));
    if (variable->server && changed) {
        if (server.active) {
            server_broadcast_printf("\"%s\" changed to \"%s\"\n", variable->name, variable->string);
        }
    }
}

/*
============
console_variable_value_set
============
*/
void console_variable_value_set(const char *variable_name, float value) {
    assert_true(variable_name != nullptr);
    assert_true(variable_name[0] != 0);
    char value_2[32];

    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(value_2, sizeof(value_2), "%f", static_cast<double>(value));
    console_variable_set(variable_name, value_2);
}

/*
============
console_variable_register

Adds a freestanding variable to the variable list.
============
*/
void console_variable_register(console_variable_t *variable) {
    assert_true(variable != nullptr);
    assert_true(variable->name != nullptr);
    assert_true(variable->string != nullptr);
    const char *old_string;

    // first check to see if it has allready been defined
    if (console_variable_find(variable->name)) {
        console_printf("Can't register variable %s, allready defined\n", variable->name);
        return;
    }

    // check for overlap with a command
    if (command_exists(variable->name)) {
        console_printf("Cvar_RegisterVariable: %s is a command\n", variable->name);
        return;
    }

    // copy the value off, because future sets will zone_free it
    old_string = variable->string;
    char *copy = static_cast<char *>(zone_allocate(string_length(variable->string) + 1));
    string_copy(copy, old_string);
    variable->string = copy;
    console_variable_float_set(variable, string_to_float(variable->string));

    // link the variable in
    variable->next = console_variable_variables;
    console_variable_variables = variable;
}

/*
============
console_variable_command_execute

Handles variable inspection and changing from the console
============
*/
[[nodiscard]] bool console_variable_command_execute(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(0) != nullptr);
    console_variable_t *value;

    // check variables
    value = console_variable_find(command_argument_get(0));
    if (!value) {
        return false;
    }

    // perform a variable print or set
    if (command_argument_count_get() == 1) {
        console_printf("\"%s\" is \"%s\"\n", value->name, value->string);
        return true;
    }

    console_variable_set(value->name, command_argument_get(1));
    return true;
}

/*
============
console_variable_write_all

Writes lines containing "set variable value" for all variables
with the archive flag set to true.
============
*/
void console_variable_write_all(FILE *file) {
    assert_true(
        console_variable_variables == nullptr || console_variable_variables->name != nullptr
    );
    assert_true(file != nullptr);

    console_variable_t *variable;

    variable = console_variable_variables;
    for (int32_t walked = 0;
         loop_iteration_check(variable != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, variable = variable->next) {
        if (variable->archive) {
            // a failed write to the config file cannot be recovered here
            (void)fprintf(file, "%s \"%s\"\n", variable->name, variable->string);
        }
    }
}
