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

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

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

static void server_fat_pvs_add(vector_3_t origin, node_memory_t *root) {
    assert_true(origin != nullptr);
    assert_true(root != nullptr);
    assert_true(fat_bytes > 0 && fat_bytes <= static_cast<int32_t>(sizeof(fat_pvs)));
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
                for (int32_t i = 0; i < loop_bound_check(fat_bytes, PVS_ROW_BYTES_MAX); i++) {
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
        float delta = vector_dot(origin, plane->normal) - plane->distance;
        if (delta > 8) {
            node = node->children[0];
        } else if (delta < -8) {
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
[[nodiscard]] static uint8_t *server_fat_pvs_build(vector_3_t origin) {
    assert_true(origin != nullptr);
    assert_true(server.world_model != nullptr);
    fat_bytes = (server.world_model->leafs_count + 31) >> 3;
    assert_true(fat_bytes > 0 && fat_bytes <= static_cast<int32_t>(sizeof(fat_pvs)));
    memory_set(fat_pvs, 0, fat_bytes);
    server_fat_pvs_add(origin, server.world_model->nodes);
    return fat_pvs;
}

//=============================================================================

// because there can be a lot of nails, there is a special
// network protocol for them
constexpr int32_t NAILS_MAX = 32;
static edict_t *nails[NAILS_MAX];
static int32_t nails_count;

[[nodiscard]] static bool server_nail_update_add(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(nails_count >= 0 && nails_count <= NAILS_MAX);
    if (!float_is_exactly(entity->v.modelindex, static_cast<float>(server_nail_model)) &&
        !float_is_exactly(entity->v.modelindex, static_cast<float>(server_super_nail_model))) {
        return false;
    }
    if (nails_count == NAILS_MAX) {
        return true;
    }
    nails[nails_count] = entity;
    nails_count++;
    return true;
}

static void server_nail_update_emit(sized_buffer_t *message) {
    assert_true(message != nullptr);
    assert_true(nails_count >= 0 && nails_count <= NAILS_MAX);
    uint8_t bits[6]; // [48 bits] xyzpy 12 12 12 4 8

    if (!nails_count) {
        return;
    }

    message_byte_write(message, SERVER_COMMAND_NAILS);
    message_byte_write(message, nails_count);

    for (int32_t count = 0; count < loop_bound_check(nails_count, NAILS_MAX); count++) {
        edict_t *entity = nails[count];
        int32_t x = static_cast<int32_t>(entity->v.origin[0] + 4096) >> 1;
        int32_t y = static_cast<int32_t>(entity->v.origin[1] + 4096) >> 1;
        int32_t z = static_cast<int32_t>(entity->v.origin[2] + 4096) >> 1;
        int32_t position = static_cast<int32_t>(16 * entity->v.angles[0] / 360) & 15;
        int32_t yaw = static_cast<int32_t>(256 * entity->v.angles[1] / 360) & 255;

        bits[0] = static_cast<uint8_t>(x);
        bits[1] = static_cast<uint8_t>((x >> 8) | (y << 4));
        bits[2] = (static_cast<uint8_t>(y >> 4));
        bits[3] = static_cast<uint8_t>(z);
        bits[4] = static_cast<uint8_t>((z >> 8) | (position << 4));
        bits[5] = static_cast<uint8_t>(yaw);

        for (int32_t i = 0; i < 6; i++) {
            message_byte_write(message, bits[i]);
        }
    }
}

//=============================================================================

static void
server_delta_fields_write(const entity_state_t *to, int32_t bits, sized_buffer_t *message) {
    assert_true(to != nullptr && message != nullptr);
    assert_true(bits >= 0);
    if (bits & ENTITY_UPDATE_MORE_BITS) {
        message_byte_write(message, bits & 255);
    }
    if (bits & ENTITY_UPDATE_MODEL) {
        message_byte_write(message, to->model_index);
    }
    if (bits & ENTITY_UPDATE_FRAME) {
        message_byte_write(message, to->frame);
    }
    if (bits & ENTITY_UPDATE_COLOR_MAP) {
        message_byte_write(message, to->color_map);
    }
    if (bits & ENTITY_UPDATE_SKIN) {
        message_byte_write(message, to->skin_number);
    }
    if (bits & ENTITY_UPDATE_EFFECTS) {
        message_byte_write(message, to->effects);
    }
    if (bits & ENTITY_UPDATE_ORIGIN_1) {
        message_coordinate_write(message, to->origin[0]);
    }
    if (bits & ENTITY_UPDATE_ANGLE_1) {
        message_angle_write(message, to->angles[0]);
    }
    if (bits & ENTITY_UPDATE_ORIGIN_2) {
        message_coordinate_write(message, to->origin[1]);
    }
    if (bits & ENTITY_UPDATE_ANGLE_2) {
        message_angle_write(message, to->angles[1]);
    }
    if (bits & ENTITY_UPDATE_ORIGIN_3) {
        message_coordinate_write(message, to->origin[2]);
    }
    if (bits & ENTITY_UPDATE_ANGLE_3) {
        message_angle_write(message, to->angles[2]);
    }
}

/*
==================
server_delta_write

Writes part of a packetentities message.
Can delta from either a baseline or a previous packet_entity
==================
*/
[[nodiscard]] static int32_t
server_delta_bits_calculate(const entity_state_t *from, const entity_state_t *to) {
    assert_true(from != nullptr && to != nullptr);
    assert_true(to->model_index >= 0 && to->model_index < MODELS_MAX);
    // send an update
    int32_t bits = 0;

    for (int32_t i = 0; i < 3; i++) {
        float miss = to->origin[i] - from->origin[i];
        if (static_cast<double>(miss) < -0.1 || static_cast<double>(miss) > 0.1) {
            bits |= ENTITY_UPDATE_ORIGIN_1 << i;
        }
    }

    if (!float_is_exactly(to->angles[0], from->angles[0])) {
        bits |= ENTITY_UPDATE_ANGLE_1;
    }

    if (!float_is_exactly(to->angles[1], from->angles[1])) {
        bits |= ENTITY_UPDATE_ANGLE_2;
    }

    if (!float_is_exactly(to->angles[2], from->angles[2])) {
        bits |= ENTITY_UPDATE_ANGLE_3;
    }

    if (to->color_map != from->color_map) {
        bits |= ENTITY_UPDATE_COLOR_MAP;
    }

    if (to->skin_number != from->skin_number) {
        bits |= ENTITY_UPDATE_SKIN;
    }

    if (to->frame != from->frame) {
        bits |= ENTITY_UPDATE_FRAME;
    }

    if (to->effects != from->effects) {
        bits |= ENTITY_UPDATE_EFFECTS;
    }

    if (to->model_index != from->model_index) {
        bits |= ENTITY_UPDATE_MODEL;
    }

    if (bits & 511) {
        bits |= ENTITY_UPDATE_MORE_BITS;
    }

    if (to->flags & UPDATE_SOLID) {
        bits |= UPDATE_SOLID;
    }
    return bits;
}

static void
server_delta_write(entity_state_t *from, entity_state_t *to, sized_buffer_t *message, bool force) {
    assert_true(from != nullptr && to != nullptr);
    assert_true(message != nullptr);
    int32_t bits = server_delta_bits_calculate(from, to);

    //
    // write the message
    //
    if (!to->number) {
        server_error("Unset entity number");
    }
    if (to->number >= 512) {
        server_error("Entity number >= 512");
    }
    assert_true(to->number > 0 && to->number < 512);
    assert_true(to->model_index >= 0 && to->model_index < MODELS_MAX);

    if (!bits && !force) {
        return; // nothing to send!
    }
    int32_t number_bits = to->number | (bits & ~511);
    if (number_bits & UPDATE_REMOVE) {
        system_error("U_REMOVE");
    }
    message_short_write(message, number_bits);

    server_delta_fields_write(to, bits, message);
}

/*
=============
server_delta_source_select

Writes the packetentities header and returns the packet to delta update from,
or NULL when the client has no acknowledged frame.
=============
*/
[[nodiscard]] static packet_entities_t *
server_delta_source_select(server_client_t *client, sized_buffer_t *message) {
    assert_true(client != nullptr && message != nullptr);
    assert_true(client->delta_sequence >= -1);
    // this is the frame that we are going to delta update from
    if (client->delta_sequence != -1) {
        client_frame_t *from_frame = &client->frames[client->delta_sequence & UPDATE_MASK];
        packet_entities_t *from = &from_frame->entities;
        assert_true(from->entities_count >= 0 && from->entities_count <= PACKET_ENTITIES_MAX);

        message_byte_write(message, SERVER_COMMAND_DELTA_PACKET_ENTITIES);
        message_byte_write(message, client->delta_sequence);
        return from;
    }
    message_byte_write(message, SERVER_COMMAND_PACKET_ENTITIES);
    return NULL;
}

/*
=============
server_packet_entities_emit

Writes a delta update of a packet_entities_t to the message.

=============
*/
static void server_packet_entities_emit(
    server_client_t *client, packet_entities_t *to, sized_buffer_t *message
) {
    assert_true(client != nullptr && to != nullptr);
    assert_true(message != nullptr);
    assert_true(to->entities_count >= 0 && to->entities_count <= PACKET_ENTITIES_MAX);
    packet_entities_t *from = server_delta_source_select(client, message);
    int32_t max_old = from ? from->entities_count : 0; // no delta update without a source

    int32_t index_new = 0;
    int32_t index_old = 0;
    //console_printf ("---%i to %i ----\n", client->delta_sequence & UPDATE_MASK
    //			, client->network_channel.outgoing_sequence & UPDATE_MASK);
    for (int32_t iteration = 0; loop_iteration_check(
             index_new < to->entities_count || index_old < max_old,
             iteration,
             2 * PACKET_ENTITIES_MAX
         );
         iteration++) {
        int32_t number_new =
            index_new >= to->entities_count ? 9999 : to->entities[index_new].number;
        int32_t number_old = index_old >= max_old ? 9999 : from->entities[index_old].number;

        if (number_new == number_old) { // delta update from old position
                                        //console_printf ("delta %i\n", newnum);
            server_delta_write(
                &from->entities[index_old], &to->entities[index_new], message, false
            );
            index_old++;
            index_new++;
            continue;
        }

        if (number_new < number_old) { // this is a new entity, send it from the baseline
            assert_true(number_new > 0 && number_new < EDICTS_MAX);
            edict_t *entity = edict_from_number(number_new);
            //console_printf ("baseline %i\n", newnum);
            server_delta_write(&entity->baseline, &to->entities[index_new], message, true);
            index_new++;
            continue;
        }

        if (number_new > number_old) { // the old entity isn't present in the new message
                                       //console_printf ("remove %i\n", oldnum);
            message_short_write(message, number_old | UPDATE_REMOVE);
            index_old++;
            continue;
        }
    }

    message_short_write(message, 0); // end of packetentities
}

/*
=============
server_players_to_client_write

=============
*/
[[nodiscard]] static bool server_entity_in_pvs(const edict_t *entity, const uint8_t *pvs) {
    assert_true(entity != nullptr && pvs != nullptr);
    assert_true(entity->leafs_count >= 0 && entity->leafs_count <= ENTITY_LEAFS_MAX);
    // ignore if not touching a PV leaf
    for (int32_t i = 0; i < loop_bound_check(entity->leafs_count, ENTITY_LEAFS_MAX); i++) {
        assert_true(
            entity->leaf_numbers[i] >= 0 &&
            (entity->leaf_numbers[i] >> 3) < static_cast<int32_t>(sizeof(fat_pvs))
        );
        if (pvs[entity->leaf_numbers[i] >> 3] & (1 << (entity->leaf_numbers[i] & 7))) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] static int32_t server_player_flags_calculate(
    const server_client_t *client,
    const server_client_t *player_client,
    const edict_t *client_entity,
    int32_t player_number
) {
    assert_true(client != nullptr && player_client != nullptr);
    assert_true(client_entity != nullptr);
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    const edict_t *entity = player_client->edict;
    assert_true(entity != nullptr);
    int32_t builtin_lags = PLAYER_FLAG_MILLISECONDS | PLAYER_FLAG_COMMAND;

    if (!float_is_exactly(entity->v.modelindex, static_cast<float>(server_player_model))) {
        builtin_lags |= PLAYER_FLAG_MODEL;
    }
    for (int32_t i = 0; i < 3; i++) {
        if (static_cast<bool>(entity->v.velocity[i])) {
            builtin_lags |= PLAYER_FLAG_VELOCITY_1 << i;
        }
    }
    if (static_cast<bool>(entity->v.effects)) {
        builtin_lags |= PLAYER_FLAG_EFFECTS;
    }
    if (static_cast<bool>(entity->v.skin)) {
        builtin_lags |= PLAYER_FLAG_SKIN_NUMBER;
    }
    if (entity->v.health <= 0) {
        builtin_lags |= PLAYER_FLAG_DEAD;
    }
    if (!float_is_exactly(entity->v.mins[2], -24)) {
        builtin_lags |= PLAYER_FLAG_GIB;
    }

    if (player_client->spectator) { // only sent origin and velocity to spectators
        builtin_lags &= PLAYER_FLAG_VELOCITY_1 | PLAYER_FLAG_VELOCITY_2 | PLAYER_FLAG_VELOCITY_3;
    } else if (entity == client_entity) { // don't send a lot of data on personal entity
        builtin_lags &= ~(PLAYER_FLAG_MILLISECONDS | PLAYER_FLAG_COMMAND);
        if (static_cast<bool>(entity->v.weaponframe)) {
            builtin_lags |= PLAYER_FLAG_WEAPON_FRAME;
        }
    }

    if (client->spec_track && client->spec_track - 1 == player_number &&
        static_cast<bool>(entity->v.weaponframe)) {
        builtin_lags |= PLAYER_FLAG_WEAPON_FRAME;
    }
    return builtin_lags;
}

static void server_player_command_write(server_client_t *player_client, sized_buffer_t *message) {
    assert_true(player_client != nullptr && message != nullptr);
    edict_t *entity = player_client->edict;
    assert_true(entity != nullptr);
    user_command_t command = player_client->command_last;

    if (entity->v.health <= 0) { // don't show the corpse looking around...
        command.angles[0] = 0;
        command.angles[1] = entity->v.angles[1];
        command.angles[0] = 0;
    }

    command.buttons = 0; // never send buttons
    command.impulse = 0; // never send impulses

    message_delta_user_command_write(message, &null_command, &command);
}

static void server_player_info_write(
    server_client_t *player_client,
    int32_t player_number,
    int32_t builtin_lags,
    sized_buffer_t *message
) {
    assert_true(player_client != nullptr && message != nullptr);
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    edict_t *entity = player_client->edict;
    message_byte_write(message, SERVER_COMMAND_PLAYER_INFO);
    message_byte_write(message, player_number);
    message_short_write(message, builtin_lags);

    for (int32_t i = 0; i < 3; i++) {
        message_coordinate_write(message, entity->v.origin[i]);
    }

    message_byte_write(message, static_cast<int32_t>(entity->v.frame));

    if (builtin_lags & PLAYER_FLAG_MILLISECONDS) {
        int32_t milliseconds =
            static_cast<int32_t>(1000 * (server.time - player_client->local_time));
        if (milliseconds > 255) {
            milliseconds = 255;
        }
        message_byte_write(message, milliseconds);
    }

    if (builtin_lags & PLAYER_FLAG_COMMAND) {
        server_player_command_write(player_client, message);
    }

    for (int32_t i = 0; i < 3; i++) {
        if (builtin_lags & (PLAYER_FLAG_VELOCITY_1 << i)) {
            message_short_write(message, static_cast<int32_t>(entity->v.velocity[i]));
        }
    }

    if (builtin_lags & PLAYER_FLAG_MODEL) {
        message_byte_write(message, static_cast<int32_t>(entity->v.modelindex));
    }

    if (builtin_lags & PLAYER_FLAG_SKIN_NUMBER) {
        message_byte_write(message, static_cast<int32_t>(entity->v.skin));
    }

    if (builtin_lags & PLAYER_FLAG_EFFECTS) {
        message_byte_write(message, static_cast<int32_t>(entity->v.effects));
    }

    if (builtin_lags & PLAYER_FLAG_WEAPON_FRAME) {
        message_byte_write(message, static_cast<int32_t>(entity->v.weaponframe));
    }
}

static void server_players_to_client_write(
    server_client_t *client, edict_t *client_entity, uint8_t *pvs, sized_buffer_t *message
) {
    assert_true(client != nullptr && client_entity != nullptr);
    assert_true(pvs != nullptr && message != nullptr);
    for (int32_t j = 0; j < CLIENTS_MAX; j++) {
        server_client_t *player_client = &server_static.clients[j];
        if (player_client->state != CLIENT_SLOT_SPAWNED) {
            continue;
        }

        edict_t *entity = player_client->edict;

        // ZOID visibility tracking
        if (entity != client_entity && (client->spec_track == 0 || client->spec_track - 1 != j)) {
            if (player_client->spectator) {
                continue;
            }
            if (!server_entity_in_pvs(entity, pvs)) {
                continue; // not visible
            }
        }

        int32_t builtin_lags =
            server_player_flags_calculate(client, player_client, client_entity, j);
        server_player_info_write(player_client, j, builtin_lags, message);
    }
}

/*
=============
server_entities_to_client_write

Encodes the current state of the world as
a SERVER_COMMAND_PACKET_ENTITIES messages and possibly
a SERVER_COMMAND_NAILS message and
SERVER_COMMAND_PLAYER_INFO messages
=============
*/
static void server_packet_entity_add(packet_entities_t *pack, edict_t *entity, int32_t index) {
    assert_true(pack != nullptr && entity != nullptr);
    assert_true(pack->entities_count >= 0 && pack->entities_count < PACKET_ENTITIES_MAX);
    entity_state_t *state = &pack->entities[pack->entities_count];
    pack->entities_count++;

    state->number = index;
    state->flags = 0;
    vector_copy(entity->v.origin, state->origin);
    vector_copy(entity->v.angles, state->angles);
    state->model_index = static_cast<int32_t>(entity->v.modelindex);
    state->frame = static_cast<int32_t>(entity->v.frame);
    state->color_map = static_cast<int32_t>(entity->v.colormap);
    state->skin_number = static_cast<int32_t>(entity->v.skin);
    state->effects = static_cast<int32_t>(entity->v.effects);
}

void server_entities_to_client_write(server_client_t *client, sized_buffer_t *message) {
    assert_true(client != nullptr && message != nullptr);
    assert_true(client->edict != nullptr);
    // this is the frame we are creating
    client_frame_t *frame =
        &client->frames[client->network_channel.incoming_sequence & UPDATE_MASK];

    // find the client's PVS
    edict_t *client_entity = client->edict;
    vector_3_t origin;
    vector_add(client_entity->v.origin, client_entity->v.view_ofs, origin);
    uint8_t *pvs = server_fat_pvs_build(origin);

    // send over the players in the PVS
    server_players_to_client_write(client, client_entity, pvs, message);

    // put other visible entities into either a packet_entities or a nails message
    packet_entities_t *pack = &frame->entities;
    pack->entities_count = 0;

    nails_count = 0;
    assert_true(server.edicts_count > CLIENTS_MAX && server.edicts_count <= EDICTS_MAX);

    int32_t index = CLIENTS_MAX + 1;
    edict_t *entity = edict_from_number(index);
    for (; index < loop_bound_check(server.edicts_count, EDICTS_MAX);
         index++, entity = edict_next(entity)) {
        // ignore ents without visible models
        if (!static_cast<bool>(entity->v.modelindex) || !*progs_string_get(entity->v.model)) {
            continue;
        }

        if (!server_entity_in_pvs(entity, pvs)) {
            continue; // not visible
        }

        if (server_nail_update_add(entity)) {
            continue; // added to the special update list
        }

        // add to the packetentities
        if (pack->entities_count == PACKET_ENTITIES_MAX) {
            continue; // all full
        }

        server_packet_entity_add(pack, entity, index);
    }

    // encode the packet entities as a delta from the
    // last packetentities acknowledged by the client

    assert_true(pack->entities_count >= 0 && pack->entities_count <= PACKET_ENTITIES_MAX);
    server_packet_entities_emit(client, pack, message);

    // now add the specialized nail update
    server_nail_update_emit(message);
}
