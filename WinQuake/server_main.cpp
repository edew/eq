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

#include "quake_definitions.h"

server_t server;
server_static_t server_static;

static char local_models[MODELS_MAX][5]; // inline model names for precache

//============================================================================

/*
===============
server_initialize
===============
*/
void server_initialize(void) {
    console_variable_register(&server_velocity_max);
    console_variable_register(&server_gravity);
    console_variable_register(&server_friction);
    console_variable_register(&server_edge_friction);
    console_variable_register(&server_stop_speed);
    console_variable_register(&server_speed_max);
    console_variable_register(&server_accelerate);
    console_variable_register(&server_ideal_pitch_scale);
    console_variable_register(&server_aim);
    console_variable_register(&server_no_step);

    for (int32_t i = 0; i < MODELS_MAX; i++) {
        // text longer than the buffer is cut
        (void)snprintf(local_models[i], sizeof(local_models[i]), "*%i", i);
    }
    assert_true(local_models[1][0] == '*');
    assert_true(local_models[MODELS_MAX - 1][0] == '*');
}

/*
=============================================================================

EVENT MESSAGES

=============================================================================
*/

/*  
==================
server_particle_start

Make sure the event gets sent to all clients
==================
*/
void server_particle_start(
    vector_3_t origin_2, const vector_3_t direction, int32_t color, int32_t count
) {
    assert_true(origin_2 != nullptr);
    assert_true(direction != nullptr);
    assert_true(count >= 0);

    if (server.datagram.size_current > DATAGRAM_MAX - 16) {
        return;
    }
    message_byte_write(&server.datagram, SERVER_TO_CLIENT_PARTICLE);
    message_coordinate_write(&server.datagram, origin_2[0]);
    message_coordinate_write(&server.datagram, origin_2[1]);
    message_coordinate_write(&server.datagram, origin_2[2]);
    for (int32_t i = 0; i < 3; i++) {
        int32_t value = static_cast<int32_t>(direction[i] * 16);
        if (value > 127) {
            value = 127;
        } else if (value < -128) {
            value = -128;
        }
        message_char_write(&server.datagram, value);
    }
    message_byte_write(&server.datagram, count);
    message_byte_write(&server.datagram, color);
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
// The precache number of a sound sample, or 0 when it is not precached.
[[nodiscard]] static int32_t server_sound_number_find(const char *sample) {
    assert_true(sample != nullptr);
    assert_true(SOUNDS_MAX > 1);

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

// The bits of the sound message fields that differ from their defaults.
[[nodiscard]] static int32_t server_sound_field_mask(int32_t volume, float attenuation) {
    assert_true(volume >= 0);
    assert_true(volume <= 255);

    int32_t field_mask = 0;
    if (volume != DEFAULT_SOUND_PACKET_VOLUME) {
        field_mask |= SOUND_VOLUME;
    }
    if (!float_is_exactly(static_cast<double>(attenuation), DEFAULT_SOUND_PACKET_ATTENUATION)) {
        field_mask |= SOUND_ATTENUATION;
    }
    return field_mask;
}

void server_sound_start(
    edict_t *edict, int32_t channel, const char *sample, int32_t volume, float attenuation
) {
    assert_true(edict != nullptr);
    assert_true(sample != nullptr);

    if (volume < 0 || volume > 255) {
        system_error("SV_StartSound: volume = %i", volume);
    }

    if (attenuation < 0 || attenuation > 4) {
        system_error("SV_StartSound: attenuation = %f", static_cast<double>(attenuation));
    }

    if (channel < 0 || channel > 7) {
        system_error("SV_StartSound: channel = %i", channel);
    }

    if (server.datagram.size_current > DATAGRAM_MAX - 16) {
        return;
    }

    // find precache number for sound
    int32_t sound_number = server_sound_number_find(sample);
    if (sound_number == 0) {
        console_printf("SV_StartSound: %s not precacheed\n", sample);
        return;
    }

    int32_t entity = edict_to_number(edict);

    channel = (entity << 3) | channel;

    int32_t field_mask = server_sound_field_mask(volume, attenuation);

    // directed messages go only to the entity the are targeted on
    message_byte_write(&server.datagram, SERVER_TO_CLIENT_SOUND);
    message_byte_write(&server.datagram, field_mask);
    if (field_mask & SOUND_VOLUME) {
        message_byte_write(&server.datagram, volume);
    }
    if (field_mask & SOUND_ATTENUATION) {
        message_byte_write(&server.datagram, static_cast<int32_t>(attenuation * 64));
    }
    message_short_write(&server.datagram, channel);
    message_byte_write(&server.datagram, sound_number);
    for (int32_t i = 0; i < 3; i++) {
        message_coordinate_write(
            &server.datagram,
            static_cast<float>(
                static_cast<double>(edict->v.origin[i]) +
                0.5 * (static_cast<double>(edict->v.mins[i] + edict->v.maxs[i]))
            )
        );
    }
}

/*
==============================================================================

CLIENT SPAWNING

==============================================================================
*/

/*
================
server_info_send

Sends the first message from the server to a connected client.
This will be sent on the initial connection and upon each server load.
================
*/
static void server_info_send(server_client_t *client) {
    assert_true(client->message.data != nullptr);
    assert_true(client->message.size_max > 0);
    assert_true(client != nullptr);

    message_byte_write(&client->message, SERVER_TO_CLIENT_PRINT);
    // text longer than the buffer is cut
    char message[2048];
    (void)snprintf(
        message, sizeof(message), "%c\nVERSION %4.2f SERVER (%i CRC)", 2, VERSION, progs_crc
    );
    message_string_write(&client->message, message);

    message_byte_write(&client->message, SERVER_TO_CLIENT_SERVER_INFO);
    message_long_write(&client->message, PROTOCOL_VERSION);
    message_byte_write(&client->message, server_static.clients_max);

    if (!static_cast<bool>(cooperative.value) && static_cast<bool>(deathmatch.value)) {
        message_byte_write(&client->message, GAME_DEATHMATCH);
    } else {
        message_byte_write(&client->message, GAME_COOPERATIVE);
    }

    // text longer than the buffer is cut
    (void)snprintf(message, sizeof(message), "%s", progs_string_get(server.edicts->v.message));

    message_string_write(&client->message, message);

    for (int32_t i = 1; i < MODELS_MAX && server.model_precache[i]; i++) {
        message_string_write(&client->message, server.model_precache[i]);
    }
    message_byte_write(&client->message, 0);

    for (int32_t i = 1; i < SOUNDS_MAX && server.sound_precache[i]; i++) {
        message_string_write(&client->message, server.sound_precache[i]);
    }
    message_byte_write(&client->message, 0);

    // send music
    message_byte_write(&client->message, SERVER_TO_CLIENT_CD_TRACK);
    message_byte_write(&client->message, static_cast<int32_t>(server.edicts->v.sounds));
    message_byte_write(&client->message, static_cast<int32_t>(server.edicts->v.sounds));

    // set view
    message_byte_write(&client->message, SERVER_TO_CLIENT_SET_VIEW);
    message_short_write(&client->message, edict_to_number(client->edict));

    message_byte_write(&client->message, SERVER_TO_CLIENT_SIGNON_NUMBER);
    message_byte_write(&client->message, 1);

    client->send_signon = true;
    client->spawned = false; // need prespawn, spawn, etc
}

/*
================
server_client_connect

Initializes a server_client_t for a new net connection.  This will only be called
once for a player each game, not once for each level change.
================
*/
static void server_client_connect(int32_t client_number) {
    assert_true(client_number >= 0);
    assert_true(client_number < server_static.clients_max);

    server_client_t *client = server_static.clients + client_number;

    console_debug_printf("Client %s connected\n", client->network_connection->address);

    int32_t edict_number = client_number + 1;

    edict_t *edict = edict_from_number(edict_number);

    // set up the server_client_t
    struct network_socket_t *network_connection = client->network_connection;

    float spawn_parameters[SPAWN_PARAMETERS_COUNT];
    if (server.load_game) {
        // the result is the destination pointer
        (void)memcpy(spawn_parameters, client->spawn_parameters, sizeof(spawn_parameters));
    }
    // the result is the destination pointer
    (void)memset(client, 0, sizeof(*client));
    client->network_connection = network_connection;

    string_copy(client->name, "unconnected");
    client->active = true;
    client->spawned = false;
    client->edict = edict;
    client->message.data = client->message_buffer;
    client->message.size_max = sizeof(client->message_buffer);
    client->message.allow_overflow = true; // we can catch it

    client->privileged = false;

    if (server.load_game) {
        // the result is the destination pointer
        (void)memcpy(client->spawn_parameters, spawn_parameters, sizeof(spawn_parameters));
    } else {
        // call the progs to get default spawn parms for the new client
        progs_program_execute(progs_global_variables->SetNewParms);
        if (host_error_state.pending) {
            return;
        }
        for (int32_t i = 0; i < SPAWN_PARAMETERS_COUNT; i++) {
            // parm1 to parm16 are consecutive floats in the progs.dat globals layout.
            // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
            client->spawn_parameters[i] = (&progs_global_variables->parm1)[i];
        }
    }

    server_info_send(client);
}

/*
===================
server_check_for_new_clients

===================
*/
void server_check_for_new_clients(void) {
    assert_true(server_static.clients != nullptr);

    //
    // check for new connections
    //
    // every new connection takes a client slot, so there are clients_max of them
    for (int32_t connections = 0; loop_iteration_check(true, connections, SCOREBOARD_MAX + 1);
         connections++) {
        assert_true(connections < server_static.clients_max + 1);
        struct network_socket_t *result = network_new_connections_check();
        if (!result) {
            break;
        }

        //
        // init a new client structure
        //
        int32_t i;
        for (i = 0; i < server_static.clients_max; i++) {
            if (!server_static.clients[i].active) {
                break;
            }
        }
        if (i == server_static.clients_max) {
            system_error("Host_CheckForNewClients: no free clients");
        }

        server_static.clients[i].network_connection = result;
        server_client_connect(i);
        if (host_error_state.pending) {
            return;
        }

        network_active_connections++;
    }
}

/*
===============================================================================

FRAME UPDATES

===============================================================================
*/

/*
==================
server_datagram_clear

==================
*/
void server_datagram_clear(void) {
    assert_true(server.datagram.data != nullptr);
    assert_true(server.datagram.size_max > 0);
    sized_buffer_clear(&server.datagram);
}

/*
=============================================================================

The PVS must include a small area around the client to allow head bobbing
or other small motion on the client side.  Otherwise, a bob might cause an
entity that should be visible to not show up, especially when the bob
crosses a waterline.

=============================================================================
*/

static int32_t fat_bytes;
static uint8_t fat_pvs[MAP_LEAFS_MAX / 8];

static void server_fat_pvs_add(vector_3_t origin_2, node_memory_t *root) {
    assert_true(root != nullptr);
    assert_true(server.world_model != nullptr);
    assert_true(origin_2 != nullptr);

    // Pending far halves, in preorder.  Each level of the tree leaves at most
    // one behind, so the stack never exceeds the tree depth: at most
    // MAP_NODES_MAX, since a node is on the path only once.  Static: it is
    // too big for the C stack and nothing re-enters this function.
    static node_memory_t *stack[MAP_NODES_MAX + 1];
    int32_t depth = 0;
    node_memory_t *node = root;

    for (int32_t step = 0; step < 2 * MAP_NODES_MAX + 1; step++) {
        // if this is a leaf, accumulate the pvs bits
        if (node->contents < 0) {
            if (node->contents != CONTENTS_SOLID) {
                uint8_t *pvs =
                    model_leaf_pvs(reinterpret_cast<leaf_memory_t *>(node), server.world_model);
                assert_true(fat_bytes <= array_count(fat_pvs));
                for (int32_t i = 0; i < fat_bytes; i++) {
                    fat_pvs[i] |= pvs[i];
                }
            }
            if (depth == 0) {
                return;
            }
            node = stack[--depth];
            continue;
        }

        plane_memory_t *plane = node->plane;
        float distance = vector_dot(origin_2, plane->normal) - plane->distance;
        if (distance > 8) {
            node = node->children[0];
        } else if (distance < -8) {
            node = node->children[1];
        } else { // go down both
            if (depth >= MAP_NODES_MAX + 1) {
                system_error("SV_AddToFatPVS: node stack overflow");
            }
            stack[depth++] = node->children[1];
            node = node->children[0];
        }
    }
    system_error("SV_AddToFatPVS: step limit exceeded");
}

/*
=============
server_fat_pvs_build

Calculates a PVS that is the inclusive or of all leafs within 8 pixels of the
given point.
=============
*/
[[nodiscard]] static uint8_t *server_fat_pvs_build(vector_3_t origin_2) {
    assert_true(origin_2 != nullptr);
    assert_true(server.world_model != nullptr);
    fat_bytes = (server.world_model->leafs_count + 31) >> 3;
    memory_set(fat_pvs, 0, fat_bytes);
    server_fat_pvs_add(origin_2, server.world_model->nodes);
    return fat_pvs;
}

//=============================================================================

/*
=============
server_entities_to_client_write

=============
*/
// Whether the entity is in the potentially visible set. The client is always sent, and
// entities without a visible model never are.
[[nodiscard]] static bool
server_entity_visible(const edict_t *edict, const edict_t *client_edict, const uint8_t *pvs) {
    assert_true(edict != nullptr);
    assert_true(pvs != nullptr);

    if (edict == client_edict) { // clent is ALLWAYS sent
        return true;
    }

    // ignore ents without visible models
    if (!static_cast<bool>(edict->v.modelindex) || !*progs_string_get(edict->v.model)) {
        return false;
    }

    assert_true(edict->leafs_count <= ENTITY_LEAFS_MAX);
    for (int32_t i = 0; i < edict->leafs_count; i++) {
        if (pvs[edict->leaf_numbers[i] >> 3] & (1 << (edict->leaf_numbers[i] & 7))) {
            return true;
        }
    }
    return false; // not visible
}

// The update bits of the fields of the entity that differ from its baseline.
[[nodiscard]] static int32_t server_entity_update_bits(const edict_t *edict, int32_t entity_index) {
    assert_true(edict != nullptr);
    assert_true(entity_index >= 1);

    int32_t bits = 0;

    for (int32_t i = 0; i < 3; i++) {
        float miss = edict->v.origin[i] - edict->baseline.origin[i];
        if (static_cast<double>(miss) < -0.1 || static_cast<double>(miss) > 0.1) {
            bits |= ENTITY_UPDATE_ORIGIN_1 << i;
        }
    }

    if (!float_is_exactly(edict->v.angles[0], edict->baseline.angles[0])) {
        bits |= ENTITY_UPDATE_ANGLE_1;
    }

    if (!float_is_exactly(edict->v.angles[1], edict->baseline.angles[1])) {
        bits |= ENTITY_UPDATE_ANGLE_2;
    }

    if (!float_is_exactly(edict->v.angles[2], edict->baseline.angles[2])) {
        bits |= ENTITY_UPDATE_ANGLE_3;
    }

    if (float_is_exactly(edict->v.movetype, MOVE_TYPE_STEP)) {
        bits |= ENTITY_UPDATE_NO_INTERPOLATION; // don't mess up the step animation
    }

    if (!float_is_exactly(static_cast<float>(edict->baseline.color_map), edict->v.colormap)) {
        bits |= ENTITY_UPDATE_COLOR_MAP;
    }

    if (!float_is_exactly(static_cast<float>(edict->baseline.skin), edict->v.skin)) {
        bits |= ENTITY_UPDATE_SKIN;
    }

    if (!float_is_exactly(static_cast<float>(edict->baseline.frame), edict->v.frame)) {
        bits |= ENTITY_UPDATE_FRAME;
    }

    if (!float_is_exactly(static_cast<float>(edict->baseline.effects), edict->v.effects)) {
        bits |= ENTITY_UPDATE_EFFECTS;
    }

    if (!float_is_exactly(static_cast<float>(edict->baseline.model_index), edict->v.modelindex)) {
        bits |= ENTITY_UPDATE_MODEL;
    }

    if (entity_index >= 256) {
        bits |= ENTITY_UPDATE_LONG_ENTITY;
    }

    if (bits >= 256) {
        bits |= ENTITY_UPDATE_MORE_BITS;
    }
    return bits;
}

// Writes the entity update that carries the fields selected by bits.
static void server_entity_update_write(
    sized_buffer_t *message, const edict_t *edict, int32_t entity_index, int32_t bits
) {
    assert_true(message != nullptr);
    assert_true(edict != nullptr);

    message_byte_write(message, bits | ENTITY_UPDATE_SIGNAL);

    if (bits & ENTITY_UPDATE_MORE_BITS) {
        message_byte_write(message, bits >> 8);
    }
    if (bits & ENTITY_UPDATE_LONG_ENTITY) {
        message_short_write(message, entity_index);
    } else {
        message_byte_write(message, entity_index);
    }

    if (bits & ENTITY_UPDATE_MODEL) {
        message_byte_write(message, static_cast<int32_t>(edict->v.modelindex));
    }
    if (bits & ENTITY_UPDATE_FRAME) {
        message_byte_write(message, static_cast<int32_t>(edict->v.frame));
    }
    if (bits & ENTITY_UPDATE_COLOR_MAP) {
        message_byte_write(message, static_cast<int32_t>(edict->v.colormap));
    }
    if (bits & ENTITY_UPDATE_SKIN) {
        message_byte_write(message, static_cast<int32_t>(edict->v.skin));
    }
    if (bits & ENTITY_UPDATE_EFFECTS) {
        message_byte_write(message, static_cast<int32_t>(edict->v.effects));
    }
    if (bits & ENTITY_UPDATE_ORIGIN_1) {
        message_coordinate_write(message, edict->v.origin[0]);
    }
    if (bits & ENTITY_UPDATE_ANGLE_1) {
        message_angle_write(message, edict->v.angles[0]);
    }
    if (bits & ENTITY_UPDATE_ORIGIN_2) {
        message_coordinate_write(message, edict->v.origin[1]);
    }
    if (bits & ENTITY_UPDATE_ANGLE_2) {
        message_angle_write(message, edict->v.angles[1]);
    }
    if (bits & ENTITY_UPDATE_ORIGIN_3) {
        message_coordinate_write(message, edict->v.origin[2]);
    }
    if (bits & ENTITY_UPDATE_ANGLE_3) {
        message_angle_write(message, edict->v.angles[2]);
    }
}

static void server_entities_to_client_write(edict_t *client_edict, sized_buffer_t *message) {
    assert_true(client_edict != nullptr);
    assert_true(message != nullptr);

    // find the client's PVS
    vector_3_t origin_2;
    vector_add(client_edict->v.origin, client_edict->v.view_ofs, origin_2);
    uint8_t *pvs = server_fat_pvs_build(origin_2);

    // send over all entities (excpet the client) that touch the pvs
    edict_t *edict = edict_next(server.edicts);
    assert_true(server.edicts_count <= EDICTS_MAX);
    for (int32_t entity_index = 1; entity_index < server.edicts_count;
         entity_index++, edict = edict_next(edict)) {
        // ignore if not touching a PV leaf
        if (!server_entity_visible(edict, client_edict, pvs)) {
            continue;
        }

        if (message->size_max - message->size_current < 16) {
            console_printf("packet overflow\n");
            return;
        }

        // send an update
        int32_t bits = server_entity_update_bits(edict, entity_index);

        //
        // write the message
        //
        server_entity_update_write(message, edict, entity_index, bits);
    }
}

/*
=============
server_entities_cleanup

=============
*/
static void server_entities_cleanup(void) {
    assert_true(server.edicts != nullptr);
    assert_true(progs_edict_size > 0);

    edict_t *edict = edict_next(server.edicts);
    assert_true(server.edicts_count <= EDICTS_MAX);
    for (int32_t entity_index = 1; entity_index < server.edicts_count;
         entity_index++, edict = edict_next(edict)) {
        edict->v.effects =
            static_cast<float>(static_cast<int32_t>(edict->v.effects) & ~EFFECT_MUZZLE_FLASH);
    }
}

/*
==================
server_client_data_to_message_write

==================
*/
// Writes the damage message for the entity, if it took any, and clears the damage.
static void server_damage_to_message_write(edict_t *edict, sized_buffer_t *message) {
    assert_true(edict != nullptr);
    assert_true(message != nullptr);

    if (static_cast<bool>(edict->v.dmg_take) || static_cast<bool>(edict->v.dmg_save)) {
        edict_t *other = progs_to_edict(edict->v.dmg_inflictor);
        message_byte_write(message, SERVER_TO_CLIENT_DAMAGE);
        message_byte_write(message, static_cast<int32_t>(edict->v.dmg_save));
        message_byte_write(message, static_cast<int32_t>(edict->v.dmg_take));
        for (int32_t i = 0; i < 3; i++) {
            message_coordinate_write(
                message,
                static_cast<float>(
                    static_cast<double>(other->v.origin[i]) +
                    0.5 * (static_cast<double>(other->v.mins[i] + other->v.maxs[i]))
                )
            );
        }

        edict->v.dmg_take = 0;
        edict->v.dmg_save = 0;
    }
}

// The bits that say which optional client data fields the entity needs.
[[nodiscard]] static int32_t server_client_data_bits(const edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_global_variables != nullptr);

    int32_t bits = 0;

    if (!float_is_exactly(edict->v.view_ofs[2], DEFAULT_VIEW_HEIGHT)) {
        bits |= CLIENT_DATA_VIEW_HEIGHT;
    }

    if (static_cast<bool>(edict->v.idealpitch)) {
        bits |= CLIENT_DATA_IDEAL_PITCH;
    }

    bits |= CLIENT_DATA_ITEMS;

    if (static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_ON_GROUND) {
        bits |= CLIENT_DATA_ON_GROUND;
    }

    if (edict->v.waterlevel >= 2) {
        bits |= CLIENT_DATA_IN_WATER;
    }

    for (int32_t i = 0; i < 3; i++) {
        if (static_cast<bool>(edict->v.punchangle[i])) {
            bits |= (CLIENT_DATA_PUNCH_1 << i);
        }
        if (static_cast<bool>(edict->v.velocity[i])) {
            bits |= (CLIENT_DATA_VELOCITY_1 << i);
        }
    }

    if (static_cast<bool>(edict->v.weapon_frame)) {
        bits |= CLIENT_DATA_WEAPON_FRAME;
    }

    if (static_cast<bool>(edict->v.armorvalue)) {
        bits |= CLIENT_DATA_ARMOR;
    }

    //	if (ent->v.weapon)
    bits |= CLIENT_DATA_WEAPON;
    return bits;
}

// Writes the client data message for the fields selected by bits.
static void server_client_data_fields_write(
    edict_t *edict, sized_buffer_t *message, int32_t bits, int32_t items
) {
    assert_true(edict != nullptr);
    assert_true(message != nullptr);

    message_byte_write(message, SERVER_TO_CLIENT_CLIENT_DATA);
    message_short_write(message, bits);

    if (bits & CLIENT_DATA_VIEW_HEIGHT) {
        message_char_write(message, static_cast<int32_t>(edict->v.view_ofs[2]));
    }

    if (bits & CLIENT_DATA_IDEAL_PITCH) {
        message_char_write(message, static_cast<int32_t>(edict->v.idealpitch));
    }

    for (int32_t i = 0; i < 3; i++) {
        if (bits & (CLIENT_DATA_PUNCH_1 << i)) {
            message_char_write(message, static_cast<int32_t>(edict->v.punchangle[i]));
        }
        if (bits & (CLIENT_DATA_VELOCITY_1 << i)) {
            message_char_write(message, static_cast<int32_t>(edict->v.velocity[i] / 16));
        }
    }

    // [always sent]	if (bits & CLIENT_DATA_ITEMS)
    message_long_write(message, items);

    if (bits & CLIENT_DATA_WEAPON_FRAME) {
        message_byte_write(message, static_cast<int32_t>(edict->v.weapon_frame));
    }
    if (bits & CLIENT_DATA_ARMOR) {
        message_byte_write(message, static_cast<int32_t>(edict->v.armorvalue));
    }
    if (bits & CLIENT_DATA_WEAPON) {
        message_byte_write(message, server_model_index(progs_string_get(edict->v.weaponmodel)));
    }

    message_short_write(message, static_cast<int32_t>(edict->v.health));
    message_byte_write(message, static_cast<int32_t>(edict->v.currentammo));
    message_byte_write(message, static_cast<int32_t>(edict->v.ammo_shells));
    message_byte_write(message, static_cast<int32_t>(edict->v.ammo_nails));
    message_byte_write(message, static_cast<int32_t>(edict->v.ammo_rockets));
    message_byte_write(message, static_cast<int32_t>(edict->v.ammo_cells));

    if (standard_quake) {
        message_byte_write(message, static_cast<int32_t>(edict->v.weapon));
    } else {
        for (int32_t i = 0; i < 32; i++) {
            if ((static_cast<int32_t>(edict->v.weapon)) & (1 << i)) {
                message_byte_write(message, i);
                break;
            }
        }
    }
}

void server_client_data_to_message_write(edict_t *edict, sized_buffer_t *message) {
    assert_true(edict != nullptr);
    assert_true(message != nullptr);

    //
    // send a damage message
    //
    server_damage_to_message_write(edict, message);

    //
    // send the current viewpos offset from the view entity
    //
    server_ideal_pitch_set(); // how much to look up / down ideally

    // a fixangle might get lost in a dropped packet.  Oh well.
    if (static_cast<bool>(edict->v.fixangle)) {
        message_byte_write(message, SERVER_TO_CLIENT_SET_ANGLE);
        for (int32_t i = 0; i < 3; i++) {
            message_angle_write(message, edict->v.angles[i]);
        }
        edict->v.fixangle = 0;
    }

    int32_t bits = server_client_data_bits(edict);

    // stuff the sigil bits into the high bits of items for sbar, or else
    // mix in items2
    progs_value_t *value = edict_field_value_get(edict, "items2");

    int32_t items;
    if (value) {
        items =
            static_cast<int32_t>(edict->v.items) | (static_cast<int32_t>(value->float_value) << 23);
    } else {
        items = static_cast<int32_t>(edict->v.items) |
                (static_cast<int32_t>(progs_global_variables->serverflags) << 28);
    }

    // send the data
    server_client_data_fields_write(edict, message, bits, items);
}

/*
=======================
server_client_datagram_send
=======================
*/
[[nodiscard]] static bool server_client_datagram_send(server_client_t *client) {
    assert_true(client->edict != nullptr);
    assert_true(client != nullptr);

    uint8_t buffer[DATAGRAM_MAX];
    sized_buffer_t message;

    message.data = buffer;
    message.size_max = sizeof(buffer);
    message.size_current = 0;

    message_byte_write(&message, SERVER_TO_CLIENT_TIME);
    message_float_write(&message, static_cast<float>(server.time));

    // add the client specific data to the datagram
    server_client_data_to_message_write(client->edict, &message);

    server_entities_to_client_write(client->edict, &message);

    // copy the server datagram if there is space
    if (message.size_current + server.datagram.size_current < message.size_max) {
        sized_buffer_write(&message, server.datagram.data, server.datagram.size_current);
    }

    // send the datagram
    if (network_unreliable_message_send(client->network_connection, &message) == -1) {
        server_client_drop(true); // if the message couldn't send, kick off
        return false;
    }

    return true;
}

/*
=======================
server_reliable_messages_update
=======================
*/
static void server_reliable_messages_update(void) {
    assert_true(server.reliable_datagram.data != nullptr);
    assert_true(server.datagram.data != nullptr);

    // check for changes to be sent over the reliable streams
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    int32_t j;
    server_client_t *client;
    for (i = 0, host_client = server_static.clients; i < server_static.clients_max;
         i++, host_client++) {
        if (!float_is_exactly(
                static_cast<float>(host_client->frags_old), host_client->edict->v.frags
            )) {
            assert_true(server_static.clients_max <= SCOREBOARD_MAX);
            for (j = 0, client = server_static.clients; j < server_static.clients_max;
                 j++, client++) {
                if (!client->active) {
                    continue;
                }
                message_byte_write(&client->message, SERVER_TO_CLIENT_UPDATE_FRAGS);
                message_byte_write(&client->message, i);
                message_short_write(
                    &client->message, static_cast<int32_t>(host_client->edict->v.frags)
                );
            }

            host_client->frags_old = static_cast<int32_t>(host_client->edict->v.frags);
        }
    }

    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    for (j = 0, client = server_static.clients; j < server_static.clients_max; j++, client++) {
        if (!client->active) {
            continue;
        }
        sized_buffer_write(
            &client->message, server.reliable_datagram.data, server.reliable_datagram.size_current
        );
    }

    sized_buffer_clear(&server.reliable_datagram);
}

/*
=======================
server_no_operation_send

Send a nop message without trashing or sending the accumulated client
message buffer
=======================
*/
static void server_no_operation_send(server_client_t *client) {
    assert_true(client->message.data != nullptr);
    assert_true(client != nullptr);

    sized_buffer_t message;
    uint8_t buffer[4];

    message.data = buffer;
    message.size_max = sizeof(buffer);
    message.size_current = 0;

    message_char_write(&message, SERVER_TO_CLIENT_NO_OPERATION);

    if (network_unreliable_message_send(client->network_connection, &message) == -1) {
        server_client_drop(true); // if the message couldn't send, kick off
    }
    client->last_message = real_time;
}

// Sends the reliable message of host_client, or drops it when it asked to be.
// Returns false when dropping it raised a host error.
[[nodiscard]] static bool server_client_pending_message_send(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client->network_connection != nullptr);

    if (host_client->message.size_current || host_client->drop_requested) {
        if (!network_can_send_message(host_client->network_connection)) {
            //				console_printf ("can't write\n");
            return true;
        }

        if (host_client->drop_requested) {
            server_client_drop(false); // went to another level
            if (host_error_state.pending) {
                return false;
            }
        } else {
            if (network_message_send(host_client->network_connection, &host_client->message) ==
                -1) {
                server_client_drop(true); // if the message couldn't send, kick off
            }
            sized_buffer_clear(&host_client->message);
            host_client->last_message = real_time;
            host_client->send_signon = false;
        }
    }
    return true;
}

/*
=======================
server_client_messages_send
=======================
*/
void server_client_messages_send(void) {
    assert_true(server_static.clients != nullptr);
    assert_true(server.datagram.data != nullptr);

    // update frags, names, etc
    server_reliable_messages_update();

    // build individual updates
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    host_client = server_static.clients;
    for (int32_t i = 0; i < server_static.clients_max; i++, host_client++) {
        if (!host_client->active) {
            continue;
        }

        if (host_client->spawned) {
            if (!server_client_datagram_send(host_client)) {
                continue;
            }
        } else {
            // the player isn't totally in the game yet
            // send small keepalive messages if too much time has passed
            // send a full message when the next signon stage has been requested
            // some other message data (name changes, etc) may accumulate
            // between signon stages
            if (!host_client->send_signon) {
                if (real_time - host_client->last_message > 5) {
                    server_no_operation_send(host_client);
                }
                continue; // don't send out non-signon messages
            }
        }

        // check for an overflowed message.  Should only happen
        // on a very fucked up connection that backs up a lot, then
        // changes level
        if (host_client->message.overflowed) {
            server_client_drop(true);
            host_client->message.overflowed = false;
            continue;
        }

        if (!server_client_pending_message_send()) {
            return;
        }
    }

    // clear muzzle flashes
    server_entities_cleanup();
}

/*
==============================================================================

SERVER SPAWNING

==============================================================================
*/

/*
================
server_model_index

================
*/
[[nodiscard]] int32_t server_model_index(const char *name) {
    if (!name || !name[0]) {
        return 0;
    }

    int32_t i;
    for (i = 0; i < MODELS_MAX && server.model_precache[i]; i++) {
        if (!strcmp(server.model_precache[i], name)) {
            return i;
        }
    }
    if (i == MODELS_MAX || !server.model_precache[i]) {
        system_error("SV_ModelIndex: model %s not precached", name);
    }
    assert_true(i >= 0);
    assert_true(i < MODELS_MAX);
    return i;
}

/*
================
server_baseline_create

================
*/
static void server_baseline_create(void) {
    assert_true(server.world_model != nullptr);
    assert_true(server.signon.data != nullptr);

    assert_true(server.edicts_count <= EDICTS_MAX);
    for (int32_t entity_number = 0; entity_number < server.edicts_count; entity_number++) {
        // get the current server version
        edict_t *server_edict = edict_from_number(entity_number);
        if (server_edict->free) {
            continue;
        }
        if (entity_number > server_static.clients_max &&
            !static_cast<bool>(server_edict->v.modelindex)) {
            continue;
        }

        //
        // create entity baseline
        //
        vector_copy(server_edict->v.origin, server_edict->baseline.origin);
        vector_copy(server_edict->v.angles, server_edict->baseline.angles);
        server_edict->baseline.frame = static_cast<int32_t>(server_edict->v.frame);
        server_edict->baseline.skin = static_cast<int32_t>(server_edict->v.skin);
        if (entity_number > 0 && entity_number <= server_static.clients_max) {
            server_edict->baseline.color_map = entity_number;
            server_edict->baseline.model_index = server_model_index("progs/player.mdl");
        } else {
            server_edict->baseline.color_map = 0;
            server_edict->baseline.model_index =
                server_model_index(progs_string_get(server_edict->v.model));
        }

        //
        // add to the message
        //
        message_byte_write(&server.signon, SERVER_TO_CLIENT_SPAWN_BASELINE);
        message_short_write(&server.signon, entity_number);

        message_byte_write(&server.signon, server_edict->baseline.model_index);
        message_byte_write(&server.signon, server_edict->baseline.frame);
        message_byte_write(&server.signon, server_edict->baseline.color_map);
        message_byte_write(&server.signon, server_edict->baseline.skin);
        for (int32_t i = 0; i < 3; i++) {
            message_coordinate_write(&server.signon, server_edict->baseline.origin[i]);
            message_angle_write(&server.signon, server_edict->baseline.angles[i]);
        }
    }
}

/*
================
server_reconnect_send

Tell all the clients that the server is changing levels
================
*/
static void server_reconnect_send(void) {
    assert_true(server_static.clients != nullptr);
    assert_true(server_static.clients_max >= 0);
    char data[128];
    sized_buffer_t message;

    message.data = reinterpret_cast<uint8_t *>(data);
    message.size_current = 0;
    message.size_max = sizeof(data);

    message_char_write(&message, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(&message, "reconnect\n");
    // clients that could not be reached are dropped when they are next read
    (void)network_send_to_all(&message, 5);

    if (client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        command_string_execute("reconnect\n", COMMAND_SOURCE_COMMAND);
    }
}

/*
================
server_spawn_parameters_save

Grabs the current state of each client for saving across the
transition to another level
================
*/
void server_spawn_parameters_save(void) {
    assert_true(progs_global_variables != nullptr);
    assert_true(server_static.clients != nullptr);

    server_static.server_flags = static_cast<int32_t>(progs_global_variables->serverflags);

    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    for (i = 0, host_client = server_static.clients; i < server_static.clients_max;
         i++, host_client++) {
        if (!host_client->active) {
            continue;
        }

        // call the progs to get default spawn parms for the new client
        progs_global_variables->self = edict_to_progs(host_client->edict);
        progs_program_execute(progs_global_variables->SetChangeParms);
        if (host_error_state.pending) {
            return;
        }
        for (int32_t j = 0; j < SPAWN_PARAMETERS_COUNT; j++) {
            // parm1 to parm16 are consecutive floats in the progs.dat globals layout.
            // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
            host_client->spawn_parameters[j] = (&progs_global_variables->parm1)[j];
        }
    }
}

// Makes the cvars consistant: coop turns deathmatch off, and the skill is rounded to 0-3.
static void server_skill_consistent_make(void) {
    assert_true(console_variable_variables != nullptr);
    assert_true(server_static.clients_max >= 1);

    if (static_cast<bool>(cooperative.value)) {
        console_variable_value_set("deathmatch", 0);
    }
    // Adding 0.5 and truncating is the original rounding; lround rounds negative halves differently.
    // NOLINTNEXTLINE(bugprone-incorrect-roundings)
    current_skill = static_cast<int32_t>(static_cast<double>(skill.value) + 0.5);
    if (current_skill < 0) {
        current_skill = 0;
    }
    if (current_skill > 3) {
        current_skill = 3;
    }

    console_variable_value_set("skill", static_cast<float>(current_skill));
}

// Clears the host memory and sets up the new server: its progs, edicts and message buffers.
static void server_memory_allocate(const char *map_name) {
    assert_true(map_name != nullptr);
    assert_true(server_static.clients != nullptr);

    host_memory_clear();

    // the result is the destination pointer
    (void)memset(&server, 0, sizeof(server));

    string_copy(server.name, map_name);

    // load progs to get entity field count
    progs_load();

    // allocate server memory
    server.edicts_max = EDICTS_MAX;

    server.edicts =
        static_cast<edict_t *>(hunk_name_allocate(server.edicts_max * progs_edict_size, "edicts"));

    server.datagram.size_max = sizeof(server.datagram_buffer);
    server.datagram.size_current = 0;
    server.datagram.data = server.datagram_buffer;

    server.reliable_datagram.size_max = sizeof(server.reliable_datagram_buffer);
    server.reliable_datagram.size_current = 0;
    server.reliable_datagram.data = server.reliable_datagram_buffer;

    server.signon.size_max = sizeof(server.signon_buffer);
    server.signon.size_current = 0;
    server.signon.data = server.signon_buffer;

    // leave slots at start for clients only
    server.edicts_count = server_static.clients_max + 1;
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    for (int32_t i = 0; i < server_static.clients_max; i++) {
        edict_t *edict = edict_from_number(i + 1);
        server_static.clients[i].edict = edict;
    }

    server.state = SERVER_STATE_LOADING;
    server.paused = false;

    server.time = 1.0;
}

// Sets up entity 0, the world, and the progs globals that describe the new level.
static void server_world_entity_create(void) {
    assert_true(server.world_model != nullptr);
    assert_true(progs_global_variables != nullptr);

    edict_t *edict = edict_from_number(0);
    // the result is the destination pointer
    (void)memset(&edict->v, 0, static_cast<size_t>(progs->entity_fields * 4));
    edict->free = false;
    edict->v.model = server.world_model->name - progs_strings;
    edict->v.modelindex = 1; // world model
    edict->v.solid = SOLID_BSP;
    edict->v.movetype = MOVE_TYPE_PUSH;

    if (static_cast<bool>(cooperative.value)) {
        progs_global_variables->coop = cooperative.value;
    } else {
        progs_global_variables->deathmatch = deathmatch.value;
    }

    progs_global_variables->mapname = server.name - progs_strings;

    // serverflags are for cross level information (sigils)
    progs_global_variables->serverflags = static_cast<float>(server_static.server_flags);
}

// Precaches the sounds and models that every level has: the world and its submodels.
static void server_models_precache_setup(void) {
    assert_true(server.world_model != nullptr);
    assert_true(server.world_model->submodels_count <= MODELS_MAX);

    server.sound_precache[0] = progs_strings;

    server.model_precache[0] = progs_strings;
    server.model_precache[1] = server.model_name;
    for (int32_t i = 1; i < server.world_model->submodels_count; i++) {
        server.model_precache[1 + i] = local_models[i];
        server.models[i + 1] = model_for_name(local_models[i], false);
    }
}

// Names the server if needed, and tells the connected clients about the new level.
static void server_level_change_announce(const char *map_name) {
    assert_true(map_name != nullptr);
    assert_true(server_static.clients != nullptr);

    // let's not have any servers with no name
    if (host_name.string[0] == 0) {
        console_variable_set("hostname", "UNNAMED");
    }
    screen_center_time_off = 0;

    console_debug_printf("SpawnServer: %s\n", map_name);
    server_static.change_level_issued = false; // now safe to issue another

    //
    // tell all connected clients that we are going to a new level
    //
    if (server.active) {
        server_reconnect_send();
    }
}

// Runs two frames of physics to allow everything to settle. Returns false when one of
// them raised a host error.
[[nodiscard]] static bool server_frames_settle(void) {
    assert_true(server.active);
    assert_true(server.state == SERVER_STATE_ACTIVE);

    host_frame_time = 0.1;
    server_physics();
    if (host_error_state.pending) {
        return false;
    }
    server_physics();
    return !host_error_state.pending;
}

/*
================
server_spawn_map

This is called at the start of each level
================
*/

void server_spawn_map(const char *map_name) {
    assert_true(server_static.clients != nullptr);
    assert_true(map_name != nullptr);

    server_level_change_announce(map_name);

    server_skill_consistent_make();

    server_memory_allocate(map_name);

    string_copy(server.name, map_name);
    // text longer than the buffer is cut
    (void)snprintf(server.model_name, sizeof(server.model_name), "maps/%s.bsp", map_name);
    server.world_model = model_for_name(server.model_name, false);
    if (!server.world_model) {
        console_printf("Couldn't spawn server %s\n", server.model_name);
        server.active = false;
        return;
    }
    server.models[1] = server.world_model;

    //
    // clear world interaction links
    //
    server_world_clear();

    server_models_precache_setup();

    server_world_entity_create();

    edict_file_load(server.world_model->entities);
    if (host_error_state.pending) {
        return;
    }

    server.active = true;

    // all setup is completed, any further precache statements are errors
    server.state = SERVER_STATE_ACTIVE;

    if (!server_frames_settle()) {
        return;
    }

    // create a baseline for more efficient communications
    server_baseline_create();

    // send serverinfo to all connected clients
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    host_client = server_static.clients;
    for (int32_t i = 0; i < server_static.clients_max; i++, host_client++) {
        if (host_client->active) {
            server_info_send(host_client);
        }
    }

    console_debug_printf("Server spawned.\n");
}
