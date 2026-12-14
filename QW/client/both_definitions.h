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

#ifndef BOTH_DEFINITIONS_H
#define BOTH_DEFINITIONS_H

#include "assertion.h"
#include "libc_checked.h"

// defs common to client and server

constexpr double GL_QUAKE_VERSION = 1.00;
constexpr double VERSION = 2.40;
constexpr double LINUX_VERSION = 0.98;

// !!! if this is changed, it must be changed in d_ifacea.h too !!!
constexpr int32_t CACHE_SIZE = 32; // used to align key data structures

constexpr int32_t MEMORY_MIN = 0x550000;

// up / down
constexpr int32_t ANGLE_PITCH = 0;

// left / right
constexpr int32_t ANGLE_YAW = 1;

// fall over
constexpr int32_t ANGLE_ROLL = 2;

constexpr int32_t SCOREBOARD_MAX = 16; // max numbers of players

constexpr int32_t SOUND_CHANNELS = 8;

constexpr int32_t QUAKE_PATH_MAX = 64;             // max length of a quake game pathname
constexpr int32_t OPERATING_SYSTEM_PATH_MAX = 128; // max length of a filesystem pathname

constexpr double ON_EPSILON = 0.1; // point on plane side epsilon

constexpr int32_t MESSAGE_LENGTH_MAX = 1450; // max length of a reliable message
constexpr int32_t DATAGRAM_MAX = 1450;       // max length of unreliable message

//
// per-level limits
//
constexpr int32_t EDICTS_MAX = 768; // FIXME: ouch! ouch! ouch!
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
//define	STAT_FRAGS			1
constexpr int32_t STATISTIC_WEAPON = 2;
constexpr int32_t STATISTIC_AMMO = 3;
constexpr int32_t STATISTIC_ARMOR = 4;
//define	STAT_WEAPONFRAME	5
constexpr int32_t STATISTIC_SHELLS = 6;
constexpr int32_t STATISTIC_NAILS = 7;
constexpr int32_t STATISTIC_ROCKETS = 8;
constexpr int32_t STATISTIC_CELLS = 9;
constexpr int32_t STATISTIC_ACTIVE_WEAPON = 10;
constexpr int32_t STATISTIC_TOTAL_SECRETS = 11;
constexpr int32_t STATISTIC_TOTAL_MONSTERS = 12;
constexpr int32_t STATISTIC_SECRETS = 13;  // bumped on client side by SERVER_TO_CLIENT_FOUND_SECRET
constexpr int32_t STATISTIC_MONSTERS = 14; // bumped by SERVER_TO_CLIENT_KILLED_MONSTER
constexpr int32_t STAT_ITEMS = 15;
//define	STAT_VIEWHEIGHT		16

//
// item flags
//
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

//
// print flags
//
constexpr int32_t PRINT_LOW = 0;    // pickup messages
constexpr int32_t PRINT_MEDIUM = 1; // death messages
constexpr int32_t PRINT_HIGH = 2;   // critical messages
constexpr int32_t PRINT_CHAT = 3;   // chat messages

#endif // BOTH_DEFINITIONS_H
