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
// quake_definitions.h -- primary header for client

//#define	GLTEST			// experimental stuff

#ifndef QUAKE_DEFINITIONS_H
#define QUAKE_DEFINITIONS_H

constexpr double VERSION = 1.09;
constexpr double GL_QUAKE_VERSION = 1.00;
constexpr double LINUX_VERSION = 1.30;
constexpr double X11_VERSION = 1.10;

//define	PARANOID			// speed sapping error checking

#define GAME_NAME "id1"

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

constexpr int32_t CACHE_SIZE = 32; // used to align key data structures

constexpr int32_t MEMORY_MIN = 0x550000;
constexpr int32_t MIN_MEMORY_LEVEL_PAK = (MEMORY_MIN + 0x100000);

constexpr int32_t COMMAND_LINE_ARGUMENT_VALUES_MAX = 50;

// up / down
constexpr int32_t ANGLE_PITCH = 0;

// left / right
constexpr int32_t ANGLE_YAW = 1;

// fall over
constexpr int32_t ANGLE_ROLL = 2;

constexpr int32_t QUAKE_PATH_MAX = 64;             // max length of a quake game pathname
constexpr int32_t OPERATING_SYSTEM_PATH_MAX = 128; // max length of a filesystem pathname

constexpr double ON_EPSILON = 0.1; // point on plane side epsilon

constexpr int32_t MESSAGE_LENGTH_MAX = 8000; // max length of a reliable message
constexpr int32_t DATAGRAM_MAX = 1024;       // max length of unreliable message

//
// per-level limits
//
constexpr int32_t EDICTS_MAX = 600; // FIXME: ouch! ouch! ouch!
constexpr int32_t LIGHT_STYLES_MAX = 64;
constexpr int32_t MODELS_MAX = 256; // these are sent over the net as bytes
constexpr int32_t SOUNDS_MAX = 256; // so they cannot be blindly increased

constexpr int32_t SAVE_GAME_COMMENT_LENGTH = 39;

constexpr int32_t STYLE_STRING_MAX = 64;

//
// stats are integers communicated to the client by the server
//
constexpr int32_t CLIENT_STATS_MAX = 32;
constexpr int32_t STATISTIC_HEALTH = 0;
constexpr int32_t STATISTIC_FRAGS = 1;
constexpr int32_t STATISTIC_WEAPON = 2;
constexpr int32_t STATISTIC_AMMO = 3;
constexpr int32_t STATISTIC_ARMOR = 4;
constexpr int32_t STATISTIC_WEAPON_FRAME = 5;
constexpr int32_t STATISTIC_SHELLS = 6;
constexpr int32_t STATISTIC_NAILS = 7;
constexpr int32_t STATISTIC_ROCKETS = 8;
constexpr int32_t STATISTIC_CELLS = 9;
constexpr int32_t STATISTIC_ACTIVE_WEAPON = 10;
constexpr int32_t STATISTIC_TOTAL_SECRETS = 11;
constexpr int32_t STATISTIC_TOTAL_MONSTERS = 12;
constexpr int32_t STATISTIC_SECRETS = 13;  // bumped on client side by SERVER_TO_CLIENT_FOUND_SECRET
constexpr int32_t STATISTIC_MONSTERS = 14; // bumped by SERVER_TO_CLIENT_KILLED_MONSTER

// stock defines

constexpr int32_t ITEM_SHOTGUN = 1;
constexpr int32_t ITEM_SUPER_SHOTGUN = 2;
constexpr int32_t ITEM_NAIL_GUN = 4;
constexpr int32_t ITEM_SUPER_NAIL_GUN = 8;
constexpr int32_t ITEM_GRENADE_LAUNCHER = 16;
constexpr int32_t ITEM_ROCKET_LAUNCHER = 32;
constexpr int32_t ITEM_LIGHTNING = 64;
constexpr int32_t ITEM_SUPER_LIGHTNING = 128;
constexpr int32_t ITEM_SHELLS = 256;
constexpr int32_t ITEM_NAILS = 512;
constexpr int32_t ITEM_ROCKETS = 1024;
constexpr int32_t ITEM_CELLS = 2048;
constexpr int32_t ITEM_AXE = 4096;
constexpr int32_t ITEM_ARMOR_1 = 8192;
constexpr int32_t ITEM_ARMOR_2 = 16384;
constexpr int32_t ITEM_ARMOR_3 = 32768;
constexpr int32_t ITEM_SUPER_HEALTH = 65536;
constexpr int32_t ITEM_KEY_1 = 131072;
constexpr int32_t ITEM_KEY_2 = 262144;
constexpr int32_t ITEM_INVISIBILITY = 524288;
constexpr int32_t ITEM_INVULNERABILITY = 1048576;
constexpr int32_t ITEM_SUIT = 2097152;
constexpr int32_t ITEM_QUAD = 4194304;
constexpr int32_t ITEM_SIGIL_1 = (1 << 28);
constexpr int32_t ITEM_SIGIL_2 = (1 << 29);
constexpr int32_t ITEM_SIGIL_3 = (1 << 30);
constexpr int32_t ITEM_SIGIL_4 = (1 << 31);

//===========================================
//rogue changed and added defines

constexpr int32_t ROGUE_ITEM_SHELLS = 128;
constexpr int32_t ROGUE_ITEM_NAILS = 256;
constexpr int32_t ROGUE_ITEM_ROCKETS = 512;
constexpr int32_t ROGUE_ITEM_CELLS = 1024;
constexpr int32_t ROGUE_ITEM_AXE = 2048;
constexpr int32_t ROGUE_ITEM_LAVA_NAIL_GUN = 4096;
constexpr int32_t ROGUE_ITEM_LAVA_SUPER_NAIL_GUN = 8192;
constexpr int32_t ROGUE_ITEM_MULTI_GRENADE = 16384;
constexpr int32_t ROGUE_ITEM_MULTI_ROCKET = 32768;
constexpr int32_t ROGUE_ITEM_PLASMA_GUN = 65536;
constexpr int32_t ROGUE_ITEM_ARMOR_1 = 8388608;
constexpr int32_t ROGUE_ITEM_ARMOR_2 = 16777216;
constexpr int32_t ROGUE_ITEM_ARMOR_3 = 33554432;
constexpr int32_t ROGUE_ITEM_LAVA_NAILS = 67108864;
constexpr int32_t ROGUE_ITEM_PLASMA_AMMO = 134217728;
constexpr int32_t ROGUE_ITEM_MULTI_ROCKETS = 268435456;
constexpr int32_t ROGUE_ITEM_SHIELD = 536870912;
constexpr int32_t ROGUE_ITEM_ANTI_GRAVITY = 1073741824;
constexpr uint32_t ROGUE_ITEM_SUPER_HEALTH = 2147483648U;

//MED 01/04/97 added hipnotic defines
//===========================================
//hipnotic added defines
constexpr int32_t HIPNOTIC_ITEM_PROXIMITY_GUN_BIT = 16;
constexpr int32_t HIPNOTIC_ITEM_MJOLNIR_BIT = 7;
constexpr int32_t HIPNOTIC_ITEM_LASER_CANNON_BIT = 23;
constexpr int32_t HIPNOTIC_ITEM_PROXIMITY_GUN = (1 << HIPNOTIC_ITEM_PROXIMITY_GUN_BIT);
constexpr int32_t HIPNOTIC_ITEM_MJOLNIR = (1 << HIPNOTIC_ITEM_MJOLNIR_BIT);
constexpr int32_t HIPNOTIC_ITEM_LASER_CANNON = (1 << HIPNOTIC_ITEM_LASER_CANNON_BIT);
constexpr int32_t HIPNOTIC_ITEM_WET_SUIT = (1 << (23 + 2));
constexpr int32_t HIPNOTIC_ITEM_EMPATHY_SHIELDS = (1 << (23 + 3));

//===========================================

constexpr int32_t SCOREBOARD_MAX = 16;
constexpr int32_t SCOREBOARD_NAME_MAX = 32;

constexpr int32_t SOUND_CHANNELS = 8;

// This makes anyone on id's net privileged
// Use for multiplayer testing only - VERY dangerous!!!
// #define IDGODS

#include "common.h"
#include "bsp_file.h"
#include "video.h"
#include "system.h"
#include "loop_bound.h"
#include "assertion.h"
#include "zone.h"
#include "math_library.h"

typedef struct {
    vector_3_t origin;
    vector_3_t angles;
    int32_t model_index;
    int32_t frame;
    int32_t color_map;
    int32_t skin;
    int32_t effects;
} entity_state_t;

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
#include "progs.h"
#include "server.h"

#include "gl_model.h"

#include "input.h"
#include "world.h"
#include "keys.h"
#include "console.h"
#include "view.h"
#include "menu.h"
#include "crc.h"
#include "cd_audio.h"

#include "gl_quake.h"

//=============================================================================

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

//=============================================================================

extern bool noclip_angle_hack;

//
// host
//
extern quake_parameters_t host_parameters;

extern console_variable_t system_tick_rate;
extern console_variable_t system_no_standard_output;
extern console_variable_t developer;

extern bool host_initialized; // true if into command execution
extern double host_frame_time;
extern uint8_t *host_base_palette;
extern uint8_t *host_color_map;
extern int32_t host_frame_count; // incremented every frame, never reset
extern double real_time;         // not bounded in any way, changed at
                                 // start of every frame, never reset

void host_memory_clear(void);
void host_server_frame(void);
void host_commands_initialize(void);
void host_initialize(quake_parameters_t *parameters);
void host_shutdown(void);

// A recoverable engine error. host_error_raise and host_game_end do their cleanup,
// record the message, set pending and RETURN. Every caller on a path that can
// reach them checks pending right after the call and returns early without
// doing any more work. host_frame_once clears it at the end of the frame.
struct host_error_state_t {
    bool pending;
    char message[1024];
};

extern host_error_state_t host_error_state;

__attribute__((format(printf, 1, 2))) void host_error_raise(const char *error, ...);
__attribute__((format(printf, 1, 2))) void host_game_end(const char *message, ...);
void host_frame(float time);
__attribute__((format(printf, 1, 2))) void host_client_commands(const char *format, ...);
void host_server_shutdown(bool crash);

extern bool message_suppress_1; // suppresses resolution and cache size console output
                                //  an fullscreen DIB focus gain/loss
extern int32_t current_skill;   // skill level for currently loaded level (in case
                                //  the user changes the cvar while the level is
                                //  running, this reflects the level actually in use)

extern bool is_dedicated;

extern int32_t minimum_memory;

//
// chase
//
extern console_variable_t chase_active;

void chase_initialize(void);
void chase_reset(void);
void chase_update(void);

extern console_variable_t pausable;

#endif
