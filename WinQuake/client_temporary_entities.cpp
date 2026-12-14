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
// client_temporary_entities.cpp -- client side temporary entities

#include "quake_definitions.h"

static int32_t temporary_entities_count;
client_entity_t client_temporary_entities[TEMPORARY_ENTITIES_MAX];
beam_t client_beams[BEAMS_MAX];

static sound_effect_t *client_sound_effect_wizard_hit;
static sound_effect_t *client_sound_effect_knight_hit;
static sound_effect_t *client_sound_effect_tink_1;
static sound_effect_t *client_sound_effect_ricochet_1;
static sound_effect_t *client_sound_effect_ricochet_2;
static sound_effect_t *client_sound_effect_ricochet_3;
static sound_effect_t *client_sound_effect_rocket_explosion_3;

/*
=================
client_temporary_entity_parse
=================
*/
void client_temporary_entities_initialize(void) {
    assert_true(client_state.entities_count <= EDICTS_MAX);

    assert_true(client_static.message.data != nullptr);
    assert_true(client_state.entities_count >= 0);

    client_sound_effect_wizard_hit = sound_effect_precache("wizard/hit.wav");
    client_sound_effect_knight_hit = sound_effect_precache("hknight/hit.wav");
    client_sound_effect_tink_1 = sound_effect_precache("weapons/tink1.wav");
    client_sound_effect_ricochet_1 = sound_effect_precache("weapons/ric1.wav");
    client_sound_effect_ricochet_2 = sound_effect_precache("weapons/ric2.wav");
    client_sound_effect_ricochet_3 = sound_effect_precache("weapons/ric3.wav");
    client_sound_effect_rocket_explosion_3 = sound_effect_precache("weapons/r_exp3.wav");
}

/*
=================
client_beam_parse
=================
*/
static void client_beam_parse(model_t *model) {
    assert_true(model != nullptr);
    assert_true(__builtin_isfinite(client_state.time) != 0);

    int32_t entity = message_short_read();
    vector_3_t start;
    vector_3_t end;

    start[0] = message_coordinate_read();
    start[1] = message_coordinate_read();
    start[2] = message_coordinate_read();

    end[0] = message_coordinate_read();
    end[1] = message_coordinate_read();
    end[2] = message_coordinate_read();

    // override any beam with the same entity
    for (int32_t i = 0; i < BEAMS_MAX; i++) {
        beam_t *beam = &client_beams[i];
        if (beam->entity == entity) {
            beam->entity = entity;
            beam->model = model;
            beam->end_time = static_cast<float>(client_state.time + 0.2);
            vector_copy(start, beam->start);
            vector_copy(end, beam->end);
            return;
        }
    }

    // find a free beam
    for (int32_t i = 0; i < BEAMS_MAX; i++) {
        beam_t *beam = &client_beams[i];
        if (!beam->model || static_cast<double>(beam->end_time) < client_state.time) {
            beam->entity = entity;
            beam->model = model;
            beam->end_time = static_cast<float>(client_state.time + 0.2);
            vector_copy(start, beam->start);
            vector_copy(end, beam->end);
            return;
        }
    }
    console_printf("beam list overflow!\n");
}

static void client_position_read(float *position) {
    assert_true(position != nullptr);
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    position[0] = message_coordinate_read();
    position[1] = message_coordinate_read();
    position[2] = message_coordinate_read();
}

// Plays the sound of a spike hitting a wall: mostly a tink, sometimes a ricochet.
static void client_spike_sound_play(float *position) {
    assert_true(position != nullptr);
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    if (random_integer() % 5) {
        sound_start(-1, 0, client_sound_effect_tink_1, position, 1, 1);
    } else {
        int32_t random_value = random_integer() & 3;
        if (random_value == 1) {
            sound_start(-1, 0, client_sound_effect_ricochet_1, position, 1, 1);
        } else if (random_value == 2) {
            sound_start(-1, 0, client_sound_effect_ricochet_2, position, 1, 1);
        } else {
            sound_start(-1, 0, client_sound_effect_ricochet_3, position, 1, 1);
        }
    }
}

// Lights up the explosion for half a second.
static void client_explosion_light_add(const float *position) {
    assert_true(position != nullptr);
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    dynamic_light_t *light = client_dynamic_light_allocate(0);
    vector_copy(position, light->origin);
    light->radius = 350;
    light->die = static_cast<float>(client_state.time + 0.5);
    light->decay = 300;
}

// Parses the temporary entities of things hitting a wall. Returns false for any other type.
[[nodiscard]] static bool client_temporary_entity_impact_parse(int32_t type) {
    assert_true(type >= 0);
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    vector_3_t position;
    switch (type) {
        case TEMPORARY_ENTITY_WIZARD_SPIKE: // spike hitting wall
            client_position_read(position);
            render_particle_effect_run(position, vector_3_origin, 20, 30);
            sound_start(-1, 0, client_sound_effect_wizard_hit, position, 1, 1);
            break;

        case TEMPORARY_ENTITY_KNIGHT_SPIKE: // spike hitting wall
            client_position_read(position);
            render_particle_effect_run(position, vector_3_origin, 226, 20);
            sound_start(-1, 0, client_sound_effect_knight_hit, position, 1, 1);
            break;

        case TEMPORARY_ENTITY_SPIKE: // spike hitting wall
            client_position_read(position);
            render_particle_effect_run(position, vector_3_origin, 0, 10);
            client_spike_sound_play(position);
            break;
        case TEMPORARY_ENTITY_SUPER_SPIKE: // super spike hitting wall
            client_position_read(position);
            render_particle_effect_run(position, vector_3_origin, 0, 20);

            client_spike_sound_play(position);
            break;

        case TEMPORARY_ENTITY_GUNSHOT: // bullet hitting wall
            client_position_read(position);
            render_particle_effect_run(position, vector_3_origin, 0, 20);
            break;
        default:
            return false;
    }
    return true;
}

// Parses the lightning and grappling hook beams. Returns false for any other type.
[[nodiscard]] static bool client_temporary_entity_beam_parse(int32_t type) {
    assert_true(type >= 0);
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    switch (type) {
        case TEMPORARY_ENTITY_LIGHTNING_1: // lightning bolts
            client_beam_parse(model_for_name("progs/bolt.mdl", true));
            break;

        case TEMPORARY_ENTITY_LIGHTNING_2: // lightning bolts
            client_beam_parse(model_for_name("progs/bolt2.mdl", true));
            break;

        case TEMPORARY_ENTITY_LIGHTNING_3: // lightning bolts
            client_beam_parse(model_for_name("progs/bolt3.mdl", true));
            break;

            // PGM 01/21/97
        case TEMPORARY_ENTITY_BEAM: // grappling hook beam
            client_beam_parse(model_for_name("progs/beam.mdl", true));
            break;
            // PGM 01/21/97
        default:
            return false;
    }
    return true;
}

/*
=================
client_temporary_entity_parse
=================
*/
void client_temporary_entity_parse(void) {
    assert_true(__builtin_isfinite(client_state.time) != 0);
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);

    vector_3_t position;

    int32_t type = message_byte_read();
    if (client_temporary_entity_impact_parse(type) || client_temporary_entity_beam_parse(type)) {
        return;
    }
    switch (type) {
        case TEMPORARY_ENTITY_EXPLOSION: // rocket explosion
            client_position_read(position);
            render_particle_explosion(position);
            client_explosion_light_add(position);
            sound_start(-1, 0, client_sound_effect_rocket_explosion_3, position, 1, 1);
            break;

        case TEMPORARY_ENTITY_TAR_EXPLOSION: // tarbaby explosion
            client_position_read(position);
            render_blob_explosion(position);

            sound_start(-1, 0, client_sound_effect_rocket_explosion_3, position, 1, 1);
            break;

        case TEMPORARY_ENTITY_LAVA_SPLASH:
            client_position_read(position);
            render_lava_splash(position);
            break;

        case TEMPORARY_ENTITY_TELEPORT:
            client_position_read(position);
            render_teleport_splash(position);
            break;

        case TEMPORARY_ENTITY_EXPLOSION_2: { // color mapped explosion
            client_position_read(position);
            int32_t color_start = message_byte_read();
            int32_t color_length = message_byte_read();
            render_particle_explosion_2(position, color_start, color_length);
            client_explosion_light_add(position);
            sound_start(-1, 0, client_sound_effect_rocket_explosion_3, position, 1, 1);
            break;
        }

        default:
            system_error("CL_ParseTEnt: bad type");
    }
}

/*
=================
client_temporary_entity_new
=================
*/
[[nodiscard]] static client_entity_t *client_temporary_entity_new(void) {
    client_entity_t *entity;

    if (client_visible_edicts_count == VISIBLE_EDICTS_MAX) {
        return NULL;
    }
    if (temporary_entities_count == TEMPORARY_ENTITIES_MAX) {
        return NULL;
    }
    assert_true(temporary_entities_count >= 0);
    assert_true(temporary_entities_count < array_count(client_temporary_entities));
    entity = &client_temporary_entities[temporary_entities_count];
    // the returned destination is already known
    (void)memset(entity, 0, sizeof(*entity));
    temporary_entities_count++;
    client_visible_edicts[client_visible_edicts_count] = entity;
    client_visible_edicts_count++;

    entity->color_map = video.color_map;
    return entity;
}

static void client_beam_angles(const float *distance, float *yaw, float *pitch) {
    assert_true(distance != nullptr);
    assert_true(yaw != nullptr && pitch != nullptr);
    if (float_is_exactly(distance[1], 0) && float_is_exactly(distance[0], 0)) {
        *yaw = 0;
        if (distance[2] > 0) {
            *pitch = 90;
        } else {
            *pitch = 270;
        }
    } else {
        *yaw = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(distance[1]), static_cast<double>(distance[0])) * 180 / M_PI
        ));
        if (*yaw < 0) {
            *yaw += 360;
        }

        float forward = static_cast<float>(
            sqrt(static_cast<double>(distance[0] * distance[0] + distance[1] * distance[1]))
        );
        *pitch = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(distance[2]), static_cast<double>(forward)) * 180 / M_PI
        ));
        if (*pitch < 0) {
            *pitch += 360;
        }
    }
}

/*
=================
client_temporary_entities_update
=================
*/
void client_temporary_entities_update(void) {
    temporary_entities_count = 0;

    // update lightning
    beam_t *beam = client_beams;
    for (int32_t i = 0; i < BEAMS_MAX; i++, beam++) {
        if (!beam->model || static_cast<double>(beam->end_time) < client_state.time) {
            continue;
        }

        // if coming from the player, update the start position
        if (beam->entity == client_state.view_entity) {
            assert_true(client_state.view_entity >= 0);
            assert_true(client_state.view_entity < array_count(client_entities));
            vector_copy(client_entities[client_state.view_entity].origin, beam->start);
        }

        // calculate pitch and yaw
        vector_3_t distance;
        vector_subtract(beam->end, beam->start, distance);
        float yaw;
        float pitch;
        client_beam_angles(distance, &yaw, &pitch);

        // add new entities for the lightning
        vector_3_t origin_2;
        vector_copy(beam->start, origin_2);
        float delta_vector = vector_normalize(distance);
        // one segment per temporary entity, and there are TEMPORARY_ENTITIES_MAX of them
        for (int32_t segment = 0; segment < TEMPORARY_ENTITIES_MAX && delta_vector > 0; segment++) {
            client_entity_t *entity = client_temporary_entity_new();
            if (!entity) {
                return;
            }
            vector_copy(origin_2, entity->origin);
            entity->model = beam->model;
            entity->angles[0] = pitch;
            entity->angles[1] = yaw;
            entity->angles[2] = static_cast<float>(random_integer() % 360);

            for (int32_t axis = 0; axis < 3; axis++) {
                origin_2[axis] += distance[axis] * 30;
            }
            delta_vector -= 30;
        }
        if (delta_vector > 0) {
            return; // out of temporary entities
        }
    }
}
