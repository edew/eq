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

#include "quake_definitions.h"
#include "render_local.h"

// default max # of particles at one time
constexpr int32_t PARTICLES_MAX = 2048;
// no fewer than this no matter what is on the command line
constexpr int32_t ABSOLUTE_PARTICLES_MIN = 512;

static int32_t ramp_1[8] = {0x6f, 0x6d, 0x6b, 0x69, 0x67, 0x65, 0x63, 0x61};
static int32_t ramp_2[8] = {0x6f, 0x6e, 0x6d, 0x6c, 0x6b, 0x6a, 0x68, 0x66};
static int32_t ramp_3[8] = {0x6d, 0x6b, 6, 5, 4, 3};

static particle_t *active_particles, *free_particles;

static particle_t *particles;
static int32_t render_particles_count;

/*
===============
render_particles_initialize
===============
*/
void render_particles_initialize(void) {
    int32_t i;

    i = argument_find("-particles");

    if (i) {
        assert_true((i + 1) >= 0);
        assert_true((i + 1) < array_count(command_line_argument_values));
        render_particles_count = (string_to_integer(command_line_argument_values[i + 1]));
        if (render_particles_count < ABSOLUTE_PARTICLES_MIN) {
            render_particles_count = ABSOLUTE_PARTICLES_MIN;
        }
    } else {
        render_particles_count = PARTICLES_MAX;
    }

    particles = static_cast<particle_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(render_particles_count) * sizeof(particle_t)),
        "particles"
    ));
}

/*
===============
render_entity_particles
===============
*/

static vector_3_t angular_velocities[VERTEX_NORMALS_COUNT];
static float beam_length = 16;

void render_entity_particles(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(render_particles_count > 0);
    assert_true(client_state.time >= 0);

    int32_t i;
    particle_t *particle;
    float angle;
    float pitch_sine;
    float yaw_sine;
    float pitch_cosine;
    float center_y;
    vector_3_t forward;
    float distance = 64;

    if (!static_cast<bool>(angular_velocities[0][0])) {
        for (i = 0; i < VERTEX_NORMALS_COUNT * 3; i++) {
            angular_velocities[0][i] =
                static_cast<vector_component_t>((random_integer() & 255) * 0.01);
        }
    }

    for (i = 0; i < VERTEX_NORMALS_COUNT; i++) {
        angle =
            static_cast<float>(client_state.time * static_cast<double>(angular_velocities[i][0]));
        yaw_sine = static_cast<float>(sin(static_cast<double>(angle)));
        center_y = static_cast<float>(cos(static_cast<double>(angle)));
        angle =
            static_cast<float>(client_state.time * static_cast<double>(angular_velocities[i][1]));
        pitch_sine = static_cast<float>(sin(static_cast<double>(angle)));
        pitch_cosine = static_cast<float>(cos(static_cast<double>(angle)));
        angle =
            static_cast<float>(client_state.time * static_cast<double>(angular_velocities[i][2]));
        (void)sin(static_cast<double>(angle));
        (void)cos(static_cast<double>(angle));

        forward[0] = pitch_cosine * center_y;
        forward[1] = pitch_cosine * yaw_sine;
        forward[2] = -pitch_sine;

        if (!free_particles) {
            return;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        particle->die = static_cast<float>(client_state.time + 0.01);
        particle->color = 0x6f;
        particle->type = PARTICLE_TYPE_EXPLODE;

        particle->origin[0] = entity->origin[0] + render_alias_vertex_normals[i][0] * distance +
                              forward[0] * beam_length;
        particle->origin[1] = entity->origin[1] + render_alias_vertex_normals[i][1] * distance +
                              forward[1] * beam_length;
        particle->origin[2] = entity->origin[2] + render_alias_vertex_normals[i][2] * distance +
                              forward[2] * beam_length;
    }
}

/*
===============
render_particles_clear
===============
*/
void render_particles_clear(void) {
    assert_true(particles != nullptr);
    assert_true(render_particles_count > 0);
    int32_t i;

    free_particles = &particles[0];
    active_particles = NULL;

    assert_true(render_particles_count <= PARTICLES_MAX);
    for (i = 0; i < render_particles_count; i++) {
        particles[i].next = &particles[i + 1];
    }
    particles[render_particles_count - 1].next = NULL;
}

void render_point_file_read_command(void) {
    assert_true(render_particles_count > 0);
    assert_true(free_particles != nullptr || active_particles != nullptr);
    FILE *file;
    vector_3_t origin_2;
    int32_t result;
    int32_t character;
    particle_t *particle;
    char name[OPERATING_SYSTEM_PATH_MAX];

    // text longer than the buffer is cut
    (void)snprintf(name, sizeof(name), "maps/%s.pts", server.name);

    file = file_open_stdio(name);
    if (!file) {
        console_printf("couldn't open %s\n", name);
        return;
    }

    console_printf("Reading %s...\n", name);
    character = 0;
    // a point takes a free particle, and there are render_particles_count of them
    for (int32_t point = 0; loop_iteration_check(true, point, PARTICLES_MAX + 1); point++) {
        assert_true(point < render_particles_count + 1);
        // The result is checked; this reads a text format whose fields the caller validates.
        // NOLINTNEXTLINE(cert-err34-c)
        result = fscanf(file, "%f %f %f\n", &origin_2[0], &origin_2[1], &origin_2[2]);
        if (result != 3) {
            break;
        }
        character++;

        if (!free_particles) {
            console_printf("Not enough free particles\n");
            break;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        particle->die = 99999;
        particle->color = static_cast<float>((-character) & 15);
        particle->type = PARTICLE_TYPE_STATIC;
        vector_copy(vector_3_origin, particle->velocity);
        vector_copy(origin_2, particle->origin);
    }

    // closing a file that was only read cannot lose data
    (void)fclose(file);
    console_printf("%i points read\n", character);
}

/*
===============
render_particle_effect_parse

Parse an effect out of the server message
===============
*/
void render_particle_effect_parse(void) {
    assert_true(render_particles_count > 0);
    assert_true(client_state.time >= 0);
    vector_3_t origin_2;
    vector_3_t direction;
    int32_t i;
    int32_t count;
    int32_t message_count;
    int32_t color;

    for (i = 0; i < 3; i++) {
        origin_2[i] = message_coordinate_read();
    }
    for (i = 0; i < 3; i++) {
        direction[i] = static_cast<vector_component_t>(message_char_read() * (1.0 / 16));
    }
    message_count = message_byte_read();
    color = message_byte_read();

    if (message_count == 255) {
        count = 1024;
    } else {
        count = message_count;
    }

    render_particle_effect_run(origin_2, direction, color, count);
}

/*
===============
render_particle_explosion

===============
*/
void render_particle_explosion(const vector_3_t origin_2) {
    assert_true(origin_2 != nullptr);
    assert_true(render_particles_count > 0);
    assert_true(client_state.time >= 0);

    int32_t i;
    int32_t j;
    particle_t *particle;

    for (i = 0; i < 1024; i++) {
        if (!free_particles) {
            return;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        particle->die = static_cast<float>(client_state.time + 5);
        particle->color = static_cast<float>(ramp_1[0]);
        particle->ramp = static_cast<float>(random_integer() & 3);
        if (i & 1) {
            particle->type = PARTICLE_TYPE_EXPLODE;
            for (j = 0; j < 3; j++) {
                particle->origin[j] =
                    origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
            }
        } else {
            particle->type = PARTICLE_TYPE_EXPLODE_2;
            for (j = 0; j < 3; j++) {
                particle->origin[j] =
                    origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
            }
        }
    }
}

/*
===============
render_particle_explosion_2

===============
*/
void render_particle_explosion_2(
    const vector_3_t origin_2, int32_t color_start, int32_t color_length
) {
    assert_true(origin_2 != nullptr);
    assert_true(color_length >= 0);

    int32_t i;
    int32_t j;
    particle_t *particle;
    int32_t color_cycle = 0;

    for (i = 0; i < 512; i++) {
        if (!free_particles) {
            return;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        particle->die = static_cast<float>(client_state.time + 0.3);
        particle->color = static_cast<float>(color_start + (color_cycle % color_length));
        color_cycle++;

        particle->type = PARTICLE_TYPE_BLOB;
        for (j = 0; j < 3; j++) {
            particle->origin[j] = origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
            particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
        }
    }
}

/*
===============
render_blob_explosion

===============
*/
void render_blob_explosion(const vector_3_t origin_2) {
    assert_true(origin_2 != nullptr);
    assert_true(render_particles_count > 0);
    assert_true(client_state.time >= 0);

    int32_t i;
    int32_t j;
    particle_t *particle;

    for (i = 0; i < 1024; i++) {
        if (!free_particles) {
            return;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        particle->die = static_cast<float>(client_state.time + 1 + (random_integer() & 8) * 0.05);

        if (i & 1) {
            particle->type = PARTICLE_TYPE_BLOB;
            particle->color = static_cast<float>(66 + random_integer() % 6);
            for (j = 0; j < 3; j++) {
                particle->origin[j] =
                    origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
            }
        } else {
            particle->type = PARTICLE_TYPE_BLOB_2;
            particle->color = static_cast<float>(150 + random_integer() % 6);
            for (j = 0; j < 3; j++) {
                particle->origin[j] =
                    origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
            }
        }
    }
}

/*
===============
render_particle_effect_run

===============
*/
void render_particle_effect_run(
    const vector_3_t origin_2, const vector_3_t direction, int32_t color, int32_t count
) {
    assert_true(origin_2 != nullptr);
    assert_true(direction != nullptr);
    assert_true(count >= 0);

    int32_t i;
    int32_t j;
    particle_t *particle;

    for (i = 0; i < count; i++) {
        if (!free_particles) {
            return;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        if (count == 1024) { // rocket explosion
            particle->die = static_cast<float>(client_state.time + 5);
            particle->color = static_cast<float>(ramp_1[0]);
            particle->ramp = static_cast<float>(random_integer() & 3);
            if (i & 1) {
                particle->type = PARTICLE_TYPE_EXPLODE;
                for (j = 0; j < 3; j++) {
                    particle->origin[j] =
                        origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
                    particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
                }
            } else {
                particle->type = PARTICLE_TYPE_EXPLODE_2;
                for (j = 0; j < 3; j++) {
                    particle->origin[j] =
                        origin_2[j] + static_cast<float>(((random_integer() % 32) - 16));
                    particle->velocity[j] = static_cast<float>((random_integer() % 512) - 256);
                }
            }
        } else {
            particle->die = static_cast<float>(client_state.time + 0.1 * (random_integer() % 5));
            particle->color = static_cast<float>((color & ~7) + (random_integer() & 7));
            particle->type = PARTICLE_TYPE_SLOW_GRAVITY;
            for (j = 0; j < 3; j++) {
                particle->origin[j] =
                    origin_2[j] + static_cast<float>(((random_integer() & 15) - 8));
                particle->velocity[j] = direction[j] * 15; // + (random_integer()%300)-150;
            }
        }
    }
}

/*
===============
render_lava_splash

===============
*/
void render_lava_splash(const vector_3_t origin_2) {
    assert_true(origin_2 != nullptr);
    assert_true(render_particles_count > 0);
    assert_true(client_state.time >= 0);

    int32_t i;
    int32_t j;
    int32_t k;
    particle_t *particle;
    float velocity_2;
    vector_3_t direction;

    for (i = -16; i < 16; i++) {
        for (j = -16; j < 16; j++) {
            for (k = 0; k < 1; k++) {
                if (!free_particles) {
                    return;
                }
                particle = free_particles;
                free_particles = particle->next;
                particle->next = active_particles;
                active_particles = particle;

                particle->die =
                    static_cast<float>(client_state.time + 2 + (random_integer() & 31) * 0.02);
                particle->color = static_cast<float>(224 + (random_integer() & 7));
                particle->type = PARTICLE_TYPE_SLOW_GRAVITY;

                direction[0] = static_cast<vector_component_t>(j * 8 + (random_integer() & 7));
                direction[1] = static_cast<vector_component_t>(i * 8 + (random_integer() & 7));
                direction[2] = 256;

                particle->origin[0] = origin_2[0] + direction[0];
                particle->origin[1] = origin_2[1] + direction[1];
                particle->origin[2] = origin_2[2] + static_cast<float>((random_integer() & 63));

                // only the direction is needed, not the length
                (void)vector_normalize(direction);
                velocity_2 = static_cast<float>(50 + (random_integer() & 63));
                vector_scale(direction, velocity_2, particle->velocity);
            }
        }
    }
}

/*
===============
render_teleport_splash

===============
*/
void render_teleport_splash(const vector_3_t origin_2) {
    assert_true(origin_2 != nullptr);
    assert_true(render_particles_count > 0);
    assert_true(client_state.time >= 0);

    int32_t i;
    int32_t j;
    int32_t k;
    particle_t *particle;
    float velocity_2;
    vector_3_t direction;

    for (i = -16; i < 16; i += 4) {
        for (j = -16; j < 16; j += 4) {
            for (k = -24; k < 32; k += 4) {
                if (!free_particles) {
                    return;
                }
                particle = free_particles;
                free_particles = particle->next;
                particle->next = active_particles;
                active_particles = particle;

                particle->die =
                    static_cast<float>(client_state.time + 0.2 + (random_integer() & 7) * 0.02);
                particle->color = static_cast<float>(7 + (random_integer() & 7));
                particle->type = PARTICLE_TYPE_SLOW_GRAVITY;

                direction[0] = static_cast<vector_component_t>(j * 8);
                direction[1] = static_cast<vector_component_t>(i * 8);
                direction[2] = static_cast<vector_component_t>(k * 8);

                particle->origin[0] = origin_2[0] + static_cast<vector_component_t>(i) +
                                      static_cast<float>((random_integer() & 3));
                particle->origin[1] = origin_2[1] + static_cast<vector_component_t>(j) +
                                      static_cast<float>((random_integer() & 3));
                particle->origin[2] = origin_2[2] + static_cast<vector_component_t>(k) +
                                      static_cast<float>((random_integer() & 3));

                // only the direction is needed, not the length
                (void)vector_normalize(direction);
                velocity_2 = static_cast<float>(50 + (random_integer() & 63));
                vector_scale(direction, velocity_2, particle->velocity);
            }
        }
    }
}

// Puts a particle at a random spot within three units of the trail point.
static void render_particle_origin_scatter(particle_t *particle, const float *start) {
    assert_true(particle != nullptr);
    assert_true(start != nullptr);
    for (int32_t j = 0; j < 3; j++) {
        particle->origin[j] = start[j] + static_cast<float>(((random_integer() % 6) - 3));
    }
}

static void render_tracer_particle_initialize(
    particle_t *particle, int32_t type, const float *start, const float *vector
) {
    assert_true(particle != nullptr);
    assert_true(type == 3 || type == 5);
    assert_true(start != nullptr && vector != nullptr);
    static int32_t tracer_count;
    particle->die = static_cast<float>(client_state.time + 0.5);
    particle->type = PARTICLE_TYPE_STATIC;
    if (type == 3) {
        particle->color = static_cast<float>(52 + ((tracer_count & 4) << 1));
    } else {
        particle->color = static_cast<float>(230 + ((tracer_count & 4) << 1));
    }

    tracer_count++;

    vector_copy(start, particle->origin);
    if (tracer_count & 1) {
        particle->velocity[0] = 30 * vector[1];
        particle->velocity[1] = 30 * -vector[0];
    } else {
        particle->velocity[0] = 30 * -vector[1];
        particle->velocity[1] = 30 * vector[0];
    }
}

// Gives a new trail particle the look of the trail type.
static void render_trail_particle_initialize(
    particle_t *particle, int32_t type, const float *start, const float *vector, float *length
) {
    assert_true(particle != nullptr);
    assert_true(start != nullptr && vector != nullptr && length != nullptr);
    switch (type) {
        case 0: // rocket trail
            particle->ramp = static_cast<float>((random_integer() & 3));
            particle->color = static_cast<float>(ramp_3[static_cast<int32_t>(particle->ramp)]);
            particle->type = PARTICLE_TYPE_FIRE;
            render_particle_origin_scatter(particle, start);
            break;

        case 1: // smoke smoke
            particle->ramp = static_cast<float>((random_integer() & 3) + 2);
            particle->color = static_cast<float>(ramp_3[static_cast<int32_t>(particle->ramp)]);
            particle->type = PARTICLE_TYPE_FIRE;
            render_particle_origin_scatter(particle, start);
            break;

        case 2: // blood
            particle->type = PARTICLE_TYPE_GRAVITY;
            particle->color = static_cast<float>(67 + (random_integer() & 3));
            render_particle_origin_scatter(particle, start);
            break;

        case 3:
        case 5: // tracer
            render_tracer_particle_initialize(particle, type, start, vector);
            break;

        case 4: // slight blood
            particle->type = PARTICLE_TYPE_GRAVITY;
            particle->color = static_cast<float>(67 + (random_integer() & 3));
            render_particle_origin_scatter(particle, start);
            *length -= 3;
            break;

        case 6: // voor trail
            particle->color = static_cast<float>(9 * 16 + 8 + (random_integer() & 3));
            particle->type = PARTICLE_TYPE_STATIC;
            particle->die = static_cast<float>(client_state.time + 0.3);
            for (int32_t j = 0; j < 3; j++) {
                particle->origin[j] = start[j] + static_cast<float>(((random_integer() & 15) - 8));
            }
            break;
        default:
            break;
    }
}

void render_rocket_trail(vector_3_t start, vector_3_t end, int32_t type) {
    assert_true(start != nullptr);
    assert_true(end != nullptr);

    vector_3_t vector;
    int32_t decimal;

    vector_subtract(end, start, vector);
    float length = vector_normalize(vector);
    if (type < 128) {
        decimal = 3;
    } else {
        decimal = 1;
        type -= 128;
    }

    // a pass takes a free particle, and there are render_particles_count of them
    for (int32_t step = 0; loop_iteration_check(length > 0, step, PARTICLES_MAX + 1); step++) {
        assert_true(step < render_particles_count + 1);
        length -= static_cast<float>(decimal);

        if (!free_particles) {
            return;
        }
        particle_t *particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        vector_copy(vector_3_origin, particle->velocity);
        particle->die = static_cast<float>(client_state.time + 2);

        render_trail_particle_initialize(particle, type, start, vector, &length);

        vector_add(start, vector, start);
    }
}

/*
===============
render_particles_draw
===============
*/

struct particle_step_t {
    float frame_time;
    float time_1;
    float time_2;
    float time_3;
    float gravity;
    float delta_velocity;
};

// Moves a particle along its color ramp, and ends it at the end of the ramp.
static void render_particle_ramp_advance(
    particle_t *particle, float delta, int32_t ramp_length, const int32_t *ramp
) {
    assert_true(particle != nullptr);
    assert_true(ramp != nullptr);
    assert_true(ramp_length > 0 && ramp_length <= 8);
    particle->ramp += delta;
    if (particle->ramp >= static_cast<float>(ramp_length)) {
        particle->die = -1;
    } else {
        particle->color = static_cast<float>(ramp[static_cast<int32_t>(particle->ramp)]);
    }
}

// Moves one particle and ages it by its type.
static void render_particle_step(particle_t *particle, const particle_step_t *step) {
    assert_true(particle != nullptr);
    assert_true(step != nullptr);
    particle->origin[0] += particle->velocity[0] * step->frame_time;
    particle->origin[1] += particle->velocity[1] * step->frame_time;
    particle->origin[2] += particle->velocity[2] * step->frame_time;

    switch (particle->type) {
        case PARTICLE_TYPE_STATIC:
            break;
        case PARTICLE_TYPE_FIRE:
            render_particle_ramp_advance(particle, step->time_1, 6, ramp_3);
            particle->velocity[2] += step->gravity;
            break;

        case PARTICLE_TYPE_EXPLODE:
            render_particle_ramp_advance(particle, step->time_2, 8, ramp_1);
            for (int32_t i = 0; i < 3; i++) {
                particle->velocity[i] += particle->velocity[i] * step->delta_velocity;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_EXPLODE_2:
            render_particle_ramp_advance(particle, step->time_3, 8, ramp_2);
            for (int32_t i = 0; i < 3; i++) {
                particle->velocity[i] -= particle->velocity[i] * step->frame_time;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_BLOB:
            for (int32_t i = 0; i < 3; i++) {
                particle->velocity[i] += particle->velocity[i] * step->delta_velocity;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_BLOB_2:
            for (int32_t i = 0; i < 2; i++) {
                particle->velocity[i] -= particle->velocity[i] * step->delta_velocity;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_GRAVITY:
        case PARTICLE_TYPE_SLOW_GRAVITY:
            particle->velocity[2] -= step->gravity;
            break;
        default:
            break;
    }
}

// Emits the triangle of one particle.
static void
render_particle_triangle_emit(const particle_t *particle, const float *up, const float *right) {
    assert_true(particle != nullptr);
    assert_true(up != nullptr && right != nullptr);
    // hack a scale up to keep particles from disapearing
    float scale = (particle->origin[0] - render_origin[0]) * view_plane_normal[0] +
                  (particle->origin[1] - render_origin[1]) * view_plane_normal[1] +
                  (particle->origin[2] - render_origin[2]) * view_plane_normal[2];
    if (scale < 20) {
        scale = 1;
    } else {
        scale = static_cast<float>(1 + static_cast<double>(scale) * 0.004);
    }
    assert_true((static_cast<int32_t>(particle->color)) >= 0);
    assert_true((static_cast<int32_t>(particle->color)) < array_count(draw_8_to_24_table));
    glColor3ubv(
        reinterpret_cast<uint8_t *>(&draw_8_to_24_table[static_cast<int32_t>(particle->color)])
    );
    glTexCoord2f(0, 0);
    glVertex3fv(particle->origin);
    glTexCoord2f(1, 0);
    glVertex3f(
        particle->origin[0] + up[0] * scale,
        particle->origin[1] + up[1] * scale,
        particle->origin[2] + up[2] * scale
    );
    glTexCoord2f(0, 1);
    glVertex3f(
        particle->origin[0] + right[0] * scale,
        particle->origin[1] + right[1] * scale,
        particle->origin[2] + right[2] * scale
    );
}

void render_particles_draw(void) {
    gl_bind(particle_texture);
    glEnable(GL_BLEND);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBegin(GL_TRIANGLES);

    vector_3_t up;
    vector_3_t right;
    vector_scale(view_up, 1.5, up);
    vector_scale(view_right, 1.5, right);
    particle_step_t step;
    step.frame_time = static_cast<float>(client_state.time - client_state.old_time);
    step.time_3 = step.frame_time * 15;
    step.time_2 = step.frame_time * 10; // 15;
    step.time_1 = step.frame_time * 5;
    step.gravity =
        static_cast<float>(static_cast<double>(step.frame_time * server_gravity.value) * 0.05);
    step.delta_velocity = 4 * step.frame_time;

    // each pass moves one particle from the active to the free list
    for (int32_t killed = 0; loop_iteration_check(true, killed, PARTICLES_MAX + 1); killed++) {
        assert_true(killed < render_particles_count + 1);
        particle_t *kill = active_particles;
        if (kill && static_cast<double>(kill->die) < client_state.time) {
            active_particles = kill->next;
            kill->next = free_particles;
            free_particles = kill;
            continue;
        }
        break;
    }

    particle_t *particle = active_particles;
    for (int32_t walked = 0; loop_iteration_check(particle != nullptr, walked, PARTICLES_MAX);
         walked++, particle = particle->next) {
        assert_true(walked < render_particles_count);
        for (int32_t killed = 0; loop_iteration_check(true, killed, PARTICLES_MAX + 1); killed++) {
            assert_true(killed < render_particles_count + 1);
            particle_t *kill = particle->next;
            if (kill && static_cast<double>(kill->die) < client_state.time) {
                particle->next = kill->next;
                kill->next = free_particles;
                free_particles = kill;
                continue;
            }
            break;
        }

        render_particle_triangle_emit(particle, up, right);
        render_particle_step(particle, &step);
    }

    glEnd();
    glDisable(GL_BLEND);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}
