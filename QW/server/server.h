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
#ifndef SERVER_H
#define SERVER_H

// server.h

constexpr int32_t MASTERS_MAX = 8; // max recipients for heartbeat packets

constexpr int32_t SIGNON_BUFFERS_MAX = 8;

typedef enum {
    SERVER_STATE_DEAD,    // no map loaded
    SERVER_STATE_LOADING, // spawning level edicts
    SERVER_STATE_ACTIVE   // actively running
} server_state_t;

// some qc commands are only valid before the server has finished
// initializing (precache commands, static sounds / objects, etc)

typedef struct {
    bool active;          // false when server is going down
    server_state_t state; // precache commands are only valid during load

    double time;

    int32_t check_last;     // used by builtin_client_check
    double check_time_last; // for monster ai

    bool paused; // are we paused?

    //check player/eyes models for hacks
    uint32_t model_player_check_sum;
    uint32_t eyes_player_check_sum;

    char name[64];                   // map name
    char model_name[QUAKE_PATH_MAX]; // maps/<name>.bsp, for model_precache[0]
    struct model_t *world_model;
    const char *model_precache[MODELS_MAX]; // NULL terminated
    const char *sound_precache[SOUNDS_MAX]; // NULL terminated
    const char *light_styles[LIGHT_STYLES_MAX];
    struct model_t *models[MODELS_MAX];

    int32_t edicts_count; // increases towards EDICTS_MAX
    edict_t *edicts;      // can NOT be array indexed, because
                          // edict_t is variable sized, but can
                          // be used to reference the world ent

    uint8_t *pvs, *phs; // fully expanded and decompressed

    // added to every client's unreliable buffer each frame, then cleared
    sized_buffer_t datagram;
    uint8_t datagram_buffer[DATAGRAM_MAX];

    // added to every client's reliable buffer each frame, then cleared
    sized_buffer_t reliable_datagram;
    uint8_t reliable_datagram_buffer[MESSAGE_LENGTH_MAX];

    // the multicast buffer is used to send a message to a set of clients
    sized_buffer_t multicast;
    uint8_t multicast_buffer[MESSAGE_LENGTH_MAX];

    // the master buffer is used for building log packets
    sized_buffer_t master;
    uint8_t master_buffer[DATAGRAM_MAX];

    // the signon buffer will be sent to each client as they connect
    // includes the entity baselines, the static entities, etc
    // large levels will have >DATAGRAM_MAX sized signons, so
    // multiple signon messages are kept
    sized_buffer_t signon;
    int32_t signon_buffers_count;
    int32_t signon_buffer_size[SIGNON_BUFFERS_MAX];
    uint8_t signon_buffers[SIGNON_BUFFERS_MAX][DATAGRAM_MAX];
} server_t;

constexpr int32_t SPAWN_PARAMETERS_COUNT = 16;

typedef enum {
    CLIENT_SLOT_FREE,   // can be reused for a new connection
    CLIENT_SLOT_ZOMBIE, // client has been disconnected, but don't reuse
    // connection for a couple seconds
    CLIENT_SLOT_CONNECTED, // has been assigned to a server_client_t, but not in game yet
    CLIENT_SLOT_SPAWNED    // client is fully in game
} client_state_t;

typedef struct {
    // received from client

    // reply
    double sent_time;
    float ping_time;
    packet_entities_t entities;
} client_frame_t;

constexpr int32_t BACK_BUFFERS_MAX = 4;

typedef struct server_client_t {
    client_state_t state;

    int32_t spectator; // non-interactive

    bool send_info;          // at end of frame, send info to all
                             // this prevents malicious multiple broadcasts
    float name_time_last;    // time of last name change
    int32_t name_count_last; // time of last name change
    uint32_t check_sum;      // checksum for calcs
    bool drop;               // lose this guy next opportunity
    int32_t loss_percentage; // loss percentage

    int32_t user_identifier;         // identifying number
    char user_info[INFO_STRING_MAX]; // infostring

    user_command_t command_last; // for filling in big drops and partial predictions
    double local_time;           // of last message
    int32_t buttons_old;

    float speed_max;      // localized maxspeed
    float entity_gravity; // localized ent gravity

    edict_t *edict;        // edict_from_number(clientnum+1)
    char name[32];         // for printing to other people
                           // extracted from userinfo
    int32_t message_level; // for filtering printed messages

    // the datagram is written to after every frame, but only cleared
    // when it is sent out to the client.  overflow is tolerated.
    sized_buffer_t datagram;
    uint8_t datagram_buffer[DATAGRAM_MAX];

    // back buffers for client reliable data
    sized_buffer_t back_buffer;
    int32_t back_buffer_count;
    int32_t back_buffer_size[BACK_BUFFERS_MAX];
    uint8_t back_buffer_data[BACK_BUFFERS_MAX][MESSAGE_LENGTH_MAX];

    double connection_started; // or time of disconnect for zombies
    bool send_message;         // set on frames a datagram arived on

    // spawn parms are carried from level to level
    float spawn_parameters[SPAWN_PARAMETERS_COUNT];

    // client known data for deltas
    int32_t frags_old;

    int32_t stats[CLIENT_STATS_MAX];

    client_frame_t frames[UPDATE_BACKUP]; // updates can be deltad from here

    FILE *download;         // file being downloaded
    int32_t download_size;  // total bytes
    int32_t download_count; // bytes sent

    int32_t spec_track; // entnum of player tracking

    double when_said[10];   // JACK: For floodprots
    int32_t when_said_head; // Head value for floodprots
    double locked_till;

    bool upgrade_warn; // did we warn him?

    FILE *upload;
    char upload_file_name[QUAKE_PATH_MAX];
    network_address_t snap_from;
    bool remote_snap;

    //===== NETWORK ============
    int32_t choke_count;
    int32_t delta_sequence; // -1 = no compression
    network_channel_t network_channel;
} server_client_t;

// a client can leave the server in one of four ways:
// dropping properly by quiting or disconnecting
// timing out if no valid messages are received for timeout.value seconds
// getting kicked off by the server operator
// a program error, like an overflowed reliable buffer

//=============================================================================

constexpr int32_t STAT_FRAMES = 100;

typedef struct {
    double active;
    double idle;
    int32_t count;
    int32_t packets;

    double latched_active;
    double latched_idle;
    int32_t latched_packets;
} server_stats_t;

// CHALLENGES_MAX is made large to prevent a denial
// of service attack that could cycle all of them
// out before legitimate users connected
constexpr int32_t CHALLENGES_MAX = 1024;

typedef struct {
    network_address_t address;
    int32_t challenge;
    int32_t time;
} challenge_t;

typedef struct {
    int32_t spawn_count; // number of servers spawned since start,
                         // used to check late spawns
    server_client_t clients[CLIENTS_MAX];
    int32_t server_flags; // episode completion information

    double heartbeat_last;
    int32_t heartbeat_sequence;
    server_stats_t stats;

    char info[SERVER_INFO_STRING_MAX];

    // log messages are used so that fraglog processes can get stats
    int32_t log_sequence; // the message currently being filled
    double log_time;      // time of last swap
    sized_buffer_t log[2];
    uint8_t log_buffer[2][DATAGRAM_MAX];

    challenge_t challenges[CHALLENGES_MAX]; // to prevent invalid IPs from connecting
} server_static_t;

//=============================================================================

// edict->movetype values
constexpr int32_t MOVE_TYPE_NONE = 0; // never moves
constexpr int32_t MOVE_TYPE_ANGLE_NOCLIP = 1;
constexpr int32_t MOVE_TYPE_ANGLE_CLIP = 2;
constexpr int32_t MOVE_TYPE_WALK = 3; // gravity
constexpr int32_t MOVE_TYPE_STEP = 4; // gravity, special edge handling
constexpr int32_t MOVE_TYPE_FLY = 5;
constexpr int32_t MOVE_TYPE_TOSS = 6; // gravity
constexpr int32_t MOVE_TYPE_PUSH = 7; // no clip to world, push and crush
constexpr int32_t MOVE_TYPE_NOCLIP = 8;
constexpr int32_t MOVE_TYPE_FLY_MISSILE = 9; // extra size to monsters
constexpr int32_t MOVE_TYPE_BOUNCE = 10;

// edict->solid values
constexpr int32_t SOLID_NOT = 0;          // no interaction with other objects
constexpr int32_t SOLID_TRIGGER = 1;      // touch on edge, but not blocking
constexpr int32_t SOLID_BOUNDING_BOX = 2; // touch on edge, block
constexpr int32_t SOLID_SLIDE_BOX = 3;    // touch on edge, but not an onground
constexpr int32_t SOLID_BSP = 4;          // bsp clip, touch on edge, block

// edict->deadflag values
constexpr int32_t DEAD_NO = 0;
constexpr int32_t DEAD_DYING = 1;
constexpr int32_t DEAD_DEAD = 2;

constexpr int32_t DAMAGE_NO = 0;
constexpr int32_t DAMAGE_YES = 1;
constexpr int32_t DAMAGE_AIM = 2;

// edict->flags
constexpr int32_t ENTITY_FLAG_FLY = 1;
constexpr int32_t ENTITY_FLAG_SWIM = 2;
constexpr int32_t ENTITY_FLAG_GLIMPSE = 4;
constexpr int32_t ENTITY_FLAG_CLIENT = 8;
constexpr int32_t ENTITY_FLAG_IN_WATER = 16;
constexpr int32_t ENTITY_FLAG_MONSTER = 32;
constexpr int32_t ENTITY_FLAG_GOD_MODE = 64;
constexpr int32_t ENTITY_FLAG_NO_TARGET = 128;
constexpr int32_t ENTITY_FLAG_ITEM = 256;
constexpr int32_t ENTITY_FLAG_ON_GROUND = 512;
constexpr int32_t ENTITY_FLAG_PARTIAL_GROUND = 1024; // not all corners are valid
constexpr int32_t ENTITY_FLAG_WATER_JUMP = 2048;     // player jumping out of water

// entity effects

//define	EFFECT_BRIGHT_FIELD			1
//define	EFFECT_MUZZLE_FLASH 			2

constexpr int32_t SPAWN_FLAG_NOT_EASY = 256;
constexpr int32_t SPAWN_FLAG_NOT_MEDIUM = 512;
constexpr int32_t SPAWN_FLAG_NOT_HARD = 1024;
constexpr int32_t SPAWN_FLAG_NOT_DEATHMATCH = 2048;

constexpr int32_t MULTICAST_ALL = 0;
constexpr int32_t MULTICAST_PHS = 1;
constexpr int32_t MULTICAST_PVS = 2;

constexpr int32_t MULTICAST_ALL_R = 3;
constexpr int32_t MULTICAST_PHS_R = 4;
constexpr int32_t MULTICAST_PVS_R = 5;

//============================================================================

extern console_variable_t server_tic_min, server_tic_max;
extern console_variable_t server_speed_max;

extern network_address_t master_address[MASTERS_MAX]; // address of the master server

extern console_variable_t spawn;
extern console_variable_t team_play;
extern console_variable_t deathmatch;
extern console_variable_t frag_limit;
extern console_variable_t time_limit;

extern server_static_t server_static; // persistant server info
extern server_t server;               // local server

extern server_client_t *host_client;

extern edict_t *server_player;

extern char local_models[MODELS_MAX][5]; // inline model names for precache

extern char local_info[LOCAL_INFO_STRING_MAX + 1];

extern int32_t host_hunk_level;
extern FILE *server_log_file;
extern FILE *server_frag_log_file;

//===========================================================

//
// server_main.cpp
//
void server_shutdown(void);
void server_frame(float time);
void server_final_message(const char *message);
void server_client_drop(server_client_t *drop);

[[nodiscard]] int32_t server_ping_calculate(server_client_t *client);
void server_full_client_update(server_client_t *client, sized_buffer_t *buffer);

[[nodiscard]] int32_t server_model_index(const char *name);

[[nodiscard]] bool server_bottom_check(edict_t *entity);
[[nodiscard]] bool server_move_step(edict_t *entity, vector_3_t move, bool relink);

void server_client_data_to_message_write(server_client_t *client, sized_buffer_t *message);

void server_goal_move_to(void);

void server_spawn_parameters_save(void);

void server_physics_client(edict_t *entity);

void server_user_command_execute(char *string);
void server_operator_commands_initialize(void);

void server_info_send(server_client_t *client);
void server_user_info_extract(server_client_t *other_client);

void master_heartbeat(void);
void master_packet(void);

//
// server_init.cpp
//
void server_spawn_map(const char *map_name);
void server_signon_flush(void);

//
// server_physics.cpp
//
void server_progs_start_frame(void);
void server_physics(void);
void server_velocity_check(edict_t *entity);
void server_gravity_add(edict_t *entity, float scale);
[[nodiscard]] bool server_think_run(edict_t *entity);
void server_physics_toss(edict_t *entity);
void server_new_missile_run(void);
void server_impact(edict_t *edict_1, edict_t *edict_2);
void server_move_variables_set(void);

//
// server_send.cpp
//
void server_client_messages_send(void);

void server_multicast(vector_3_t origin, int32_t to);
void server_sound_start(
    edict_t *entity, int32_t channel, const char *sample, int32_t volume, float attenuation
);
__attribute__((format(printf, 3, 4))) void
server_client_printf(server_client_t *client, int32_t level, const char *format, ...);
__attribute__((format(printf, 2, 3))) void
server_broadcast_printf(int32_t level, const char *format, ...);
__attribute__((format(printf, 1, 2))) void server_broadcast_command(const char *format, ...);
void server_messages_to_all_send(void);
void server_model_numbers_find(void);

//
// server_user.cpp
//
void server_client_message_execute(server_client_t *client);
void server_user_initialize(void);
void server_pause_toggle(const char *message);

//
// svonly.c
//
typedef enum {
    REDIRECT_NONE,
    REDIRECT_CLIENT,
    REDIRECT_PACKET
} redirect_t;

void server_redirect_begin(redirect_t redirect);
void server_redirect_end(void);

//
// server_console_commands.cpp
//
// server_status_command is declared in command_identifiers.h

//
// server_entities.cpp
//
void server_entities_to_client_write(server_client_t *client, sized_buffer_t *message);

//
// server_network_channel.cpp
//

void client_reliable_check_block(server_client_t *client, int32_t size_max);
void client_reliable_write_finish(server_client_t *client);
void client_reliable_write_begin(server_client_t *client, int32_t character, int32_t size_max);
void client_reliable_write_angle(server_client_t *client, float factor);
void client_reliable_write_angle_16(server_client_t *client, float factor);
void client_reliable_write_byte(server_client_t *client, int32_t character);
void client_reliable_write_char(server_client_t *client, int32_t character);
void client_reliable_write_float(server_client_t *client, float factor);
void client_reliable_write_coordinate(server_client_t *client, float factor);
void client_reliable_write_long(server_client_t *client, int32_t character);
void client_reliable_write_short(server_client_t *client, int32_t character);
void client_reliable_write_string(server_client_t *client, const char *string);
void client_reliable_write_sized_buffer(server_client_t *client, void *data, int32_t length);

void server_full_client_update_to_client(server_client_t *client, server_client_t *recipient);

extern int32_t flood_protection_per_second;
extern int32_t flood_protection_seconds_dead;
extern int32_t flood_protection_messages;
extern char flood_protection_message[255];
void server_info_change_send(const char *key, const char *value);
extern console_variable_t allow_download;
extern console_variable_t allow_download_skins;
extern console_variable_t allow_download_models;
extern console_variable_t allow_download_sounds;
extern console_variable_t allow_download_maps;
extern console_variable_t server_high_characters;
extern console_variable_t server_phs;
extern console_variable_t pausable;
[[nodiscard]] bool server_is_paused(void);
extern console_variable_t server_velocity_max;
extern console_variable_t server_gravity;
extern console_variable_t server_stop_speed;
extern console_variable_t server_spectator_speed_max;
extern console_variable_t server_accelerate;
extern console_variable_t server_air_accelerate;
extern console_variable_t server_water_accelerate;
extern console_variable_t server_friction;
extern console_variable_t server_water_friction;
extern redirect_t server_redirected;
extern int32_t server_super_nail_model;
extern int32_t server_player_model;
extern int32_t server_nail_model;

#endif // SERVER_H
