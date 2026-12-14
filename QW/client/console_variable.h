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
#ifndef CONSOLE_VARIABLE_H
#define CONSOLE_VARIABLE_H

// console_variable.h

/*

console_variable_t variables are used to hold scalar or string variables that can be changed or displayed at the console or prog code as well as accessed directly
in C code.

it is sufficient to initialize a console_variable_t with just the first two fields, or
you can add a ,true flag for variables that you want saved to the configuration
file when the game is quit:

console_variable_t	r_draworder = {"r_draworder","1"};
console_variable_t	scr_screensize = {"screensize","1",true};

Cvars must be registered before use, or they will have a 0 value instead of the float interpretation of the string.  Generally, all console_variable_t declarations should be registered in the apropriate init function before any console commands are executed:
console_variable_register (&host_framerate);


C code usually just references a console_variable in place:
if ( r_draworder.value )

It could optionally ask for the value to be looked up for a string name:
if (console_variable_value ("r_draworder"))

Interpreted prog code can access console_variables with the console_variable(name) or
console_variable_set (name, value) internal functions:
teamplay = console_variable("teamplay");
console_variable_set ("registered", "1");

The user can access console_variables from the console in two ways:
r_draworder			prints the current value
r_draworder 0		sets the current value to 0
Cvars are restricted from having the same names as commands to keep this
interface from being ambiguous.
*/

typedef struct console_variable_t {
    const char *name;
    const char *string;
    bool archive = false; // set to true to cause it to be saved to vars.rc
    bool info = false;    // added to serverinfo or userinfo when changed
    float value = 0;
    // value as an int when it is exactly integral, else CONSOLE_VARIABLE_NOT_INTEGER;
    // lets code test `shownet.integer == 2` without comparing floats.
    int32_t integer = 0;
    struct console_variable_t *next = nullptr;
} console_variable_t;

constexpr int32_t CONSOLE_VARIABLE_NOT_INTEGER = (-2147483647 - 1);

// the integer field for a float value: the value itself when integral,
// else CONSOLE_VARIABLE_NOT_INTEGER (which no integer comparison matches, like the
// float compare it replaces)
[[nodiscard]] int32_t console_variable_integer(float value);

// the one way to store a number straight into a console_variable (not via its string)
void console_variable_float_set(console_variable_t *variable, float value);

void console_variable_register(console_variable_t *variable);
// registers a console_variable that allready has the name, string, and optionally the
// archive elements set.

void console_variable_set(const char *variable_name, const char *value);
// equivelant to "<name> <variable>" typed at the console

void console_variable_value_set(const char *variable_name, float value);
// expands value to a string and calls console_variable_set

[[nodiscard]] float console_variable_value(const char *variable_name);
// returns 0 if not defined or non numeric

[[nodiscard]] const char *console_variable_string(const char *variable_name);
// returns an empty string if not defined

[[nodiscard]] const char *console_variable_complete(char *partial);
// attempts to match a partial variable name for command line completion
// returns NULL if nothing fits

[[nodiscard]] bool console_variable_command_execute(void);
// called by command_string_execute when command_argument_get(0) doesn't match a known
// command.  Returns true if the command was a variable reference that
// was handled. (print or change)

void console_variable_write_all(FILE *file);
// Writes lines containing "set variable value" for all variables
// with the archive flag set to true.

[[nodiscard]] console_variable_t *console_variable_find(const char *variable_name);

extern console_variable_t *console_variable_variables;

// Called when a variable flagged as info changes. console_variable_client.cpp
// (glqwcl) updates the user info and tells the server; console_variable_server.cpp
// (qwsv) updates the server info and tells the clients.
void console_variable_info_changed(const char *variable_name, const char *value);

#endif // CONSOLE_VARIABLE_H
