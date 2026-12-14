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

#ifndef COMMAND_H
#define COMMAND_H

// command.h -- Command buffer and command execution

//===========================================================================

/*

Any number of commands can be added in a frame, from several different sources.
Most commands come from either keybindings or console line input, but remote
servers can also send across commands and entire text files can be execed.

The + command line options are also added to the command buffer.

The game starts with a command_buffer_text_add ("exec quake.rc\n"); command_buffer_execute ();

*/

constexpr int32_t ARGUMENTS_MAX = 80; // tokens in one command line

void command_buffer_initialize(void);
// allocates an initial text buffer that will grow as needed

void command_buffer_text_add(const char *text);
// as new commands are generated from the console or keybindings,
// the text is added to the end of the command buffer.

void command_buffer_text_insert(const char *text);
// when a command wants to issue other commands immediately, the text is
// inserted at the beginning of the buffer, before any remaining unexecuted
// commands.

void command_buffer_execute(void);
// Pulls off \n terminated lines of text from the command buffer and sends
// them through command_string_execute.  Stops when the buffer is empty.
// Normally called once per frame, but may be explicitly invoked.
// Do not call inside a command function!

//===========================================================================

/*

Command execution takes a null terminated string, breaks it into tokens,
then searches for a command or variable that matches the first token.

*/

#include "command_identifiers.h"

void command_initialize(void);

void command_add(const char *command_name, command_identifier_t identifier);
// called by the init functions of other parts of the program to
// register commands and functions to call for them.
// The cmd_name is referenced later, so it should not be in temp memory
// if function is NULL, the command will be forwarded to the server
// as a CLIENT_TO_SERVER_STRING_COMMAND instead of executed locally

[[nodiscard]] bool command_exists(const char *command_name);
// used by the console_variable code to check for console_variable / command name overlap

[[nodiscard]] const char *command_complete(char *partial);
// attempts to match a partial command for automatic command line completion
// returns NULL if nothing fits

[[nodiscard]] int32_t command_argument_count_get(void);
[[nodiscard]] char *command_argument_get(int32_t argument);
[[nodiscard]] char *command_arguments_get(void);
// The functions that execute commands get their parameters with these
// functions. command_argument_get () will return an empty string, not a NULL
// if arg > argc, so string operations are allways safe.

[[nodiscard]] int32_t command_argument_find(char *parameter);
// Returns the position (1 to argc-1) in the command's argument list
// where the given parameter apears, or 0 if not present

void command_string_tokenize(const char *text);
// Takes a null terminated string.  Does not need to be /n terminated.
// breaks the string up into arg tokens.

void command_string_execute(const char *text);
// Parses a single line of text into arguments and tries to execute it
// as if it was typed at the console

void command_forward_to_server(void);
// adds the current command line as a CLIENT_TO_SERVER_STRING_COMMAND to the client message.
// things like godmode, noclip, etc, are commands directed to the server,
// so when they are typed in at the console, they will need to be forwarded.

[[nodiscard]] char *string_duplicate(char *input);
extern sized_buffer_t command_text;

// Where glqwcl and qwsv differ, command.cpp calls these. command_client.cpp
// defines them for glqwcl and command_server.cpp for qwsv; the Makefile links
// one into each program.

// Runs the handler of a command that only this program registers.
void command_dispatch_program(command_identifier_t identifier);
// Registers the commands that only this program has.
void command_program_initialize(void);

extern console_variable_t client_warn_command; // cl_warncmd

#endif // COMMAND_H
