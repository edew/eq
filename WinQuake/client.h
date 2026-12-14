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
// client.h

#ifndef CLIENT_H
#define CLIENT_H

typedef struct {
    vector_3_t view_angles;

    // intended velocities
    float forward_move;
    float side_move;
    float up_move;
} user_command_t;

typedef struct {
    int32_t length;
    char map[STYLE_STRING_MAX];
} light_style_t;

typedef struct {
    char name[SCOREBOARD_NAME_MAX];
    float enter_time;
    int32_t frags;
    int32_t colors; // two 4 bit fields
    uint8_t translations[VIDEO_GRADES * 256];
} scoreboard_t;

typedef struct {
    int32_t destination_color[3];
    int32_t percent; // 0-256
} color_shift_t;

constexpr int32_t COLOR_SHIFT_CONTENTS = 0;
constexpr int32_t COLOR_SHIFT_DAMAGE = 1;
constexpr int32_t COLOR_SHIFT_BONUS = 2;
constexpr int32_t COLOR_SHIFT_POWER_UP = 3;
constexpr int32_t COLOR_SHIFTS_COUNT = 4;

constexpr int32_t NAME_LENGTH = 64;

//
// client_state_t should hold all pieces of the client state
//

constexpr int32_t SIGNONS = 4; // signon messages to receive before connected

constexpr int32_t DYNAMIC_LIGHTS_MAX = 32;

typedef struct {
    vector_3_t origin;
    float radius;
    float die;       // stop lighting after this time
    float decay;     // drop this each second
    float light_min; // don't add when contributing less
    int32_t key;
} dynamic_light_t;

constexpr int32_t BEAMS_MAX = 24;

typedef struct {
    int32_t entity;
    struct model_t *model;
    float end_time;
    vector_3_t start, end;
} beam_t;

constexpr int32_t ENTITY_FRAGMENTS_MAX = 640;

constexpr int32_t MAP_STRING_MAX = 2048;
constexpr int32_t DEMOS_MAX = 8;
constexpr int32_t DEMO_NAME_MAX = 16;

typedef enum {
    CLIENT_CONNECTION_STATE_DEDICATED,    // a dedicated server with no ability to start a client
    CLIENT_CONNECTION_STATE_DISCONNECTED, // full screen console with no connection
    CLIENT_CONNECTION_STATE_CONNECTED     // valid network_connection, talking to a server
} client_connection_state_t;

//
// the client_static_t structure is persistant through an arbitrary number
// of server connections
//
typedef struct {
    client_connection_state_t state;

    // personalization data sent to server
    char map_string[QUAKE_PATH_MAX];
    char spawn_parameters[MAP_STRING_MAX]; // to restart a level

    // demo loop control
    int32_t demo_number;                  // -1 = don't play demos
    char demos[DEMOS_MAX][DEMO_NAME_MAX]; // when not playing

    // demo recording info must be here, because record is started before
    // entering a map (and clearing client_state_t)
    bool demo_recording;
    bool demo_playback;
    bool timedemo;
    bool quit_after_demo; // -quitafterdemo: exit when playback ends
    int32_t force_track;  // -1 = use normal cd track
    FILE *demo_file;
    int32_t timedemo_last_frame;  // to meter out one message a frame
    int32_t timedemo_start_frame; // host_frame_count at start
    float timedemo_start_time;    // realtime at second frame of timedemo

    // connection information
    int32_t signon; // 0 to SIGNONS
    struct network_socket_t *network_connection;
    sized_buffer_t message; // writing buffer to send to server

} client_static_t;

extern client_static_t client_static;

//
// the client_state_t structure is wiped completely at every
// server signon
//
typedef struct {
    int32_t move_messages;  // since connecting to this server
                            // throw out the first couple, so the player
                            // doesn't accidentally do something the
                            // first frame
    user_command_t command; // last command sent to the server

    // information for local display
    int32_t stats[CLIENT_STATS_MAX]; // health, etc
    int32_t items;                   // inventory bit flags
    float item_get_time[32];         // client_state.time of aquiring item, for blinking
    float face_animation_time;       // use anim frame if client_state.time < this

    color_shift_t color_shifts[COLOR_SHIFTS_COUNT];          // color shifts for damage, powerups
    color_shift_t color_shifts_previous[COLOR_SHIFTS_COUNT]; // and content types

    // the client maintains its own idea of view angles, which are
    // sent to the server each frame.  The server sets punchangle when
    // the view is temporarliy offset, and an angle reset commands at the start
    // of each level and after teleporting.
    vector_3_t message_view_angles[2]; // during demo playback viewangles is lerped
                                       // between these
    vector_3_t view_angles;

    vector_3_t message_velocity[2]; // update by server, used for lean+bob
                                    // (0 is newest)
    vector_3_t velocity;            // lerped between message_velocity[0] and [1]

    vector_3_t punch_angle; // temporary offset

    // pitch drifting vars
    float idealpitch;
    float pitch_velocity;
    bool no_drift;
    float drift_move;
    double stop_last;

    float view_height;
    float crouch; // local amount for smoothing stepups

    bool paused; // send over by server
    bool on_ground;
    bool in_water;

    int32_t intermission;   // don't change view angle, full screen, etc
    int32_t completed_time; // latched at intermission start

    double message_time[2]; // the timestamp of last two messages
    double time;            // clients view of time, should be between
                            // servertime and oldservertime to generate
                            // a lerp point for other data
    double old_time;        // previous client_state.time, time-oldtime is used
                            // to decay light values and smooth step ups

    float last_received_message; // (realtime) for net trouble icon

    //
    // information that is static for the entire time connected to a server
    //
    struct model_t *model_precache[MODELS_MAX];
    struct sound_effect_t *sound_precache[SOUNDS_MAX];

    char level_name[40]; // for display on solo scoreboard
    int32_t view_entity; // client_entities[client_state.view_entity] = player
    int32_t clients_max;
    int32_t game_type;

    // refresh related state
    struct model_t *world_model; // client_entities[0].model
    struct entity_fragment_t *free_entity_fragments;
    int32_t entities_count;            // held in client_entities array
    int32_t static_entities_count;     // held in client_static_entities array
    client_entity_t view_model_entity; // the gun model

    int32_t cd_track, loop_track; // cd audio

    // frag scoreboard
    scoreboard_t *scores; // [client_state.maxclients]

} client_state_t;

//
// cvars
//
extern console_variable_t client_name;
extern console_variable_t client_color;

extern console_variable_t client_up_speed;
extern console_variable_t client_forward_speed;
extern console_variable_t client_back_speed;
extern console_variable_t client_side_speed;

extern console_variable_t client_move_speed_key;

extern console_variable_t client_yaw_speed;
extern console_variable_t client_pitch_speed;

extern console_variable_t client_angle_speed_key;

extern console_variable_t client_auto_fire;

extern console_variable_t client_show_network;
extern console_variable_t client_no_interpolation;

extern console_variable_t client_pitch_drift_speed;
extern console_variable_t look_spring;
extern console_variable_t look_strafe;
extern console_variable_t sensitivity;

extern console_variable_t mouse_pitch;
extern console_variable_t mouse_yaw;
extern console_variable_t mouse_forward;
extern console_variable_t mouse_side;

constexpr int32_t TEMPORARY_ENTITIES_MAX = 64; // lightning bolts, etc
constexpr int32_t STATIC_ENTITIES_MAX = 128;   // torches, etc

extern client_state_t client_state;

// FIXME, allocate dynamically
extern entity_fragment_t client_entity_fragments[ENTITY_FRAGMENTS_MAX];
extern client_entity_t client_entities[EDICTS_MAX];
extern client_entity_t client_static_entities[STATIC_ENTITIES_MAX];
extern light_style_t client_light_style[LIGHT_STYLES_MAX];
extern dynamic_light_t client_dynamic_lights[DYNAMIC_LIGHTS_MAX];
extern client_entity_t client_temporary_entities[TEMPORARY_ENTITIES_MAX];
extern beam_t client_beams[BEAMS_MAX];

//=============================================================================

//
// client_main
//
[[nodiscard]] dynamic_light_t *client_dynamic_light_allocate(int32_t key);
void client_lights_decay(void);

void client_initialize(void);

void client_connection_establish(const char *host);
void client_signon_1(void);
void client_signon_2(void);
void client_signon_3(void);
void client_signon_4(void);

void client_disconnect(void);
void client_disconnect_client(void);
void client_demo_next(void);

constexpr int32_t VISIBLE_EDICTS_MAX = 256;
extern int32_t client_visible_edicts_count;
extern client_entity_t *client_visible_edicts[VISIBLE_EDICTS_MAX];

//
// client_input
//
typedef struct {
    int32_t down[2]; // key nums holding it down
    int32_t state;   // low bit is down state
} key_button_t;

extern key_button_t input_mouse_look, input_keyboard_look;
extern key_button_t input_strafe;
extern key_button_t input_speed;

void client_input_initialize(void);
void client_command_send(void);
void client_move_send(user_command_t *command);

void client_temporary_entity_parse(void);
void client_temporary_entities_update(void);

void client_state_clear(void);

[[nodiscard]] int32_t client_server_read(void);
void client_server_write(user_command_t *command);
void client_move_base(user_command_t *command);

[[nodiscard]] float client_key_state(key_button_t *key);
[[nodiscard]] const char *key_number_to_string(int32_t key_number);

//
// client_demo.cpp
//
void client_playback_stop(void);
[[nodiscard]] int32_t client_message_get(void);

//
// client_parse.cpp
//
void client_server_message_parse(void);
void client_translation_new(int32_t slot);

//
// view
//
void view_pitch_drift_stop(void);

void view_render(void);
void view_palette_update(void);
void view_register(void);
void view_damage_parse(void);
void view_contents_color_set(int32_t contents);

//
// client_temporary_entities
//
void client_temporary_entities_initialize(void);
void client_signon_reply(void);

#endif
