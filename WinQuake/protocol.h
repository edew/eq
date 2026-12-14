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
// protocol.h -- communications protocols

#ifndef PROTOCOL_H
#define PROTOCOL_H

constexpr int32_t PROTOCOL_VERSION = 15;

// if the high bit of the servercmd is set, the low bits are fast update flags:
constexpr int32_t ENTITY_UPDATE_MORE_BITS = (1 << 0);
constexpr int32_t ENTITY_UPDATE_ORIGIN_1 = (1 << 1);
constexpr int32_t ENTITY_UPDATE_ORIGIN_2 = (1 << 2);
constexpr int32_t ENTITY_UPDATE_ORIGIN_3 = (1 << 3);
constexpr int32_t ENTITY_UPDATE_ANGLE_2 = (1 << 4);
constexpr int32_t ENTITY_UPDATE_NO_INTERPOLATION = (1 << 5); // don't interpolate movement
constexpr int32_t ENTITY_UPDATE_FRAME = (1 << 6);
constexpr int32_t ENTITY_UPDATE_SIGNAL = (1 << 7); // just differentiates from other updates

// SERVER_TO_CLIENT_UPDATE can pass all of the fast update bits, plus more
constexpr int32_t ENTITY_UPDATE_ANGLE_1 = (1 << 8);
constexpr int32_t ENTITY_UPDATE_ANGLE_3 = (1 << 9);
constexpr int32_t ENTITY_UPDATE_MODEL = (1 << 10);
constexpr int32_t ENTITY_UPDATE_COLOR_MAP = (1 << 11);
constexpr int32_t ENTITY_UPDATE_SKIN = (1 << 12);
constexpr int32_t ENTITY_UPDATE_EFFECTS = (1 << 13);
constexpr int32_t ENTITY_UPDATE_LONG_ENTITY = (1 << 14);

constexpr int32_t CLIENT_DATA_VIEW_HEIGHT = (1 << 0);
constexpr int32_t CLIENT_DATA_IDEAL_PITCH = (1 << 1);
constexpr int32_t CLIENT_DATA_PUNCH_1 = (1 << 2);
constexpr int32_t CLIENT_DATA_PUNCH_2 = (1 << 3);
constexpr int32_t CLIENT_DATA_PUNCH_3 = (1 << 4);
constexpr int32_t CLIENT_DATA_VELOCITY_1 = (1 << 5);
constexpr int32_t CLIENT_DATA_VELOCITY_2 = (1 << 6);
constexpr int32_t CLIENT_DATA_VELOCITY_3 = (1 << 7);
//define	SU_AIMENT		(1<<8)  AVAILABLE BIT
constexpr int32_t CLIENT_DATA_ITEMS = (1 << 9);
constexpr int32_t CLIENT_DATA_ON_GROUND = (1 << 10); // no data follows, the bit is it
constexpr int32_t CLIENT_DATA_IN_WATER = (1 << 11);  // no data follows, the bit is it
constexpr int32_t CLIENT_DATA_WEAPON_FRAME = (1 << 12);
constexpr int32_t CLIENT_DATA_ARMOR = (1 << 13);
constexpr int32_t CLIENT_DATA_WEAPON = (1 << 14);

// a sound with no channel is a local only sound
constexpr int32_t SOUND_VOLUME = (1 << 0);      // a byte
constexpr int32_t SOUND_ATTENUATION = (1 << 1); // a byte
constexpr int32_t SOUND_LOOPING = (1 << 2);     // a long

// defaults for clientinfo messages
constexpr int32_t DEFAULT_VIEW_HEIGHT = 22;

// game types sent by serverinfo
// these determine which intermission screen plays
constexpr int32_t GAME_COOPERATIVE = 0;
constexpr int32_t GAME_DEATHMATCH = 1;

//==================
// note that there are some defs.qc that mirror to these numbers
// also related to server_connectionless_strings[] in client_parse
//==================

//
// server to client
//
constexpr int32_t SERVER_TO_CLIENT_BAD = 0;
constexpr int32_t SERVER_TO_CLIENT_NO_OPERATION = 1;
constexpr int32_t SERVER_TO_CLIENT_DISCONNECT = 2;
constexpr int32_t SERVER_TO_CLIENT_UPDATE_STAT = 3; // [byte] [long]
constexpr int32_t SERVER_TO_CLIENT_VERSION = 4;     // [long] server version
constexpr int32_t SERVER_TO_CLIENT_SET_VIEW = 5;    // [short] entity number
constexpr int32_t SERVER_TO_CLIENT_SOUND = 6;       // <see code>
constexpr int32_t SERVER_TO_CLIENT_TIME = 7;        // [float] server time
constexpr int32_t SERVER_TO_CLIENT_PRINT = 8;       // [string] null terminated string
// [string] stuffed into client's console buffer; the string should be newline terminated
constexpr int32_t SERVER_TO_CLIENT_STUFF_TEXT = 9;
constexpr int32_t SERVER_TO_CLIENT_SET_ANGLE =
    10; // [angle3] set the view angle to this absolute value

// [long] version, [string] signon string, [string]..[0] model cache,
// [string]...[0] sounds cache
constexpr int32_t SERVER_TO_CLIENT_SERVER_INFO = 11;
constexpr int32_t SERVER_TO_CLIENT_LIGHT_STYLE = 12;   // [byte] [string]
constexpr int32_t SERVER_TO_CLIENT_UPDATE_NAME = 13;   // [byte] [string]
constexpr int32_t SERVER_TO_CLIENT_UPDATE_FRAGS = 14;  // [byte] [short]
constexpr int32_t SERVER_TO_CLIENT_CLIENT_DATA = 15;   // <shortbits + data>
constexpr int32_t SERVER_TO_CLIENT_STOP_SOUND = 16;    // <see code>
constexpr int32_t SERVER_TO_CLIENT_UPDATE_COLORS = 17; // [byte] [byte]
constexpr int32_t SERVER_TO_CLIENT_PARTICLE = 18;      // [vec3] <variable>
constexpr int32_t SERVER_TO_CLIENT_DAMAGE = 19;

constexpr int32_t SERVER_TO_CLIENT_SPAWN_STATIC = 20;
//	SERVER_TO_CLIENT_SPAWN_BINARY		21
constexpr int32_t SERVER_TO_CLIENT_SPAWN_BASELINE = 22;

constexpr int32_t SERVER_TO_CLIENT_TEMPORARY_ENTITY = 23;

constexpr int32_t SERVER_TO_CLIENT_SET_PAUSE = 24;     // [byte] on / off
constexpr int32_t SERVER_TO_CLIENT_SIGNON_NUMBER = 25; // [byte]  used for the signon sequence

constexpr int32_t SERVER_TO_CLIENT_CENTER_PRINT = 26; // [string] to put in center of the screen

constexpr int32_t SERVER_TO_CLIENT_KILLED_MONSTER = 27;
constexpr int32_t SERVER_TO_CLIENT_FOUND_SECRET = 28;

constexpr int32_t SERVER_TO_CLIENT_SPAWN_STATIC_SOUND =
    29; // [coord3] [byte] samp [byte] vol [byte] aten

constexpr int32_t SERVER_TO_CLIENT_INTERMISSION = 30; // [string] music
constexpr int32_t SERVER_TO_CLIENT_FINALE = 31;       // [string] music [string] text

constexpr int32_t SERVER_TO_CLIENT_CD_TRACK = 32; // [byte] track [byte] looptrack
constexpr int32_t SERVER_TO_CLIENT_SELL_SCREEN = 33;

constexpr int32_t SERVER_TO_CLIENT_CUTSCENE = 34;

//
// client to server
//
constexpr int32_t CLIENT_TO_SERVER_BAD = 0;
constexpr int32_t CLIENT_TO_SERVER_NO_OPERATION = 1;
constexpr int32_t CLIENT_TO_SERVER_DISCONNECT = 2;
constexpr int32_t CLIENT_TO_SERVER_MOVE = 3;           // [user_command_t]
constexpr int32_t CLIENT_TO_SERVER_STRING_COMMAND = 4; // [string] message

//
// temp entity events
//
constexpr int32_t TEMPORARY_ENTITY_SPIKE = 0;
constexpr int32_t TEMPORARY_ENTITY_SUPER_SPIKE = 1;
constexpr int32_t TEMPORARY_ENTITY_GUNSHOT = 2;
constexpr int32_t TEMPORARY_ENTITY_EXPLOSION = 3;
constexpr int32_t TEMPORARY_ENTITY_TAR_EXPLOSION = 4;
constexpr int32_t TEMPORARY_ENTITY_LIGHTNING_1 = 5;
constexpr int32_t TEMPORARY_ENTITY_LIGHTNING_2 = 6;
constexpr int32_t TEMPORARY_ENTITY_WIZARD_SPIKE = 7;
constexpr int32_t TEMPORARY_ENTITY_KNIGHT_SPIKE = 8;
constexpr int32_t TEMPORARY_ENTITY_LIGHTNING_3 = 9;
constexpr int32_t TEMPORARY_ENTITY_LAVA_SPLASH = 10;
constexpr int32_t TEMPORARY_ENTITY_TELEPORT = 11;
constexpr int32_t TEMPORARY_ENTITY_EXPLOSION_2 = 12;

// PGM 01/21/97
constexpr int32_t TEMPORARY_ENTITY_BEAM = 13;
// PGM 01/21/97

#endif
