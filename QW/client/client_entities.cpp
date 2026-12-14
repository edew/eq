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
// client_entities.cpp -- entity parsing and management

#include "quake_definitions.h"
#include "loop_bound.h"

typedef struct {
    int32_t flags;
    bool active;
    vector_3_t origin; // predicted origin
} predicted_player_t;

static predicted_player_t predicted_players[CLIENTS_MAX];

//============================================================

/*
===============
client_dynamic_light_allocate

===============
*/
dynamic_light_t *client_dynamic_light_allocate(int32_t key) {
    assert_true(key >= 0);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t i;
    dynamic_light_t *dynamic_light;

    // first look for an exact key match
    if (key) {
        dynamic_light = client_dynamic_lights;
        for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, dynamic_light++) {
            if (dynamic_light->key == key) {
                memory_set(dynamic_light, 0, sizeof(*dynamic_light));
                dynamic_light->key = key;
                return dynamic_light;
            }
        }
    }

    // then look for anything else
    dynamic_light = client_dynamic_lights;
    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, dynamic_light++) {
        if (static_cast<double>(dynamic_light->die) < client_state.time) {
            memory_set(dynamic_light, 0, sizeof(*dynamic_light));
            dynamic_light->key = key;
            return dynamic_light;
        }
    }

    dynamic_light = &client_dynamic_lights[0];
    memory_set(dynamic_light, 0, sizeof(*dynamic_light));
    dynamic_light->key = key;
    return dynamic_light;
}

/*
===============
client_dynamic_light_new
===============
*/
static void client_dynamic_light_new(
    int32_t key, float x, float y, float z, float radius, float time, int32_t type
) {
    assert_true(type >= 0 && type <= 3);
    assert_true(radius >= 0.0F && time >= 0.0F);
    dynamic_light_t *dynamic_light;

    dynamic_light = client_dynamic_light_allocate(key);
    dynamic_light->origin[0] = x;
    dynamic_light->origin[1] = y;
    dynamic_light->origin[2] = z;
    dynamic_light->radius = radius;
    dynamic_light->die = static_cast<float>(client_state.time + static_cast<double>(time));
    if (type == 0) {
        dynamic_light->color[0] = static_cast<float>(0.2);
        dynamic_light->color[1] = static_cast<float>(0.1);
        dynamic_light->color[2] = static_cast<float>(0.05);
        dynamic_light->color[3] = static_cast<float>(0.7);
    } else if (type == 1) {
        dynamic_light->color[0] = static_cast<float>(0.05);
        dynamic_light->color[1] = static_cast<float>(0.05);
        dynamic_light->color[2] = static_cast<float>(0.3);
        dynamic_light->color[3] = static_cast<float>(0.7);
    } else if (type == 2) {
        dynamic_light->color[0] = 0.5;
        dynamic_light->color[1] = static_cast<float>(0.05);
        dynamic_light->color[2] = static_cast<float>(0.05);
        dynamic_light->color[3] = static_cast<float>(0.7);
    } else if (type == 3) {
        dynamic_light->color[0] = 0.5;
        dynamic_light->color[1] = static_cast<float>(0.05);
        dynamic_light->color[2] = static_cast<float>(0.4);
        dynamic_light->color[3] = static_cast<float>(0.7);
    }
}

/*
===============
client_lights_decay

===============
*/
void client_lights_decay(void) {
    assert_true(host_frame_time >= 0.0);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t i;
    dynamic_light_t *dynamic_light;

    dynamic_light = client_dynamic_lights;
    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, dynamic_light++) {
        if (static_cast<double>(dynamic_light->die) < client_state.time ||
            !static_cast<bool>(dynamic_light->radius)) {
            continue;
        }

        dynamic_light->radius = static_cast<float>(
            static_cast<double>(dynamic_light->radius) -
            (host_frame_time * static_cast<double>(dynamic_light->decay))
        );
        if (dynamic_light->radius < 0) {
            dynamic_light->radius = 0;
        }
    }
}

/*
=========================================================================

PACKET ENTITY PARSING / LINKING

=========================================================================
*/

/*
==================
client_delta_parse

Can go from either a baseline or a previous packet_entity
==================
*/
static int32_t bit_counts[32]; /// just for protocol profiling

// Reads the origin and angle components that the bits announce, in wire order.
static void client_delta_position_parse(entity_state_t *to, int32_t bits) {
    assert_true(to != nullptr);
    assert_true(bits >= 0 && bits <= 0xffff);
    if (bits & ENTITY_UPDATE_ORIGIN_1) {
        to->origin[0] = message_coordinate_read();
    }

    if (bits & ENTITY_UPDATE_ANGLE_1) {
        to->angles[0] = message_angle_read();
    }

    if (bits & ENTITY_UPDATE_ORIGIN_2) {
        to->origin[1] = message_coordinate_read();
    }

    if (bits & ENTITY_UPDATE_ANGLE_2) {
        to->angles[1] = message_angle_read();
    }

    if (bits & ENTITY_UPDATE_ORIGIN_3) {
        to->origin[2] = message_coordinate_read();
    }

    if (bits & ENTITY_UPDATE_ANGLE_3) {
        to->angles[2] = message_angle_read();
    }
}

static void client_delta_parse(entity_state_t *from, entity_state_t *to, int32_t bits) {
    assert_true(from != nullptr && to != nullptr);
    assert_true(from != to);
    assert_true(bits >= 0 && bits <= 0xffff);

    // set everything to the state we are delta'ing from
    *to = *from;

    to->number = bits & 511;
    bits &= ~511;

    if (bits & ENTITY_UPDATE_MORE_BITS) { // read in the low order bits
        const int32_t low_bits = message_byte_read();
        bits |= low_bits;
    }

    // count the bits for net profiling
    for (int32_t i = 0; i < 16; i++) {
        if (bits & (1 << i)) {
            bit_counts[i]++;
        }
    }

    to->flags = bits;

    if (bits & ENTITY_UPDATE_MODEL) {
        to->model_index = message_byte_read();
    }

    if (bits & ENTITY_UPDATE_FRAME) {
        to->frame = message_byte_read();
    }

    if (bits & ENTITY_UPDATE_COLOR_MAP) {
        to->color_map = message_byte_read();
    }

    if (bits & ENTITY_UPDATE_SKIN) {
        to->skin_number = message_byte_read();
    }

    if (bits & ENTITY_UPDATE_EFFECTS) {
        to->effects = message_byte_read();
    }

    client_delta_position_parse(to, bits);

    if (bits & UPDATE_SOLID) {
        // FIXME
    }
    assert_true(to->number >= 0 && to->number < EDICTS_MAX);
    assert_true(message_bad_read || (to->model_index >= 0 && to->model_index < MODELS_MAX));
}

/*
=================
entity_packet_flush
=================
*/
static void entity_packet_flush(void) {
    assert_true(client_static.network_channel.incoming_sequence >= 0);
    assert_true(!host_error_state.pending);
    int32_t word;
    entity_state_t edict_old;
    entity_state_t edict_new;

    console_debug_printf("FlushEntityPacket\n");

    memory_set(&edict_old, 0, sizeof(edict_old));

    client_state.valid_sequence = 0; // can't render a frame
    client_state.frames[client_static.network_channel.incoming_sequence & UPDATE_MASK].invalid =
        true;

    // read it all, but ignore it
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MESSAGE_LENGTH_MAX);
         iteration++) {
        word = static_cast<uint16_t>(message_short_read());
        if (message_bad_read) { // something didn't parse right...
            host_game_end("msg_badread in packetentities");
            return;
        }

        if (!word) {
            break; // done
        }

        client_delta_parse(&edict_old, &edict_new, word);
    }
}

// Result of one step of merging the old packet into the new one.
enum packet_merge_result_t : uint8_t {
    PACKET_MERGE_CONTINUE,
    PACKET_MERGE_DONE,
    PACKET_MERGE_ABORT,
};

// Copies one old entity over to the new packet unchanged. Returns false when the new packet is
// full (the game has been ended).
[[nodiscard]] static bool client_packet_entity_copy(
    const packet_entities_t *point_old,
    packet_entities_t *point_new,
    int32_t *index_old,
    int32_t *index_new
) {
    assert_true(point_old != nullptr && point_new != nullptr);
    assert_true(index_old != nullptr && index_new != nullptr);
    assert_true(*index_old >= 0 && *index_old < point_old->entities_count);
    if (*index_new >= PACKET_ENTITIES_MAX) {
        host_game_end("CL_ParsePacketEntities: newindex == MAX_PACKET_ENTITIES");
        return false;
    }
    point_new->entities[*index_new] = point_old->entities[*index_old];
    (*index_new)++;
    (*index_old)++;
    return true;
}

// Number of the old entity at the index, or 9999 once the old packet is used up.
[[nodiscard]] static int32_t
client_packet_entity_number_old(const packet_entities_t *point_old, int32_t index_old) {
    assert_true(point_old != nullptr);
    assert_true(index_old >= 0 && point_old->entities_count <= PACKET_ENTITIES_MAX);
    return index_old >= point_old->entities_count ? 9999 : point_old->entities[index_old].number;
}

// Merge cursor over the old and the new packet.
struct packet_merge_t {
    packet_entities_t *point_old;
    packet_entities_t *point_new;
    int32_t index_old;
    int32_t index_new;
    bool full;
};

// An entity that is not in the old packet: delta from its baseline, or a removal.
[[nodiscard]] static packet_merge_result_t
client_packet_entity_baseline_merge(packet_merge_t *merge, int32_t word) {
    assert_true(merge != nullptr);
    assert_true(word > 0 && word <= 0xffff);
    if (word & UPDATE_REMOVE) {
        if (merge->full) {
            client_state.valid_sequence = 0;
            console_printf("WARNING: U_REMOVE on full update\n");
            entity_packet_flush();
            return PACKET_MERGE_ABORT;
        }
        return PACKET_MERGE_CONTINUE;
    }
    if (merge->index_new >= PACKET_ENTITIES_MAX) {
        host_game_end("CL_ParsePacketEntities: newindex == MAX_PACKET_ENTITIES");
        return PACKET_MERGE_ABORT;
    }
    client_delta_parse(
        &client_baselines[word & 511], &merge->point_new->entities[merge->index_new], word
    );
    merge->index_new++;
    return PACKET_MERGE_CONTINUE;
}

// Handles one entity word of the packet. The old entities that come before it are copied over.
[[nodiscard]] static packet_merge_result_t
client_packet_entity_word_merge(packet_merge_t *merge, int32_t word) {
    assert_true(merge != nullptr);
    assert_true(word > 0 && word <= 0xffff);
    const int32_t number_new = word & 511;
    int32_t number_old = client_packet_entity_number_old(merge->point_old, merge->index_old);

    for (int32_t skipped = 0;
         loop_iteration_check(number_new > number_old, skipped, PACKET_ENTITIES_MAX);
         skipped++) {
        if (merge->full) {
            console_printf("WARNING: oldcopy on full update");
            entity_packet_flush();
            return PACKET_MERGE_ABORT;
        }

        // copy one of the old entities over to the new packet unchanged
        if (!client_packet_entity_copy(
                merge->point_old, merge->point_new, &merge->index_old, &merge->index_new
            )) {
            return PACKET_MERGE_ABORT;
        }
        number_old = client_packet_entity_number_old(merge->point_old, merge->index_old);
    }

    if (number_new < number_old) { // new from baseline
        return client_packet_entity_baseline_merge(merge, word);
    }

    if (number_new == number_old) { // delta from previous
        if (merge->full) {
            client_state.valid_sequence = 0;
            console_printf("WARNING: delta on full update");
        }
        if (word & UPDATE_REMOVE) {
            merge->index_old++;
            return PACKET_MERGE_CONTINUE;
        }
        assert_true(merge->index_old >= 0 && merge->index_old < merge->point_old->entities_count);
        assert_true(merge->index_new >= 0 && merge->index_new < PACKET_ENTITIES_MAX);
        client_delta_parse(
            &merge->point_old->entities[merge->index_old],
            &merge->point_new->entities[merge->index_new],
            word
        );
        merge->index_new++;
        merge->index_old++;
    }
    return PACKET_MERGE_CONTINUE;
}

// Reads the entity words until the terminating zero, then copies the rest of the old packet.
// Returns false when the packet was bad and the game was ended or the packet flushed.
[[nodiscard]] static bool client_packet_entities_merge(packet_merge_t *merge) {
    assert_true(merge != nullptr);
    assert_true(merge->point_old != nullptr && merge->point_new != nullptr);
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MESSAGE_LENGTH_MAX);
         iteration++) {
        const int32_t word = static_cast<uint16_t>(message_short_read());
        if (message_bad_read) { // something didn't parse right...
            host_game_end("msg_badread in packetentities");
            return false;
        }

        if (!word) {
            for (int32_t copied = 0; loop_iteration_check(
                     merge->index_old < merge->point_old->entities_count,
                     copied,
                     PACKET_ENTITIES_MAX
                 );
                 copied++) { // copy all the rest of the entities from the old packet
                if (!client_packet_entity_copy(
                        merge->point_old, merge->point_new, &merge->index_old, &merge->index_new
                    )) {
                    return false;
                }
            }
            break;
        }
        if (client_packet_entity_word_merge(merge, word) == PACKET_MERGE_ABORT) {
            return false;
        }
    }
    return true;
}

/*
==================
client_packet_entities_parse

An SERVER_COMMAND_PACKET_ENTITIES has just been parsed, deal with the
rest of the data stream.
==================
*/
void client_packet_entities_parse(bool delta) {
    assert_true(client_static.network_channel.incoming_sequence >= 0);
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    packet_entities_t dummy;

    const int32_t packet_new = client_static.network_channel.incoming_sequence & UPDATE_MASK;
    assert_true(packet_new >= 0 && packet_new < UPDATE_BACKUP);
    packet_entities_t *point_new = &client_state.frames[packet_new].packet_entities;
    client_state.frames[packet_new].invalid = false;

    int32_t packet_old;
    if (delta) {
        const uint8_t from = static_cast<uint8_t>(message_byte_read());

        packet_old = client_state.frames[packet_new].delta_sequence;

        if ((from & UPDATE_MASK) != (packet_old & UPDATE_MASK)) {
            console_debug_printf("WARNING: from mismatch\n");
        }
    } else {
        packet_old = -1;
    }

    bool full = false;
    packet_entities_t *point_old;
    if (packet_old != -1) {
        if (client_static.network_channel.outgoing_sequence - packet_old >=
            UPDATE_BACKUP - 1) { // we can't use this, it is too old
            entity_packet_flush();
            return;
        }
        client_state.valid_sequence = client_static.network_channel.incoming_sequence;
        point_old = &client_state.frames[packet_old & UPDATE_MASK].packet_entities;
    } else { // this is a full update that we can start delta compressing from now
        point_old = &dummy;
        dummy.entities_count = 0;
        client_state.valid_sequence = client_static.network_channel.incoming_sequence;
        full = true;
    }

    point_new->entities_count = 0;
    packet_merge_t merge = {point_old, point_new, 0, 0, full};
    if (!client_packet_entities_merge(&merge)) {
        return;
    }

    assert_true(merge.index_new >= 0 && merge.index_new <= PACKET_ENTITIES_MAX);
    point_new->entities_count = merge.index_new;
}

// Spawns the light flash of the effects bits, even for ones coming from invisible objects.
static void client_effects_light_spawn(int32_t key, const vector_3_t origin, int32_t effects) {
    assert_true(origin != nullptr);
    assert_true(key >= 0 && key < EDICTS_MAX);
    if ((effects & (EFFECT_BLUE | EFFECT_RED)) == (EFFECT_BLUE | EFFECT_RED)) {
        client_dynamic_light_new(
            key,
            origin[0],
            origin[1],
            origin[2],
            static_cast<float>(200 + (random_next() & 31)),
            static_cast<float>(0.1),
            3
        );
    } else if (effects & EFFECT_BLUE) {
        client_dynamic_light_new(
            key,
            origin[0],
            origin[1],
            origin[2],
            static_cast<float>(200 + (random_next() & 31)),
            static_cast<float>(0.1),
            1
        );
    } else if (effects & EFFECT_RED) {
        client_dynamic_light_new(
            key,
            origin[0],
            origin[1],
            origin[2],
            static_cast<float>(200 + (random_next() & 31)),
            static_cast<float>(0.1),
            2
        );
    } else if (effects & EFFECT_BRIGHT_LIGHT) {
        client_dynamic_light_new(
            key,
            origin[0],
            origin[1],
            origin[2] + 16,
            static_cast<float>(400 + (random_next() & 31)),
            static_cast<float>(0.1),
            0
        );
    } else if (effects & EFFECT_DIM_LIGHT) {
        client_dynamic_light_new(
            key,
            origin[0],
            origin[1],
            origin[2],
            static_cast<float>(200 + (random_next() & 31)),
            static_cast<float>(0.1),
            0
        );
    }
}

// Sets the colour map and scoreboard slot: players get their own translations.
static void
client_packet_entity_color_map_set(client_entity_t *entity, const entity_state_t *entity_state) {
    assert_true(entity != nullptr && entity_state != nullptr);
    assert_true(entity->model != nullptr);
    if (entity_state->color_map && (entity_state->color_map < CLIENTS_MAX) &&
        !strcmp(entity->model->name, "progs/player.mdl")) {
        entity->color_map = client_state.players[entity_state->color_map - 1].translations;
        entity->scoreboard = &client_state.players[entity_state->color_map - 1];
    } else {
        entity->color_map = video.color_map;
        entity->scoreboard = NULL;
    }
}

// Rotating models spin locally, everything else takes its (not interpolated) angles and origin.
static void client_packet_entity_transform_set(
    client_entity_t *entity,
    const entity_state_t *entity_state_1,
    const entity_state_t *entity_state_2,
    float factor,
    float automatic_rotate
) {
    assert_true(entity != nullptr && entity->model != nullptr);
    assert_true(entity_state_1 != nullptr && entity_state_2 != nullptr);
    // rotate binary objects locally
    if (entity->model->flags & EFFECT_ROTATE) {
        entity->angles[0] = 0;
        entity->angles[1] = automatic_rotate;
        entity->angles[2] = 0;
    } else {
        for (int32_t i = 0; i < 3; i++) {
            float angle_1 = entity_state_1->angles[i];
            const float angle_2 = entity_state_2->angles[i];
            if (angle_1 - angle_2 > 180) {
                angle_1 -= 360;
            }
            if (angle_1 - angle_2 < -180) {
                angle_1 += 360;
            }
            entity->angles[i] = angle_2 + factor * (angle_1 - angle_2);
        }
    }

    // calculate origin
    for (int32_t i = 0; i < 3; i++) {
        entity->origin[i] = entity_state_2->origin[i] +
                            factor * (entity_state_1->origin[i] - entity_state_2->origin[i]);
    }
}

// Adds the automatic particle trail of the model flags, if the entity was in the last message.
static void client_packet_entity_trail_add(client_entity_t *entity, int32_t state_number) {
    assert_true(entity != nullptr && entity->model != nullptr);
    assert_true(state_number >= 0 && state_number < EDICTS_MAX);
    const model_t *model = entity->model;
    vector_3_t origin_old = {};

    // scan the old entity display list for a matching
    int32_t i;
    for (i = 0; i < loop_bound_check(client_visibility_edicts_count_old, VISIBLE_EDICTS_MAX); i++) {
        if (client_visibility_edicts_old[i].key_number == entity->key_number) {
            vector_copy(client_visibility_edicts_old[i].origin, origin_old);
            break;
        }
    }
    if (i == client_visibility_edicts_count_old) {
        return; // not in last message
    }

    for (i = 0; i < 3; i++) {
        if (abs(static_cast<int32_t>(origin_old[i] - entity->origin[i])) >
            128) { // no trail if too far
            vector_copy(entity->origin, origin_old);
            break;
        }
    }
    if (model->flags & EFFECT_ROCKET) {
        render_rocket_trail(origin_old, entity->origin, 0);
        dynamic_light_t *dynamic_light = client_dynamic_light_allocate(state_number);
        vector_copy(entity->origin, dynamic_light->origin);
        dynamic_light->radius = 200;
        dynamic_light->die = static_cast<float>(client_state.time + 0.1);
    } else if (model->flags & EFFECT_GRENADE) {
        render_rocket_trail(origin_old, entity->origin, 1);
    } else if (model->flags & EFFECT_GIB) {
        render_rocket_trail(origin_old, entity->origin, 2);
    } else if (model->flags & EFFECT_ZOMBIE_GIB) {
        render_rocket_trail(origin_old, entity->origin, 4);
    } else if (model->flags & EFFECT_TRACER) {
        render_rocket_trail(origin_old, entity->origin, 3);
    } else if (model->flags & EFFECT_TRACER_2) {
        render_rocket_trail(origin_old, entity->origin, 5);
    } else if (model->flags & EFFECT_TRACER_3) {
        render_rocket_trail(origin_old, entity->origin, 6);
    }
}

/*
===============
client_link_packet_entities

===============
*/
static void client_link_packet_entities(void) {
    assert_true(client_visible_edicts != nullptr);
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    packet_entities_t *pack =
        &client_state.frames[client_static.network_channel.incoming_sequence & UPDATE_MASK]
             .packet_entities;

    const float automatic_rotate = angle_modulo(static_cast<float>(100 * client_state.time));

    const float factor = 0; // FIXME: no interpolation right now

    for (int32_t player_number = 0;
         player_number < loop_bound_check(pack->entities_count, PACKET_ENTITIES_MAX);
         player_number++) {
        assert_true(player_number >= 0 && player_number < PACKET_ENTITIES_MAX);
        const entity_state_t *entity_state_1 = &pack->entities[player_number];
        const entity_state_t *entity_state_2 = entity_state_1; // FIXME: no interpolation right now

        client_effects_light_spawn(
            entity_state_1->number, entity_state_1->origin, entity_state_1->effects
        );

        // if set to invisible, skip
        if (!entity_state_1->model_index) {
            continue;
        }

        // create a new entity
        if (client_visible_edicts_count == VISIBLE_EDICTS_MAX) {
            break; // object list is full
        }

        client_entity_t *entity = &client_visible_edicts[client_visible_edicts_count];
        client_visible_edicts_count++;

        entity->key_number = entity_state_1->number;
        assert_true(entity_state_1->model_index > 0 && entity_state_1->model_index < MODELS_MAX);
        entity->model = client_state.model_precache[entity_state_1->model_index];
        assert_true(entity->model != nullptr);

        client_packet_entity_color_map_set(entity, entity_state_1);

        entity->skin_number = entity_state_1->skin_number;
        entity->frame = entity_state_1->frame;

        client_packet_entity_transform_set(
            entity, entity_state_1, entity_state_2, factor, automatic_rotate
        );

        // add automatic particle trails
        if (!entity->model->flags) {
            continue;
        }
        client_packet_entity_trail_add(entity, entity_state_1->number);
    }
}

/*
=========================================================================

PROJECTILE PARSING / LINKING

=========================================================================
*/

typedef struct {
    int32_t model_index;
    vector_3_t origin;
    vector_3_t angles;
} projectile_t;

constexpr int32_t PROJECTILES_MAX = 32;
static projectile_t client_projectiles[PROJECTILES_MAX];
static int32_t client_projectiles_count;

void client_projectiles_clear(void) {
    assert_true(client_projectiles_count >= 0 && client_projectiles_count <= PROJECTILES_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    client_projectiles_count = 0;
}

/*
=====================
client_projectiles_parse

Nails are passed as efficient temporary entities
=====================
*/
void client_projectiles_parse(void) {
    assert_true(client_projectiles_count >= 0 && client_projectiles_count <= PROJECTILES_MAX);
    assert_true(client_spike_index >= -1 && client_spike_index < MODELS_MAX);
    int32_t i;
    int32_t character;
    int32_t j;
    uint8_t bits[6];
    projectile_t *projectile;

    character = message_byte_read();
    for (i = 0; i < loop_bound_check(character, PROJECTILES_MAX); i++) {
        for (j = 0; j < 6; j++) {
            bits[j] = static_cast<uint8_t>(message_byte_read());
        }

        if (client_projectiles_count == PROJECTILES_MAX) {
            continue;
        }

        projectile = &client_projectiles[client_projectiles_count];
        client_projectiles_count++;

        projectile->model_index = client_spike_index;
        projectile->origin[0] =
            static_cast<vector_component_t>(((bits[0] + ((bits[1] & 15) << 8)) << 1) - 4096);
        projectile->origin[1] =
            static_cast<vector_component_t>((((bits[1] >> 4) + (bits[2] << 4)) << 1) - 4096);
        projectile->origin[2] =
            static_cast<vector_component_t>(((bits[3] + ((bits[4] & 15) << 8)) << 1) - 4096);
        // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
        projectile->angles[0] = static_cast<float>(360 * (bits[4] >> 4) / 16);
        // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
        projectile->angles[1] = static_cast<float>(360 * bits[5] / 256);
    }
}

/*
=============
client_link_projectiles

=============
*/
static void client_link_projectiles(void) {
    assert_true(client_projectiles_count >= 0 && client_projectiles_count <= PROJECTILES_MAX);
    assert_true(client_visible_edicts != nullptr);
    int32_t i;
    projectile_t *projectile;
    client_entity_t *entity;

    for (i = 0, projectile = client_projectiles;
         i < loop_bound_check(client_projectiles_count, PROJECTILES_MAX);
         i++, projectile++) {
        // grab an entity to fill in
        if (client_visible_edicts_count == VISIBLE_EDICTS_MAX) {
            break; // object list is full
        }
        entity = &client_visible_edicts[client_visible_edicts_count];
        client_visible_edicts_count++;
        entity->key_number = 0;

        if (projectile->model_index < 1) {
            continue;
        }
        assert_true(projectile->model_index < MODELS_MAX);
        entity->model = client_state.model_precache[projectile->model_index];
        entity->skin_number = 0;
        entity->frame = 0;
        entity->color_map = video.color_map;
        entity->scoreboard = NULL;
        vector_copy(projectile->origin, entity->origin);
        vector_copy(projectile->angles, entity->angles);
    }
}

//========================================

// Reads the fields of a player state that the flags announce, and defaults the others.
static void client_player_state_optional_read(player_state_t *state, int32_t flags) {
    assert_true(state != nullptr);
    assert_true(flags >= 0 && flags <= 0xffff);
    for (int32_t i = 0; i < 3; i++) {
        if (flags & (PLAYER_FLAG_VELOCITY_1 << i)) {
            state->velocity[i] = static_cast<vector_component_t>(message_short_read());
        } else {
            state->velocity[i] = 0;
        }
    }
    if (flags & PLAYER_FLAG_MODEL) {
        state->model_index = message_byte_read();
    } else {
        state->model_index = client_player_index;
    }

    if (flags & PLAYER_FLAG_SKIN_NUMBER) {
        state->skin_number = message_byte_read();
    } else {
        state->skin_number = 0;
    }

    if (flags & PLAYER_FLAG_EFFECTS) {
        state->effects = message_byte_read();
    } else {
        state->effects = 0;
    }

    if (flags & PLAYER_FLAG_WEAPON_FRAME) {
        state->weapon_frame = message_byte_read();
    } else {
        state->weapon_frame = 0;
    }
}

/*
===================
client_player_info_parse
===================
*/

void client_player_info_parse(void) {
    assert_true(parse_count_model >= 0 && parse_count_model < UPDATE_BACKUP);
    assert_true(client_player_index >= -1 && client_player_index < MODELS_MAX);
    const int32_t number = message_byte_read();
    if (number >= CLIENTS_MAX || number < 0) {
        host_game_end("CL_ParsePlayerinfo: bad num");
        return;
    }

    player_state_t *state = &client_state.frames[parse_count_model].player_state[number];

    const int32_t flags = state->flags = message_short_read();

    state->message_number = client_state.parse_count;
    state->origin[0] = message_coordinate_read();
    state->origin[1] = message_coordinate_read();
    state->origin[2] = message_coordinate_read();

    state->frame = message_byte_read();

    // the other player's last move was likely some time
    // before the packet was sent out, so accurately track
    // the exact time it was valid at
    if (flags & PLAYER_FLAG_MILLISECONDS) {
        const int32_t milliseconds = message_byte_read();
        state->state_time = parse_count_time - milliseconds * 0.001;
    } else {
        state->state_time = parse_count_time;
    }

    if (flags & PLAYER_FLAG_COMMAND) {
        message_delta_user_command_read(&null_command, &state->command);
    }

    client_player_state_optional_read(state, flags);

    vector_copy(state->command.angles, state->view_angles);
}

// How far behind the player the flag is carried, by animation frame.
[[nodiscard]] static float client_flag_backward_offset(int32_t frame) {
    assert_true(frame >= 0);
    assert_true(frame < 256);
    float factor = 14;
    if (frame >= 29 && frame <= 40) {
        if (frame >= 29 && frame <= 34) { //axpain
            if (frame == 29) {
                factor = factor + 2;
            } else if (frame == 30) {
                factor = factor + 8;
            } else if (frame == 31) {
                factor = factor + 12;
            } else if (frame == 32) {
                factor = factor + 11;
            } else if (frame == 33) {
                factor = factor + 10;
            } else if (frame == 34) {
                factor = factor + 4;
            }
        } else if (frame >= 35 && frame <= 40) { // pain
            if (frame == 35 || frame == 40) {
                factor = factor + 2;
            } else if (frame == 36 || frame == 37) {
                factor = factor + 10;
            } else if (frame == 38) {
                factor = factor + 8;
            } else if (frame == 39) {
                factor = factor + 4;
            }
        }
    } else if (frame >= 103 && frame <= 118) {
        if (frame >= 103 && frame <= 106) {
            factor = factor + 6; //nailattack and light
        } else if (frame >= 107 && frame <= 118) {
            factor = factor + 7; //rocketattack and shotattack
        }
    }
    return factor;
}

/*
================
client_flag_models_add

Called when the CTF flags are set
================
*/
static void client_flag_models_add(client_entity_t *entity, int32_t team) {
    assert_true(entity != nullptr);
    assert_true(team == 0 || team == 1);
    assert_true(client_flag_index >= -1 && client_flag_index < MODELS_MAX);
    if (client_flag_index == -1) {
        return;
    }

    const float factor = client_flag_backward_offset(entity->frame);

    client_entity_t *entity_new = client_temporary_entity_new();
    assert_true(entity_new != nullptr);
    entity_new->model = client_state.model_precache[client_flag_index];
    entity_new->skin_number = team;

    vector_3_t view_forward;
    vector_3_t view_right_v_right;
    vector_3_t view_up_v_up;
    angle_vectors(entity->angles, view_forward, view_right_v_right, view_up_v_up);
    view_forward[2] = -view_forward[2]; // reverse z component
    for (int32_t i = 0; i < 3; i++) {
        entity_new->origin[i] =
            entity->origin[i] - factor * view_forward[i] + 22 * view_right_v_right[i];
    }
    entity_new->origin[2] -= 16;

    vector_copy(entity->angles, entity_new->angles);
    entity_new->angles[2] -= 45;
}

// Fills in the visible entity of one other player, predicting half of his last move.
static void client_player_entity_fill(
    client_entity_t *entity,
    player_info_t *info,
    player_state_t *state,
    int32_t player_index,
    double player_time
) {
    assert_true(entity != nullptr && info != nullptr && state != nullptr);
    assert_true(player_index >= 0 && player_index < CLIENTS_MAX);
    entity->key_number = 0;

    assert_true(state->model_index > 0 && state->model_index < MODELS_MAX);
    entity->model = client_state.model_precache[state->model_index];
    assert_true(entity->model != nullptr);
    entity->skin_number = state->skin_number;
    entity->frame = state->frame;
    entity->color_map = info->translations;
    if (state->model_index == client_player_index) {
        entity->scoreboard = info; // use custom skin
    } else {
        entity->scoreboard = NULL;
    }

    //
    // angles
    //
    entity->angles[ANGLE_PITCH] = -state->view_angles[ANGLE_PITCH] / 3;
    entity->angles[ANGLE_YAW] = state->view_angles[ANGLE_YAW];
    entity->angles[ANGLE_ROLL] = 0;
    entity->angles[ANGLE_ROLL] =
        view_roll_from_velocity_calculate(entity->angles, state->velocity) * 4;

    // only predict half the move to minimize overruns
    int32_t milliseconds = static_cast<int32_t>(500 * (player_time - state->state_time));
    if (milliseconds <= 0 || (!static_cast<bool>(client_predict_players.value) &&
                              !static_cast<bool>(client_predict_players_2.value))) {
        vector_copy(state->origin, entity->origin);
    } else {
        // predict players movement
        if (milliseconds > 255) {
            milliseconds = 255;
        }
        state->command.milliseconds = static_cast<uint8_t>(milliseconds);

        const int32_t physics_entity_old = player_move_state.physics_entity_count;
        client_solid_players_set(player_index);
        player_state_t exact;
        client_user_command_predict(state, &exact, &state->command, false);
        player_move_state.physics_entity_count = physics_entity_old;
        vector_copy(exact.origin, entity->origin);
    }
}

/*
=============
client_link_players

Create visible entities in the correct position
for all current players
=============
*/
static void client_link_players(void) {
    assert_true(client_visible_edicts != nullptr);
    assert_true(client_state.parse_count >= 0);
    double player_time = real_time - static_cast<double>(client_static.latency) + 0.02;
    if (player_time > real_time) {
        player_time = real_time;
    }

    frame_t *frame = &client_state.frames[client_state.parse_count & UPDATE_MASK];

    player_info_t *info = client_state.players;
    player_state_t *state = frame->player_state;
    for (int32_t j = 0; j < CLIENTS_MAX; j++, info++, state++) {
        if (state->message_number != client_state.parse_count) {
            continue; // not present this frame
        }

        // spawn light flashes, even ones coming from invisible objects
        if (!static_cast<bool>(gl_flash_blend.value) || j != client_state.player_number) {
            client_effects_light_spawn(j, state->origin, state->effects);
        }

        // the player object never gets added
        if (j == client_state.player_number) {
            continue;
        }

        if (!state->model_index) {
            continue;
        }

        if (!camera_player_draw(j)) {
            continue;
        }

        // grab an entity to fill in
        if (client_visible_edicts_count == VISIBLE_EDICTS_MAX) {
            break; // object list is full
        }
        client_entity_t *entity = &client_visible_edicts[client_visible_edicts_count];
        client_visible_edicts_count++;
        client_player_entity_fill(entity, info, state, j, player_time);

        if (state->effects & EFFECT_FLAG_1) {
            client_flag_models_add(entity, 0);
        } else if (state->effects & EFFECT_FLAG_2) {
            client_flag_models_add(entity, 1);
        }
    }
}

//======================================================================

/*
===============
client_solid_entities_set

Builds all the player_move physents for the current frame
===============
*/
void client_solid_entities_set(void) {
    assert_true(parse_count_model >= 0 && parse_count_model < UPDATE_BACKUP);
    assert_true(client_state.entities_count >= 0);
    int32_t i;
    frame_t *frame;
    packet_entities_t *pack;
    entity_state_t *state;

    player_move_state.physics_entities[0].model = client_state.world_model;
    vector_copy(vector_3_origin, player_move_state.physics_entities[0].origin);
    player_move_state.physics_entities[0].info = 0;
    player_move_state.physics_entity_count = 1;

    frame = &client_state.frames[parse_count_model];
    pack = &frame->packet_entities;

    for (i = 0; i < loop_bound_check(pack->entities_count, PACKET_ENTITIES_MAX); i++) {
        state = &pack->entities[i];

        if (!state->model_index) {
            continue;
        }
        assert_true(state->model_index > 0 && state->model_index < MODELS_MAX);
        if (!client_state.model_precache[state->model_index]) {
            continue;
        }
        assert_true(player_move_state.physics_entity_count < PHYSICS_ENTITIES_MAX);
        if (client_state.model_precache[state->model_index]->hulls[1].clip_node_first ||
            client_state.model_precache[state->model_index]->clip_box) {
            player_move_state.physics_entities[player_move_state.physics_entity_count].model =
                client_state.model_precache[state->model_index];
            vector_copy(
                state->origin,
                player_move_state.physics_entities[player_move_state.physics_entity_count].origin
            );
            player_move_state.physics_entity_count++;
        }
    }
}

// Origin of a remote player: where he was last seen, or predicted half of his last move forward.
static void client_remote_player_origin_predict(
    player_state_t *state, predicted_player_t *player, double player_time, bool do_progs_edict
) {
    assert_true(state != nullptr && player != nullptr);
    assert_true(player_time <= real_time);
    // only predict half the move to minimize overruns
    int32_t milliseconds = static_cast<int32_t>(500 * (player_time - state->state_time));
    if (milliseconds <= 0 ||
        (!static_cast<bool>(client_predict_players.value) &&
         !static_cast<bool>(client_predict_players_2.value)) ||
        !do_progs_edict ||
        // no world model yet (the map is still loading): nothing to
        // predict through, and player_move would read through null
        player_move_state.physics_entities[0].model == nullptr) {
        vector_copy(state->origin, player->origin);
        return;
    }
    // predict players movement
    if (milliseconds > 255) {
        milliseconds = 255;
    }
    state->command.milliseconds = static_cast<uint8_t>(milliseconds);

    player_state_t exact;
    client_user_command_predict(state, &exact, &state->command, false);
    vector_copy(exact.origin, player->origin);
}

/*
===
Calculate the new position of players, without other player clipping

We do this to set up real player prediction.
Players are predicted twice, first without clipping other players,
then with clipping against them.
This sets up the first phase.
===
*/
void client_player_prediction_set_up(bool do_progs_edict) {
    assert_true(client_state.parse_count >= 0);
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    double player_time = real_time - static_cast<double>(client_static.latency) + 0.02;
    if (player_time > real_time) {
        player_time = real_time;
    }

    frame_t *frame = &client_state.frames[client_state.parse_count & UPDATE_MASK];

    predicted_player_t *player = predicted_players;
    player_state_t *state = frame->player_state;
    for (int32_t j = 0; j < CLIENTS_MAX; j++, player++, state++) {
        player->active = false;

        if (state->message_number != client_state.parse_count) {
            continue; // not present this frame
        }

        if (!state->model_index) {
            continue;
        }

        player->active = true;
        player->flags = state->flags;

        // note that the local player is special, since he moves locally
        // we use his last predicted postition
        if (j == client_state.player_number) {
            vector_copy(
                client_state.frames[client_static.network_channel.outgoing_sequence & UPDATE_MASK]
                    .player_state[client_state.player_number]
                    .origin,
                player->origin
            );
        } else {
            client_remote_player_origin_predict(state, player, player_time, do_progs_edict);
        }
    }
}

/*
===============
client_solid_players_set

Builds all the player_move physents for the current frame
Note that client_player_prediction_set_up() must be called first!
player_move must be setup with world and solid entity hulls before calling
(via client_move_predict)
===============
*/
void client_solid_players_set(int32_t player_number) {
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    int32_t j;
    predicted_player_t *player;
    physics_entity_t *pent;

    if (!static_cast<bool>(client_solid_players.value)) {
        return;
    }

    pent = player_move_state.physics_entities + player_move_state.physics_entity_count;

    for (j = 0, player = predicted_players; j < CLIENTS_MAX; j++, player++) {
        if (!player->active) {
            continue; // not present this frame
        }

        // the player object never gets added
        if (j == player_number) {
            continue;
        }

        if (player->flags & PLAYER_FLAG_DEAD) {
            continue; // dead players aren't solid
        }

        assert_true(player_move_state.physics_entity_count < PHYSICS_ENTITIES_MAX);
        pent->model = nullptr;
        vector_copy(player->origin, pent->origin);
        vector_copy(player_minimums, pent->minimums);
        vector_copy(player_maximums, pent->maximums);
        player_move_state.physics_entity_count++;
        pent++;
    }
}

/*
===============
client_entities_emit

Builds the visedicts array for client_state.time

Made up of: clients, packet_entities, nails, and tents
===============
*/
void client_entities_emit(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(client_state.valid_sequence >= 0);
    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
        return;
    }
    if (!client_state.valid_sequence) {
        return;
    }

    client_visibility_edicts_count_old = client_visible_edicts_count;
    client_visibility_edicts_old =
        client_visibility_edicts_list[(client_static.network_channel.incoming_sequence - 1) & 1];
    client_visible_edicts =
        client_visibility_edicts_list[client_static.network_channel.incoming_sequence & 1];

    client_visible_edicts_count = 0;

    client_link_players();
    client_link_packet_entities();
    client_link_projectiles();
    client_temporary_entities_update();
}
