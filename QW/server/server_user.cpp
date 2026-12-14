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
// server_user.cpp -- server code for moving users

#include <math.h>

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

// lost packets for which the moves are made up: fewer than this many
constexpr int32_t NETWORK_DROP_MOVES_MAX = 20;

edict_t *server_player;

static user_command_t server_command;

// user_command_t.msec is a byte: 255 -> 127 -> 63 -> 31 is three halvings
enum {
    SERVER_RUN_COMMAND_PIECES_MAX = 8
};

static console_variable_t client_roll_speed = {"cl_rollspeed", "200"};
static console_variable_t client_roll_angle = {"cl_rollangle", "2.0"};
static console_variable_t server_spectator_talk = {"sv_spectalk", "1"};

static console_variable_t server_map_check = {"sv_mapcheck", "1"};

/*
============================================================

USER STRINGCMD EXECUTION

host_client and server_player will be valid.
============================================================
*/

//NOTE:  This doesn't go through ClientReliableWrite since it's before the user
//spawns.  These functions are written to not overflow
static void server_back_buffer_discard(const char *command_name) {
    assert_true(host_client != nullptr && command_name != nullptr);
    assert_true(host_client->back_buffer_count >= 0);
    if (host_client->back_buffer_count) {
        console_printf(
            "WARNING %s: [%s] Back buffered (%d0, clearing",
            host_client->name,
            command_name,
            host_client->network_channel.message.size_current
        );
        host_client->back_buffer_count = 0;
        sized_buffer_clear(&host_client->network_channel.message);
    }
}

static void server_move_variables_write(sized_buffer_t *message) {
    if (message == nullptr) { // an explicit test: the static analyzer then knows the path ends
        system_error("server_move_variables_write: null message");
    }
    assert_true(message->data != nullptr);
    // send the movevars
    message_float_write(message, move_variables.gravity);
    message_float_write(message, move_variables.stop_speed);
    message_float_write(message, move_variables.speed_max);
    message_float_write(message, move_variables.spectator_speed_max);
    message_float_write(message, move_variables.accelerate);
    message_float_write(message, move_variables.air_accelerate);
    message_float_write(message, move_variables.water_accelerate);
    message_float_write(message, move_variables.friction);
    message_float_write(message, move_variables.water_friction);
    message_float_write(message, move_variables.entity_gravity);
}

/*
================
server_new_command

Sends the first message from the server to a connected client.
This will be sent on the initial connection and upon each server load.
================
*/
static void server_new_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );
    assert_true(server.state != SERVER_STATE_DEAD);
    if (host_client->state == CLIENT_SLOT_SPAWNED) {
        return;
    }

    host_client->state = CLIENT_SLOT_CONNECTED;
    host_client->connection_started = real_time;

    // send the info about the new client to all connected clients
    //	server_full_client_update (host_client, &server.reliable_datagram);
    //	host_client->sendinfo = true;

    const char *game_directory = info_value_get(server_static.info, "*gamedir");
    if (!game_directory[0]) {
        game_directory = "qw";
    }

    server_back_buffer_discard("SV_New");

    // send the serverdata
    message_byte_write(&host_client->network_channel.message, SERVER_COMMAND_SERVER_DATA);
    message_long_write(&host_client->network_channel.message, PROTOCOL_VERSION);
    message_long_write(&host_client->network_channel.message, server_static.spawn_count);
    message_string_write(&host_client->network_channel.message, game_directory);

    int32_t player_number = edict_to_number(host_client->edict) - 1;
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    if (host_client->spectator) {
        player_number |= 128;
    }
    message_byte_write(&host_client->network_channel.message, player_number);

    // send full levelname
    message_string_write(
        &host_client->network_channel.message, progs_string_get(server.edicts->v.message)
    );

    server_move_variables_write(&host_client->network_channel.message);

    // send music
    message_byte_write(&host_client->network_channel.message, SERVER_TO_CLIENT_CD_TRACK);
    message_byte_write(
        &host_client->network_channel.message, static_cast<int32_t>(server.edicts->v.sounds)
    );

    // send server info string
    message_byte_write(&host_client->network_channel.message, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(
        &host_client->network_channel.message,
        string_format_temporary("fullserverinfo \"%s\"\n", server_static.info)
    );
}

/*
==================
server_sound_list_command
==================
*/
static void server_sound_list_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );

    if (host_client->state != CLIENT_SLOT_CONNECTED) {
        console_printf("soundlist not valid -- allready spawned\n");
        return;
    }

    // handle the case of a level changing while a client was connecting
    if (server_string_to_integer(command_argument_get(1)) != server_static.spawn_count) {
        console_printf("SV_Soundlist_f from different level\n");
        server_new_command();
        return;
    }

    int32_t count = server_string_to_integer(command_argument_get(2));
    // the client chose this index into sound_precache: it must stay inside the array
    if (count < 0 || count >= SOUNDS_MAX - 1) {
        console_printf("SV_Soundlist_f: bad start index %d\n", count);
        server_client_drop(host_client);
        return;
    }

    //NOTE:  This doesn't go through ClientReliableWrite since it's before the user
    //spawns.  These functions are written to not overflow
    if (host_client->back_buffer_count) {
        console_printf(
            "WARNING %s: [SV_Soundlist] Back buffered (%d0, clearing",
            host_client->name,
            host_client->network_channel.message.size_current
        );
        host_client->back_buffer_count = 0;
        sized_buffer_clear(&host_client->network_channel.message);
    }

    message_byte_write(&host_client->network_channel.message, SERVER_COMMAND_SOUND_LIST);
    message_byte_write(&host_client->network_channel.message, count);
    for (; server.sound_precache[1 + count] &&
           host_client->network_channel.message.size_current < (MESSAGE_LENGTH_MAX / 2);
         count++) {
        message_string_write(
            &host_client->network_channel.message, server.sound_precache[1 + count]
        );
    }

    message_byte_write(&host_client->network_channel.message, 0);

    // next msg
    if (server.sound_precache[1 + count]) {
        message_byte_write(&host_client->network_channel.message, count);
    } else {
        message_byte_write(&host_client->network_channel.message, 0);
    }
}

/*
==================
server_model_list_command
==================
*/
static void server_model_list_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );

    if (host_client->state != CLIENT_SLOT_CONNECTED) {
        console_printf("modellist not valid -- allready spawned\n");
        return;
    }

    // handle the case of a level changing while a client was connecting
    if (server_string_to_integer(command_argument_get(1)) != server_static.spawn_count) {
        console_printf("SV_Modellist_f from different level\n");
        server_new_command();
        return;
    }

    int32_t count = server_string_to_integer(command_argument_get(2));
    // the client chose this index into model_precache: it must stay inside the array
    if (count < 0 || count >= MODELS_MAX - 1) {
        console_printf("SV_Modellist_f: bad start index %d\n", count);
        server_client_drop(host_client);
        return;
    }

    //NOTE:  This doesn't go through ClientReliableWrite since it's before the user
    //spawns.  These functions are written to not overflow
    if (host_client->back_buffer_count) {
        console_printf(
            "WARNING %s: [SV_Modellist] Back buffered (%d0, clearing",
            host_client->name,
            host_client->network_channel.message.size_current
        );
        host_client->back_buffer_count = 0;
        sized_buffer_clear(&host_client->network_channel.message);
    }

    message_byte_write(&host_client->network_channel.message, SERVER_COMMAND_MODEL_LIST);
    message_byte_write(&host_client->network_channel.message, count);
    for (; server.model_precache[1 + count] &&
           host_client->network_channel.message.size_current < (MESSAGE_LENGTH_MAX / 2);
         count++) {
        message_string_write(
            &host_client->network_channel.message, server.model_precache[1 + count]
        );
    }
    message_byte_write(&host_client->network_channel.message, 0);

    // next msg
    if (server.model_precache[1 + count]) {
        message_byte_write(&host_client->network_channel.message, count);
    } else {
        message_byte_write(&host_client->network_channel.message, 0);
    }
}

// The client sends three numbers following the prespawn command, containing
// checksums of the map. Drops the client when the map does not match.
[[nodiscard]] static bool server_map_check_sum_verify(void) {
    assert_true(host_client != nullptr);
    assert_true(server.world_model != nullptr);
    // should be three numbers following containing checksums
    uint32_t check = static_cast<uint32_t>(server_string_to_integer(command_argument_get(3)));

    //		console_debug_printf("Client check = %d\n", check);

    if (static_cast<bool>(server_map_check.value) && check != server.world_model->check_sum &&
        check != server.world_model->check_sum_2) {
        server_client_printf(
            host_client,
            PRINT_HIGH,
            "Map model file does not match (%s), %i != %i/%i.\n"
            "You may need a new version of the map, or the proper install files.\n",
            server.model_name,
            check,
            server.world_model->check_sum,
            server.world_model->check_sum_2
        );
        server_client_drop(host_client);
        return false;
    }
    host_client->check_sum = check;
    return true;
}

/*
==================
server_before_spawn_command
==================
*/
static void server_before_spawn_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );
    if (host_client->state != CLIENT_SLOT_CONNECTED) {
        console_printf("prespawn not valid -- allready spawned\n");
        return;
    }

    // handle the case of a level changing while a client was connecting
    if (server_string_to_integer(command_argument_get(1)) != server_static.spawn_count) {
        console_printf("SV_PreSpawn_f from different level\n");
        server_new_command();
        return;
    }

    uint32_t buffer = static_cast<uint32_t>(server_string_to_integer(command_argument_get(2)));
    if (buffer >= static_cast<uint32_t>(server.signon_buffers_count)) {
        buffer = 0;
    }

    if (!buffer && !server_map_check_sum_verify()) {
        return;
    }

    server_back_buffer_discard("SV_PreSpawn");

    assert_true(buffer < static_cast<uint32_t>(server.signon_buffers_count));
    assert_true(
        server.signon_buffer_size[buffer] >= 0 &&
        server.signon_buffer_size[buffer] <= static_cast<int32_t>(sizeof(server.signon_buffers[0]))
    );
    sized_buffer_write(
        &host_client->network_channel.message,
        server.signon_buffers[buffer],
        server.signon_buffer_size[buffer]
    );

    buffer++;
    if (buffer == static_cast<uint32_t>(server.signon_buffers_count)) { // all done prespawning
        message_byte_write(&host_client->network_channel.message, SERVER_TO_CLIENT_STUFF_TEXT);
        message_string_write(
            &host_client->network_channel.message,
            string_format_temporary("cmd spawn %i 0\n", server_static.spawn_count)
        );
    } else { // need to prespawn more
        message_byte_write(&host_client->network_channel.message, SERVER_TO_CLIENT_STUFF_TEXT);
        message_string_write(
            &host_client->network_channel.message,
            string_format_temporary("cmd prespawn %i %i\n", server_static.spawn_count, buffer)
        );
    }
}

static void server_stats_initialize(void) {
    assert_true(host_client != nullptr);
    assert_true(progs_global_struct != nullptr);
    //
    // force stats to be updated
    //
    memory_set(host_client->stats, 0, sizeof(host_client->stats));

    client_reliable_write_begin(host_client, SERVER_COMMAND_UPDATE_STAT_LONG, 6);
    client_reliable_write_byte(host_client, STATISTIC_TOTAL_SECRETS);
    client_reliable_write_long(
        host_client, static_cast<int32_t>(progs_global_struct->total_secrets)
    );

    client_reliable_write_begin(host_client, SERVER_COMMAND_UPDATE_STAT_LONG, 6);
    client_reliable_write_byte(host_client, STATISTIC_TOTAL_MONSTERS);
    client_reliable_write_long(
        host_client, static_cast<int32_t>(progs_global_struct->total_monsters)
    );

    client_reliable_write_begin(host_client, SERVER_COMMAND_UPDATE_STAT_LONG, 6);
    client_reliable_write_byte(host_client, STATISTIC_SECRETS);
    client_reliable_write_long(
        host_client, static_cast<int32_t>(progs_global_struct->found_secrets)
    );

    client_reliable_write_begin(host_client, SERVER_COMMAND_UPDATE_STAT_LONG, 6);
    client_reliable_write_byte(host_client, STATISTIC_MONSTERS);
    client_reliable_write_long(
        host_client, static_cast<int32_t>(progs_global_struct->killed_monsters)
    );
}

static void server_spawn_edict_setup(edict_t *entity) {
    assert_true(host_client != nullptr);
    assert_true(entity != nullptr && progs != nullptr);
    // set up the edict
    assert_true(progs->entity_fields > 0 && progs->entity_fields * 4 <= progs_edict_size);
    memory_set(&entity->v, 0, static_cast<size_t>(progs->entity_fields * 4));
    entity->v.colormap = static_cast<float>(edict_to_number(entity));
    entity->v.team = 0; // FIXME
    entity->v.netname = progs_string_set(host_client->name);

    host_client->entity_gravity = 1.0;
    progs_value_t *value = edict_field_value_get(entity, "gravity");
    if (value) {
        value->float_value = 1.0;
    }
    host_client->speed_max = server_speed_max.value;
    value = edict_field_value_get(entity, "maxspeed");
    if (value) {
        value->float_value = server_speed_max.value;
    }
}

/*
==================
server_spawn_command
==================
*/
static void server_spawn_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );
    if (host_client->state != CLIENT_SLOT_CONNECTED) {
        console_printf("Spawn not valid -- allready spawned\n");
        return;
    }

    // handle the case of a level changing while a client was connecting
    if (server_string_to_integer(command_argument_get(1)) != server_static.spawn_count) {
        console_printf("SV_Spawn_f from different level\n");
        server_new_command();
        return;
    }

    int32_t count = server_string_to_integer(command_argument_get(2));

    // make sure n is valid
    if (count < 0 || count > CLIENTS_MAX) {
        console_printf("SV_Spawn_f invalid client start\n");
        server_new_command();
        return;
    }

    assert_true(count >= 0 && count <= CLIENTS_MAX);
    // send all current names, colors, and frag counts
    // FIXME: is this a good thing?
    sized_buffer_clear(&host_client->network_channel.message);

    // send current status of all other players

    // normally this could overflow, but no need to check due to backbuf
    server_client_t *client = server_static.clients + count;
    for (int32_t i = count; i < CLIENTS_MAX; i++, client++) {
        server_full_client_update_to_client(client, host_client);
    }

    // send all current light styles
    for (int32_t i = 0; i < LIGHT_STYLES_MAX; i++) {
        client_reliable_write_begin(
            host_client,
            SERVER_TO_CLIENT_LIGHT_STYLE,
            static_cast<int32_t>(3 + (server.light_styles[i] ? strlen(server.light_styles[i]) : 1))
        );
        client_reliable_write_byte(host_client, static_cast<char>(i));
        client_reliable_write_string(host_client, server.light_styles[i]);
    }

    server_spawn_edict_setup(host_client->edict);

    server_stats_initialize();

    // get the client to check and download skins
    // when that is completed, a begin command will be issued
    client_reliable_write_begin(host_client, SERVER_TO_CLIENT_STUFF_TEXT, 8);
    client_reliable_write_string(host_client, "skins\n");
}

/*
==================
server_spectator_spawn
==================
*/
static void server_spectator_spawn(void) {
    assert_true(server_player != nullptr);
    assert_true(server.edicts_count > CLIENTS_MAX && server.edicts_count <= EDICTS_MAX);

    vector_copy(vector_3_origin, server_player->v.origin);
    vector_copy(vector_3_origin, server_player->v.view_ofs);
    server_player->v.view_ofs[2] = 22;

    edict_t *edict;
    // search for an info_playerstart to spawn the spectator at
    for (int32_t i = CLIENTS_MAX - 1; i < loop_bound_check(server.edicts_count, EDICTS_MAX); i++) {
        edict = edict_from_number(i);
        if (!strcmp(progs_string_get(edict->v.classname), "info_player_start")) {
            vector_copy(edict->v.origin, server_player->v.origin);
            return;
        }
    }
}

/*
==================
server_begin_command
==================
*/
static void server_spawn_parameters_copy(void) {
    assert_true(host_client != nullptr);
    assert_true(progs_global_struct != nullptr);
    // copy spawn parms out of the server_client_t
    memory_copy(
        &progs_global_struct->parm1,
        host_client->spawn_parameters,
        sizeof(host_client->spawn_parameters)
    );
}

static void server_player_progs_call(function_index_t function) {
    assert_true(server_player != nullptr);
    assert_true(progs_global_struct != nullptr);
    // call the spawn function
    progs_global_struct->time = static_cast<float>(server.time);
    progs_global_struct->self = edict_to_progs(server_player);
    progs_program_execute(function);
}

static void server_player_models_check(void) {
    assert_true(host_client != nullptr);
    assert_true(strlen(host_client->user_info) < sizeof(host_client->user_info));
    //check he's not cheating

    uint32_t player_model = static_cast<uint32_t>(
        server_string_to_integer(info_value_get(host_client->user_info, "pmodel"))
    );
    uint32_t eyes_model = static_cast<uint32_t>(
        server_string_to_integer(info_value_get(host_client->user_info, "emodel"))
    );

    if (player_model != server.model_player_check_sum ||
        eyes_model != server.eyes_player_check_sum) {
        server_broadcast_printf(
            PRINT_HIGH, "%s WARNING: non standard player/eyes model detected\n", host_client->name
        );
    }
}

static void server_begin_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );
    assert_true(server_player != nullptr);
    if (host_client->state == CLIENT_SLOT_SPAWNED) {
        return; // don't begin again
    }

    host_client->state = CLIENT_SLOT_SPAWNED;

    // handle the case of a level changing while a client was connecting
    if (server_string_to_integer(command_argument_get(1)) != server_static.spawn_count) {
        console_printf("SV_Begin_f from different level\n");
        server_new_command();
        return;
    }

    if (host_client->spectator) {
        server_spectator_spawn();

        if (spectator_connect) {
            server_spawn_parameters_copy();
            server_player_progs_call(spectator_connect);
        }
    } else {
        server_spawn_parameters_copy();
        server_player_progs_call(progs_global_struct->ClientConnect);

        // actually spawn the player
        server_player_progs_call(progs_global_struct->PutClientInServer);
    }

    // clear the net statistics, because connecting gives a bogus picture
    host_client->network_channel.frame_latency = 0;
    host_client->network_channel.frame_rate = 0;
    host_client->network_channel.drop_count = 0;
    host_client->network_channel.good_count = 0;

    server_player_models_check();

    // if we are paused, tell the client
    if (server.paused) {
        client_reliable_write_begin(host_client, SERVER_TO_CLIENT_SET_PAUSE, 2);
        client_reliable_write_byte(host_client, server.paused ? 1 : 0);
        server_client_printf(host_client, PRINT_HIGH, "Server is paused.\n");
    }
}

//=============================================================================

/*
==================
server_download_next_command
==================
*/
static void server_download_next_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client->download_count >= 0 &&
        host_client->download_count <= host_client->download_size
    );

    if (!host_client->download) {
        return;
    }

    int32_t result = host_client->download_size - host_client->download_count;
    if (result > 768) {
        result = 768;
    }
    assert_true(result >= 0 && result <= 768);
    uint8_t buffer[1024];
    result =
        static_cast<int32_t>(fread(buffer, 1, static_cast<size_t>(result), host_client->download));
    assert_true(result >= 0 && result <= static_cast<int32_t>(sizeof(buffer)));
    client_reliable_write_begin(host_client, SERVER_COMMAND_DOWNLOAD, 6 + result);
    client_reliable_write_short(host_client, result);

    host_client->download_count += result;
    int32_t size = host_client->download_size;
    if (!size) {
        size = 1;
    }
    int32_t percent = host_client->download_count * 100 / size;
    client_reliable_write_byte(host_client, percent);
    client_reliable_write_sized_buffer(host_client, buffer, result);

    if (host_client->download_count != host_client->download_size) {
        return;
    }

    file_close(host_client->download);
    host_client->download = NULL;
}

__attribute__((format(printf, 2, 3))) static void
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
network_out_of_band_printf(network_address_t where, const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(where.port <= 65535);
    char send[1024];

    send[0] = static_cast<char>(0xff);
    send[1] = static_cast<char>(0xff);
    send[2] = static_cast<char>(0xff);
    send[3] = static_cast<char>(0xff);
    send[4] = ANY_TO_CLIENT_PRINT;
    va_list argument_pointer;
    va_start(argument_pointer, format);
    string_format_arguments_truncate(send + 5, sizeof(send) - 5, format, argument_pointer);
    va_end(argument_pointer);

    network_packet_send(static_cast<int32_t>(strlen(send) + 1), send, where);
}

/*
==================
server_upload_next
==================
*/
static void server_upload_deny(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client->upload_file_name[0] == '\0');
    server_client_printf(host_client, PRINT_HIGH, "Upload denied\n");
    client_reliable_write_begin(host_client, SERVER_TO_CLIENT_STUFF_TEXT, 8);
    client_reliable_write_string(host_client, "stopul");

    // suck out rest of packet
    int32_t size = message_short_read();
    if (size < 0 || message_read_position + size > network_message.size_current) {
        message_bad_read = true; // the message loop drops the client
        return;
    }
    // the value of the skipped byte is not needed.
    (void)message_byte_read();
    message_read_position += size;
}

// Opens the upload file on the first packet. Returns false when it cannot be
// created.
[[nodiscard]] static bool server_upload_file_open(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client->upload == nullptr);
    host_client->upload = fopen(host_client->upload_file_name, "wb");
    if (!host_client->upload) {
        system_printf("Can't create %s\n", host_client->upload_file_name);
        client_reliable_write_begin(host_client, SERVER_TO_CLIENT_STUFF_TEXT, 8);
        client_reliable_write_string(host_client, "stopul");
        *host_client->upload_file_name = 0;
        return false;
    }
    system_printf(
        "Receiving %s from %d...\n", host_client->upload_file_name, host_client->user_identifier
    );
    if (host_client->remote_snap) {
        network_out_of_band_printf(
            host_client->snap_from,
            "Server receiving %s from %d...\n",
            host_client->upload_file_name,
            host_client->user_identifier
        );
    }
    return true;
}

static void server_upload_complete(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client->upload != nullptr);
    file_close(host_client->upload);
    host_client->upload = NULL;

    system_printf("%s upload completed.\n", host_client->upload_file_name);

    if (host_client->remote_snap) {
        char *cursor = strchr(host_client->upload_file_name, '/');
        if (cursor != nullptr) {
            cursor++;
        } else {
            cursor = host_client->upload_file_name;
        }
        network_out_of_band_printf(
            host_client->snap_from,
            "%s upload completed.\nTo download, enter:\ndownload %s\n",
            host_client->upload_file_name,
            cursor
        );
    }
}

static void server_upload_next(void) {
    assert_true(host_client != nullptr);
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    if (!*host_client->upload_file_name) {
        server_upload_deny();
        return;
    }

    int32_t size = message_short_read();
    int32_t percent = message_byte_read();
    // the client chose this length: the data it names must lie inside the packet
    if (size < 0 || message_read_position + size > network_message.size_current || percent < 0 ||
        percent > 100) {
        message_bad_read = true; // the message loop drops the client
        return;
    }

    if (!host_client->upload && !server_upload_file_open()) {
        return;
    }

    file_write(
        network_message.data + message_read_position,
        1,
        static_cast<size_t>(size),
        host_client->upload
    );
    message_read_position += size;

    console_debug_printf("UPLOAD: %d received\n", size);

    if (percent != 100) {
        client_reliable_write_begin(host_client, SERVER_TO_CLIENT_STUFF_TEXT, 8);
        client_reliable_write_string(host_client, "nextul\n");
    } else {
        server_upload_complete();
    }
}

[[nodiscard]] static bool server_download_name_denied(const char *name) {
    assert_true(name != nullptr);
    assert_true(host_client != nullptr);
    // hacked by zoid to allow more conrol over download
    // first off, no .. or global allow check
    return strstr(name, "..") != nullptr ||
           !static_cast<bool>(allow_download.value)
           // leading dot is no good
           || *name == '.'
           // leading slash bad as well, must be in subdir
           || *name == '/'
           // next up, skin check
           || (strncmp(name, "skins/", 6) == 0 && !static_cast<bool>(allow_download_skins.value))
           // now models
           || (strncmp(name, "progs/", 6) == 0 && !static_cast<bool>(allow_download_models.value))
           // now sounds
           || (strncmp(name, "sound/", 6) == 0 && !static_cast<bool>(allow_download_sounds.value))
           // now maps (note special case for maps, must not be in pak)
           || (strncmp(name, "maps/", 5) == 0 && !static_cast<bool>(allow_download_maps.value))
           // MUST be in a subdirectory
           || strstr(name, "/") == nullptr; // don't allow anything with .. path
}

/*
==================
server_download_begin_command
==================
*/
static void server_download_begin_command(void) {
    assert_true(host_client != nullptr);
    assert_true(command_argument_get(1) != nullptr);
    char *name = command_argument_get(1);
    // hacked by zoid to allow more conrol over download
    // first off, no .. or global allow check
    if (server_download_name_denied(name)) {
        client_reliable_write_begin(host_client, SERVER_COMMAND_DOWNLOAD, 4);
        client_reliable_write_short(host_client, -1);
        client_reliable_write_byte(host_client, 0);
        return;
    }

    if (host_client->download) {
        file_close(host_client->download);
        host_client->download = NULL;
    }

    // lowercase name (needed for casesen file systems)
    {
        char *cursor = name;
        for (int32_t iteration = 0;
             loop_iteration_check(*cursor != '\0', iteration, TEXT_LENGTH_MAX);
             iteration++, cursor++) {
            *cursor = static_cast<char>(tolower(*cursor));
        }
    }

    file_open_result_t opened = file_open_stdio(name);
    host_client->download = opened.file;
    host_client->download_size = opened.size;
    host_client->download_count = 0;

    if (!host_client->download
        // special check for maps, if it came from a pak file, don't allow
        // download  ZOID
        || (strncmp(name, "maps/", 5) == 0 && file_from_pak)) {
        if (host_client->download) {
            file_close(host_client->download);
            host_client->download = NULL;
        }

        system_printf("Couldn't download %s to %s\n", name, host_client->name);
        client_reliable_write_begin(host_client, SERVER_COMMAND_DOWNLOAD, 4);
        client_reliable_write_short(host_client, -1);
        client_reliable_write_byte(host_client, 0);
        return;
    }

    server_download_next_command();
    system_printf("Downloading %s to %s\n", name, host_client->name);
}

//=============================================================================

/*
==================
server_say
==================
*/
// Flood protection. Returns true when the client may not talk now.
[[nodiscard]] static bool server_say_flood_blocked(void) {
    assert_true(host_client != nullptr);
    assert_true(flood_protection_messages > 0);
    if (!server.paused && real_time < host_client->locked_till) {
        server_client_printf(
            host_client,
            PRINT_CHAT,
            "You can't talk for %d more seconds\n",
            static_cast<int32_t>(host_client->locked_till - real_time)
        );
        return true;
    }
    assert_true(host_client->when_said_head >= 0 && host_client->when_said_head <= 9);
    int32_t temporary = host_client->when_said_head - flood_protection_messages + 1;
    if (temporary < 0) {
        temporary = 10 + temporary;
    }
    assert_true(temporary >= 0 && temporary < 10);
    if (!server.paused && static_cast<bool>(host_client->when_said[temporary]) &&
        (real_time - host_client->when_said[temporary] < flood_protection_per_second)) {
        host_client->locked_till = real_time + flood_protection_seconds_dead;
        if (flood_protection_message[0]) {
            server_client_printf(
                host_client, PRINT_CHAT, "FloodProt: %s\n", flood_protection_message
            );
        } else {
            server_client_printf(
                host_client,
                PRINT_CHAT,
                "FloodProt: You can't talk for %d seconds.\n",
                flood_protection_seconds_dead
            );
        }
        return true;
    }
    host_client->when_said_head++;
    if (host_client->when_said_head > 9) {
        host_client->when_said_head = 0;
    }
    host_client->when_said[host_client->when_said_head] = real_time;
    return false;
}

[[nodiscard]] static bool
server_say_client_hears(server_client_t *client, bool team, const char *team_name) {
    assert_true(client != nullptr && team_name != nullptr);
    assert_true(host_client != nullptr);
    if (client->state != CLIENT_SLOT_SPAWNED) {
        return false;
    }
    if (host_client->spectator && !static_cast<bool>(server_spectator_talk.value)) {
        if (!client->spectator) {
            return false;
        }
    }

    if (team) {
        // the spectator team
        if (host_client->spectator) {
            if (!client->spectator) {
                return false;
            }
        } else {
            const char *time_second = info_value_get(client->user_info, "team");
            if (strcmp(team_name, time_second) != 0 || client->spectator) {
                return false; // on different teams
            }
        }
    }
    return true;
}

static void server_say(bool team) {
    assert_true(host_client != nullptr);
    assert_true(command_argument_count_get() >= 1);
    char time_first[32];
    time_first[0] = 0;

    if (command_argument_count_get() < 2) {
        return;
    }

    if (team) {
        string_copy_count(time_first, info_value_get(host_client->user_info, "team"), 31);
        time_first[31] = 0;
    }

    char text[2048];
    if (host_client->spectator && (!static_cast<bool>(server_spectator_talk.value) || team)) {
        string_format(text, "[SPEC] %s: ", host_client->name);
    } else if (team) {
        string_format(text, "(%s): ", host_client->name);
    } else {
        string_format(text, "%s: ", host_client->name);
    }

    if (flood_protection_messages && server_say_flood_blocked()) {
        return;
    }

    char *cursor = command_arguments_get();

    if (*cursor == '"') {
        cursor++;
        cursor[string_length(cursor) - 1] = 0;
    }

    string_append(text, cursor);
    string_append(text, "\n");

    system_printf("%s", text);

    server_client_t *client = server_static.clients;
    for (int32_t j = 0; j < CLIENTS_MAX; j++, client++) {
        if (server_say_client_hears(client, team, time_first)) {
            server_client_printf(client, PRINT_CHAT, "%s", text);
        }
    }
}

/*
==================
server_say_command
==================
*/
static void server_say_command(void) {
    assert_true(host_client != nullptr);
    server_say(false);
}

/*
==================
server_say_team_command
==================
*/
static void server_say_team_command(void) {
    assert_true(host_client != nullptr);
    server_say(true);
}

//============================================================================

/*
=================
server_pings_command

The client is showing the scoreboard, so send new ping times for all
clients
=================
*/
static void server_pings_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );

    server_client_t *client;
    int32_t j;
    for (j = 0, client = server_static.clients; j < CLIENTS_MAX; j++, client++) {
        if (client->state != CLIENT_SLOT_SPAWNED) {
            continue;
        }

        client_reliable_write_begin(host_client, SERVER_COMMAND_UPDATE_PING, 4);
        client_reliable_write_byte(host_client, j);
        client_reliable_write_short(host_client, server_ping_calculate(client));
        client_reliable_write_begin(host_client, SERVER_COMMAND_UPDATE_PACKET_LOSS, 4);
        client_reliable_write_byte(host_client, j);
        client_reliable_write_byte(host_client, client->loss_percentage);
    }
}

/*
==================
server_kill_command
==================
*/
static void server_kill_command(void) {
    assert_true(host_client != nullptr);
    assert_true(server_player != nullptr);
    if (server_player->v.health <= 0) {
        server_client_printf(host_client, PRINT_HIGH, "Can't suicide -- allready dead!\n");
        return;
    }

    progs_global_struct->time = static_cast<float>(server.time);
    progs_global_struct->self = edict_to_progs(server_player);
    progs_program_execute(progs_global_struct->ClientKill);
}

/*
==================
server_pause_toggle
==================
*/
void server_pause_toggle(const char *message) {
    assert_true(message == nullptr || strlen(message) < TEXT_LENGTH_MAX);

    server.paused = !server.paused;

    if (message) {
        server_broadcast_printf(PRINT_HIGH, "%s", message);
    }

    int32_t i;
    server_client_t *client;
    // send notification to all clients
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (!client->state) {
            continue;
        }
        client_reliable_write_begin(client, SERVER_TO_CLIENT_SET_PAUSE, 2);
        client_reliable_write_byte(client, server.paused ? 1 : 0);
    }
}

/*
==================
server_pause_command
==================
*/
static void server_pause_command(void) {
    assert_true(host_client != nullptr);
    assert_true(strlen(host_client->name) < sizeof(host_client->name));
    char text[sizeof(host_client->name) + 32];

    if (!static_cast<bool>(pausable.value)) {
        server_client_printf(host_client, PRINT_HIGH, "Pause not allowed.\n");
        return;
    }

    if (host_client->spectator) {
        server_client_printf(host_client, PRINT_HIGH, "Spectators can not pause.\n");
        return;
    }

    if (server.paused) {
        string_format(text, "%s paused the game\n", host_client->name);
    } else {
        string_format(text, "%s unpaused the game\n", host_client->name);
    }

    server_pause_toggle(text);
}

/*
=================
server_drop_command

The client is going to disconnect, so remove the connection immediately
=================
*/
static void server_drop_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );
    server_redirect_end();
    if (!host_client->spectator) {
        server_broadcast_printf(PRINT_HIGH, "%s dropped\n", host_client->name);
    }
    server_client_drop(host_client);
}

/*
=================
server_player_track_command

Change the bandwidth estimate for a client
=================
*/
static void server_player_track_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );

    if (!host_client->spectator) {
        return;
    }

    edict_t *temporary_entity;
    edict_t *entity;
    if (command_argument_count_get() != 2) {
        // turn off tracking
        host_client->spec_track = 0;
        entity = edict_from_number(host_client - server_static.clients + 1);
        temporary_entity = edict_from_number(0);
        entity->v.goalentity = edict_to_progs(temporary_entity);
        return;
    }

    int32_t i = server_string_to_integer(command_argument_get(1));
    if (i < 0 || i >= CLIENTS_MAX || server_static.clients[i].state != CLIENT_SLOT_SPAWNED ||
        server_static.clients[i].spectator) {
        server_client_printf(host_client, PRINT_HIGH, "Invalid client to track\n");
        host_client->spec_track = 0;
        entity = edict_from_number(host_client - server_static.clients + 1);
        temporary_entity = edict_from_number(0);
        entity->v.goalentity = edict_to_progs(temporary_entity);
        return;
    }
    assert_true(i >= 0 && i < CLIENTS_MAX);
    host_client->spec_track = i + 1; // now tracking

    entity = edict_from_number(host_client - server_static.clients + 1);
    temporary_entity = edict_from_number(i + 1);
    entity->v.goalentity = edict_to_progs(temporary_entity);
}

/*
=================
server_rate_command

Change the bandwidth estimate for a client
=================
*/
static void server_rate_command(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client->network_channel.rate > 0.0);

    if (command_argument_count_get() != 2) {
        server_client_printf(
            host_client,
            PRINT_HIGH,
            "Current rate is %i\n",
            static_cast<int32_t>(lround(1.0 / host_client->network_channel.rate))
        );
        return;
    }

    int32_t rate = server_string_to_integer(command_argument_get(1));
    if (rate < 500) {
        rate = 500;
    }
    if (rate > 10000) {
        rate = 10000;
    }

    server_client_printf(host_client, PRINT_HIGH, "Net rate set to %i\n", rate);
    host_client->network_channel.rate = 1.0 / rate;
}

/*
=================
server_message_command

Change the message level for a client
=================
*/
static void server_message_command(void) {
    assert_true(host_client != nullptr);
    assert_true(
        host_client >= server_static.clients && host_client < server_static.clients + CLIENTS_MAX
    );
    if (command_argument_count_get() != 2) {
        server_client_printf(
            host_client, PRINT_HIGH, "Current msg level is %i\n", host_client->message_level
        );
        return;
    }

    host_client->message_level = server_string_to_integer(command_argument_get(1));

    server_client_printf(
        host_client, PRINT_HIGH, "Msg level set to %i\n", host_client->message_level
    );
}

/*
==================
server_set_info_command

Allow clients to change userinfo
==================
*/
static void server_set_info_command(void) {
    assert_true(host_client != nullptr);
    assert_true(strlen(host_client->user_info) < sizeof(host_client->user_info));

    if (command_argument_count_get() == 1) {
        console_printf("User info settings:\n");
        info_print(host_client->user_info);
        return;
    }

    if (command_argument_count_get() != 3) {
        console_printf("usage: setinfo [ <key> <value> ]\n");
        return;
    }

    if (command_argument_get(1)[0] == '*') {
        return; // don't set priveledged values
    }

    char value_old[INFO_STRING_MAX];
    string_copy(value_old, info_value_get(host_client->user_info, command_argument_get(1)));

    info_value_set(
        host_client->user_info, command_argument_get(1), command_argument_get(2), INFO_STRING_MAX
    );
    // name is extracted below in ExtractFromUserInfo
    //	strncpy (host_client->name, info_value_get (host_client->userinfo, "name")
    //		, sizeof(host_client->name)-1);
    //	server_full_client_update (host_client, &server.reliable_datagram);
    //	host_client->sendinfo = true;

    if (!strcmp(info_value_get(host_client->user_info, command_argument_get(1)), value_old)) {
        return; // key hasn't changed
    }

    // process any changed values
    server_user_info_extract(host_client);

    int32_t i = host_client - server_static.clients;
    assert_true(i >= 0 && i < CLIENTS_MAX);
    message_byte_write(&server.reliable_datagram, SERVER_COMMAND_SET_INFO);
    message_byte_write(&server.reliable_datagram, i);
    message_string_write(&server.reliable_datagram, command_argument_get(1));
    message_string_write(
        &server.reliable_datagram, info_value_get(host_client->user_info, command_argument_get(1))
    );
}

/*
==================
server_info_show_command

Dumps the serverinfo info string
==================
*/
static void server_info_show_command(void) {
    assert_true(strlen(server_static.info) <= SERVER_INFO_STRING_MAX);
    assert_true(command_argument_count_get() >= 1);
    info_print(server_static.info);
}

static void server_no_snapshot_command(void) {
    assert_true(host_client != nullptr);
    assert_true(strlen(host_client->upload_file_name) < sizeof(host_client->upload_file_name));
    if (*host_client->upload_file_name) {
        *host_client->upload_file_name = 0;
        server_broadcast_printf(PRINT_HIGH, "%s refused remote screenshot\n", host_client->name);
    }
}

typedef enum {
    USER_COMMAND_NEW,
    USER_COMMAND_MODEL_LIST,
    USER_COMMAND_SOUND_LIST,
    USER_COMMAND_BEFORE_SPAWN,
    USER_COMMAND_SPAWN,
    USER_COMMAND_BEGIN,
    USER_COMMAND_DROP,
    USER_COMMAND_PINGS,
    USER_COMMAND_RATE,
    USER_COMMAND_KILL,
    USER_COMMAND_PAUSE,
    USER_COMMAND_MESSAGE,
    USER_COMMAND_SAY,
    USER_COMMAND_SAY_TEAM,
    USER_COMMAND_SET_INFO,
    USER_COMMAND_SHOW_SERVER_INFO,
    USER_COMMAND_BEGIN_DOWNLOAD,
    USER_COMMAND_NEXT_DOWNLOAD,
    USER_COMMAND_PLAYER_TRACK,
    USER_COMMAND_NO_SNAP,
} user_command_identifier_t;

typedef struct {
    const char *name;
    user_command_identifier_t identifier;
} user_command_entry_t;

static const user_command_entry_t USER_COMMANDS[] = {
    {"new", USER_COMMAND_NEW},
    {"modellist", USER_COMMAND_MODEL_LIST},
    {"soundlist", USER_COMMAND_SOUND_LIST},
    {"prespawn", USER_COMMAND_BEFORE_SPAWN},
    {"spawn", USER_COMMAND_SPAWN},
    {"begin", USER_COMMAND_BEGIN},
    {"drop", USER_COMMAND_DROP},
    {"pings", USER_COMMAND_PINGS},
    {"rate", USER_COMMAND_RATE},
    {"kill", USER_COMMAND_KILL},
    {"pause", USER_COMMAND_PAUSE},
    {"msg", USER_COMMAND_MESSAGE},
    {"say", USER_COMMAND_SAY},
    {"say_team", USER_COMMAND_SAY_TEAM},
    {"setinfo", USER_COMMAND_SET_INFO},
    {"serverinfo", USER_COMMAND_SHOW_SERVER_INFO},
    {"download", USER_COMMAND_BEGIN_DOWNLOAD},
    {"nextdl", USER_COMMAND_NEXT_DOWNLOAD},
    {"ptrack", USER_COMMAND_PLAYER_TRACK},
    {"snap", USER_COMMAND_NO_SNAP},
};

// Runs one client command from the table above.
[[nodiscard]] static bool server_user_command_run_session(user_command_identifier_t identifier) {
    assert_true(identifier >= USER_COMMAND_NEW && identifier <= USER_COMMAND_NO_SNAP);
    assert_true(host_client != nullptr);
    switch (identifier) {
        case USER_COMMAND_NEW:
            server_new_command();
            break;
        case USER_COMMAND_MODEL_LIST:
            server_model_list_command();
            break;
        case USER_COMMAND_SOUND_LIST:
            server_sound_list_command();
            break;
        case USER_COMMAND_BEFORE_SPAWN:
            server_before_spawn_command();
            break;
        case USER_COMMAND_SPAWN:
            server_spawn_command();
            break;
        case USER_COMMAND_BEGIN:
            server_begin_command();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool server_user_command_run_misc(user_command_identifier_t identifier) {
    assert_true(identifier >= USER_COMMAND_NEW && identifier <= USER_COMMAND_NO_SNAP);
    assert_true(host_client != nullptr);
    switch (identifier) {
        case USER_COMMAND_DROP:
            server_drop_command();
            break;
        case USER_COMMAND_PINGS:
            server_pings_command();
            break;
        case USER_COMMAND_RATE:
            server_rate_command();
            break;
        case USER_COMMAND_KILL:
            server_kill_command();
            break;
        case USER_COMMAND_PAUSE:
            server_pause_command();
            break;
        case USER_COMMAND_MESSAGE:
            server_message_command();
            break;
        case USER_COMMAND_SAY:
            server_say_command();
            break;
        case USER_COMMAND_SAY_TEAM:
            server_say_team_command();
            break;
        case USER_COMMAND_SET_INFO:
            server_set_info_command();
            break;
        case USER_COMMAND_SHOW_SERVER_INFO:
            server_info_show_command();
            break;
        case USER_COMMAND_BEGIN_DOWNLOAD:
            server_download_begin_command();
            break;
        case USER_COMMAND_NEXT_DOWNLOAD:
            server_download_next_command();
            break;
        case USER_COMMAND_PLAYER_TRACK:
            server_player_track_command();
            break;
        case USER_COMMAND_NO_SNAP:
            server_no_snapshot_command();
            break;
        default:
            return false;
    }
    return true;
}

static void server_user_command_run(user_command_identifier_t identifier) {
    assert_true(identifier >= USER_COMMAND_NEW && identifier <= USER_COMMAND_NO_SNAP);
    assert_true(host_client != nullptr);
    if (server_user_command_run_session(identifier)) {
        return;
    }
    if (server_user_command_run_misc(identifier)) {
        return;
    }
    system_error("SV_RunUserCommand: bad id %d", static_cast<int32_t>(identifier));
}

/*
==================
server_user_command_execute
==================
*/
void server_user_command_execute(char *string) {
    assert_true(string != nullptr);
    assert_true(host_client != nullptr);

    command_string_tokenize(string);
    server_player = host_client->edict;

    server_redirect_begin(REDIRECT_CLIENT);

    size_t i;
    for (i = 0; i < sizeof(USER_COMMANDS) / sizeof(USER_COMMANDS[0]); i++) {
        if (!strcmp(command_argument_get(0), USER_COMMANDS[i].name)) {
            server_user_command_run(USER_COMMANDS[i].identifier);
            break;
        }
    }

    if (i == sizeof(USER_COMMANDS) / sizeof(USER_COMMANDS[0])) {
        console_printf("Bad user command: %s\n", command_argument_get(0));
    }

    server_redirect_end();
}

/*
===========================================================================

USER CMD EXECUTION

===========================================================================
*/

/*
===============
view_roll_from_velocity_calculate

Used by view and sv_user
===============
*/
[[nodiscard]] static float
view_roll_from_velocity_calculate(vector_3_t angles, vector_3_t velocity) {
    assert_true(angles != nullptr && velocity != nullptr);
    assert_true(angles != velocity);

    vector_3_t forward;
    vector_3_t up;
    vector_3_t right;
    angle_vectors(angles, forward, right, up);
    float side = vector_dot(velocity, right);
    float sign = side < 0 ? -1 : 1;
    side = static_cast<float>(fabs(static_cast<double>(side)));

    float value = client_roll_angle.value;

    if (side < client_roll_speed.value) {
        side = side * value / client_roll_speed.value;
    } else {
        side = value;
    }

    return side * sign;
}

//============================================================================

static vector_3_t player_move_minimums, player_move_maximums;

/*
====================
player_move_node_add

Adds the solids linked into one area node.  Returns false once the physents
are full.
====================
*/
static void player_move_entity_add(edict_t *check) {
    assert_true(check != nullptr);
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count < PHYSICS_ENTITIES_MAX
    );
    physics_entity_t *physics_entity =
        &player_move_state.physics_entities[player_move_state.physics_entity_count];
    player_move_state.physics_entity_count++;

    vector_copy(check->v.origin, physics_entity->origin);
    physics_entity->info = edict_to_number(check);
    if (float_is_exactly(check->v.solid, SOLID_BSP)) {
        // the model index comes from the progs: it must name a precached model
        assert_true(
            check->v.modelindex >= 0.0F && check->v.modelindex < static_cast<float>(MODELS_MAX)
        );
        physics_entity->model = server.models[static_cast<int32_t>(check->v.modelindex)];
    } else {
        physics_entity->model = NULL;
        vector_copy(check->v.mins, physics_entity->minimums);
        vector_copy(check->v.maxs, physics_entity->maximums);
    }
}

[[nodiscard]] static bool player_move_node_add(area_node_t *node) {
    assert_true(node != nullptr);
    assert_true(server_player != nullptr);
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    int32_t player_number = edict_to_progs(server_player);

    // touch linked edicts
    list_link_t *link_entry = node->solid_edicts.next;
    list_link_t *next;
    for (int32_t iteration = 0;
         loop_iteration_check(link_entry != &node->solid_edicts, iteration, EDICTS_MAX);
         iteration++, link_entry = next) {
        next = link_entry->next;
        edict_t *check = edict_from_area(link_entry);

        if (check->v.owner == player_number) {
            continue; // player's own missile
        }
        if (float_is_exactly(check->v.solid, SOLID_BSP) ||
            float_is_exactly(check->v.solid, SOLID_BOUNDING_BOX) ||
            float_is_exactly(check->v.solid, SOLID_SLIDE_BOX)) {
            if (check == server_player) {
                continue;
            }

            int32_t i = 0;
            for (; i < 3; i++) {
                if (check->v.absmin[i] > player_move_maximums[i] ||
                    check->v.absmax[i] < player_move_minimums[i]) {
                    break;
                }
            }
            if (i != 3) {
                continue;
            }
            if (player_move_state.physics_entity_count == PHYSICS_ENTITIES_MAX) {
                return false;
            }
            player_move_entity_add(check);
        }
    }
    return true;
}

/*
====================
player_move_links_add

Walks the area tree in preorder.  The player_move box never changes during the
walk, so the child tests are made when the children are pushed.  A path of
AREA_DEPTH + 1 nodes leaves at most one sibling per level.
====================
*/
static void player_move_links_add(area_node_t *root) {
    assert_true(root != nullptr);
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    int32_t depth = 0;

    area_node_t *stack[AREA_STACK];
    stack[depth++] = root;
    for (int32_t step = 0; step < AREA_NODES; step++) {
        if (depth == 0) {
            return;
        }
        area_node_t *node = stack[--depth];

        if (!player_move_node_add(node)) {
            continue; // full: skip the children
        }

        // recurse down both sides
        if (node->axis == -1) {
            continue;
        }
        if (depth + 2 > AREA_STACK) {
            system_error("AddLinksToPmove: area stack overflow");
        }
        assert_true(node->axis >= 0 && node->axis < 3);
        if (player_move_minimums[node->axis] < node->distance) {
            stack[depth++] = node->children[1];
        }
        if (player_move_maximums[node->axis] > node->distance) {
            stack[depth++] = node->children[0];
        }
    }
    system_error("AddLinksToPmove: too many steps");
}

/*
================
player_move_entities_add_all

For debugging
================
*/
[[maybe_unused]] static void player_move_entities_add_all(void) {
    assert_true(server_player != nullptr);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);

    int32_t player_number = edict_to_progs(server_player);
    edict_t *check = edict_next(server.edicts);
    int32_t i;
    physics_entity_t *physics_entity;
    int32_t index;
    for (index = 1; index < loop_bound_check(server.edicts_count, EDICTS_MAX);
         index++, check = edict_next(check)) {
        if (check->free) {
            continue;
        }
        if (check->v.owner == player_number) {
            continue;
        }
        if (float_is_exactly(check->v.solid, SOLID_BSP) ||
            float_is_exactly(check->v.solid, SOLID_BOUNDING_BOX) ||
            float_is_exactly(check->v.solid, SOLID_SLIDE_BOX)) {
            if (check == server_player) {
                continue;
            }

            for (i = 0; i < 3; i++) {
                if (check->v.absmin[i] > player_move_maximums[i] ||
                    check->v.absmax[i] < player_move_minimums[i]) {
                    break;
                }
            }
            if (i != 3) {
                continue;
            }
            physics_entity =
                &player_move_state.physics_entities[player_move_state.physics_entity_count];

            vector_copy(check->v.origin, physics_entity->origin);
            player_move_state.physics_entities[player_move_state.physics_entity_count].info = index;
            if (float_is_exactly(check->v.solid, SOLID_BSP)) {
                physics_entity->model = server.models[static_cast<int32_t>(check->v.modelindex)];
            } else {
                physics_entity->model = NULL;
                vector_copy(check->v.mins, physics_entity->minimums);
                vector_copy(check->v.maxs, physics_entity->maximums);
            }

            if (++player_move_state.physics_entity_count == PHYSICS_ENTITIES_MAX) {
                break;
            }
        }
    }
}

/*
===========
server_user_command_run_before
===========
Done before running a player command.  Clears the touch array
*/
static uint8_t player_touch[(EDICTS_MAX + 7) / 8];

static void server_user_command_run_before(void) {
    assert_true(host_client != nullptr);
    memory_set(player_touch, 0, sizeof(player_touch));
}

/*
===========
server_user_command_run_leaf
===========
*/
static void server_player_input_apply(user_command_t *user_command) {
    assert_true(user_command != nullptr);
    assert_true(host_client != nullptr);
    assert_true(server_player == host_client->edict);
    if (!static_cast<bool>(server_player->v.fixangle)) {
        vector_copy(user_command->angles, server_player->v.v_angle);
    }

    server_player->v.button0 = static_cast<float>(user_command->buttons & 1);
    server_player->v.button2 = static_cast<float>((user_command->buttons & 2) >> 1);
    if (user_command->impulse) {
        server_player->v.impulse = user_command->impulse;
    }

    //
    // angles
    // show 1/3 the pitch angle and all the roll angle
    if (server_player->v.health > 0) {
        if (!static_cast<bool>(server_player->v.fixangle)) {
            server_player->v.angles[ANGLE_PITCH] = -server_player->v.v_angle[ANGLE_PITCH] / 3;
            server_player->v.angles[ANGLE_YAW] = server_player->v.v_angle[ANGLE_YAW];
        }
        server_player->v.angles[ANGLE_ROLL] =
            view_roll_from_velocity_calculate(server_player->v.angles, server_player->v.velocity) *
            4;
    }
}

static void server_player_move_state_set(user_command_t *user_command) {
    assert_true(user_command != nullptr);
    assert_true(host_client != nullptr);
    assert_true(server_player == host_client->edict);
    for (int32_t i = 0; i < 3; i++) {
        player_move_state.origin[i] =
            server_player->v.origin[i] + (server_player->v.mins[i] - player_minimums[i]);
    }
    vector_copy(server_player->v.velocity, player_move_state.velocity);
    vector_copy(server_player->v.v_angle, player_move_state.angles);

    player_move_state.spectator = host_client->spectator;
    player_move_state.water_jump_time = server_player->v.teleport_time;
    player_move_state.physics_entity_count = 1;
    player_move_state.physics_entities[0].model = server.world_model;
    player_move_state.command = *user_command;
    player_move_state.dead = server_player->v.health <= 0;
    player_move_state.buttons_old = host_client->buttons_old;

    move_variables.entity_gravity = host_client->entity_gravity;
    move_variables.speed_max = host_client->speed_max;

    for (int32_t i = 0; i < 3; i++) {
        player_move_minimums[i] = player_move_state.origin[i] - 256;
        player_move_maximums[i] = player_move_state.origin[i] + 256;
    }
    player_move_links_add(server_area_nodes);
}

static void server_player_move_result_apply(void) {
    assert_true(host_client != nullptr);
    assert_true(server_player == host_client->edict);
    assert_true(on_ground >= -1 && on_ground < player_move_state.physics_entity_count);
    host_client->buttons_old = player_move_state.buttons_old;
    server_player->v.teleport_time = player_move_state.water_jump_time;
    server_player->v.waterlevel = static_cast<float>(water_level);
    server_player->v.watertype = static_cast<float>(water_type);
    if (on_ground != -1) {
        server_player->v.flags = static_cast<float>(
            static_cast<int32_t>(server_player->v.flags) | ENTITY_FLAG_ON_GROUND
        );
        server_player->v.groundentity =
            edict_to_progs(edict_from_number(player_move_state.physics_entities[on_ground].info));
    } else {
        server_player->v.flags = static_cast<float>(
            static_cast<int32_t>(server_player->v.flags) & ~ENTITY_FLAG_ON_GROUND
        );
    }
    for (int32_t i = 0; i < 3; i++) {
        server_player->v.origin[i] =
            player_move_state.origin[i] - (server_player->v.mins[i] - player_minimums[i]);
    }

    vector_copy(player_move_state.velocity, server_player->v.velocity);

    vector_copy(player_move_state.angles, server_player->v.v_angle);
}

static void server_player_touch_run(void) {
    assert_true(host_client != nullptr);
    assert_true(server_player == host_client->edict);
    assert_true(host_client->spectator == 0);
    // link into place and touch triggers
    server_link_edict(server_player, true);

    // touch other objects
    for (int32_t i = 0; i < loop_bound_check(player_move_state.touch_count, PHYSICS_ENTITIES_MAX);
         i++) {
        assert_true(
            player_move_state.touch_index[i] >= 0 &&
            player_move_state.touch_index[i] < player_move_state.physics_entity_count
        );
        int32_t count = player_move_state.physics_entities[player_move_state.touch_index[i]].info;
        assert_true(count >= 0 && count < server.edicts_count);
        edict_t *entity = edict_from_number(count);
        if (!entity->v.touch || (player_touch[count / 8] & (1 << (count % 8)))) {
            continue;
        }
        progs_global_struct->self = edict_to_progs(entity);
        progs_global_struct->other = edict_to_progs(server_player);
        progs_program_execute(entity->v.touch);
        player_touch[count / 8] |= 1 << (count % 8);
    }
}

static void server_user_command_run_leaf(user_command_t *user_command) {
    assert_true(user_command != nullptr);
    assert_true(host_client != nullptr);
    assert_true(server_player == host_client->edict);
    server_player_input_apply(user_command);

    host_frame_time = user_command->milliseconds * 0.001;
    if (host_frame_time > 0.1) {
        host_frame_time = 0.1;
    }

    if (!host_client->spectator) {
        progs_global_struct->frametime = static_cast<float>(host_frame_time);

        progs_global_struct->time = static_cast<float>(server.time);
        progs_global_struct->self = edict_to_progs(server_player);
        progs_program_execute(progs_global_struct->PlayerPreThink);

        // whether the entity was freed is not needed after its think.
        (void)server_think_run(server_player);
    }

    server_player_move_state_set(user_command);

    player_move();
    assert_true(on_ground >= -1 && on_ground < player_move_state.physics_entity_count);
    assert_true(
        player_move_state.touch_count >= 0 && player_move_state.touch_count <= PHYSICS_ENTITIES_MAX
    );

    server_player_move_result_apply();

    if (!host_client->spectator) {
        server_player_touch_run();
    }
}

/*
===========
server_user_command_run_move

Chops up very long commands: msec is a byte, so halving until it is at most
50 takes at most 3 steps and yields at most 8 identical pieces.  Only the
first piece keeps the impulse.
===========
*/
static void server_user_command_run_move(user_command_t *user_command) {
    assert_true(user_command != nullptr);
    assert_true(host_client != nullptr);
    int32_t pieces = 1;

    server_command = *user_command;
    int32_t milliseconds = server_command.milliseconds;
    for (int32_t iteration = 0;
         loop_iteration_check(milliseconds > 50, iteration, SERVER_RUN_COMMAND_PIECES_MAX);
         iteration++) {
        milliseconds /= 2;
        pieces *= 2;
        if (pieces > SERVER_RUN_COMMAND_PIECES_MAX) {
            system_error("SV_RunCmd: too many pieces");
        }
    }
    assert_true(pieces >= 1 && pieces <= SERVER_RUN_COMMAND_PIECES_MAX);
    if (pieces == 1) {
        server_user_command_run_leaf(user_command);
        return;
    }
    for (int32_t piece = 0; piece < pieces; piece++) {
        server_command.milliseconds = static_cast<uint8_t>(milliseconds);
        if (piece > 0) {
            server_command.impulse = 0;
        }
        server_user_command_run_leaf(&server_command);
    }
}

/*
===========
server_user_command_run_post
===========
Done after running a player command.
*/
static void server_user_command_run_post(void) {
    assert_true(host_client != nullptr);
    assert_true(server_player != nullptr);
    // run post-think

    if (!host_client->spectator) {
        progs_global_struct->time = static_cast<float>(server.time);
        progs_global_struct->self = edict_to_progs(server_player);
        progs_program_execute(progs_global_struct->PlayerPostThink);
        server_new_missile_run();
    } else if (spectator_think) {
        progs_global_struct->time = static_cast<float>(server.time);
        progs_global_struct->self = edict_to_progs(server_player);
        progs_program_execute(spectator_think);
    }
}

static void server_user_moves_run(
    server_client_t *client,
    user_command_t *oldest,
    user_command_t *command_old,
    user_command_t *command_new
) {
    assert_true(client != nullptr && oldest != nullptr);
    assert_true(command_old != nullptr && command_new != nullptr);
    server_user_command_run_before();

    if (network_drop < 20) {
        for (int32_t drop_move = 0;
             loop_iteration_check(network_drop > 2, drop_move, NETWORK_DROP_MOVES_MAX);
             drop_move++) {
            server_user_command_run_move(&client->command_last);
            network_drop--;
        }
        if (network_drop > 1) {
            server_user_command_run_move(oldest);
        }
        if (network_drop > 0) {
            server_user_command_run_move(command_old);
        }
    }
    server_user_command_run_move(command_new);

    server_user_command_run_post();
}

// Reads and runs a move command. Returns false when the rest of the packet
// must be ignored.
[[nodiscard]] static bool
server_client_move_execute(server_client_t *client, int32_t sequence_hash) {
    assert_true(client != nullptr);
    assert_true(client == host_client);
    int32_t check_sum_index = message_read_count_get();
    uint8_t check_sum = static_cast<uint8_t>(message_byte_read());

    // read loss percentage
    client->loss_percentage = message_byte_read();

    user_command_t oldest;
    message_delta_user_command_read(&null_command, &oldest);
    user_command_t command_old;
    message_delta_user_command_read(&oldest, &command_old);
    user_command_t command_new;
    message_delta_user_command_read(&command_old, &command_new);

    if (client->state != CLIENT_SLOT_SPAWNED) {
        return true;
    }

    // a short or truncated packet leaves the checksummed span negative:
    // reject it before it reaches the CRC (the known negative-size-param crash)
    if (message_read_count_get() - check_sum_index - 1 < 0 ||
        message_read_count_get() > network_message.size_current) {
        return false; // a truncated packet: ignored like one that fails its checksum
    }
    // if the checksum fails, ignore the rest of the packet
    uint8_t calculated_check_sum = block_sequence_crc_byte(
        network_message.data + check_sum_index + 1,
        message_read_count_get() - check_sum_index - 1,
        sequence_hash
    );

    if (calculated_check_sum != check_sum) {
        console_debug_printf(
            "Failed command checksum for %s(%d) (%d != %d)\n",
            client->name,
            client->network_channel.incoming_sequence,
            check_sum,
            calculated_check_sum
        );
        return false;
    }

    if (!server.paused) {
        server_user_moves_run(client, &oldest, &command_old, &command_new);
    }

    client->command_last = command_new;
    client->command_last.buttons = 0; // avoid multiple fires on lag
    return true;
}

static void server_client_sequence_acknowledge(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client >= server_static.clients && client < server_static.clients + CLIENTS_MAX);
    // calc ping time
    client_frame_t *frame =
        &client->frames[client->network_channel.incoming_acknowledged & UPDATE_MASK];
    frame->ping_time = static_cast<float>(real_time - frame->sent_time);

    // make sure the reply sequence number matches the incoming
    // sequence number
    if (client->network_channel.incoming_sequence >= client->network_channel.outgoing_sequence) {
        client->network_channel.outgoing_sequence = client->network_channel.incoming_sequence;
    } else {
        client->send_message = false; // don't reply, sequences have slipped
    }

    // save time for ping calculations
    client->frames[client->network_channel.outgoing_sequence & UPDATE_MASK].sent_time = real_time;
    client->frames[client->network_channel.outgoing_sequence & UPDATE_MASK].ping_time = -1;
}

static void server_client_tiny_move_read(void) {
    assert_true(host_client != nullptr);
    assert_true(server_player != nullptr);
    vector_3_t origin;
    origin[0] = message_coordinate_read();
    origin[1] = message_coordinate_read();
    origin[2] = message_coordinate_read();
    // only allowed by spectators
    if (host_client->spectator) {
        vector_copy(origin, server_player->v.origin);
        server_link_edict(server_player, false);
    }
}

// Reads and runs one command of the client message. Returns false when the
// rest of the message must be ignored.
[[nodiscard]] static bool server_client_command_read(
    server_client_t *client, int32_t character, int32_t sequence_hash, bool *move_issued
) {
    assert_true(client != nullptr && move_issued != nullptr);
    assert_true(client == host_client);
    switch (character) {
        default:
            console_printf("SV_ReadClientMessage: unknown command char\n");
            server_client_drop(client);
            return false;

        case CLIENT_TO_SERVER_NO_OPERATION:
            break;

        case CLIENT_COMMAND_DELTA:
            client->delta_sequence = message_byte_read();
            break;

        case CLIENT_TO_SERVER_MOVE:
            if (*move_issued) {
                return false; // someone is trying to cheat...
            }

            *move_issued = true;

            if (!server_client_move_execute(client, sequence_hash)) {
                return false;
            }
            break;

        case CLIENT_TO_SERVER_STRING_COMMAND:
            server_user_command_execute(message_string_read());
            break;

        case CLIENT_COMMAND_TINY_MOVE:
            server_client_tiny_move_read();
            break;

        case CLIENT_COMMAND_UPLOAD:
            server_upload_next();
            break;
    }
    return true;
}

/*
===================
server_client_message_execute

The current network_message is parsed for the given client
===================
*/
void server_client_message_execute(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client >= server_static.clients && client < server_static.clients + CLIENTS_MAX);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    bool move_issued = false; //only allow one move command

    server_client_sequence_acknowledge(client);

    host_client = client;
    server_player = host_client->edict;

    //	seq_hash = (cl->network_channel.incoming_sequence & 0xffff) ; // ^ QUAKEWORLD_CHECK_HASH;
    int32_t sequence_hash = client->network_channel.incoming_sequence;

    // mark time so clients will know how much to predict
    // other players
    client->local_time = server.time;
    client->delta_sequence = -1; // no delta unless requested
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MESSAGE_LENGTH_MAX);
         iteration++) {
        if (message_bad_read) {
            console_printf("SV_ReadClientMessage: badread\n");
            server_client_drop(client);
            return;
        }

        int32_t character = message_byte_read();
        if (character == -1) {
            break;
        }

        if (!server_client_command_read(client, character, sequence_hash, &move_issued)) {
            return;
        }
    }
}

/*
==============
server_user_initialize
==============
*/
void server_user_initialize(void) {
    assert_true(client_roll_speed.name != nullptr);
    assert_true(server_map_check.name != nullptr);
    console_variable_register(&client_roll_speed);
    console_variable_register(&client_roll_angle);
    console_variable_register(&server_spectator_talk);
    console_variable_register(&server_map_check);
}
