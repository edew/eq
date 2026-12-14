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
#ifndef PROTOCOL_H
#define PROTOCOL_H

// protocol.h -- communications protocols

constexpr int32_t PROTOCOL_VERSION = 28;

constexpr int32_t QUAKEWORLD_CHECK_HASH = 0x5157;

//=========================================

constexpr int32_t PORT_CLIENT = 27001;
constexpr int32_t PORT_MASTER = 27000;
constexpr int32_t PORT_SERVER = 27500;

//=========================================

// out of band message id bytes

// M = master, S = server, C = client, A = any
// the second character will allways be \n if the message isn't a single
// byte long (?? not true anymore?)

constexpr char SERVER_TO_CLIENT_CHALLENGE = 'c';
constexpr char SERVER_TO_CLIENT_CONNECTION = 'j';
constexpr char ANY_TO_ANY_PING = 'k';                 // respond with an ANY_TO_ANY_ACKNOWLEDGE
constexpr char ANY_TO_ANY_ACKNOWLEDGE = 'l';          // general acknowledgement without info
constexpr char ANY_TO_ANY_NEGATIVE_ACKNOWLEDGE = 'm'; // [+ comment] general failure
constexpr char ANY_TO_ANY_ECHO = 'e';                 // for echoing
constexpr char ANY_TO_CLIENT_PRINT = 'n';             // print a message on client

constexpr char SERVER_TO_MASTER_HEARTBEAT = 'a'; // + serverinfo + userlist + fraglist
constexpr char ANY_TO_CLIENT_COMMAND = 'B';      // + command line
constexpr char SERVER_TO_MASTER_SHUTDOWN = 'C';

//==================
// note that there are some defs.qc that mirror to these numbers
// also related to server_connectionless_strings[] in cl_parse
//==================

//
// server to client
//
constexpr int32_t SERVER_TO_CLIENT_BAD = 0;
constexpr int32_t SERVER_TO_CLIENT_NO_OPERATION = 1;
constexpr int32_t SERVER_TO_CLIENT_DISCONNECT = 2;
constexpr int32_t SERVER_TO_CLIENT_UPDATE_STAT = 3; // [byte] [byte]
//define	svc_version			4	// [long] server version
constexpr int32_t SERVER_TO_CLIENT_SET_VIEW = 5; // [short] entity number
constexpr int32_t SERVER_TO_CLIENT_SOUND = 6;    // <see code>
//define	svc_time			7	// [float] server time
constexpr int32_t SERVER_TO_CLIENT_PRINT = 8; // [byte] id [string] null terminated string
constexpr int32_t SERVER_TO_CLIENT_STUFF_TEXT =
    9; // [string] stuffed into client's console buffer                           \               \ \ \ \  // the string should be \n terminated
constexpr int32_t SERVER_TO_CLIENT_SET_ANGLE =
    10; // [angle3] set the view angle to this absolute value

constexpr int32_t SERVER_COMMAND_SERVER_DATA = 11;   // [long] protocol ...
constexpr int32_t SERVER_TO_CLIENT_LIGHT_STYLE = 12; // [byte] [string]
//define	svc_updatename		13	// [byte] [string]
constexpr int32_t SERVER_TO_CLIENT_UPDATE_FRAGS = 14; // [byte] [short]
//define	svc_clientdata		15	// <shortbits + data>
constexpr int32_t SERVER_TO_CLIENT_STOP_SOUND = 16; // <see code>
//define	svc_updatecolors	17	// [byte] [byte] [byte]
//define	svc_particle		18	// [vec3] <variable>
constexpr int32_t SERVER_TO_CLIENT_DAMAGE = 19;

constexpr int32_t SERVER_TO_CLIENT_SPAWN_STATIC = 20;
//	svc_spawnbinary		21
constexpr int32_t SERVER_TO_CLIENT_SPAWN_BASELINE = 22;

constexpr int32_t SERVER_TO_CLIENT_TEMPORARY_ENTITY = 23; // variable
constexpr int32_t SERVER_TO_CLIENT_SET_PAUSE = 24;        // [byte] on / off
//	svc_signonnum		25	// [byte]  used for the signon sequence

constexpr int32_t SERVER_TO_CLIENT_CENTER_PRINT = 26; // [string] to put in center of the screen

constexpr int32_t SERVER_TO_CLIENT_KILLED_MONSTER = 27;
constexpr int32_t SERVER_TO_CLIENT_FOUND_SECRET = 28;

constexpr int32_t SERVER_TO_CLIENT_SPAWN_STATIC_SOUND =
    29; // [coord3] [byte] samp [byte] vol [byte] aten

constexpr int32_t SERVER_TO_CLIENT_INTERMISSION = 30; // [vector_3_t] origin [vector_3_t] angle
constexpr int32_t SERVER_TO_CLIENT_FINALE = 31;       // [string] text

constexpr int32_t SERVER_TO_CLIENT_CD_TRACK = 32; // [byte] track
constexpr int32_t SERVER_TO_CLIENT_SELL_SCREEN = 33;

constexpr int32_t SERVER_COMMAND_SMALL_KICK = 34; // set client punchangle to 2
constexpr int32_t SERVER_COMMAND_BIG_KICK = 35;   // set client punchangle to 4

constexpr int32_t SERVER_COMMAND_UPDATE_PING = 36;       // [byte] [short]
constexpr int32_t SERVER_COMMAND_UPDATE_ENTER_TIME = 37; // [byte] [float]

constexpr int32_t SERVER_COMMAND_UPDATE_STAT_LONG = 38; // [byte] [long]

constexpr int32_t SERVER_COMMAND_MUZZLE_FLASH = 39; // [short] entity

constexpr int32_t SERVER_COMMAND_UPDATE_USER_INFO = 40; // [byte] slot [long] uid

constexpr int32_t SERVER_COMMAND_DOWNLOAD = 41;        // [short] size [size bytes]
constexpr int32_t SERVER_COMMAND_PLAYER_INFO = 42;     // variable
constexpr int32_t SERVER_COMMAND_NAILS = 43;           // [byte] num [48 bits] xyzpy 12 12 12 4 8
constexpr int32_t SERVER_COMMAND_CHOKE_COUNT = 44;     // [byte] packets choked
constexpr int32_t SERVER_COMMAND_MODEL_LIST = 45;      // [strings]
constexpr int32_t SERVER_COMMAND_SOUND_LIST = 46;      // [strings]
constexpr int32_t SERVER_COMMAND_PACKET_ENTITIES = 47; // [...]
constexpr int32_t SERVER_COMMAND_DELTA_PACKET_ENTITIES = 48; // [...]
constexpr int32_t SERVER_COMMAND_SPEED_MAX = 49;             // maxspeed change, for prediction
constexpr int32_t SERVER_COMMAND_ENTITY_GRAVITY = 50;        // gravity change, for prediction
constexpr int32_t SERVER_COMMAND_SET_INFO = 51;              // setinfo on a client
constexpr int32_t SERVER_TO_CLIENT_SERVER_INFO = 52;         // serverinfo
constexpr int32_t SERVER_COMMAND_UPDATE_PACKET_LOSS = 53;    // [byte] [byte]

//==============================================

//
// client to server
//
constexpr int32_t CLIENT_TO_SERVER_BAD = 0;
constexpr int32_t CLIENT_TO_SERVER_NO_OPERATION = 1;
//define	clc_doublemove	2
constexpr int32_t CLIENT_TO_SERVER_MOVE = 3;           // [[user_command_t]
constexpr int32_t CLIENT_TO_SERVER_STRING_COMMAND = 4; // [string] message
constexpr int32_t CLIENT_COMMAND_DELTA =
    5; // [byte] sequence number, requests delta compression of message
constexpr int32_t CLIENT_COMMAND_TINY_MOVE = 6; // teleport request, spectator only
constexpr int32_t CLIENT_COMMAND_UPLOAD = 7;    // teleport request, spectator only

//==============================================

// playerinfo flags from server
// playerinfo allways sends: playernum, flags, origin[] and framenumber

constexpr int32_t PLAYER_FLAG_MILLISECONDS = (1 << 0);
constexpr int32_t PLAYER_FLAG_COMMAND = (1 << 1);
constexpr int32_t PLAYER_FLAG_VELOCITY_1 = (1 << 2);
constexpr int32_t PLAYER_FLAG_VELOCITY_2 = (1 << 3);
constexpr int32_t PLAYER_FLAG_VELOCITY_3 = (1 << 4);
constexpr int32_t PLAYER_FLAG_MODEL = (1 << 5);
constexpr int32_t PLAYER_FLAG_SKIN_NUMBER = (1 << 6);
constexpr int32_t PLAYER_FLAG_EFFECTS = (1 << 7);
constexpr int32_t PLAYER_FLAG_WEAPON_FRAME = (1 << 8); // only sent for view player
constexpr int32_t PLAYER_FLAG_DEAD = (1 << 9);         // don't block movement any more
constexpr int32_t PLAYER_FLAG_GIB = (1 << 10);         // offset the view height differently
constexpr int32_t PLAYER_FLAG_NO_GRAVITY = (1 << 11);  // don't apply gravity for prediction

//==============================================

// if the high bit of the client to server byte is set, the low bits are
// client move cmd bits
// ms and angle2 are allways sent, the others are optional
constexpr int32_t CLIENT_MOVE_ANGLE_1 = (1 << 0);
constexpr int32_t CLIENT_MOVE_ANGLE_3 = (1 << 1);
constexpr int32_t CLIENT_MOVE_FORWARD = (1 << 2);
constexpr int32_t CLIENT_MOVE_SIDE = (1 << 3);
constexpr int32_t CLIENT_MOVE_UP = (1 << 4);
constexpr int32_t CLIENT_MOVE_BUTTONS = (1 << 5);
constexpr int32_t CLIENT_MOVE_IMPULSE = (1 << 6);
constexpr int32_t CLIENT_MOVE_ANGLE_2 = (1 << 7);

//==============================================

// the first 16 bits of a packetentities update holds 9 bits
// of entity number and 7 bits of flags
constexpr int32_t ENTITY_UPDATE_ORIGIN_1 = (1 << 9);
constexpr int32_t ENTITY_UPDATE_ORIGIN_2 = (1 << 10);
constexpr int32_t ENTITY_UPDATE_ORIGIN_3 = (1 << 11);
constexpr int32_t ENTITY_UPDATE_ANGLE_2 = (1 << 12);
constexpr int32_t ENTITY_UPDATE_FRAME = (1 << 13);
constexpr int32_t UPDATE_REMOVE = (1 << 14); // REMOVE this entity, don't add it
constexpr int32_t ENTITY_UPDATE_MORE_BITS = (1 << 15);

// if MOREBITS is set, these additional flags are read in next
constexpr int32_t ENTITY_UPDATE_ANGLE_1 = (1 << 0);
constexpr int32_t ENTITY_UPDATE_ANGLE_3 = (1 << 1);
constexpr int32_t ENTITY_UPDATE_MODEL = (1 << 2);
constexpr int32_t ENTITY_UPDATE_COLOR_MAP = (1 << 3);
constexpr int32_t ENTITY_UPDATE_SKIN = (1 << 4);
constexpr int32_t ENTITY_UPDATE_EFFECTS = (1 << 5);
constexpr int32_t UPDATE_SOLID = (1 << 6); // the entity should be solid for prediction

//==============================================

// a sound with no channel is a local only sound
// the sound field has bits 0-2: channel, 3-12: entity
constexpr int32_t SOUND_VOLUME = (1 << 15);      // a byte
constexpr int32_t SOUND_ATTENUATION = (1 << 14); // a byte

constexpr int32_t DEFAULT_SOUND_PACKET_VOLUME = 255;
constexpr double DEFAULT_SOUND_PACKET_ATTENUATION = 1.0;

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
constexpr int32_t TEMPORARY_ENTITY_BLOOD = 12;
constexpr int32_t TEMPORARY_ENTITY_LIGHTNING_BLOOD = 13;

/*
==========================================================

  ELEMENTS COMMUNICATED ACROSS THE NET

==========================================================
*/

constexpr int32_t CLIENTS_MAX = 32;

constexpr int32_t UPDATE_BACKUP =
    64; // copies of entity_state_t to keep buffered                                               \ \ \ \ \  // must be power of two
constexpr int32_t UPDATE_MASK = (UPDATE_BACKUP - 1);

// entity_state_t is the information conveyed from the server
// in an update message
typedef struct {
    int32_t number; // edict index

    int32_t flags; // nolerp, etc
    vector_3_t origin;
    vector_3_t angles;
    int32_t model_index;
    int32_t frame;
    int32_t color_map;
    int32_t skin_number;
    int32_t effects;
} entity_state_t;

constexpr int32_t PACKET_ENTITIES_MAX = 64; // doesn't count nails

typedef struct {
    int32_t entities_count;
    entity_state_t entities[PACKET_ENTITIES_MAX];
} packet_entities_t;

typedef struct user_command_t {
    uint8_t milliseconds;
    vector_3_t angles;
    int16_t forward_move, side_move, up_move;
    uint8_t buttons;
    uint8_t impulse;
} user_command_t;

#endif // PROTOCOL_H
