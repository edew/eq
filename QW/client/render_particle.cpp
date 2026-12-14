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
#include "loop_bound.h"

constexpr int32_t PARTICLES_MAX =
    2048; // default max # of particles at one                                                      \ \ \ \ \ \ \  //  time
constexpr int32_t PARTICLES_LIMIT_MAX = 65536; // largest pool the -particles option may ask for
constexpr int32_t ABSOLUTE_PARTICLES_MIN =
    512; // no fewer than this no matter what's                                                     \ \ \ \ \ \ \ \ \ \ \ \ \  //  on the command line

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
    assert_true(particles == nullptr);
    int32_t i;

    i = argument_find("-particles");

    if (i) {
        render_particles_count = (string_to_integer(command_line_argument_values[i + 1]));
        assert_true(i + 1 < command_line_argument_count);
        assert_true(command_line_argument_values[i + 1] != nullptr);
        if (render_particles_count < ABSOLUTE_PARTICLES_MIN) {
            render_particles_count = ABSOLUTE_PARTICLES_MIN;
        }
        if (render_particles_count > PARTICLES_LIMIT_MAX) { // the pool is carved from the hunk
            render_particles_count = PARTICLES_LIMIT_MAX;
        }
    } else {
        render_particles_count = PARTICLES_MAX;
    }

    assert_true(render_particles_count >= ABSOLUTE_PARTICLES_MIN);
    assert_true(render_particles_count <= PARTICLES_LIMIT_MAX);
    particles = static_cast<particle_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(render_particles_count) * sizeof(particle_t)),
        "particles"
    ));
}

/*
===============
render_particles_clear
===============
*/
void render_particles_clear(void) {
    assert_true(particles != nullptr);
    assert_true(render_particles_count > 0 && render_particles_count <= PARTICLES_LIMIT_MAX);
    int32_t i;

    free_particles = &particles[0];
    active_particles = NULL;

    for (i = 0; i < loop_bound_check(render_particles_count, PARTICLES_LIMIT_MAX); i++) {
        particles[i].next = &particles[i + 1];
    }
    particles[render_particles_count - 1].next = NULL;
}

void render_point_file_read_command(void) {
    assert_true(particles != nullptr);
    assert_true(render_particles_count > 0);
    FILE *file;
    vector_3_t origin;
    int32_t result;
    int32_t character;
    particle_t *particle;
    char name[OPERATING_SYSTEM_PATH_MAX];

    // FIXME	sprintf (name,"maps/%s.pts", server.name);

    file = file_open_stdio(name).file;
    if (!file) {
        console_printf("couldn't open %s\n", name);
        return;
    }

    console_printf("Reading %s...\n", name);
    character = 0;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, PARTICLES_LIMIT_MAX);
         iteration++) {
        // NOLINTNEXTLINE(cert-err34-c): the number of items converted is checked below
        result = fscanf(file, "%f %f %f\n", &origin[0], &origin[1], &origin[2]);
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
        vector_copy(origin, particle->origin);
    }

    assert_true(character >= 0 && character <= render_particles_count);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
    file_close(file);
    console_printf("%i points read\n", character);
}

/*
===============
render_particle_explosion

===============
*/
void render_particle_explosion(const vector_3_t origin) {
    assert_true(origin != nullptr);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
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
        particle->ramp = static_cast<float>(random_next() & 3);
        if (i & 1) {
            particle->type = PARTICLE_TYPE_EXPLODE;
            for (j = 0; j < 3; j++) {
                particle->origin[j] = origin[j] + static_cast<float>(((random_next() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_next() % 512) - 256);
            }
        } else {
            particle->type = PARTICLE_TYPE_EXPLODE_2;
            for (j = 0; j < 3; j++) {
                particle->origin[j] = origin[j] + static_cast<float>(((random_next() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_next() % 512) - 256);
            }
        }
    }
}

/*
===============
render_blob_explosion

===============
*/
void render_blob_explosion(const vector_3_t origin) {
    assert_true(origin != nullptr);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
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

        particle->die = static_cast<float>(client_state.time + 1 + (random_next() & 8) * 0.05);

        if (i & 1) {
            particle->type = PARTICLE_TYPE_BLOB;
            particle->color = static_cast<float>(66 + random_next() % 6);
            for (j = 0; j < 3; j++) {
                particle->origin[j] = origin[j] + static_cast<float>(((random_next() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_next() % 512) - 256);
            }
        } else {
            particle->type = PARTICLE_TYPE_BLOB_2;
            particle->color = static_cast<float>(150 + random_next() % 6);
            for (j = 0; j < 3; j++) {
                particle->origin[j] = origin[j] + static_cast<float>(((random_next() % 32) - 16));
                particle->velocity[j] = static_cast<float>((random_next() % 512) - 256);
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
    const vector_3_t origin, const vector_3_t direction, int32_t color, int32_t count
) {
    assert_true(origin != nullptr && direction != nullptr);
    assert_true(color >= 0 && color < 256);
    assert_true(count >= 0 && count <= PARTICLES_LIMIT_MAX);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
    int32_t i;
    int32_t j;
    particle_t *particle;
    int32_t scale;

    if (count > 130) {
        scale = 3;
    } else if (count > 20) {
        scale = 2;
    } else {
        scale = 1;
    }

    for (i = 0; i < loop_bound_check(count, PARTICLES_LIMIT_MAX); i++) {
        if (!free_particles) {
            return;
        }
        particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        particle->die = static_cast<float>(client_state.time + 0.1 * (random_next() % 5));
        particle->color = static_cast<float>((color & ~7) + (random_next() & 7));
        particle->type = PARTICLE_TYPE_GRAVITY;
        for (j = 0; j < 3; j++) {
            particle->origin[j] =
                origin[j] + static_cast<vector_component_t>(scale * ((random_next() & 15) - 8));
            particle->velocity[j] = direction[j] * 15; // + (random_next()%300)-150;
        }
    }
}

/*
===============
render_lava_splash

===============
*/
void render_lava_splash(const vector_3_t origin) {
    assert_true(origin != nullptr);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
    int32_t i;
    int32_t j;
    int32_t k;
    particle_t *particle;
    float velocity;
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
                    static_cast<float>(client_state.time + 2 + (random_next() & 31) * 0.02);
                particle->color = static_cast<float>(224 + (random_next() & 7));
                particle->type = PARTICLE_TYPE_GRAVITY;

                direction[0] = static_cast<vector_component_t>(j * 8 + (random_next() & 7));
                direction[1] = static_cast<vector_component_t>(i * 8 + (random_next() & 7));
                direction[2] = 256;

                particle->origin[0] = origin[0] + direction[0];
                particle->origin[1] = origin[1] + direction[1];
                particle->origin[2] = origin[2] + static_cast<float>((random_next() & 63));

                vector_normalize_direction(direction);
                velocity = static_cast<float>(50 + (random_next() & 63));
                vector_scale(direction, velocity, particle->velocity);
            }
        }
    }
}

/*
===============
render_teleport_splash

===============
*/
void render_teleport_splash(const vector_3_t origin) {
    assert_true(origin != nullptr);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
    int32_t i;
    int32_t j;
    int32_t k;
    particle_t *particle;
    float velocity;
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
                    static_cast<float>(client_state.time + 0.2 + (random_next() & 7) * 0.02);
                particle->color = static_cast<float>(7 + (random_next() & 7));
                particle->type = PARTICLE_TYPE_GRAVITY;

                direction[0] = static_cast<vector_component_t>(j * 8);
                direction[1] = static_cast<vector_component_t>(i * 8);
                direction[2] = static_cast<vector_component_t>(k * 8);

                particle->origin[0] = origin[0] + static_cast<vector_component_t>(i) +
                                      static_cast<float>((random_next() & 3));
                particle->origin[1] = origin[1] + static_cast<vector_component_t>(j) +
                                      static_cast<float>((random_next() & 3));
                particle->origin[2] = origin[2] + static_cast<vector_component_t>(k) +
                                      static_cast<float>((random_next() & 3));

                vector_normalize_direction(direction);
                velocity = static_cast<float>(50 + (random_next() & 63));
                vector_scale(direction, velocity, particle->velocity);
            }
        }
    }
}

// Scatters the particle around the trail point by +-3 units.
static void render_trail_origin_scatter_small(particle_t *particle, const vector_3_t start) {
    assert_true(particle != nullptr && start != nullptr);
    for (int32_t j = 0; j < 3; j++) {
        particle->origin[j] = start[j] + static_cast<float>(((random_next() % 6) - 3));
    }
}

// Alternating tracer particle that flies sideways off the trail.
static void render_trail_tracer_initialize(
    particle_t *particle, const vector_3_t start, const vector_3_t vector, int32_t type
) {
    assert_true(particle != nullptr && start != nullptr && vector != nullptr);
    assert_true(type == 3 || type == 5);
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

// Fills in one trail particle for the trail type. Slight blood also eats one more step of length.
static void render_trail_particle_initialize(
    particle_t *particle,
    const vector_3_t start,
    const vector_3_t vector,
    int32_t type,
    float *length
) {
    assert_true(particle != nullptr && start != nullptr && vector != nullptr);
    assert_true(length != nullptr && type >= 0 && type <= 6);
    if (type == 4) { // slight blood
        particle->type = PARTICLE_TYPE_SLOW_GRAVITY;
        particle->color = static_cast<float>(67 + (random_next() & 3));
        render_trail_origin_scatter_small(particle, start);
        *length -= 3;
    } else if (type == 2) { // blood
        particle->type = PARTICLE_TYPE_SLOW_GRAVITY;
        particle->color = static_cast<float>(67 + (random_next() & 3));
        render_trail_origin_scatter_small(particle, start);
    } else if (type == 6) { // voor trail
        particle->color = static_cast<float>(9 * 16 + 8 + (random_next() & 3));
        particle->type = PARTICLE_TYPE_STATIC;
        particle->die = static_cast<float>(client_state.time + 0.3);
        for (int32_t j = 0; j < 3; j++) {
            particle->origin[j] = start[j] + static_cast<float>(((random_next() & 15) - 8));
        }
    } else if (type == 1) { // smoke smoke
        particle->ramp = static_cast<float>((random_next() & 3) + 2);
        particle->color = static_cast<float>(ramp_3[static_cast<int32_t>(particle->ramp)]);
        particle->type = PARTICLE_TYPE_FIRE;
        render_trail_origin_scatter_small(particle, start);
    } else if (type == 0) { // rocket trail
        particle->ramp = static_cast<float>((random_next() & 3));
        particle->color = static_cast<float>(ramp_3[static_cast<int32_t>(particle->ramp)]);
        particle->type = PARTICLE_TYPE_FIRE;
        render_trail_origin_scatter_small(particle, start);
    } else if (type == 3 || type == 5) { // tracer
        render_trail_tracer_initialize(particle, start, vector, type);
    }
}

void render_rocket_trail(vector_3_t start, vector_3_t end, int32_t type) {
    assert_true(start != nullptr && end != nullptr);
    assert_true(type >= 0 && type <= 6);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
    vector_3_t vector;

    vector_subtract(end, start, vector);
    float length = vector_normalize(vector);
    for (int32_t iteration = 0; loop_iteration_check(length > 0, iteration, PARTICLES_LIMIT_MAX);
         iteration++) {
        length -= 3;

        if (!free_particles) {
            return;
        }
        particle_t *particle = free_particles;
        free_particles = particle->next;
        particle->next = active_particles;
        active_particles = particle;

        vector_copy(vector_3_origin, particle->velocity);
        particle->die = static_cast<float>(client_state.time + 2);

        render_trail_particle_initialize(particle, start, vector, type, &length);

        vector_add(start, vector, start);
    }
}

// Frees the particles at the head of the active list that have expired.
static void render_particles_head_expire(void) {
    assert_true(free_particles == nullptr || free_particles >= particles);
    assert_true(render_particles_count >= 0);
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, PARTICLES_LIMIT_MAX);
         iteration++) {
        particle_t *kill = active_particles;
        if (kill && static_cast<double>(kill->die) < client_state.time) {
            active_particles = kill->next;
            kill->next = free_particles;
            free_particles = kill;
            continue;
        }
        break;
    }
}

// Frees the expired particles that directly follow this one in the active list.
static void render_particles_next_expire(particle_t *particle) {
    assert_true(particle != nullptr);
    assert_true(particle >= particles && particle < particles + render_particles_count);
    for (int32_t killed = 0; loop_iteration_check(true, killed, PARTICLES_LIMIT_MAX); killed++) {
        particle_t *kill = particle->next;
        if (kill && static_cast<double>(kill->die) < client_state.time) {
            particle->next = kill->next;
            kill->next = free_particles;
            free_particles = kill;
            continue;
        }
        break;
    }
}

// Emits the triangle of one particle, scaled up with distance to keep it from disappearing.
static void render_particle_vertices_emit(
    const particle_t *particle, const vector_3_t up, const vector_3_t right
) {
    assert_true(particle != nullptr && up != nullptr && right != nullptr);
    assert_true(particle >= particles && particle < particles + render_particles_count);
    // hack a scale up to keep particles from disapearing
    float scale = (particle->origin[0] - render_origin[0]) * view_plane_normal[0] +
                  (particle->origin[1] - render_origin[1]) * view_plane_normal[1] +
                  (particle->origin[2] - render_origin[2]) * view_plane_normal[2];
    if (scale < 20) {
        scale = 1;
    } else {
        scale = static_cast<float>(1 + static_cast<double>(scale) * 0.004);
    }
    assert_true(
        static_cast<int32_t>(particle->color) >= 0 && static_cast<int32_t>(particle->color) < 256
    );
    const uint8_t *color_bytes = reinterpret_cast<const uint8_t *>(
        &draw_8_to_24_table[static_cast<int32_t>(particle->color)]
    );
    uint8_t the_alpha;
    if (particle->type == PARTICLE_TYPE_FIRE) {
        the_alpha = static_cast<uint8_t>(255 * (6 - particle->ramp) / 6);
    } else {
        the_alpha = 255;
    }
    glColor4ub(*color_bytes, *(color_bytes + 1), *(color_bytes + 2), the_alpha);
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

// Per-frame constants of the particle physics.
struct particle_step_t {
    float frame_time;
    float time_1;
    float time_2;
    float time_3;
    float gravity;
    float velocity_delta;
};

// Physics of the particle types that walk a colour ramp while they fly.
static void render_particle_ramp_advance(particle_t *particle, const particle_step_t *step) {
    assert_true(particle != nullptr && step != nullptr);
    assert_true(
        particle->type == PARTICLE_TYPE_FIRE || particle->type == PARTICLE_TYPE_EXPLODE ||
        particle->type == PARTICLE_TYPE_EXPLODE_2
    );
    switch (particle->type) {
        case PARTICLE_TYPE_FIRE:
            particle->ramp += step->time_1;
            if (particle->ramp >= 6) {
                particle->die = -1;
            } else {
                particle->color = static_cast<float>(ramp_3[static_cast<int32_t>(particle->ramp)]);
            }
            particle->velocity[2] += step->gravity;
            break;

        case PARTICLE_TYPE_EXPLODE:
            particle->ramp += step->time_2;
            if (particle->ramp >= 8) {
                particle->die = -1;
            } else {
                particle->color = static_cast<float>(ramp_1[static_cast<int32_t>(particle->ramp)]);
            }
            for (int32_t i = 0; i < 3; i++) {
                particle->velocity[i] += particle->velocity[i] * step->velocity_delta;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_EXPLODE_2:
            particle->ramp += step->time_3;
            if (particle->ramp >= 8) {
                particle->die = -1;
            } else {
                particle->color = static_cast<float>(ramp_2[static_cast<int32_t>(particle->ramp)]);
            }
            for (int32_t i = 0; i < 3; i++) {
                particle->velocity[i] -= particle->velocity[i] * step->frame_time;
            }
            particle->velocity[2] -= step->gravity;
            break;
        default:
            break;
    }
}

// Moves one particle and applies the physics of its type.
static void render_particle_advance(particle_t *particle, const particle_step_t *step) {
    assert_true(particle != nullptr && step != nullptr);
    assert_true(particle >= particles && particle < particles + render_particles_count);
    particle->origin[0] += particle->velocity[0] * step->frame_time;
    particle->origin[1] += particle->velocity[1] * step->frame_time;
    particle->origin[2] += particle->velocity[2] * step->frame_time;

    switch (particle->type) {
        case PARTICLE_TYPE_STATIC:
            break;
        case PARTICLE_TYPE_FIRE:
        case PARTICLE_TYPE_EXPLODE:
        case PARTICLE_TYPE_EXPLODE_2:
            render_particle_ramp_advance(particle, step);
            break;

        case PARTICLE_TYPE_BLOB:
            for (int32_t i = 0; i < 3; i++) {
                particle->velocity[i] += particle->velocity[i] * step->velocity_delta;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_BLOB_2:
            for (int32_t i = 0; i < 2; i++) {
                particle->velocity[i] -= particle->velocity[i] * step->velocity_delta;
            }
            particle->velocity[2] -= step->gravity;
            break;

        case PARTICLE_TYPE_SLOW_GRAVITY:
        case PARTICLE_TYPE_GRAVITY:
            particle->velocity[2] -= step->gravity;
            break;
        default:
            break;
    }
}

/*
===============
render_particles_draw
===============
*/
void render_particles_draw(void) {
    assert_true(particle_texture > 0);
    assert_true(host_frame_time >= 0.0);
    assert_true(
        free_particles == nullptr ||
        (free_particles >= particles && free_particles < particles + render_particles_count)
    );
    gl_bind(particle_texture);
    const bool alpha_test_enabled = glIsEnabled(GL_ALPHA_TEST) == GL_TRUE;

    if (alpha_test_enabled) {
        glDisable(GL_ALPHA_TEST);
    }
    glEnable(GL_BLEND);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBegin(GL_TRIANGLES);

    vector_3_t up;
    vector_3_t right;
    vector_scale(view_up, 1.5, up);
    vector_scale(view_right, 1.5, right);

    particle_step_t step;
    step.frame_time = static_cast<float>(host_frame_time);
    step.time_3 = step.frame_time * 15;
    step.time_2 = step.frame_time * 10; // 15;
    step.time_1 = step.frame_time * 5;
    step.gravity = static_cast<float>(static_cast<double>(step.frame_time * 800) * 0.05);
    step.velocity_delta = 4 * step.frame_time;

    render_particles_head_expire();

    particle_t *particle = active_particles;
    for (int32_t iteration = 0; loop_iteration_check(particle, iteration, PARTICLES_LIMIT_MAX);
         iteration++, particle = particle->next) {
        render_particles_next_expire(particle);
        render_particle_vertices_emit(particle, up, right);
        render_particle_advance(particle, &step);
    }

    glEnd();
    glDisable(GL_BLEND);
    if (alpha_test_enabled) {
        glEnable(GL_ALPHA_TEST);
    }
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}
