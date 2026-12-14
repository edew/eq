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
// server.h

#ifndef SERVER_H
#define SERVER_H

typedef struct {
    int32_t clients_max;
    int32_t clients_max_limit;
    struct server_client_t *clients; // [maxclients]
    int32_t server_flags;            // episode completion information
    bool change_level_issued;        // cleared when at server_spawn_map
} server_static_t;

//=============================================================================

typedef enum {
    SERVER_STATE_LOADING,
    SERVER_STATE_ACTIVE
} server_state_t;

typedef struct {
    bool active; // false if only a net client

    bool paused;
    bool load_game; // handle connections specially

    double time;

    int32_t check_last; // used by builtin_client_check
    double check_time_last;

    char name[64];       // map name
    char model_name[64]; // maps/<name>.bsp, for model_precache[0]
    struct model_t *world_model;
    char *model_precache[MODELS_MAX]; // NULL terminated
    struct model_t *models[MODELS_MAX];
    char *sound_precache[SOUNDS_MAX]; // NULL terminated
    char *light_styles[LIGHT_STYLES_MAX];
    int32_t edicts_count;
    int32_t edicts_max;
    edict_t *edicts;      // can NOT be array indexed, because
                          // edict_t is variable sized, but can
                          // be used to reference the world ent
    server_state_t state; // some actions are only valid during load

    sized_buffer_t datagram;
    uint8_t datagram_buffer[DATAGRAM_MAX];

    sized_buffer_t reliable_datagram; // copied to all clients at end of frame
    uint8_t reliable_datagram_buffer[DATAGRAM_MAX];

    sized_buffer_t signon;
    uint8_t signon_buffer[8192];
} server_t;

constexpr int32_t PING_TIMES_COUNT = 16;
constexpr int32_t SPAWN_PARAMETERS_COUNT = 16;

typedef struct server_client_t {
    bool active;         // false = client is free
    bool spawned;        // false = don't send datagrams
    bool drop_requested; // has been told to go to another level
    bool privileged;     // can execute any host command
    bool send_signon;    // only valid before spawned

    double last_message; // reliable messages must be sent
                         // periodically

    struct network_socket_t *network_connection; // communications handle

    user_command_t command;    // movement
    vector_3_t wish_direction; // intended motion calced from cmd

    sized_buffer_t message; // can be added to at any time,
                            // copied and clear once per frame
    uint8_t message_buffer[MESSAGE_LENGTH_MAX];
    edict_t *edict; // edict_from_number(clientnum+1)
    char name[32];  // for printing to other people
    int32_t colors;

    float ping_times[PING_TIMES_COUNT];
    int32_t pings_count; // ping_times[pings_count%PING_TIMES_COUNT]

    // spawn parms are carried from level to level
    float spawn_parameters[SPAWN_PARAMETERS_COUNT];

    // client known data for deltas
    int32_t frags_old;
} server_client_t;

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
//#define	FL_GLIMPSE				4
constexpr int32_t FLAG_CONVEYOR = 4;
constexpr int32_t ENTITY_FLAG_CLIENT = 8;
constexpr int32_t ENTITY_FLAG_IN_WATER = 16;
constexpr int32_t ENTITY_FLAG_MONSTER = 32;
constexpr int32_t ENTITY_FLAG_GOD_MODE = 64;
constexpr int32_t ENTITY_FLAG_NO_TARGET = 128;
constexpr int32_t ENTITY_FLAG_ITEM = 256;
constexpr int32_t ENTITY_FLAG_ON_GROUND = 512;
constexpr int32_t ENTITY_FLAG_PARTIAL_GROUND = 1024; // not all corners are valid
constexpr int32_t ENTITY_FLAG_WATER_JUMP = 2048;     // player jumping out of water
constexpr int32_t FLAG_JUMP_RELEASED = 4096;         // for jump debouncing

// entity effects

constexpr int32_t EFFECT_BRIGHT_FIELD = 1;
constexpr int32_t EFFECT_MUZZLE_FLASH = 2;
constexpr int32_t EFFECT_BRIGHT_LIGHT = 4;
constexpr int32_t EFFECT_DIM_LIGHT = 8;

constexpr int32_t SPAWN_FLAG_NOT_EASY = 256;
constexpr int32_t SPAWN_FLAG_NOT_MEDIUM = 512;
constexpr int32_t SPAWN_FLAG_NOT_HARD = 1024;
constexpr int32_t SPAWN_FLAG_NOT_DEATHMATCH = 2048;

//============================================================================

extern console_variable_t team_play;
extern console_variable_t skill;
extern console_variable_t deathmatch;
extern console_variable_t cooperative;
extern console_variable_t frag_limit;
extern console_variable_t time_limit;

extern server_static_t server_static; // persistant server info
extern server_t server;               // local server

extern server_client_t *host_client;

extern double host_time;

extern edict_t *server_player;

//===========================================================

void server_initialize(void);

void server_particle_start(
    vector_3_t origin_2, const vector_3_t direction, int32_t color, int32_t count
);
void server_sound_start(
    edict_t *edict, int32_t channel, const char *sample, int32_t volume, float attenuation
);

void server_client_drop(bool crash);

void server_client_messages_send(void);
void server_datagram_clear(void);

[[nodiscard]] int32_t server_model_index(const char *name);

void server_ideal_pitch_set(void);

void server_updates_add(void);

void server_client_think(void);
void server_add_client_to(struct network_socket_t *result);

__attribute__((format(printf, 1, 2))) void server_client_printf(const char *format, ...);
__attribute__((format(printf, 1, 2))) void server_broadcast_printf(const char *format, ...);

void server_physics(void);

[[nodiscard]] bool server_bottom_check(edict_t *edict);
[[nodiscard]] bool server_move_step(edict_t *edict, vector_3_t move, bool relink);

void server_client_data_to_message_write(edict_t *edict, sized_buffer_t *message);

void server_goal_move_to(void);

void server_check_for_new_clients(void);
void server_clients_run(void);
void server_spawn_parameters_save();
void server_spawn_map(const char *map_name);

extern console_variable_t server_friction;
extern console_variable_t server_stop_speed;
extern console_variable_t server_gravity;
extern console_variable_t server_velocity_max;
extern console_variable_t server_no_step;
extern console_variable_t server_speed_max;
extern console_variable_t server_accelerate;
extern console_variable_t server_edge_friction;
extern console_variable_t server_ideal_pitch_scale;

// Accessors over the progs globals and edict fields. The progs interpreter addresses
// both as arrays of 32-bit slots, each holding a float, an int, a string offset, a
// function index or an edict byte offset, so the reads reinterpret the slot.
[[nodiscard]] inline edict_t *edict_from_area(list_link_t *link) {
    assert_true(link != nullptr);
    assert_true(server.edicts != nullptr);

    edict_t *edict =
        reinterpret_cast<edict_t *>(reinterpret_cast<uint8_t *>(link) - offsetof(edict_t, area));
    // the link is the area member of an edict in the pool
    assert_true(reinterpret_cast<uint8_t *>(edict) >= reinterpret_cast<uint8_t *>(server.edicts));
    return edict;
}

[[nodiscard]] inline edict_t *edict_next(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_edict_size > 0);
    return reinterpret_cast<edict_t *>(reinterpret_cast<uint8_t *>(edict) + progs_edict_size);
}

[[nodiscard]] inline int32_t edict_to_progs(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_edict_size > 0);
    assert_true(reinterpret_cast<uint8_t *>(edict) >= reinterpret_cast<uint8_t *>(server.edicts));

    const int32_t offset = static_cast<int32_t>(
        reinterpret_cast<uint8_t *>(edict) - reinterpret_cast<uint8_t *>(server.edicts)
    );
    assert_true(offset <= EDICTS_MAX * progs_edict_size);
    assert_true(offset % progs_edict_size == 0); // an edict, not a pointer into one
    return offset;
}

[[nodiscard]] inline edict_t *progs_to_edict(int32_t offset) {
    // an entity value stored by the progs is a byte offset into the edict pool
    assert_true(offset >= 0);
    assert_true(offset <= EDICTS_MAX * progs_edict_size);
    return reinterpret_cast<edict_t *>(reinterpret_cast<uint8_t *>(server.edicts) + offset);
}

[[nodiscard]] inline float &progs_global_float(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);
    return progs_globals[offset];
}

[[nodiscard]] inline int32_t &progs_global_integer(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);
    return *reinterpret_cast<int32_t *>(&progs_globals[offset]);
}

[[nodiscard]] inline edict_t *progs_global_edict(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);
    return progs_to_edict(progs_global_integer(offset));
}

[[nodiscard]] inline int32_t progs_global_edict_number(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);

    const int32_t number = edict_to_number(progs_global_edict(offset));
    assert_true(number >= 0 && number <= EDICTS_MAX);
    return number;
}

[[nodiscard]] inline float *progs_global_vector(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset + 2 < progs->globals_count); // a vector takes three slots
    return &progs_globals[offset];
}

[[nodiscard]] inline char *progs_global_string(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);

    const string_offset_t string_offset =
        *reinterpret_cast<string_offset_t *>(&progs_globals[offset]);
    return progs_string_get(string_offset);
}

[[nodiscard]] inline function_index_t &progs_global_function(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);
    return *reinterpret_cast<function_index_t *>(&progs_globals[offset]);
}

[[nodiscard]] inline float &edict_field_float(edict_t *edict, int32_t offset) {
    assert_true(edict != nullptr);
    assert_true(offset >= 0);
    assert_true(offset < progs->entity_fields);
    return reinterpret_cast<float *>(&edict->v)[offset];
}

[[nodiscard]] inline int32_t &edict_field_integer(edict_t *edict, int32_t offset) {
    assert_true(edict != nullptr);
    assert_true(offset >= 0);
    assert_true(offset < progs->entity_fields);
    return *reinterpret_cast<int32_t *>(&edict_field_float(edict, offset));
}

[[nodiscard]] inline float *edict_field_vector(edict_t *edict, int32_t offset) {
    assert_true(edict != nullptr);
    assert_true(offset >= 0);
    assert_true(offset + 2 < progs->entity_fields); // a vector takes three slots
    return &edict_field_float(edict, offset);
}

[[nodiscard]] inline char *edict_field_string(edict_t *edict, int32_t offset) {
    assert_true(edict != nullptr);
    assert_true(offset >= 0);
    assert_true(offset < progs->entity_fields);

    const string_offset_t string_offset =
        *reinterpret_cast<string_offset_t *>(&edict_field_float(edict, offset));
    return progs_string_get(string_offset);
}

inline void progs_return_edict_set(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs->globals_count > OFFSET_RETURN); // the return slot exists

    progs_global_integer(OFFSET_RETURN) = edict_to_progs(edict);
}

#endif
