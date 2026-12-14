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
#ifndef QUAKE_DEFINITIONS_H
#define QUAKE_DEFINITIONS_H

// quake_definitions.h -- primary header for client

//define	PARANOID			// speed sapping error checking

#include <math.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "both_definitions.h"
#include "quakeworld_shared_definitions.h"

#include "common.h"
#include "bsp_file.h"
#include "video.h"
#include "system.h"
#include "zone.h"
#include "math_library.h"
#include "wad.h"
#include "draw.h"
#include "console_variable.h"
#include "screen.h"
#include "network.h"
#include "protocol.h"
#include "command.h"
#include "status_bar.h"
#include "sound.h"
#include "render.h"
#include "client.h"

#include "gl_model.h"

#include "input.h"
#include "keys.h"
#include "console.h"
#include "view.h"
#include "menu.h"
#include "crc.h"
#include "cd_audio.h"
#include "player_move.h"

#include "gl_quake.h"

//=============================================================================

//=============================================================================

extern bool noclip_angle_hack;

//
// host
//

extern console_variable_t system_tic_rate;

extern console_variable_t password;

extern uint8_t *host_base_palette;
extern uint8_t *host_color_map;
extern int32_t host_frame_count; // incremented every frame, never reset

void host_server_frame(void);
void host_commands_initialize(void);
void host_initialize(quake_parameters_t *parameters);
void host_shutdown(void);
[[noreturn]] __attribute__((format(printf, 1, 2))) void host_error_raise(const char *error, ...);

// A recoverable client error. host_game_end does its cleanup, records the
// message, sets pending and RETURNS. Every caller on a path that can reach it
// checks pending right after the call and returns early without doing any more
// work. host_frame clears it at the end of the frame. (host_error_raise is fatal.)
struct host_error_state_t {
    bool pending;
    char message[1024];
};

extern host_error_state_t host_error_state;

__attribute__((format(printf, 1, 2))) void host_game_end(const char *message, ...);
[[nodiscard]] bool host_simulation_time(float time);
void host_frame(float time);
void host_quit_command(void);
__attribute__((format(printf, 1, 2))) void host_client_commands(const char *format, ...);
void host_server_shutdown(bool crash);

extern bool message_suppress_1; // suppresses resolution and cache size console output
                                //  an fullscreen DIB focus gain/loss

#endif // QUAKE_DEFINITIONS_H
