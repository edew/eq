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
// quakeworld_shared_definitions.h -- primary header for the source files that
// both qwsv and glqwcl compile. It declares only what both programs have. The
// parts of those files that differ live in separate client and server files
// (for example network_channel_client.cpp and network_channel_server.cpp), one
// of which the Makefile links into each program.

#ifndef QUAKEWORLD_SHARED_DEFINITIONS_H
#define QUAKEWORLD_SHARED_DEFINITIONS_H

#include <math.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>

#include "both_definitions.h"

#include "common.h"
#include "bsp_file.h"
#include "system.h"
#include "zone.h"
#include "math_library.h"
#include "model_shared.h"
#include "console_variable.h"
#include "network.h"
#include "protocol.h"
#include "command.h"
#include "crc.h"
#include "player_move.h"

// the host system specifies the base of the directory tree, the
// command line parms passed to the program, and the amount of memory
// available for the program to use

typedef struct {
    const char *base_directory;
    const char *cache_directory; // for development over ISDN lines
    int32_t argument_count;
    void *memory_base;
    int32_t memory_size;
} quake_parameters_t;

extern quake_parameters_t host_parameters;

extern console_variable_t system_no_standard_output;
extern console_variable_t developer;

extern bool host_initialized; // true if into command execution
extern double host_frame_time;
extern double real_time; // not bounded in any way, changed at
                         // start of every frame, never reset

__attribute__((format(printf, 1, 2))) void console_printf(const char *format, ...);
__attribute__((format(printf, 1, 2))) void console_debug_printf(const char *format, ...);

#endif // QUAKEWORLD_SHARED_DEFINITIONS_H
