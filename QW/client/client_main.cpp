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
// client_main.cpp  -- client main loop

#include "quake_definitions.h"
#include "loop_bound.h"
#include <netinet/in.h>
#include <ctype.h>

// we need to declare some mouse variables here, because the menu system
// references them even when on a unix system.

bool noclip_angle_hack; // remnant from old quake

static console_variable_t remote_console_password = {"rcon_password", "", false};

static console_variable_t remote_console_address = {"rcon_address", ""};

static console_variable_t client_timeout = {"cl_timeout", "60"};

console_variable_t client_show_network = {"cl_shownet", "0"}; // can be 0, 1, or 2

console_variable_t client_status_bar = {"cl_sbar", "0", true};
console_variable_t client_hud_swap = {"cl_hudswap", "0", true};
static console_variable_t client_frames_per_second_max = {"cl_maxfps", "0", true};

console_variable_t look_spring = {"lookspring", "0", true};
console_variable_t look_strafe = {"lookstrafe", "0", true};
console_variable_t sensitivity = {"sensitivity", "3", true};

console_variable_t mouse_pitch = {"m_pitch", "0.022", true};
console_variable_t mouse_yaw = {"m_yaw", "0.022"};
console_variable_t mouse_forward = {"m_forward", "1"};
console_variable_t mouse_side = {"m_side", "0.8"};

static console_variable_t entity_latency = {"entlatency", "20"};
console_variable_t client_predict_players = {"cl_predict_players", "1"};
console_variable_t client_predict_players_2 = {"cl_predict_players2", "1"};
console_variable_t client_solid_players = {"cl_solid_players", "1"};

static console_variable_t local_identifier = {"localid", ""};

static bool allow_remote_command = true;

//
// info mirrors
//
console_variable_t password = {"password", "", false, true};
static console_variable_t spectator = {"spectator", "", false, true};
console_variable_t client_name = {"name", "unnamed", true, true};
static console_variable_t team = {"team", "", true, true};
static console_variable_t skin = {"skin", "", true, true};
static console_variable_t top_color = {"topcolor", "0", true, true};
static console_variable_t bottom_color = {"bottomcolor", "0", true, true};
static console_variable_t rate = {"rate", "2500", true, true};
static console_variable_t no_aim = {"noaim", "0", true, true};
static console_variable_t message_level = {"msg", "1", true, true};

extern console_variable_t client_high_track;

client_static_t client_static;
client_state_t client_state;

entity_state_t client_baselines[EDICTS_MAX];
entity_fragment_t client_entity_fragments[ENTITY_FRAGMENTS_MAX];
client_entity_t client_static_entities[STATIC_ENTITIES_MAX];
light_style_t client_light_style[LIGHT_STYLES_MAX];
dynamic_light_t client_dynamic_lights[DYNAMIC_LIGHTS_MAX];

// refresh list
// this is double buffered so the last frame
// can be scanned for oldorigins of trailing objects
int32_t client_visible_edicts_count, client_visibility_edicts_count_old;
client_entity_t *client_visible_edicts, *client_visibility_edicts_old;
client_entity_t client_visibility_edicts_list[2][VISIBLE_EDICTS_MAX];

static double connect_time;           // for connection retransmits
static bool connect_idle = true;      // no connection attempt in progress
static bool connect_send_now = false; // attempt started: send without waiting

quake_parameters_t host_parameters;

bool host_initialized; // true if into command execution
bool no_master;

double host_frame_time;
double real_time;            // without any filtering or bounding
static double real_time_old; // last frame run
int32_t host_frame_count;

static int32_t host_hunk_level;

uint8_t *host_base_palette;
uint8_t *host_color_map;

static console_variable_t host_speeds = {"host_speeds", "0"};  // set for running times
console_variable_t show_frames_per_second = {"show_fps", "0"}; // set for running times
console_variable_t developer = {"developer", "0"};

int32_t frames_per_second_count;

host_error_state_t host_error_state;

void master_connect_command(void);

float server_version = 0; // version of server we connected to

const char EYES_MODEL_NAME[] = "emodel";
const char PLAYER_MODEL_NAME[] = "pmodel";

/*
==================
client_quit_command
==================
*/
void client_quit_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    menu_quit_command();
}

/*
=======================
client_version_command
======================
*/
void client_version_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    console_printf("Version %4.2f\n", VERSION);
    console_printf("Exe: " __TIME__ " " __DATE__ "\n");
}

/*
=======================
client_connect_packet_send

called by client_connect_command and client_resend_check
======================
*/
static void client_connect_packet_send(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(strlen(client_static.server_name) < sizeof(client_static.server_name));
    assert_true(strlen(client_static.user_info) < sizeof(client_static.user_info));
    // JACK: Fixed bug where DNS lookups would cause two connects real fast
    //       Now, adds lookup time to the connect time.
    //		 Should I add it to realtime instead?!?!

    if (client_static.state != CLIENT_CONNECTION_STATE_DISCONNECTED) {
        return;
    }

    double time_first = system_double_time();

    network_address_t address;
    if (!network_string_to_address(client_static.server_name, &address)) {
        console_printf("Bad server address\n");
        connect_idle = true;
        return;
    }

    if (!network_client_is_legal(&address)) {
        console_printf("Illegal server address\n");
        connect_idle = true;
        return;
    }

    if (address.port == 0) {
        address.port = static_cast<uint16_t>(endian_big_short(27500));
    }
    double time_second = system_double_time();

    connect_idle = false;
    connect_send_now = false;
    connect_time = real_time + time_second - time_first; // for retransmit requests

    client_static.query_port = static_cast<int32_t>(console_variable_value("qport"));

    info_value_set_star(
        client_static.user_info, "*ip", network_address_to_string(address), INFO_STRING_MAX
    );

    //	console_printf ("Connecting to %s...\n", client_static.server_name);
    char data[2048];
    string_format(
        data,
        "%c%c%c%cconnect %i %i %i \"%s\"\n",
        255,
        255,
        255,
        255,
        PROTOCOL_VERSION,
        client_static.query_port,
        client_static.challenge,
        client_static.user_info
    );
    network_packet_send(static_cast<int32_t>(strlen(data)), data, address);
}

/*
=================
client_resend_check

Resend a connect message if the last one has timed out

=================
*/
static void client_resend_check(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(strlen(client_static.server_name) < sizeof(client_static.server_name));
    assert_true(real_time >= 0.0);

    if (connect_idle) {
        return;
    }
    if (client_static.state != CLIENT_CONNECTION_STATE_DISCONNECTED) {
        return;
    }
    if (!connect_send_now && real_time - connect_time < 5.0) {
        return;
    }

    double time_first = system_double_time();
    network_address_t address;
    if (!network_string_to_address(client_static.server_name, &address)) {
        console_printf("Bad server address\n");
        connect_idle = true;
        return;
    }
    if (!network_client_is_legal(&address)) {
        console_printf("Illegal server address\n");
        connect_idle = true;
        return;
    }

    if (address.port == 0) {
        address.port = static_cast<uint16_t>(endian_big_short(27500));
    }
    double time_second = system_double_time();

    connect_idle = false;
    connect_send_now = false;
    connect_time = real_time + time_second - time_first; // for retransmit requests

    console_printf("Connecting to %s...\n", client_static.server_name);
    char data[2048];
    string_format(data, "%c%c%c%cgetchallenge\n", 255, 255, 255, 255);
    network_packet_send(static_cast<int32_t>(strlen(data)), data, address);
}

void client_server_connect_begin(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(strlen(client_static.server_name) < sizeof(client_static.server_name));
    connect_idle = false;
    connect_send_now = true;
    client_resend_check();
}

/*
================
client_connect_command

================
*/
void client_connect_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    if (command_argument_count_get() != 2) {
        console_printf("usage: connect <server>\n");
        return;
    }

    char *map_name = command_argument_get(1);

    client_disconnect();

    string_copy_count(client_static.server_name, map_name, sizeof(client_static.server_name) - 1);
    client_server_connect_begin();
}

/*
=====================
client_remote_console_command

  Send the rest of the command line over as
  an unconnected command.
=====================
*/
void client_remote_console_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(remote_console_address.string != nullptr);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    if (!remote_console_password.string) {
        console_printf(
            "You must set 'rcon_password' before\n"
            "issuing an rcon command.\n"
        );
        return;
    }

    char message[1024];
    message[0] = static_cast<char>(0xff);
    message[1] = static_cast<char>(0xff);
    message[2] = static_cast<char>(0xff);
    message[3] = static_cast<char>(0xff);
    message[4] = 0;

    string_append(message, "rcon ");

    string_append(message, remote_console_password.string);
    string_append(message, " ");

    for (int32_t i = 1; i < loop_bound_check(command_argument_count_get(), ARGUMENTS_MAX); i++) {
        string_append(message, command_argument_get(i));
        string_append(message, " ");
    }

    network_address_t to;
    if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED) {
        to = client_static.network_channel.remote_address;
    } else {
        if (!strlen(remote_console_address.string)) {
            console_printf(
                "You must either be connected,\n"
                "or set the 'rcon_address' cvar\n"
                "to issue rcon commands\n"
            );

            return;
        }
        // an address that does not resolve leaves the zeroed destination, which sends nowhere.
        (void)network_string_to_address(remote_console_address.string, &to);
    }

    network_packet_send(static_cast<int32_t>(strlen(message) + 1), message, to);
}

/*
=====================
client_state_clear

=====================
*/
void client_state_clear(void) {
    assert_true(host_hunk_level >= 0);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    sound_all_stop(true);

    console_debug_printf("Clearing memory\n");
    surface_cache_flush();
    model_clear_all();
    if (host_hunk_level) { // FIXME: check this...
        hunk_low_mark_free_to(host_hunk_level);
    }

    client_temporary_entities_clear();

    // wipe the entire cl structure
    memory_set(&client_state, 0, sizeof(client_state));

    sized_buffer_clear(&client_static.network_channel.message);

    // clear other arrays
    memory_set(client_entity_fragments, 0, sizeof(client_entity_fragments));
    memory_set(client_dynamic_lights, 0, sizeof(client_dynamic_lights));
    memory_set(client_light_style, 0, sizeof(client_light_style));

    //
    // allocate the efrags and chain together into a free list
    //
    client_state.free_entity_fragments = client_entity_fragments;
    int32_t i;
    for (i = 0; i < ENTITY_FRAGMENTS_MAX - 1; i++) {
        client_state.free_entity_fragments[i].entity_next =
            &client_state.free_entity_fragments[i + 1];
    }
    client_state.free_entity_fragments[i].entity_next = NULL;
}

/*
=====================
client_disconnect

Sends a disconnect message to the server
This is also called on host_error_raise, so it shouldn't cause any errors
=====================
*/
void client_disconnect(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(client_static.demo_number >= -1 && client_static.demo_number <= DEMOS_MAX);
    uint8_t final[10];

    connect_idle = true;

    // stop sounds (especially looping!)
    sound_all_stop(true);

    // if running a local server, shut it down
    if (client_static.demo_playback) {
        client_playback_stop();
    } else if (client_static.state != CLIENT_CONNECTION_STATE_DISCONNECTED) {
        if (client_static.demo_recording) {
            client_stop_command();
        }

        final[0] = CLIENT_TO_SERVER_STRING_COMMAND;
        string_copy_bounded(reinterpret_cast<char *>(final) + 1, sizeof(final) - 1, "drop");
        network_channel_transmit(&client_static.network_channel, 6, final);
        network_channel_transmit(&client_static.network_channel, 6, final);
        network_channel_transmit(&client_static.network_channel, 6, final);

        client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;

        client_static.demo_playback = client_static.demo_recording = client_static.timedemo = false;
    }
    camera_reset();

    if (client_static.download) {
        file_close(client_static.download);
        client_static.download = NULL;
    }

    client_upload_stop();
}

void client_disconnect_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    client_disconnect();
}

/*
====================
client_user_command

user <name or userid>

Dump userdata / masterdata for a user
====================
*/
void client_user_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    if (command_argument_count_get() != 2) {
        console_printf("Usage: user <username / userid>\n");
        return;
    }

    int32_t user_identifier = string_integer_parse(command_argument_get(1));

    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        if (!client_state.players[i].name[0]) {
            continue;
        }
        if (client_state.players[i].user_identifier == user_identifier ||
            !strcmp(client_state.players[i].name, command_argument_get(1))) {
            info_print(client_state.players[i].user_info);
            return;
        }
    }
    console_printf("User not in server.\n");
}

/*
====================
client_users_command

Dump userids for all current players
====================
*/
void client_users_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    int32_t character = 0;
    console_printf("userid frags name\n");
    console_printf("------ ----- ----\n");
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        if (client_state.players[i].name[0]) {
            console_printf(
                "%6i %4i %s\n",
                client_state.players[i].user_identifier,
                client_state.players[i].frags,
                client_state.players[i].name
            );
            character++;
        }
    }

    console_printf("%i total users\n", character);
}

void client_color_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(strlen(client_static.user_info) < sizeof(client_static.user_info));
    // just for quake compatability...

    if (command_argument_count_get() == 1) {
        console_printf(
            "\"color\" is \"%s %s\"\n",
            info_value_get(client_static.user_info, "topcolor"),
            info_value_get(client_static.user_info, "bottomcolor")
        );
        console_printf("color <0-13> [0-13]\n");
        return;
    }

    int32_t bottom;
    int32_t top;
    if (command_argument_count_get() == 2) {
        top = bottom = string_integer_parse(command_argument_get(1));
    } else {
        top = string_integer_parse(command_argument_get(1));
        bottom = string_integer_parse(command_argument_get(2));
    }

    top &= 15;
    if (top > 13) {
        top = 13;
    }
    bottom &= 15;
    if (bottom > 13) {
        bottom = 13;
    }

    char number[16];
    string_format(number, "%i", top);
    console_variable_set("topcolor", number);
    string_format(number, "%i", bottom);
    console_variable_set("bottomcolor", number);
}

/*
==================
client_full_server_info_command

Sent by server when serverinfo changes
==================
*/
void client_full_server_info_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(strlen(client_state.server_info) < sizeof(client_state.server_info));

    if (command_argument_count_get() != 2) {
        console_printf("usage: fullserverinfo <complete info string>\n");
        return;
    }

    string_copy(client_state.server_info, command_argument_get(1));

    const char *cursor;
    cursor = info_value_get(client_state.server_info, "*vesion");
    if (cursor != nullptr && *cursor != 0) {
        float vector = string_to_float(cursor);
        if (static_cast<bool>(vector)) {
            if (!static_cast<bool>(server_version)) {
                console_printf("Version %1.2f Server\n", static_cast<double>(vector));
            }
            server_version = vector;
        }
    }
}

/*
==================
client_full_info_command

Allow clients to change userinfo
==================
Casey was here :)
*/
void client_full_info_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(strlen(client_static.user_info) < sizeof(client_static.user_info));
    char key[512];
    char value[512];

    if (command_argument_count_get() != 2) {
        console_printf("fullinfo <complete info string>\n");
        return;
    }

    char *string = command_argument_get(1);
    if (*string == '\\') {
        string++;
    }
    for (int32_t pair = 0; loop_iteration_check(*string != 0, pair, INFO_STRING_MAX); pair++) {
        char *origin = key;
        for (int32_t length = 0; loop_iteration_check(
                 *string != 0 && *string != '\\', length, static_cast<int32_t>(sizeof(key)) - 1
             );
             length++) {
            *origin++ = *string++;
        }
        *origin = 0;

        if (!*string) {
            console_printf("MISSING VALUE\n");
            return;
        }

        origin = value;
        string++;
        for (int32_t length = 0; loop_iteration_check(
                 *string != 0 && *string != '\\', length, static_cast<int32_t>(sizeof(value)) - 1
             );
             length++) {
            *origin++ = *string++;
        }
        *origin = 0;

        if (*string) {
            string++;
        }

        if (!strcasecmp(key, PLAYER_MODEL_NAME) || !strcasecmp(key, EYES_MODEL_NAME)) {
            continue;
        }

        info_value_set(client_static.user_info, key, value, INFO_STRING_MAX);
    }
}

/*
==================
client_info_set_command

Allow clients to change userinfo
==================
*/
void client_info_set_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(strlen(client_static.user_info) < sizeof(client_static.user_info));
    if (command_argument_count_get() == 1) {
        info_print(client_static.user_info);
        return;
    }
    if (command_argument_count_get() != 3) {
        console_printf("usage: setinfo [ <key> <value> ]\n");
        return;
    }
    if (!strcasecmp(command_argument_get(1), PLAYER_MODEL_NAME) ||
        !strcmp(command_argument_get(1), EYES_MODEL_NAME)) {
        return;
    }

    info_value_set(
        client_static.user_info, command_argument_get(1), command_argument_get(2), INFO_STRING_MAX
    );
    if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED) {
        command_forward_to_server();
    }
}

/*
====================
client_packet_command

packet <destination> <contents>

Contents allows \n escape character
====================
*/
void client_packet_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    if (command_argument_count_get() != 3) {
        console_printf("packet <destination> <contents>\n");
        return;
    }

    network_address_t address;
    if (!network_string_to_address(command_argument_get(1), &address)) {
        console_printf("Bad address\n");
        return;
    }

    char *input = command_argument_get(2);
    char send[2048];
    char *output = send + 4;
    send[0] = send[1] = send[2] = send[3] = static_cast<char>(0xff);

    int32_t length = static_cast<int32_t>(strlen(input));
    assert_true(length < static_cast<int32_t>(sizeof(send)) - 4);
    for (int32_t i = 0; i < loop_bound_check(length, static_cast<int32_t>(sizeof(send))); i++) {
        if (input[i] == '\\' && input[i + 1] == 'n') {
            *output++ = '\n';
            i++;
        } else {
            *output++ = input[i];
        }
    }
    *output = 0;
    assert_true(output - send <= static_cast<int32_t>(sizeof(send)) - 1);

    network_packet_send(output - send, send, address);
}

/*
=====================
client_demo_next

Called to play the next demo in the demo loop
=====================
*/
void client_demo_next(void) {
    assert_true(client_static.demo_number >= -1 && client_static.demo_number <= DEMOS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);

    if (client_static.demo_number == -1) {
        return; // don't play demos
    }

    if (client_static.demo_number == DEMOS_MAX ||
        !client_static.demos[client_static.demo_number][0]) {
        client_static.demo_number = 0;
        if (!client_static.demos[client_static.demo_number][0]) {
            //			console_printf ("No demos listed with startdemos\n");
            client_static.demo_number = -1;
            return;
        }
    }

    char string[1024];
    string_format(string, "playdemo %s\n", client_static.demos[client_static.demo_number]);
    command_buffer_text_insert(string);
    client_static.demo_number++;
}

/*
=================
client_changing_command

Just sent as a hint to the client that they should
drop to full console
=================
*/
void client_changing_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    if (client_static.download) { // don't change when downloading
        return;
    }

    sound_all_stop(true);
    client_state.intermission = 0;
    client_static.state =
        CLIENT_CONNECTION_STATE_CONNECTED; // not active anymore, but not disconnected
    console_printf("\nChanging map...\n");
}

/*
=================
client_reconnect_command

The server is changing levels
=================
*/
void client_reconnect_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(strlen(client_static.server_name) < sizeof(client_static.server_name));
    if (client_static.download) { // don't change when downloading
        return;
    }

    sound_all_stop(true);

    if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
        console_printf("reconnecting...\n");
        message_char_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        message_string_write(&client_static.network_channel.message, "new");
        return;
    }

    if (!*client_static.server_name) {
        console_printf("No server to reconnect to...\n");
        return;
    }

    client_disconnect();
    client_server_connect_begin();
}

/*
=================
client_connectionless_packet

Responses to broadcasts, etc
=================
*/
static void client_connectionless_connection_accept(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(network_message.data != nullptr);
    console_printf("connection\n");
    if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED) {
        if (!client_static.demo_playback) {
            console_printf("Dup connect received.  Ignored.\n");
        }
        return;
    }
    network_channel_setup(&client_static.network_channel, network_from, client_static.query_port);
    message_char_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    message_string_write(&client_static.network_channel.message, "new");
    client_static.state = CLIENT_CONNECTION_STATE_CONNECTED;
    console_printf("Connected.\n");
    allow_remote_command = false; // localid required now for remote cmds
}

// Remote command from the gui front end.
static void client_connectionless_remote_command(void) {
    assert_true(network_message.data != nullptr);
    assert_true(network_message.size_current <= network_message.size_max);

    console_printf("client command\n");

    if ((*reinterpret_cast<uint32_t *>(network_from.ip) !=
             *reinterpret_cast<uint32_t *>(network_local_address.ip) &&
         *reinterpret_cast<uint32_t *>(network_from.ip) != htonl(INADDR_LOOPBACK))) {
        console_printf("Command packet from remote host.  Ignored.\n");
        return;
    }
    char *string = message_string_read();

    char command_line[2048];
    string_copy_count(command_line, string, sizeof(command_line) - 1);
    command_line[sizeof(command_line) - 1] = 0;

    string = message_string_read();

    for (int32_t length = 0;
         loop_iteration_check(*string != 0 && isspace(*string) != 0, length, MESSAGE_LENGTH_MAX);
         length++) {
        string++;
    }
    for (int32_t length = 0; loop_iteration_check(
             *string != 0 && isspace(string[strlen(string) - 1]) != 0, length, MESSAGE_LENGTH_MAX
         );
         length++) {
        string[strlen(string) - 1] = 0;
    }

    if (!allow_remote_command &&
        (!*local_identifier.string || strcmp(local_identifier.string, string) != 0)) {
        if (!*local_identifier.string) {
            console_printf("===========================\n");
            console_printf(
                "Command packet received from local host, but no "
                "localid has been set.  You may need to upgrade your server "
                "browser.\n"
            );
            console_printf("===========================\n");
            return;
        }
        console_printf("===========================\n");
        console_printf(
            "Invalid localid on command packet received from local host. "
            "\n|%s| != |%s|\n"
            "You may need to reload your server browser and QuakeWorld.\n",
            string,
            local_identifier.string
        );
        console_printf("===========================\n");
        console_variable_set("localid", "");
        return;
    }

    command_buffer_text_add(command_line);
    allow_remote_command = false;
}

static void client_connectionless_ping_answer(void) {
    assert_true(network_message.data != nullptr);
    assert_true(network_message.size_current >= 0);

    console_printf("ping\n");

    char data[6];
    data[0] = static_cast<char>(0xff);
    data[1] = static_cast<char>(0xff);
    data[2] = static_cast<char>(0xff);
    data[3] = static_cast<char>(0xff);
    data[4] = ANY_TO_ANY_ACKNOWLEDGE;
    data[5] = 0;

    network_packet_send(6, &data, network_from);
}

static void client_connectionless_packet(void) {
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    assert_true(network_message.data != nullptr);

    message_reading_begin();
    // the value of the skipped -1 marker is not needed.
    (void)message_long_read(); // skip the -1

    const int32_t character = message_byte_read();
    if (!client_static.demo_playback) {
        console_printf("%s: ", network_address_to_string(network_from));
    }
    //	console_debug_printf ("%s", network_message.data + 5);
    if (character == SERVER_TO_CLIENT_CONNECTION) {
        client_connectionless_connection_accept();
        return;
    }
    if (character == ANY_TO_CLIENT_COMMAND) {
        client_connectionless_remote_command();
        return;
    }
    // print command from somewhere
    if (character == ANY_TO_CLIENT_PRINT) {
        console_printf("print\n");

        console_print(message_string_read());
        return;
    }

    // ping from somewhere
    if (character == ANY_TO_ANY_PING) {
        client_connectionless_ping_answer();
        return;
    }

    if (character == SERVER_TO_CLIENT_CHALLENGE) {
        console_printf("challenge\n");

        client_static.challenge = string_integer_parse(message_string_read());
        client_connect_packet_send();
        return;
    }

    console_printf("unknown:  %c\n", character);
}

/*
=================
client_packets_read
=================
*/
void client_packets_read(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(client_static.network_channel.message.size_current >= 0);
    //	while (network_packet_get ())
    for (int32_t packet = 0;
         loop_iteration_check(client_message_get(), packet, NETWORK_PACKETS_PER_PASS_MAX);
         packet++) {
        //
        // remote command packet
        //
        if (*reinterpret_cast<int32_t *>(network_message.data) == -1) {
            client_connectionless_packet();
            continue;
        }

        if (network_message.size_current < 8) {
            console_printf("%s: Runt packet\n", network_address_to_string(network_from));
            continue;
        }

        //
        // packet from server
        //
        if (!client_static.demo_playback &&
            !network_address_compare(network_from, client_static.network_channel.remote_address)) {
            console_debug_printf(
                "%s:sequenced packet without connection\n", network_address_to_string(network_from)
            );
            continue;
        }
        if (!network_channel_process(&client_static.network_channel)) {
            continue; // wasn't accepted for some reason
        }
        client_server_message_parse();
        if (host_error_state.pending) {
            return;
        }

        //		if (client_static.demo_playback && client_static.state >= CLIENT_CONNECTION_STATE_ACTIVE && !client_demo_behind())
        //			return;
    }

    //
    // check timeout
    //
    if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED &&
        real_time - static_cast<double>(client_static.network_channel.received_last) >
            static_cast<double>(client_timeout.value)) {
        console_printf("\nServer connection timed out.\n");
        client_disconnect();
        return;
    }
}

//=============================================================================

/*
=====================
client_download_command
=====================
*/
void client_download_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    char *slash;

    if (client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED) {
        console_printf("Must be connected.\n");
        return;
    }

    if (command_argument_count_get() != 2) {
        console_printf("Usage: download <datafile>\n");
        return;
    }

    string_format(
        client_static.download_name, "%s/%s", file_game_directory, command_argument_get(1)
    );

    char *cursor = client_static.download_name;
    for (int32_t iteration = 0; loop_iteration_check(
             true, iteration, static_cast<int32_t>(sizeof(client_static.download_name))
         );
         iteration++) {
        slash = strchr(cursor, '/');
        if (slash != NULL) {
            *slash = 0;
            system_directory_make(client_static.download_name);
            *slash = '/';
            cursor = slash + 1;
        } else {
            break;
        }
    }

    string_copy(client_static.download_temporary_name, client_static.download_name);
    client_static.download = fopen(client_static.download_name, "wb");
    client_static.download_type = DOWNLOAD_TYPE_SINGLE;

    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    sized_buffer_print(
        &client_static.network_channel.message,
        string_format_temporary("download %s\n", command_argument_get(1))
    );
}

/*
=================
client_initialize
=================
*/
static void client_user_info_defaults_set(void) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED);
    assert_true(!host_initialized);

    info_value_set(client_static.user_info, "name", "unnamed", INFO_STRING_MAX);
    info_value_set(client_static.user_info, "topcolor", "0", INFO_STRING_MAX);
    info_value_set(client_static.user_info, "bottomcolor", "0", INFO_STRING_MAX);
    info_value_set(client_static.user_info, "rate", "2500", INFO_STRING_MAX);
    info_value_set(client_static.user_info, "msg", "1", INFO_STRING_MAX);
    char text[80];
    string_format(text, "%4.2f-%04d", VERSION, build_number_get());
    info_value_set_star(client_static.user_info, "*ver", text, INFO_STRING_MAX);
}

static void client_variables_register(void) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED);
    assert_true(!host_initialized);
    //
    // register our commands
    //
    console_variable_register(&show_frames_per_second);
    console_variable_register(&host_speeds);
    console_variable_register(&developer);

    console_variable_register(&client_warn_command);
    console_variable_register(&client_up_speed);
    console_variable_register(&client_forward_speed);
    console_variable_register(&client_back_speed);
    console_variable_register(&client_side_speed);
    console_variable_register(&client_move_speed_key);
    console_variable_register(&client_yaw_speed);
    console_variable_register(&client_pitch_speed);
    console_variable_register(&client_angle_speed_key);
    console_variable_register(&client_show_network);
    console_variable_register(&client_status_bar);
    console_variable_register(&client_hud_swap);
    console_variable_register(&client_frames_per_second_max);
    console_variable_register(&client_timeout);
    console_variable_register(&look_spring);
    console_variable_register(&look_strafe);
    console_variable_register(&sensitivity);

    console_variable_register(&mouse_pitch);
    console_variable_register(&mouse_yaw);
    console_variable_register(&mouse_forward);
    console_variable_register(&mouse_side);

    console_variable_register(&remote_console_password);
    console_variable_register(&remote_console_address);

    console_variable_register(&entity_latency);
    console_variable_register(&client_predict_players_2);
    console_variable_register(&client_predict_players);
    console_variable_register(&client_solid_players);

    console_variable_register(&local_identifier);

    console_variable_register(&base_skin);
    console_variable_register(&no_skins);

    //
    // info mirrors
    //
    console_variable_register(&client_name);
    console_variable_register(&password);
    console_variable_register(&spectator);
    console_variable_register(&skin);
    console_variable_register(&team);
    console_variable_register(&top_color);
    console_variable_register(&bottom_color);
    console_variable_register(&rate);
    console_variable_register(&message_level);
    console_variable_register(&no_aim);
}

static void client_commands_add(void) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED);
    assert_true(!host_initialized);
    command_add("version", COMMAND_CLIENT_VERSION_COMMAND);

    command_add("changing", COMMAND_CLIENT_CHANGING_COMMAND);
    command_add("disconnect", COMMAND_CLIENT_DISCONNECT_COMMAND);
    command_add("record", COMMAND_CLIENT_RECORD_COMMAND);
    command_add("rerecord", COMMAND_CLIENT_RECORD_AGAIN_COMMAND);
    command_add("stop", COMMAND_CLIENT_STOP_COMMAND);
    command_add("playdemo", COMMAND_CLIENT_DEMO_PLAY_COMMAND);
    command_add("timedemo", COMMAND_CLIENT_TIMEDEMO_COMMAND);

    command_add("skins", COMMAND_SKIN_SKINS_COMMAND);
    command_add("allskins", COMMAND_SKIN_ALL_SKINS_COMMAND);

    command_add("quit", COMMAND_CLIENT_QUIT_COMMAND);

    command_add("connect", COMMAND_CLIENT_CONNECT_COMMAND);
    command_add("reconnect", COMMAND_CLIENT_RECONNECT_COMMAND);

    command_add("rcon", COMMAND_CLIENT_REMOTE_CONSOLE_COMMAND);
    command_add("packet", COMMAND_CLIENT_PACKET_COMMAND);
    command_add("user", COMMAND_CLIENT_USER_COMMAND);
    command_add("users", COMMAND_CLIENT_USERS_COMMAND);

    command_add("setinfo", COMMAND_CLIENT_INFO_SET_COMMAND);
    command_add("fullinfo", COMMAND_CLIENT_FULL_INFO_COMMAND);
    command_add("fullserverinfo", COMMAND_CLIENT_FULL_SERVER_INFO_COMMAND);

    command_add("color", COMMAND_CLIENT_COLOR_COMMAND);
    command_add("download", COMMAND_CLIENT_DOWNLOAD_COMMAND);

    command_add("nextul", COMMAND_CLIENT_UPLOAD_NEXT);
    command_add("stopul", COMMAND_CLIENT_UPLOAD_STOP);

    //
    // forward to server commands
    //
    command_add("kill", COMMAND_FORWARD);
    command_add("pause", COMMAND_FORWARD);
    command_add("say", COMMAND_FORWARD);
    command_add("say_team", COMMAND_FORWARD);
    command_add("serverinfo", COMMAND_FORWARD);

    //
    //  Windows commands
    //
}

void client_initialize(void) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED);
    assert_true(!host_initialized);
    client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;

    client_user_info_defaults_set();

    client_input_initialize();
    client_temporary_entities_initialize();
    client_prediction_initialize();
    client_camera_initialize();
    player_move_initialize();

    client_variables_register();
    client_commands_add();
}

/*
================
host_game_end

Call this to drop to a console without exiting the qwcl. It records a pending
error and returns. The caller must return too, all the way up to host_frame,
which clears it.
================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void host_game_end(const char *message, ...) {
    assert_true(message != nullptr);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    va_list argument_pointer;

    if (host_error_state.pending) {
        system_error("Host_EndGame: an error is already pending");
    }

    va_start(argument_pointer, message);
    string_format_arguments_truncate(
        host_error_state.message, sizeof(host_error_state.message), message, argument_pointer
    );
    va_end(argument_pointer);
    console_printf("\n===========================\n");
    console_printf("Host_EndGame: %s\n", host_error_state.message);
    console_printf("===========================\n\n");

    client_disconnect();

    host_error_state.pending = true;
}

/*
================
host_error_raise

This shuts down the client and exits qwcl
================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) void host_error_raise(const char *error, ...) {
    assert_true(error != nullptr);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    va_list argument_pointer;
    char string[1024];
    static bool in_error = false;

    if (in_error) {
        system_error("Host_Error: recursively entered");
    }
    in_error = true;

    va_start(argument_pointer, error);
    string_format_arguments_truncate(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);
    console_printf("Host_Error: %s\n", string);

    client_disconnect();
    client_static.demo_number = -1;

    in_error = false;

    // FIXME
    system_error("Host_Error: %s\n", string);
}

/*
===============
host_configuration_write

Writes key bindings and archived console_variables to config.cfg
===============
*/
void host_configuration_write(void) {
    assert_true(strlen(file_game_directory) < sizeof(file_game_directory));
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    FILE *file;

    if (host_initialized) {
        file = fopen(string_format_temporary("%s/config.cfg", file_game_directory), "w");
        if (!file) {
            console_printf("Couldn't write config.cfg.\n");
            return;
        }

        key_bindings_write(file);
        console_variable_write_all(file);

        file_close(file);
    }
}

//============================================================================

/*
==================
host_frame

Runs all active servers
==================
*/

// The frame rate cap: the cvar when set, otherwise derived from the network rate.
[[nodiscard]] static float host_frames_per_second_get(void) {
    assert_true(client_frames_per_second_max.string != nullptr);
    assert_true(rate.string != nullptr);
    if (static_cast<bool>(client_frames_per_second_max.value)) {
        return static_cast<float>(double_maximum(
            30.0, double_minimum(static_cast<double>(client_frames_per_second_max.value), 72.0)
        ));
    }
    return static_cast<float>(
        double_maximum(30.0, double_minimum(static_cast<double>(rate.value) / 80.0, 72.0))
    );
}

// Prints the host_speeds timing line.  time_3 carries over to the next frame.
static void host_speeds_print(double time_1, double time_2) {
    assert_true(time_1 >= 0.0);
    assert_true(time_2 >= time_1);
    static double time_3 = 0;
    const int32_t pass_1 = static_cast<int32_t>((time_1 - time_3) * 1000);
    time_3 = system_double_time();
    const int32_t pass_2 = static_cast<int32_t>((time_2 - time_1) * 1000);
    const int32_t pass_3 = static_cast<int32_t>((time_3 - time_2) * 1000);
    console_printf(
        "%3i tot %3i server %3i gfx %3i snd\n", pass_1 + pass_2 + pass_3, pass_1, pass_2, pass_3
    );
}

// Advances the real time by time.  Returns false when the frame rate cap says
// this frame should be skipped.
[[nodiscard]] static bool host_frame_time_advance(float time) {
    assert_true(time >= 0.0F);
    assert_true(real_time >= 0.0);
    // decide the simulation time
    real_time += static_cast<double>(time);
    if (real_time_old > real_time) {
        real_time_old = 0;
    }

    const float frames_per_second = host_frames_per_second_get();

    if (!client_static.timedemo &&
        real_time - real_time_old < 1.0 / static_cast<double>(frames_per_second)) {
        return false; // framerate is too high
    }

    host_frame_time = real_time - real_time_old;
    real_time_old = real_time;
    if (host_frame_time > 0.2) {
        host_frame_time = 0.2;
    }
    return true;
}

// Sends the user commands, predicts the local and other players, and builds the
// refresh entity list.
static void host_frame_entities_prepare(void) {
    assert_true(!host_error_state.pending);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    // send intentions now
    // resend a connection request if necessary
    if (client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED) {
        client_resend_check();
    } else {
        client_command_send();
    }

    // Set up prediction for other players
    client_player_prediction_set_up(false);

    // do client side motion prediction
    client_move_predict();

    // Set up prediction for other players
    client_player_prediction_set_up(true);

    // build a refresh entity list
    client_entities_emit();
}

// Updates the sound listener, and decays lights while in the game.
static void host_audio_update(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(!host_error_state.pending);
    if (client_static.state == CLIENT_CONNECTION_STATE_ACTIVE) {
        sound_update(render_origin, view_plane_normal, view_right, view_up);
        client_lights_decay();
    } else {
        sound_update(vector_3_origin, vector_3_origin, vector_3_origin, vector_3_origin);
    }

    cd_audio_update();
}

static void host_frame_body(float time) {
    assert_true(time >= 0.0F);
    assert_true(!host_error_state.pending);
    static double time_1 = 0;
    static double time_2 = 0;

    if (!host_frame_time_advance(time)) {
        return;
    }

    // get new key events
    system_key_events_send();

    // allow mice or other external controllers to add commands
    input_commands_process();

    // process console commands
    command_buffer_execute();

    // fetch results from server
    client_packets_read();
    if (host_error_state.pending) {
        return;
    }

    host_frame_entities_prepare();

    // update video
    if (static_cast<bool>(host_speeds.value)) {
        time_1 = system_double_time();
    }

    screen_update();

    if (static_cast<bool>(host_speeds.value)) {
        time_2 = system_double_time();
    }

    // update audio
    host_audio_update();

    if (static_cast<bool>(host_speeds.value)) {
        host_speeds_print(time_1, time_2);
    }

    host_frame_count++;
    frames_per_second_count++;
}

/*
==================
host_frame

The frame loop. An error raised anywhere in the frame (host_game_end) has
already done its cleanup and unwound back here, so all that is left is to
forget it.
==================
*/
void host_frame(float time) {
    assert_true(time >= 0.0F);
    assert_true(host_initialized);
    host_frame_body(time);

    // something bad happened, or the server disconnected
    host_error_state.pending = false;
}

//============================================================================

/*
====================
host_initialize
====================
*/
static void host_memory_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_base != nullptr);
    argument_initialize(parameters->argument_count, command_line_argument_values);
    argument_add("-game");
    argument_add("qw");

    system_directory_make("qw");

    if (argument_find("-minmemory")) {
        parameters->memory_size = MEMORY_MIN;
    }

    host_parameters = *parameters;

    if (parameters->memory_size < MEMORY_MIN) {
        system_error(
            "Only %4.1f megs of memory reported, can't execute game",
            static_cast<double>(
                static_cast<float>(parameters->memory_size) / static_cast<float>(0x100000)
            )
        );
    }

    memory_initialize(parameters->memory_base, parameters->memory_size);
}

static void host_subsystems_initialize(const quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_size >= MEMORY_MIN);
    command_buffer_initialize();
    command_initialize();
    view_initialize();

    common_initialize();

    network_initialize(PORT_CLIENT);
    network_channel_initialize();

    wad_file_load("gfx.wad");
    key_initialize();
    console_initialize();
    menu_initialize();
    model_initialize();

    //	console_printf ("Exe: " __TIME__ " " __DATE__ "\n");
    console_printf("%4.1f megs RAM used.\n", parameters->memory_size / (1024 * 1024.0));

    render_textures_initialize();
}

static void host_video_initialize(void) {
    assert_true(host_base_palette == nullptr);
    assert_true(!host_initialized);
    host_base_palette = file_hunk_load("gfx/palette.lmp");
    if (!host_base_palette) {
        system_error("Couldn't load gfx/palette.lmp");
    }
    host_color_map = file_hunk_load("gfx/colormap.lmp");
    if (!host_color_map) {
        system_error("Couldn't load gfx/colormap.lmp");
    }
    input_initialize();
    // a machine without a CD drive is not an error.
    (void)cd_audio_initialize();
    video_initialize(host_base_palette);
    draw_initialize();
    screen_initialize();
    render_initialize();

    //	sound_initialize ();		// sound_initialize is now done as part of VID. Sigh.

    client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;
    status_bar_initialize();
    client_initialize();
}

void host_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_base != nullptr);
    host_memory_initialize(parameters);
    host_subsystems_initialize(parameters);
    host_video_initialize();

    command_buffer_text_insert("exec quake.rc\n");
    command_buffer_text_add(
        "echo Type connect <internet address> or use GameSpy to connect to a game.\n"
    );
    command_buffer_text_add("cl_warncmd 1\n");

    // zero bytes: only the name of the hunk level is recorded.
    (void)hunk_name_allocate(0, "-HOST_HUNKLEVEL-");
    host_hunk_level = hunk_low_mark();

    host_initialized = true;

    console_printf("\nClient Version %4.2f (Build %04d)\n\n", VERSION, build_number_get());

    console_printf(
        "\200\201\201\201\201\201\201 QuakeWorld Initialized \201\201\201\201\201\201\202\n"
    );
}

/*
===============
host_shutdown

FIXME: this is a callback from system_quit and system_error.  It would be better
to run quit through here before the final handoff to the sys code.
===============
*/
void host_shutdown(void) {
    assert_true(host_hunk_level >= 0);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    static bool is_down = false;

    if (is_down) {
        // a failed diagnostic print has no recovery: the terminal is gone.
        (void)printf("recursive shutdown\n");
        return;
    }
    is_down = true;

    host_configuration_write();

    cd_audio_shutdown();
    network_shutdown();
    sound_shutdown();
    input_shutdown();
    if (host_base_palette) {
        video_shutdown();
    }
}
