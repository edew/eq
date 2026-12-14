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
#ifndef CLIENT_H
#define CLIENT_H

// client.h

typedef struct {
    char name[16];
    bool failed_load; // the name isn't a valid skin
    cache_user_t cache;
} skin_t;

// player_state_t is the information needed by a player entity
// to do move prediction and to generate a drawable entity
typedef struct {
    int32_t message_number; // all player's won't be updated each frame

    double state_time;      // not the same as the packet time,
                            // because player commands come asyncronously
    user_command_t command; // last command for prediction

    vector_3_t origin;
    vector_3_t view_angles; // only for demos, not from server
    vector_3_t velocity;
    int32_t weapon_frame;

    int32_t model_index;
    int32_t frame;
    int32_t skin_number;
    int32_t effects;

    int32_t flags; // dead, gib, etc

    float water_jump_time;
    int32_t on_ground; // -1 = in air, else player_move entity number
    int32_t buttons_old;
} player_state_t;

constexpr int32_t SCOREBOARD_NAME_MAX = 16;

typedef struct player_info_t {
    int32_t user_identifier;
    char user_info[INFO_STRING_MAX];

    // scoreboard information
    char name[SCOREBOARD_NAME_MAX];
    float enter_time;
    int32_t frags;
    int32_t ping;
    uint8_t packet_loss;

    // skin information
    int32_t top_color;
    int32_t bottom_color;

    int32_t top_color_latched;
    int32_t bottom_color_latched;

    bool spectator;
    uint8_t translations[VIDEO_GRADES * 256];
    skin_t *skin;
} player_info_t;

typedef struct {
    // generated on client side
    user_command_t command; // cmd that generated the frame
    double sent_time;       // time cmd was sent off
    int32_t delta_sequence; // sequence number to delta from, -1 = full update

    // received from server
    // FRAME_RECEIVED: receivedtime is when it arrived; otherwise it is not
    // meaningful (no reply yet, or the server choked the packet)
    enum {
        FRAME_RECEIVED,
        FRAME_NO_REPLY,
        FRAME_CHOKED
    } reply_state;

    double received_time;                     // time message was received
    player_state_t player_state[CLIENTS_MAX]; // message received that reflects performing
                                              // the usercmd
    packet_entities_t packet_entities;
    bool invalid; // true if the packet_entities delta was invalid
} frame_t;

typedef struct {
    int32_t destination_color[3];
    int32_t percent; // 0-256
} color_shift_t;

constexpr int32_t COLOR_SHIFT_CONTENTS = 0;
constexpr int32_t COLOR_SHIFT_DAMAGE = 1;
constexpr int32_t COLOR_SHIFT_BONUS = 2;
constexpr int32_t COLOR_SHIFT_POWER_UP = 3;
constexpr int32_t COLOR_SHIFTS_COUNT = 4;

//
// client_state_t should hold all pieces of the client state
//
constexpr int32_t DYNAMIC_LIGHTS_MAX = 32;

typedef struct {
    int32_t key; // so entities can reuse same entry
    vector_3_t origin;
    float radius;
    float die;       // stop lighting after this time
    float decay;     // drop this each second
    float light_min; // don't add when contributing less
    float color[4];
} dynamic_light_t;

typedef struct {
    int32_t length;
    char map[STYLE_STRING_MAX];
} light_style_t;

constexpr int32_t ENTITY_FRAGMENTS_MAX = 512;

constexpr int32_t DEMOS_MAX = 8;
constexpr int32_t DEMO_NAME_MAX = 16;

typedef enum {
    CLIENT_CONNECTION_STATE_DISCONNECTED, // full screen console with no connection
    CLIENT_CONNECTION_STATE_DEMO_START,   // starting up a demo
    CLIENT_CONNECTION_STATE_CONNECTED, // network_channel_t established, waiting for SERVER_COMMAND_SERVER_DATA
    CLIENT_CONNECTION_STATE_ON_SERVER, // processing data lists, donwloading, etc
    CLIENT_CONNECTION_STATE_ACTIVE     // everything is in, so frames can be rendered
} client_connection_state_t;

typedef enum {
    DOWNLOAD_TYPE_NONE,
    DOWNLOAD_TYPE_MODEL,
    DOWNLOAD_TYPE_SOUND,
    DOWNLOAD_TYPE_SKIN,
    DOWNLOAD_TYPE_SINGLE
} download_type_t; // download type

//
// the client_static_t structure is persistant through an arbitrary number
// of server connections
//
typedef struct {
    // connection information
    client_connection_state_t state;

    // network stuff
    network_channel_t network_channel;

    // private userinfo for sending to masterless servers
    char user_info[INFO_STRING_MAX];

    char server_name[OPERATING_SYSTEM_PATH_MAX]; // name of server from original connect

    int32_t query_port;

    FILE *download; // file transfer from server
    char download_temporary_name[OPERATING_SYSTEM_PATH_MAX];
    char download_name[OPERATING_SYSTEM_PATH_MAX];
    int32_t download_number;
    download_type_t download_type;
    int32_t download_percent;

    // demo loop control
    int32_t demo_number;                  // -1 = don't play demos
    char demos[DEMOS_MAX][DEMO_NAME_MAX]; // when not playing

    // demo recording info must be here, because record is started before
    // entering a map (and clearing client_state_t)
    bool demo_recording;
    bool demo_playback;
    bool timedemo;
    FILE *demo_file;
    float timedemo_last_frame;    // to meter out one message a frame
    int32_t timedemo_start_frame; // host_frame_count at start
    float timedemo_start_time;    // realtime at second frame of timedemo

    int32_t challenge;

    float latency; // rolling average
} client_static_t;

extern client_static_t client_static;

//
// the client_state_t structure is wiped completely at every
// server signon
//
typedef struct {
    int32_t server_count; // server identification for prespawns

    char server_info[SERVER_INFO_STRING_MAX];

    int32_t parse_count;    // server message counter
    int32_t valid_sequence; // this is the sequence number of the last good
                            // packetentity_t we got.  If this is 0, we can't
                            // render a frame yet
    int32_t move_messages;  // since connecting to this server
                            // throw out the first couple, so the player
                            // doesn't accidentally do something the
                            // first frame

    bool spectator;

    double ping_request_last; // while showing scoreboard
    double server_message_last;

    // sentcmds[client_state.network_channel.outgoing_sequence & UPDATE_MASK] = cmd
    frame_t frames[UPDATE_BACKUP];

    // information for local display
    int32_t stats[CLIENT_STATS_MAX]; // health, etc
    float item_get_time[32];         // client_state.time of aquiring item, for blinking
    float face_animation_time;       // use anim frame if client_state.time < this

    color_shift_t color_shifts[COLOR_SHIFTS_COUNT];          // color shifts for damage, powerups
    color_shift_t color_shifts_previous[COLOR_SHIFTS_COUNT]; // and content types

    // the client maintains its own idea of view angles, which are
    // sent to the server each frame.  And only reset at level change
    // and teleport times
    vector_3_t view_angles;

    // the client simulates or interpolates movement to get these values
    double time; // this is the time value that the client
                 // is rendering at.  allways <= realtime
    vector_3_t simulated_origin;
    vector_3_t simulated_velocity;
    vector_3_t simulated_angles;

    // pitch drifting vars
    float pitch_velocity;
    bool no_drift;
    float drift_move;
    double stop_last;

    float crouch; // local amount for smoothing stepups

    bool paused; // send over by server

    float punch_angle; // temporar yview kick from weapon firing

    int32_t intermission;   // don't change view angle, full screen, etc
    int32_t completed_time; // latched ffrom time at intermission start

    //
    // information that is static for the entire time connected to a server
    //
    char model_name[MODELS_MAX][QUAKE_PATH_MAX];
    char sound_name[SOUNDS_MAX][QUAKE_PATH_MAX];

    struct model_t *model_precache[MODELS_MAX];
    struct sound_effect_t *sound_precache[SOUNDS_MAX];

    char level_name[40]; // for display on solo scoreboard
    int32_t player_number;

    // refresh related state
    struct model_t *world_model; // cl_entitites[0].model
    struct entity_fragment_t *free_entity_fragments;
    int32_t entities_count; // stored bottom up in cl_entities array
    int32_t statics_count;  // stored top down in cl_entitiers

    int32_t cd_track; // cd audio

    client_entity_t view_model_entity; // weapon model

    // all player information
    player_info_t players[CLIENTS_MAX];
} client_state_t;

//
// console_variables
//
extern console_variable_t client_up_speed;
extern console_variable_t client_forward_speed;
extern console_variable_t client_back_speed;
extern console_variable_t client_side_speed;

extern console_variable_t client_move_speed_key;

extern console_variable_t client_yaw_speed;
extern console_variable_t client_pitch_speed;

extern console_variable_t client_angle_speed_key;

extern console_variable_t client_show_network;
extern console_variable_t client_status_bar;
extern console_variable_t client_hud_swap;

extern console_variable_t client_pitch_drift_speed;
extern console_variable_t look_spring;
extern console_variable_t look_strafe;
extern console_variable_t sensitivity;

extern console_variable_t mouse_pitch;
extern console_variable_t mouse_yaw;
extern console_variable_t mouse_forward;
extern console_variable_t mouse_side;

extern console_variable_t windowed_mouse;

extern console_variable_t client_name;

constexpr int32_t STATIC_ENTITIES_MAX = 128; // torches, etc

extern client_state_t client_state;

// FIXME, allocate dynamically
extern entity_state_t client_baselines[EDICTS_MAX];
extern entity_fragment_t client_entity_fragments[ENTITY_FRAGMENTS_MAX];
extern client_entity_t client_static_entities[STATIC_ENTITIES_MAX];
extern light_style_t client_light_style[LIGHT_STYLES_MAX];
extern dynamic_light_t client_dynamic_lights[DYNAMIC_LIGHTS_MAX];

extern bool no_master;
extern float server_version; // version of server we connected to

//=============================================================================

//
// cl_main
//
[[nodiscard]] dynamic_light_t *client_dynamic_light_allocate(int32_t key);
void client_lights_decay(void);

void client_initialize(void);
void host_configuration_write(void);

void client_connection_establish(const char *host);

void client_disconnect(void);
void client_demo_next(void);
[[nodiscard]] bool client_demo_behind(void);

void client_server_connect_begin(void);

constexpr int32_t VISIBLE_EDICTS_MAX = 256;
extern int32_t client_visible_edicts_count, client_visibility_edicts_count_old;
extern client_entity_t *client_visible_edicts, *client_visibility_edicts_old;
extern client_entity_t client_visibility_edicts_list[2][VISIBLE_EDICTS_MAX];

extern const char EYES_MODEL_NAME[], PLAYER_MODEL_NAME[];

//
// cl_input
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

void client_packets_read(void);

[[nodiscard]] int32_t client_server_read(void);
void client_server_write(user_command_t *command);
void client_move_base(user_command_t *command);

[[nodiscard]] float client_key_state(key_button_t *key);
[[nodiscard]] const char *key_number_to_string(int32_t key_number);

//
// client_demo.cpp
//
void client_playback_stop(void);
[[nodiscard]] bool client_message_get(void);
void client_demo_command_write(user_command_t *previous_command);

//
// client_parse.cpp
//
constexpr int32_t NETWORK_TIMINGS = 256;
constexpr int32_t NETWORK_TIMINGS_MASK = 255;
extern int32_t packet_latency[NETWORK_TIMINGS];
[[nodiscard]] int32_t client_network_calculate(void);
void client_server_message_parse(void);
void client_translation_new(int32_t slot);
[[nodiscard]] bool client_file_download_check(char *file_name);
[[nodiscard]] bool client_upload_is_active(void);
void client_upload_start(uint8_t *data, int32_t size);

//
// view.c
//
void view_pitch_drift_stop(void);

void view_render(void);
void view_palette_update(void);
void view_register(void);
void view_damage_parse(void);
void view_contents_color_set(int32_t contents);
void view_blend_calculate(void);

//
// cl_tent
//
void client_temporary_entities_initialize(void);
void client_temporary_entities_clear(void);

//
// client_entities.cpp
//
void client_solid_players_set(int32_t player_number);
void client_player_prediction_set_up(bool do_progs_edict);
void client_entities_emit(void);
void client_projectiles_clear(void);
void client_projectiles_parse(void);
void client_packet_entities_parse(bool delta);
void client_solid_entities_set(void);
void client_player_info_parse(void);

//
// client_prediction.cpp
//
void client_prediction_initialize(void);
void client_move_predict(void);
void client_user_command_predict(
    player_state_t *from, player_state_t *to, user_command_t *user_command, bool spectator
);

//
// client_camera.cpp
//
constexpr int32_t CAMERA_NONE = 0;
constexpr int32_t CAMERA_TRACK = 1;

extern int32_t automatic_camera;
extern int32_t spec_track; // player# of who we are tracking

[[nodiscard]] bool camera_view_model_draw(void);
[[nodiscard]] bool camera_player_draw(int32_t player_number);
void camera_track(user_command_t *command);
void camera_move_finish(user_command_t *command);
void camera_reset(void);
void client_camera_initialize(void);

//
// skin.c
//

typedef struct {
    char manufacturer;
    char version;
    char encoding;
    char bits_per_pixel;
    uint16_t x_min, y_min, x_max, y_max;
    uint16_t horizontal_resolution, vertical_resolution;
    uint8_t palette[48];
    char reserved;
    char color_planes;
    uint16_t bytes_per_line;
    uint16_t palette_type;
    char filler[58];
    uint8_t data; // unbounded
} pcx_t;

void skin_find(player_info_t *player_info);
[[nodiscard]] uint8_t *skin_cache(skin_t *skin);
void skin_download_next(void);

constexpr int32_t REMOTE_SCREENSHOT_WIDTH = 320;
constexpr int32_t REMOTE_SCREENSHOT_HEIGHT = 200;

extern console_variable_t show_frames_per_second;
extern int32_t frames_per_second_count;
extern console_variable_t client_predict_players;
extern console_variable_t client_predict_players_2;
extern console_variable_t client_solid_players;
extern int32_t parse_count_model;
extern double parse_count_time;
extern int32_t client_player_index;
extern int32_t client_flag_index;
extern int32_t client_spike_index;
[[nodiscard]] client_entity_t *client_temporary_entity_new(void);
extern console_variable_t base_skin;
extern console_variable_t no_skins;

#endif // CLIENT_H
