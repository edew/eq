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
// server_main.cpp -- server main program

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

/*
=============================================================================

console_printf redirection

=============================================================================
*/

static char output_buffer[8000];

redirect_t server_redirected;

// console_printf -> server_redirect_flush -> ClientReliable* -> console_printf is the only
// cycle here: the client write functions print warnings.  While flushing,
// console_printf does not redirect, so the inner call never flushes again and the
// cycle is one level deep.
static bool server_flushing;

/*
==================
server_redirect_flush
==================
*/
static void server_redirect_flush(void) {
    assert_true(strlen(output_buffer) < sizeof(output_buffer));

    if (server_flushing) {
        system_error("SV_FlushRedirect: recursive flush");
    }
    server_flushing = true;
    assert_true(server_redirected != REDIRECT_CLIENT || host_client != nullptr);

    char send[8000 + 6];
    if (server_redirected == REDIRECT_PACKET) {
        send[0] = static_cast<char>(0xff);
        send[1] = static_cast<char>(0xff);
        send[2] = static_cast<char>(0xff);
        send[3] = static_cast<char>(0xff);
        send[4] = ANY_TO_CLIENT_PRINT;
        memory_copy(send + 5, output_buffer, strlen(output_buffer) + 1);

        network_packet_send(static_cast<int32_t>(strlen(send) + 1), send, network_from);
    } else if (server_redirected == REDIRECT_CLIENT) {
        client_reliable_write_begin(
            host_client, SERVER_TO_CLIENT_PRINT, static_cast<int32_t>(strlen(output_buffer) + 3)
        );
        client_reliable_write_byte(host_client, PRINT_HIGH);
        client_reliable_write_string(host_client, output_buffer);
    }

    server_flushing = false;

    // clear it
    output_buffer[0] = 0;
}

/*
==================
server_redirect_begin

  Send console_printf data to the remote client
  instead of the console
==================
*/
void server_redirect_begin(redirect_t redirect) {
    assert_true(!server_flushing);
    assert_true(
        redirect == REDIRECT_NONE || redirect == REDIRECT_PACKET || redirect == REDIRECT_CLIENT
    );
    server_redirected = redirect;
    output_buffer[0] = 0;
}

void server_redirect_end(void) {
    assert_true(!server_flushing);
    assert_true(server_redirected >= REDIRECT_NONE && server_redirected <= REDIRECT_PACKET);
    server_redirect_flush();
    server_redirected = REDIRECT_NONE;
}

/*
================
console_printf

Handles cursor positioning, line wrapping, etc
================
*/
constexpr int32_t PRINT_MESSAGE_MAX = 4096;

// FIXME: make a buffer size safe vsprintf?
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
__attribute__((format(printf, 1, 2))) void console_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(strlen(output_buffer) < sizeof(output_buffer));

    va_list argument_pointer;
    va_start(argument_pointer, format);
    char message[PRINT_MESSAGE_MAX];
    string_format_arguments_truncate(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);

    // add to redirected message
    if (server_redirected && !server_flushing) {
        if (strlen(message) + strlen(output_buffer) > sizeof(output_buffer) - 1) {
            server_redirect_flush();
        }
        string_append(output_buffer, message);
        return;
    }

    system_printf("%s", message); // also echo to debugging console
    if (server_log_file) {
        file_print(server_log_file, "%s", message);
    }
}

/*
================
console_debug_printf

A console_printf that only shows up if the "developer" console_variable is set
================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
__attribute__((format(printf, 1, 2))) void console_debug_printf(const char *format, ...) {
    assert_true(format != nullptr);

    if (!static_cast<bool>(developer.value)) {
        return;
    }

    va_list argument_pointer;
    va_start(argument_pointer, format);
    char message[PRINT_MESSAGE_MAX];
    string_format_arguments_truncate(message, sizeof(message), format, argument_pointer);
    va_end(argument_pointer);
    assert_true(strlen(message) < sizeof(message));

    console_printf("%s", message);
}

/*
=============================================================================

EVENT MESSAGES

=============================================================================
*/

static void server_to_client_print(server_client_t *client, int32_t level, char *string) {
    assert_true(client != nullptr && string != nullptr);
    assert_true(level >= 0 && level <= PRINT_CHAT);
    client_reliable_write_begin(
        client, SERVER_TO_CLIENT_PRINT, static_cast<int32_t>(strlen(string) + 3)
    );
    client_reliable_write_byte(client, level);
    client_reliable_write_string(client, string);
}

/*
=================
server_client_printf

Sends text across to be displayed if the level passes
=================
*/
__attribute__((format(printf, 3, 4))) void
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
server_client_printf(server_client_t *client, int32_t level, const char *format, ...) {
    assert_true(client != nullptr);
    assert_true(format != nullptr);

    if (level < client->message_level) {
        return;
    }

    va_list argument_pointer;
    va_start(argument_pointer, format);
    char string[1024];
    string_format_arguments_truncate(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    server_to_client_print(client, level, string);
}

/*
=================
server_broadcast_printf

Sends text to all active clients
=================
*/
__attribute__((format(printf, 2, 3))) void
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
server_broadcast_printf(int32_t level, const char *format, ...) {
    assert_true(format != nullptr);

    va_list argument_pointer;
    va_start(argument_pointer, format);
    char string[1024];
    string_format_arguments_truncate(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    system_printf("%s", string); // print to the console

    server_client_t *client;
    int32_t i;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (level < client->message_level) {
            continue;
        }
        if (!client->state) {
            continue;
        }

        server_to_client_print(client, level, string);
    }
}

/*
=================
server_broadcast_command

Sends text to all active clients
=================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
__attribute__((format(printf, 1, 2))) void server_broadcast_command(const char *format, ...) {
    assert_true(format != nullptr);

    if (!server.state) {
        return;
    }
    va_list argument_pointer;
    va_start(argument_pointer, format);
    char string[1024];
    string_format_arguments_truncate(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    assert_true(strlen(string) < sizeof(string));
    message_byte_write(&server.reliable_datagram, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(&server.reliable_datagram, string);
}

/*
=================
server_multicast

Sends the contents of server.multicast to a subset of the clients,
then clears server.multicast.

MULTICAST_ALL	same as broadcast
MULTICAST_PVS	send to clients potentially visible from org
MULTICAST_PHS	send to clients potentially hearable from org
=================
*/
[[nodiscard]] static uint8_t *server_multicast_mask_select(int32_t to, int32_t leaf_number) {
    assert_true(to >= MULTICAST_ALL && to <= MULTICAST_PVS_R);
    assert_true(server.world_model != nullptr);
    switch (to) {
        case MULTICAST_ALL_R:
        case MULTICAST_ALL:
            return server.pvs; // leaf 0 is everything;

        case MULTICAST_PHS_R:
        case MULTICAST_PHS:
            return server.phs + leaf_number * 4 * ((server.world_model->leafs_count + 31) >> 5);

        case MULTICAST_PVS_R:
        case MULTICAST_PVS:
            return server.pvs + leaf_number * 4 * ((server.world_model->leafs_count + 31) >> 5);

        default:
            server_error("SV_Multicast: bad to:%i", to);
    }
    return NULL;
}

// Whether the multicast reaches the client: it is within the PHS range, or the
// client's leaf is set in the mask.
[[nodiscard]] static bool server_multicast_client_reached(
    server_client_t *client, vector_3_t origin, int32_t to, const uint8_t *mask
) {
    assert_true(client != nullptr && client->edict != nullptr);
    assert_true(origin != nullptr && mask != nullptr);
    bool input_range = false;
    if (to == MULTICAST_PHS_R || to == MULTICAST_PHS) {
        vector_3_t delta;
        vector_subtract(origin, client->edict->v.origin, delta);
        input_range = vector_length(delta) <= 1024;
    }

    if (!input_range) {
        leaf_memory_t *leaf = model_leaf_for_point(client->edict->v.origin, server.world_model);
        if (leaf) {
            // -1 is because pvs rows are 1 based, not 0 based like leafs
            int32_t leaf_number = leaf - server.world_model->leafs - 1;
            assert_true(leaf_number >= -1 && leaf_number < server.world_model->leafs_count);
            if (!(mask[leaf_number >> 3] & (1 << (leaf_number & 7)))) {
                //				console_printf ("supressed multicast\n");
                return false;
            }
        }
    }
    return true;
}

void server_multicast(vector_3_t origin, int32_t to) {
    assert_true(origin != nullptr);
    assert_true(server.world_model != nullptr);
    assert_true(to >= MULTICAST_ALL && to <= MULTICAST_PVS_R);
    leaf_memory_t *leaf = model_leaf_for_point(origin, server.world_model);
    int32_t leaf_number = 0;
    if (leaf) {
        leaf_number = leaf - server.world_model->leafs;
    }
    uint8_t *mask = server_multicast_mask_select(to, leaf_number);
    bool reliable = to == MULTICAST_ALL_R || to == MULTICAST_PHS_R || to == MULTICAST_PVS_R;

    // send the data to all relevent clients
    server_client_t *client = server_static.clients;
    for (int32_t j = 0; j < CLIENTS_MAX; j++, client++) {
        if (client->state != CLIENT_SLOT_SPAWNED) {
            continue;
        }
        if (!server_multicast_client_reached(client, origin, to, mask)) {
            continue;
        }

        if (reliable) {
            client_reliable_check_block(client, server.multicast.size_current);
            client_reliable_write_sized_buffer(
                client, server.multicast.data, server.multicast.size_current
            );
        } else {
            sized_buffer_write(
                &client->datagram, server.multicast.data, server.multicast.size_current
            );
        }
    }

    sized_buffer_clear(&server.multicast);
}

[[nodiscard]] static int32_t server_sound_channel_flags(int32_t volume, float attenuation) {
    assert_true(volume >= 0 && volume <= 255);
    assert_true(attenuation >= 0 && attenuation <= 4);
    int32_t flags = 0;
    if (volume != DEFAULT_SOUND_PACKET_VOLUME) {
        flags |= SOUND_VOLUME;
    }
    if (!float_is_exactly(static_cast<double>(attenuation), DEFAULT_SOUND_PACKET_ATTENUATION)) {
        flags |= SOUND_ATTENUATION;
    }
    return flags;
}

static void server_sound_message_write(
    int32_t channel, int32_t volume, float attenuation, int32_t sound_number, vector_3_t origin
) {
    assert_true(origin != nullptr);
    assert_true(sound_number > 0 && sound_number < SOUNDS_MAX);
    message_byte_write(&server.multicast, SERVER_TO_CLIENT_SOUND);
    message_short_write(&server.multicast, channel);
    if (channel & SOUND_VOLUME) {
        message_byte_write(&server.multicast, volume);
    }
    if (channel & SOUND_ATTENUATION) {
        message_byte_write(&server.multicast, static_cast<int32_t>(attenuation * 64));
    }
    message_byte_write(&server.multicast, sound_number);
    for (int32_t i = 0; i < 3; i++) {
        message_coordinate_write(&server.multicast, origin[i]);
    }
}

/*  
==================
server_sound_start

Each entity can have eight independant sound sources, like voice,
weapon, feet, etc.

Channel 0 is an auto-allocate channel, the others override anything
allready running on that entity/channel pair.

An attenuation of 0 will play full volume everywhere in the level.
Larger attenuations will drop off.  (max 4 attenuation)

==================
*/
// The precache number of the sample, or 0 when it is not precached.
[[nodiscard]] static int32_t server_sound_number_find(const char *sample) {
    assert_true(sample != nullptr);
    assert_true(server.state != SERVER_STATE_DEAD);
    // find precache number for sound
    int32_t sound_number = 1;
    for (; sound_number < SOUNDS_MAX && server.sound_precache[sound_number]; sound_number++) {
        if (!strcmp(sample, server.sound_precache[sound_number])) {
            break;
        }
    }

    if (sound_number == SOUNDS_MAX || !server.sound_precache[sound_number]) {
        return 0;
    }
    return sound_number;
}

static void server_sound_origin_get(const edict_t *entity, vector_3_t origin) {
    assert_true(entity != nullptr && origin != nullptr);
    assert_true(double_is_finite(static_cast<double>(entity->v.origin[0])));
    // use the entity origin unless it is a bmodel
    if (float_is_exactly(entity->v.solid, SOLID_BSP)) {
        for (int32_t i = 0; i < 3; i++) {
            origin[i] = static_cast<vector_component_t>(
                static_cast<double>(entity->v.origin[i]) +
                0.5 * (static_cast<double>(entity->v.mins[i] + entity->v.maxs[i]))
            );
        }
    } else {
        vector_copy(entity->v.origin, origin);
    }
}

void server_sound_start(
    edict_t *entity, int32_t channel, const char *sample, int32_t volume, float attenuation
) {
    assert_true(entity != nullptr && sample != nullptr);
    assert_true(server.state != SERVER_STATE_DEAD);
    bool reliable = false;

    if (volume < 0 || volume > 255) {
        server_error("SV_StartSound: volume = %i", volume);
    }

    if (attenuation < 0 || attenuation > 4) {
        server_error("SV_StartSound: attenuation = %f", static_cast<double>(attenuation));
    }

    if (channel < 0 || channel > 15) {
        server_error("SV_StartSound: channel = %i", channel);
    }

    int32_t sound_number = server_sound_number_find(sample);
    if (sound_number == 0) {
        console_printf("SV_StartSound: %s not precacheed\n", sample);
        return;
    }

    int32_t entity_number = edict_to_number(entity);
    assert_true(entity_number >= 0 && entity_number < server.edicts_count);
    assert_true(sound_number > 0 && sound_number < SOUNDS_MAX);

    bool use_phs;
    if ((channel & 8) || !static_cast<bool>(server_phs.value)) // no PHS flag
    {
        if (channel & 8) {
            reliable = true; // sounds that break the phs are reliable
        }
        use_phs = false;
        channel &= 7;
    } else {
        use_phs = true;
    }

    //	if (channel == CHANNEL_BODY || channel == CHANNEL_VOICE)
    //		reliable = true;

    channel = (entity_number << 3) | channel;

    channel |= server_sound_channel_flags(volume, attenuation);

    vector_3_t origin;
    server_sound_origin_get(entity, origin);

    server_sound_message_write(channel, volume, attenuation, sound_number, origin);

    if (use_phs) {
        server_multicast(origin, reliable ? MULTICAST_PHS_R : MULTICAST_PHS);
    } else {
        server_multicast(origin, reliable ? MULTICAST_ALL_R : MULTICAST_ALL);
    }
}

/*
===============================================================================

FRAME UPDATES

===============================================================================
*/

int32_t server_nail_model, server_super_nail_model, server_player_model;

void server_model_numbers_find(void) {
    assert_true(server.state != SERVER_STATE_DEAD);
    assert_true(server.model_precache[0] != nullptr);

    server_nail_model = -1;
    server_super_nail_model = -1;
    server_player_model = -1;

    for (int32_t i = 0; i < MODELS_MAX; i++) {
        if (!server.model_precache[i]) {
            break;
        }
        if (!strcmp(server.model_precache[i], "progs/spike.mdl")) {
            server_nail_model = i;
        }
        if (!strcmp(server.model_precache[i], "progs/s_spike.mdl")) {
            server_super_nail_model = i;
        }
        if (!strcmp(server.model_precache[i], "progs/player.mdl")) {
            server_player_model = i;
        }
    }
    assert_true(
        server_nail_model < MODELS_MAX && server_super_nail_model < MODELS_MAX &&
        server_player_model < MODELS_MAX
    );
}

/*
==================
server_client_data_to_message_write

==================
*/
void server_client_data_to_message_write(server_client_t *client, sized_buffer_t *message) {
    assert_true(client != nullptr && message != nullptr);
    assert_true(client->edict != nullptr);

    edict_t *entity = client->edict;

    // send the chokecount for render_network_graph
    if (client->choke_count) {
        message_byte_write(message, SERVER_COMMAND_CHOKE_COUNT);
        message_byte_write(message, client->choke_count);
        client->choke_count = 0;
    }

    edict_t *other;
    // send a damage message if the player got hit this frame
    if (static_cast<bool>(entity->v.dmg_take) || static_cast<bool>(entity->v.dmg_save)) {
        other = progs_to_edict(entity->v.dmg_inflictor);
        message_byte_write(message, SERVER_TO_CLIENT_DAMAGE);
        message_byte_write(message, static_cast<int32_t>(entity->v.dmg_save));
        message_byte_write(message, static_cast<int32_t>(entity->v.dmg_take));
        for (int32_t i = 0; i < 3; i++) {
            message_coordinate_write(
                message,
                static_cast<float>(
                    static_cast<double>(other->v.origin[i]) +
                    0.5 * (static_cast<double>(other->v.mins[i] + other->v.maxs[i]))
                )
            );
        }

        entity->v.dmg_take = 0;
        entity->v.dmg_save = 0;
    }

    // a fixangle might get lost in a dropped packet.  Oh well.
    if (static_cast<bool>(entity->v.fixangle)) {
        message_byte_write(message, SERVER_TO_CLIENT_SET_ANGLE);
        for (int32_t i = 0; i < 3; i++) {
            message_angle_write(message, entity->v.angles[i]);
        }
        entity->v.fixangle = 0;
    }
}

/*
=======================
server_client_stats_update

Performs a delta update of the stats array.  This should only be performed
when a reliable message can be delivered this frame.
=======================
*/
static void server_client_stats_update(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client->spec_track >= 0 && client->spec_track <= CLIENTS_MAX);

    edict_t *entity = client->edict;
    int32_t stats[CLIENT_STATS_MAX];
    memory_set(stats, 0, sizeof(stats));

    // if we are a spectator and we are tracking a player, we get his stats
    // so our status bar reflects his
    if (client->spectator && client->spec_track > 0) {
        entity = server_static.clients[client->spec_track - 1].edict;
    }

    assert_true(entity != nullptr);
    stats[STATISTIC_HEALTH] = static_cast<int32_t>(entity->v.health);
    stats[STATISTIC_WEAPON] = server_model_index(progs_string_get(entity->v.weaponmodel));
    stats[STATISTIC_AMMO] = static_cast<int32_t>(entity->v.currentammo);
    stats[STATISTIC_ARMOR] = static_cast<int32_t>(entity->v.armorvalue);
    stats[STATISTIC_SHELLS] = static_cast<int32_t>(entity->v.ammo_shells);
    stats[STATISTIC_NAILS] = static_cast<int32_t>(entity->v.ammo_nails);
    stats[STATISTIC_ROCKETS] = static_cast<int32_t>(entity->v.ammo_rockets);
    stats[STATISTIC_CELLS] = static_cast<int32_t>(entity->v.ammo_cells);
    if (!client->spectator) {
        stats[STATISTIC_ACTIVE_WEAPON] = static_cast<int32_t>(entity->v.weapon);
    }
    // stuff the sigil bits into the high bits of items for status_bar
    stats[STAT_ITEMS] = static_cast<int32_t>(entity->v.items) |
                        (static_cast<int32_t>(progs_global_struct->serverflags) << 28);

    for (int32_t i = 0; i < CLIENT_STATS_MAX; i++) {
        if (stats[i] != client->stats[i]) {
            client->stats[i] = stats[i];
            if (stats[i] >= 0 && stats[i] <= 255) {
                client_reliable_write_begin(client, SERVER_TO_CLIENT_UPDATE_STAT, 3);
                client_reliable_write_byte(client, i);
                client_reliable_write_byte(client, stats[i]);
            } else {
                client_reliable_write_begin(client, SERVER_COMMAND_UPDATE_STAT_LONG, 6);
                client_reliable_write_byte(client, i);
                client_reliable_write_long(client, stats[i]);
            }
        }
    }
}

/*
=======================
server_client_datagram_send
=======================
*/
[[nodiscard]] static bool server_client_datagram_send(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client->state == CLIENT_SLOT_SPAWNED);

    uint8_t buffer[DATAGRAM_MAX];
    sized_buffer_t message;
    message.data = buffer;
    message.size_max = sizeof(buffer);
    message.size_current = 0;
    message.allow_overflow = true;
    message.overflowed = false;

    // add the client specific data to the datagram
    server_client_data_to_message_write(client, &message);

    // send over all the objects that are in the PVS
    // this will include clients, a packetentities, and
    // possibly a nails update
    server_entities_to_client_write(client, &message);

    // copy the accumulated multicast datagram
    // for this client out to the message
    if (client->datagram.overflowed) {
        console_printf("WARNING: datagram overflowed for %s\n", client->name);
    } else {
        sized_buffer_write(&message, client->datagram.data, client->datagram.size_current);
    }
    sized_buffer_clear(&client->datagram);

    // send deltas over reliable stream
    if (network_channel_can_send_reliable(&client->network_channel)) {
        server_client_stats_update(client);
    }

    if (message.overflowed) {
        console_printf("WARNING: msg overflowed for %s\n", client->name);
        sized_buffer_clear(&message);
    }

    assert_true(message.size_current >= 0 && message.size_current <= DATAGRAM_MAX);
    // send the datagram
    network_channel_transmit(&client->network_channel, message.size_current, buffer);

    return true;
}

/*
=======================
server_reliable_messages_update
=======================
*/
static void server_client_changes_send(server_client_t *spawned_client, int32_t i) {
    assert_true(spawned_client != nullptr && spawned_client->edict != nullptr);
    assert_true(i >= 0 && i < CLIENTS_MAX);
    if (spawned_client->send_info) {
        spawned_client->send_info = false;
        server_full_client_update(spawned_client, &server.reliable_datagram);
    }
    if (!float_is_exactly(
            static_cast<float>(spawned_client->frags_old), spawned_client->edict->v.frags
        )) {
        server_client_t *client = server_static.clients;
        for (int32_t j = 0; j < CLIENTS_MAX; j++, client++) {
            if (client->state < CLIENT_SLOT_CONNECTED) {
                continue;
            }
            client_reliable_write_begin(client, SERVER_TO_CLIENT_UPDATE_FRAGS, 4);
            client_reliable_write_byte(client, i);
            client_reliable_write_short(
                client, static_cast<int32_t>(spawned_client->edict->v.frags)
            );
        }

        spawned_client->frags_old = static_cast<int32_t>(spawned_client->edict->v.frags);
    }

    // maxspeed/entgravity changes
    edict_t *entity = spawned_client->edict;

    progs_value_t *value = edict_field_value_get(entity, "gravity");
    if (value && !float_is_exactly(spawned_client->entity_gravity, value->float_value)) {
        spawned_client->entity_gravity = value->float_value;
        client_reliable_write_begin(spawned_client, SERVER_COMMAND_ENTITY_GRAVITY, 5);
        client_reliable_write_float(spawned_client, spawned_client->entity_gravity);
    }
    value = edict_field_value_get(entity, "maxspeed");
    if (value && !float_is_exactly(spawned_client->speed_max, value->float_value)) {
        spawned_client->speed_max = value->float_value;
        client_reliable_write_begin(spawned_client, SERVER_COMMAND_SPEED_MAX, 5);
        client_reliable_write_float(spawned_client, spawned_client->speed_max);
    }
}

static void server_reliable_messages_update(void) {
    assert_true(server.reliable_datagram.size_current >= 0);
    assert_true(server.datagram.size_current >= 0);
    // check for changes to be sent over the reliable streams to all clients
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        host_client = &server_static.clients[i];
        if (host_client->state != CLIENT_SLOT_SPAWNED) {
            continue;
        }
        server_client_changes_send(host_client, i);
    }

    if (server.datagram.overflowed) {
        sized_buffer_clear(&server.datagram);
    }

    // append the broadcast messages to each client messages
    server_client_t *client = server_static.clients;
    for (int32_t j = 0; j < CLIENTS_MAX; j++, client++) {
        if (client->state < CLIENT_SLOT_CONNECTED) {
            continue; // reliables go to all connected or spawned
        }

        client_reliable_check_block(client, server.reliable_datagram.size_current);
        client_reliable_write_sized_buffer(
            client, server.reliable_datagram.data, server.reliable_datagram.size_current
        );

        if (client->state != CLIENT_SLOT_SPAWNED) {
            continue; // datagrams only go to spawned
        }
        sized_buffer_write(&client->datagram, server.datagram.data, server.datagram.size_current);
    }

    sized_buffer_clear(&server.reliable_datagram);
    sized_buffer_clear(&server.datagram);
}

static void server_back_buffer_flush(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    // check to see if we have a backbuf to stick in the reliable
    if (client->back_buffer_count) {
        // will it fit?
        if (client->network_channel.message.size_current + client->back_buffer_size[0] <
            client->network_channel.message.size_max) {
            console_debug_printf(
                "%s: backbuf %d bytes\n", client->name, client->back_buffer_size[0]
            );

            // it'll fit
            sized_buffer_write(
                &client->network_channel.message,
                client->back_buffer_data[0],
                client->back_buffer_size[0]
            );

            //move along, move along
            for (int32_t j = 1; j < loop_bound_check(client->back_buffer_count, BACK_BUFFERS_MAX);
                 j++) {
                memory_copy(
                    client->back_buffer_data[j - 1],
                    client->back_buffer_data[j],
                    static_cast<size_t>(client->back_buffer_size[j])
                );
                client->back_buffer_size[j - 1] = client->back_buffer_size[j];
            }

            client->back_buffer_count--;
            if (client->back_buffer_count > 0 && client->back_buffer_count <= BACK_BUFFERS_MAX) {
                memory_set(&client->back_buffer, 0, sizeof(client->back_buffer));
                client->back_buffer.data = client->back_buffer_data[client->back_buffer_count - 1];
                client->back_buffer.size_current =
                    client->back_buffer_size[client->back_buffer_count - 1];
                client->back_buffer.size_max = sizeof(client->back_buffer_data[0]);
            }
        }
    }
}

static void server_reliable_overflow_check(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client->state != 0);
    // if the reliable message overflowed,
    // drop the client
    if (client->network_channel.message.overflowed) {
        sized_buffer_clear(&client->network_channel.message);
        sized_buffer_clear(&client->datagram);
        server_broadcast_printf(PRINT_HIGH, "%s overflowed\n", client->name);
        console_printf("WARNING: reliable overflow for %s\n", client->name);
        server_client_drop(client);
        client->send_message = true;
        client->network_channel.clear_time = 0; // don't choke this message
    }
}

/*
=======================
server_client_messages_send
=======================
*/
void server_client_messages_send(void) {
    assert_true(server.reliable_datagram.size_current >= 0);
    assert_true(server.datagram.size_current >= 0);

    // update frags, names, etc
    server_reliable_messages_update();

    // build individual updates
    server_client_t *client = server_static.clients;
    for (int32_t i = 0; i < CLIENTS_MAX; i++, client++) {
        if (!client->state) {
            continue;
        }

        if (client->drop) {
            server_client_drop(client);
            client->drop = false;
            continue;
        }

        server_back_buffer_flush(client);

        server_reliable_overflow_check(client);

        // only send messages if the client has sent one
        // and the bandwidth is not choked
        if (!client->send_message) {
            continue;
        }
        client->send_message = false; // try putting this after choke?
        if (!server.paused && !network_channel_can_send_packet(&client->network_channel)) {
            client->choke_count++;
            continue; // bandwidth choke
        }

        if (client->state == CLIENT_SLOT_SPAWNED) {
            // a failed send is handled by the client's rate and drop logic.
            (void)server_client_datagram_send(client);
        } else {
            network_channel_transmit(&client->network_channel, 0, NULL); // just update reliable
        }
    }
}

/*
=======================
server_messages_to_all_send

FIXME: does this sequence right?
=======================
*/
void server_messages_to_all_send(void) {
    assert_true(server.reliable_datagram.size_current >= 0);
    assert_true(server.datagram.size_current >= 0);

    int32_t i;
    server_client_t *client;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (client->state) { // FIXME: should this only send to active?
            client->send_message = true;
        }
    }

    server_client_messages_send();
}
