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

#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"

// the variables are static objects registered at startup
constexpr int32_t CONSOLE_VARIABLES_MAX = 1024;

console_variable_t *console_variable_variables;
static const char *console_variable_null_string = "";

/*
============
console_variable_find
============
*/
console_variable_t *console_variable_find(const char *variable_name) {
    assert_true(variable_name != nullptr);

    console_variable_t *variable = console_variable_variables;
    for (int32_t iteration = 0; loop_iteration_check(variable, iteration, CONSOLE_VARIABLES_MAX);
         iteration++, variable = variable->next) {
        assert_true(variable->name != nullptr);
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
float console_variable_value(const char *variable_name) {
    assert_true(variable_name != nullptr);

    console_variable_t *variable = console_variable_find(variable_name);
    if (!variable) {
        return 0;
    }
    assert_true(variable->string != nullptr);
    return string_to_float(variable->string);
}

/*
============
console_variable_string
============
*/
const char *console_variable_string(const char *variable_name) {
    assert_true(variable_name != nullptr);

    console_variable_t *variable = console_variable_find(variable_name);
    if (!variable) {
        return console_variable_null_string;
    }
    assert_true(variable->string != nullptr);
    return variable->string;
}

/*
============
console_variable_complete
============
*/
const char *console_variable_complete(char *partial) {
    assert_true(console_variable_variables != nullptr);
    assert_true(partial != nullptr);

    int32_t length = string_length(partial);

    if (!length) {
        return NULL;
    }

    // check exact match
    console_variable_t *console_variable = console_variable_variables;
    for (int32_t iteration = 0;
         loop_iteration_check(console_variable, iteration, CONSOLE_VARIABLES_MAX);
         iteration++, console_variable = console_variable->next) {
        if (!strcmp(partial, console_variable->name)) {
            return console_variable->name;
        }
    }

    // check partial match
    console_variable = console_variable_variables;
    for (int32_t iteration = 0;
         loop_iteration_check(console_variable, iteration, CONSOLE_VARIABLES_MAX);
         iteration++, console_variable = console_variable->next) {
        if (!string_compare_limit(partial, console_variable->name, length)) {
            return console_variable->name;
        }
    }

    return NULL;
}

int32_t console_variable_integer(float value) {
    // outside the int range the cast is undefined; never integral here
    if (value <= -2147483648.0F || value >= 2147483648.0F) {
        return CONSOLE_VARIABLE_NOT_INTEGER;
    }
    const int32_t i = static_cast<int32_t>(value);
    return float_is_exactly(static_cast<float>(i), value) ? i : CONSOLE_VARIABLE_NOT_INTEGER;
}

void console_variable_float_set(console_variable_t *variable, float value) {
    assert_true(variable != nullptr);
    assert_true(variable->name != nullptr);
    variable->value = value;
    variable->integer = console_variable_integer(value);
    assert_true(
        variable->integer == CONSOLE_VARIABLE_NOT_INTEGER ||
        float_is_exactly(static_cast<float>(variable->integer), value)
    );
}

/*
============
console_variable_set
============
*/
void console_variable_set(const char *variable_name, const char *value) {
    assert_true(variable_name != nullptr);
    assert_true(value != nullptr);

    console_variable_t *variable = console_variable_find(variable_name);
    if (!variable) { // there is an error in C code if this happens
        console_printf("Cvar_Set: variable %s not found\n", variable_name);
        return;
    }

    if (variable->info) {
        console_variable_info_changed(variable_name, value);
    }

    zone_free(variable->string); // free the old value string

    char *copy = static_cast<char *>(zone_allocate(string_length(value) + 1));
    string_copy_bounded(copy, strlen(value) + 1, value);
    assert_true(copy != nullptr);
    variable->string = copy;
    console_variable_float_set(variable, string_to_float(variable->string));
}

/*
============
console_variable_value_set
============
*/
void console_variable_value_set(const char *variable_name, float value) {
    assert_true(variable_name[0] != 0);
    assert_true(variable_name != nullptr);
    char value_text[32];

    string_format(value_text, "%f", static_cast<double>(value));
    console_variable_set(variable_name, value_text);
}

/*
============
console_variable_register

Adds a freestanding variable to the variable list.
============
*/
void console_variable_register(console_variable_t *variable) {
    assert_true(variable != nullptr && variable->name != nullptr);
    assert_true(variable->string != nullptr);
    assert_true(strlen(variable->string) < 512);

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

    // link the variable in
    variable->next = console_variable_variables;
    console_variable_variables = variable;

    // copy the value off, because future sets will zone_free it
    char value[512];
    string_copy(value, variable->string);
    variable->string = static_cast<char *>(zone_allocate(1));

    // set it through the function to be consistant
    console_variable_set(variable->name, value);
}

/*
============
console_variable_command_execute

Handles variable inspection and changing from the console
============
*/
bool console_variable_command_execute(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(0) != nullptr);

    // check variables
    console_variable_t *vector = console_variable_find(command_argument_get(0));
    if (!vector) {
        return false;
    }

    // perform a variable print or set
    if (command_argument_count_get() == 1) {
        console_printf("\"%s\" is \"%s\"\n", vector->name, vector->string);
        return true;
    }

    console_variable_set(vector->name, command_argument_get(1));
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
    assert_true(console_variable_variables != nullptr);
    assert_true(file != nullptr);

    console_variable_t *variable = console_variable_variables;
    for (int32_t iteration = 0; loop_iteration_check(variable, iteration, CONSOLE_VARIABLES_MAX);
         iteration++, variable = variable->next) {
        if (variable->archive) {
            file_print(file, "%s \"%s\"\n", variable->name, variable->string);
        }
    }
}
