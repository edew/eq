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
#include "loop_bound.h"

constexpr int32_t BEAMS_MAX = 8;

typedef struct {
    int32_t entity;
    struct model_t *model;
    float end_time;
    vector_3_t start, end;
} beam_t;

static beam_t client_beams[BEAMS_MAX];

constexpr int32_t EXPLOSIONS_MAX = 8;

typedef struct {
    vector_3_t origin;
    float start;
    model_t *model;
} explosion_t;

static explosion_t client_explosions[EXPLOSIONS_MAX];

static sound_effect_t *client_sound_effect_wizard_hit;
static sound_effect_t *client_sound_effect_knight_hit;
static sound_effect_t *client_sound_effect_tink_1;
static sound_effect_t *client_sound_effect_ricochet_1;
static sound_effect_t *client_sound_effect_ricochet_2;
static sound_effect_t *client_sound_effect_ricochet_3;
static sound_effect_t *client_sound_effect_rocket_explosion_3;

/*
=================
client_temporary_entities_initialize
=================
*/
void client_temporary_entities_initialize(void) {
    assert_true(!host_initialized);
    assert_true(client_sound_effect_wizard_hit == nullptr);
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
client_temporary_entities_clear
=================
*/
void client_temporary_entities_clear(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    memory_set(&client_beams, 0, sizeof(client_beams));
    memory_set(&client_explosions, 0, sizeof(client_explosions));
}

/*
=================
client_explosion_allocate
=================
*/
[[nodiscard]] static explosion_t *client_explosion_allocate(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    int32_t i;

    for (i = 0; i < EXPLOSIONS_MAX; i++) {
        if (!client_explosions[i].model) {
            return &client_explosions[i];
        }
    }
    // find the oldest explosion
    float time = static_cast<float>(client_state.time);
    int32_t index = 0;

    for (i = 0; i < EXPLOSIONS_MAX; i++) {
        if (client_explosions[i].start < time) {
            time = client_explosions[i].start;
            index = i;
        }
    }
    assert_true(index >= 0 && index < EXPLOSIONS_MAX);
    return &client_explosions[index];
}

/*
=================
client_beam_parse
=================
*/
static void client_beam_parse(model_t *model) {
    assert_true(model != nullptr);
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );

    int32_t entity = message_short_read();

    vector_3_t start;
    start[0] = message_coordinate_read();
    start[1] = message_coordinate_read();
    start[2] = message_coordinate_read();

    vector_3_t end;
    end[0] = message_coordinate_read();
    end[1] = message_coordinate_read();
    end[2] = message_coordinate_read();

    // override any beam with the same entity
    beam_t *second;
    int32_t i;
    for (i = 0, second = client_beams; i < BEAMS_MAX; i++, second++) {
        if (second->entity == entity) {
            second->entity = entity;
            second->model = model;
            second->end_time = static_cast<float>(client_state.time + 0.2);
            vector_copy(start, second->start);
            vector_copy(end, second->end);
            return;
        }
    }

    // find a free beam
    for (i = 0, second = client_beams; i < BEAMS_MAX; i++, second++) {
        if (!second->model || static_cast<double>(second->end_time) < client_state.time) {
            second->entity = entity;
            second->model = model;
            second->end_time = static_cast<float>(client_state.time + 0.2);
            vector_copy(start, second->start);
            vector_copy(end, second->end);
            return;
        }
    }
    console_printf("beam list overflow!\n");
}

/*
=================
client_temporary_entity_parse
=================
*/
static void client_position_read(vector_3_t position) {
    assert_true(position != nullptr);
    assert_true(message_read_position <= network_message.size_current);
    position[0] = message_coordinate_read();
    position[1] = message_coordinate_read();
    position[2] = message_coordinate_read();
}

// A spike hitting a wall: a tink most of the time, otherwise a random ricochet.
static void client_spike_sound_start(vector_3_t position) {
    assert_true(position != nullptr);
    assert_true(message_read_position <= network_message.size_current);
    if (random_next() % 5) {
        sound_start(-1, 0, client_sound_effect_tink_1, position, 1, 1);
    } else {
        const int32_t random_value = random_next() & 3;
        if (random_value == 1) {
            sound_start(-1, 0, client_sound_effect_ricochet_1, position, 1, 1);
        } else if (random_value == 2) {
            sound_start(-1, 0, client_sound_effect_ricochet_2, position, 1, 1);
        } else {
            sound_start(-1, 0, client_sound_effect_ricochet_3, position, 1, 1);
        }
    }
}

// Rocket explosion: particles, a dynamic light, a sound and a sprite.
static void client_explosion_parse(void) {
    assert_true(message_read_position <= network_message.size_current);
    assert_true(client_visible_edicts_count <= VISIBLE_EDICTS_MAX);
    vector_3_t position;
    client_position_read(position);
    render_particle_explosion(position);

    // light
    dynamic_light_t *dynamic_light = client_dynamic_light_allocate(0);
    assert_true(dynamic_light != nullptr);
    vector_copy(position, dynamic_light->origin);
    dynamic_light->radius = 350;
    dynamic_light->die = static_cast<float>(client_state.time + 0.5);
    dynamic_light->decay = 300;
    dynamic_light->color[0] = static_cast<float>(0.2);
    dynamic_light->color[1] = static_cast<float>(0.1);
    dynamic_light->color[2] = static_cast<float>(0.05);
    dynamic_light->color[3] = static_cast<float>(0.7);

    // sound
    sound_start(-1, 0, client_sound_effect_rocket_explosion_3, position, 1, 1);

    // sprite
    explosion_t *explosion = client_explosion_allocate();
    assert_true(explosion != nullptr);
    vector_copy(position, explosion->origin);
    explosion->start = static_cast<float>(client_state.time);
    explosion->model = model_for_name("progs/s_explod.spr", true);
}

// Particle effects that carry a position (and sometimes a count byte first).
// Returns false when the type is not one of them.
[[nodiscard]] static bool client_particle_effect_parse(int32_t type) {
    assert_true(type >= 0);
    assert_true(message_read_position <= network_message.size_current);
    vector_3_t position;
    int32_t count;
    switch (type) {
        case TEMPORARY_ENTITY_WIZARD_SPIKE: // spike hitting wall
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 20, 30);
            sound_start(-1, 0, client_sound_effect_wizard_hit, position, 1, 1);
            return true;

        case TEMPORARY_ENTITY_KNIGHT_SPIKE: // spike hitting wall
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 226, 20);
            sound_start(-1, 0, client_sound_effect_knight_hit, position, 1, 1);
            return true;

        case TEMPORARY_ENTITY_SPIKE: // spike hitting wall
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 0, 10);
            client_spike_sound_start(position);
            return true;

        case TEMPORARY_ENTITY_SUPER_SPIKE: // super spike hitting wall
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 0, 20);
            client_spike_sound_start(position);
            return true;

        case TEMPORARY_ENTITY_GUNSHOT: // bullet hitting wall
            count = message_byte_read();
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 0, 20 * count);
            return true;

        case TEMPORARY_ENTITY_BLOOD: // bullets hitting body
            count = message_byte_read();
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 73, 20 * count);
            return true;

        case TEMPORARY_ENTITY_LIGHTNING_BLOOD: // lightning hitting body
            client_position_read(position);
            // NOLINTNEXTLINE(readability-suspicious-call-argument): the effect's origin and a zero direction, in that order
            render_particle_effect_run(position, vector_3_origin, 225, 50);
            return true;

        default:
            return false;
    }
}

void client_temporary_entity_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(network_message.size_current <= network_message.size_max);
    vector_3_t position;

    const int32_t type = message_byte_read();
    if (client_particle_effect_parse(type)) {
        return;
    }
    switch (type) {
        case TEMPORARY_ENTITY_EXPLOSION: // rocket explosion
            client_explosion_parse();
            break;

        case TEMPORARY_ENTITY_TAR_EXPLOSION: // tarbaby explosion
            client_position_read(position);
            render_blob_explosion(position);

            sound_start(-1, 0, client_sound_effect_rocket_explosion_3, position, 1, 1);
            break;

        case TEMPORARY_ENTITY_LIGHTNING_1: // lightning bolts
            client_beam_parse(model_for_name("progs/bolt.mdl", true));
            break;

        case TEMPORARY_ENTITY_LIGHTNING_2: // lightning bolts
            client_beam_parse(model_for_name("progs/bolt2.mdl", true));
            break;

        case TEMPORARY_ENTITY_LIGHTNING_3: // lightning bolts
            client_beam_parse(model_for_name("progs/bolt3.mdl", true));
            break;

        case TEMPORARY_ENTITY_LAVA_SPLASH:
            client_position_read(position);
            render_lava_splash(position);
            break;

        case TEMPORARY_ENTITY_TELEPORT:
            client_position_read(position);
            render_teleport_splash(position);
            break;

        default:
            system_error("CL_ParseTEnt: bad type");
    }
}

/*
=================
client_temporary_entity_new
=================
*/
client_entity_t *client_temporary_entity_new(void) {
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    assert_true(client_visible_edicts != nullptr);

    if (client_visible_edicts_count == VISIBLE_EDICTS_MAX) {
        return NULL;
    }
    client_entity_t *entity = &client_visible_edicts[client_visible_edicts_count];
    client_visible_edicts_count++;
    entity->key_number = 0;

    memory_set(entity, 0, sizeof(*entity));

    entity->color_map = video.color_map;
    return entity;
}

/*
=================
client_beams_update
=================
*/
// Pitch and yaw (degrees) of the vector from a beam's start to its end.
static void client_beam_angles_get(const vector_3_t distance, float *pitch, float *yaw) {
    assert_true(pitch != nullptr);
    assert_true(yaw != nullptr);
    if (float_is_exactly(distance[1], 0) && float_is_exactly(distance[0], 0)) {
        *yaw = 0;
        if (distance[2] > 0) {
            *pitch = 90;
        } else {
            *pitch = 270;
        }
        return;
    }
    *yaw = static_cast<float>(static_cast<int32_t>(
        atan2(static_cast<double>(distance[1]), static_cast<double>(distance[0])) * 180 / M_PI
    ));
    if (*yaw < 0) {
        *yaw += 360;
    }

    const float forward = static_cast<float>(
        sqrt(static_cast<double>(distance[0] * distance[0] + distance[1] * distance[1]))
    );
    *pitch = static_cast<float>(static_cast<int32_t>(
        atan2(static_cast<double>(distance[2]), static_cast<double>(forward)) * 180 / M_PI
    ));
    if (*pitch < 0) {
        *pitch += 360;
    }
}

// Adds the chain of temporary entities that draws one beam.  Returns false
// when the visible entity list filled up, true otherwise; *added reports
// whether at least one entity was made.
[[nodiscard]] static bool client_beam_entities_add(const beam_t *beam, bool *added) {
    assert_true(beam != nullptr);
    assert_true(added != nullptr);
    vector_3_t distance;
    vector_subtract(beam->end, beam->start, distance);

    float yaw;
    float pitch;
    client_beam_angles_get(distance, &pitch, &yaw);

    // add new entities for the lightning
    vector_3_t origin;
    vector_copy(beam->start, origin);
    float delta = vector_normalize(distance);
    assert_true(delta >= 0.0F);
    *added = false;
    for (int32_t iteration = 0; loop_iteration_check(delta > 0, iteration, VISIBLE_EDICTS_MAX);
         iteration++) {
        client_entity_t *entity = client_temporary_entity_new();
        if (!entity) {
            return false;
        }
        vector_copy(origin, entity->origin);
        entity->model = beam->model;
        entity->angles[0] = pitch;
        entity->angles[1] = yaw;
        entity->angles[2] = static_cast<float>(random_next() % 360);

        for (int32_t axis = 0; axis < 3; axis++) {
            origin[axis] += distance[axis] * 30;
        }
        *added = true;
        delta -= 30;
    }
    return true;
}

static void client_beams_update(void) {
    assert_true(client_visible_edicts != nullptr);
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    // update lightning
    beam_t *second = client_beams;
    for (int32_t i = 0; i < BEAMS_MAX; i++, second++) {
        if (!second->model || static_cast<double>(second->end_time) < client_state.time) {
            continue;
        }

        // if coming from the player, update the start position
        if (second->entity == client_state.player_number + 1) // entity 0 is the world
        {
            vector_copy(client_state.simulated_origin, second->start);
            //			b->start[2] -= 22;	// adjust for view height
        }

        bool added;
        if (!client_beam_entities_add(second, &added)) {
            return;
        }
        if (added) {
            // The original reused the beam counter for the axis loop, which
            // left it at 3 after every beam that made entities.  The goldens
            // depend on the resulting beam skipping, so it is kept.
            i = 3;
        }
    }
}

/*
=================
client_explosions_update
=================
*/
static void client_explosions_update(void) {
    assert_true(client_visible_edicts != nullptr);
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    int32_t i;
    int32_t flags;
    explosion_t *explosion;

    for (i = 0, explosion = client_explosions; i < EXPLOSIONS_MAX; i++, explosion++) {
        if (!explosion->model) {
            continue;
        }
        flags =
            static_cast<int32_t>(10 * (client_state.time - static_cast<double>(explosion->start)));
        assert_true(explosion->model->frames_count >= 0);
        if (flags >= explosion->model->frames_count) {
            explosion->model = NULL;
            continue;
        }

        client_entity_t *entity = client_temporary_entity_new();
        if (!entity) {
            return;
        }
        vector_copy(explosion->origin, entity->origin);
        entity->model = explosion->model;
        entity->frame = flags;
    }
}

/*
=================
client_temporary_entities_update
=================
*/
void client_temporary_entities_update(void) {
    assert_true(client_visible_edicts != nullptr);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    client_beams_update();
    client_explosions_update();
}
