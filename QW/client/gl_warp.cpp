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
// gl_warp.c -- sky and water polygons

#include "quake_definitions.h"
#include "loop_bound.h"

int32_t solid_sky_texture;
int32_t alpha_sky_texture;
float speed_scale; // for top sky and bottom sky

static surface_memory_t *warp_face;

static void
polygon_bound(int32_t vertices_count, float *vertices, vector_3_t minimums, vector_3_t maximums) {
    assert_true(vertices != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    assert_true(vertices_count >= 0 && vertices_count <= MAP_FACE_EDGES_MAX);
    int32_t j;

    minimums[0] = minimums[1] = minimums[2] = 9999;
    maximums[0] = maximums[1] = maximums[2] = -9999;
    float *vector = vertices;
    for (int32_t i = 0; i < loop_bound_check(vertices_count, MAP_FACE_EDGES_MAX); i++) {
        for (j = 0; j < 3; j++, vector++) {
            if (*vector < minimums[j]) {
                minimums[j] = *vector;
            }
            if (*vector > maximums[j]) {
                maximums[j] = *vector;
            }
        }
    }
}

// Polygons still to subdivide.  A cut halves the extent of the polygon on one
// axis along a grid plane at least 8 units inside it, and map coordinates span
// at most 8192 units per axis (-4096..4096), so with the default
// gl_subdivide_size of 64 a path of cuts has at most 3 * 8192 / 64 = 384
// levels, and the stack holds one pending sibling per level.
enum {
    SUBDIVIDE_STACK = 400,
    SUBDIVIDE_STEPS_MAX = 1 << 20
};

// polygon_subdivide rejects polygons with more vertices than this; the cut
// buffers hold 64, leaving room for the vertices a cut adds.
constexpr int32_t POLYGON_VERTICES_MAX = 60;

struct sub_polygon_t {
    int32_t vertices_count;
    vector_3_t vertices[64];
};

static sub_polygon_t subdivide_stack[SUBDIVIDE_STACK];

static void subdivide_push(int32_t *depth, int32_t vertices_count, float *vertices) {
    assert_true(depth != nullptr && vertices != nullptr);
    assert_true(*depth >= 0);
    assert_true(vertices_count >= 0 && vertices_count <= POLYGON_VERTICES_MAX);
    if (*depth >= SUBDIVIDE_STACK) {
        system_error("SubdividePolygon: polygon stack overflow");
    }
    sub_polygon_t *polygon = &subdivide_stack[*depth];
    (*depth)++;
    polygon->vertices_count = vertices_count;
    for (int32_t i = 0; i < loop_bound_check(vertices_count, MAP_FACE_EDGES_MAX); i++) {
        vector_copy(vertices + 3 * i, polygon->vertices[i]);
    }
}

// Splits the polygon at middle along one axis and pushes the back half and
// then the front half.
static void subdivide_axis_split(
    float *vertices, int32_t vertices_count, int32_t axis, float middle, int32_t *depth
) {
    assert_true(vertices != nullptr && depth != nullptr);
    assert_true(axis >= 0 && axis < 3);
    vector_3_t front[64];
    vector_3_t back[64];
    float distance[64];
    int32_t j;
    float *vector = vertices + axis;
    for (j = 0; j < loop_bound_check(vertices_count, MAP_FACE_EDGES_MAX); j++, vector += 3) {
        distance[j] = *vector - middle;
    }

    // wrap cases
    distance[j] = distance[0];
    vector -= axis;
    vector_copy(vertices, vector);

    int32_t flags = 0;
    int32_t second = 0;
    vector = vertices;
    for (j = 0; j < loop_bound_check(vertices_count, MAP_FACE_EDGES_MAX); j++, vector += 3) {
        assert_true(flags + 2 <= 64 && second + 2 <= 64);
        if (distance[j] >= 0) {
            vector_copy(vector, front[flags]);
            flags++;
        }
        if (distance[j] <= 0) {
            vector_copy(vector, back[second]);
            second++;
        }
        if (float_is_exactly(distance[j], 0) || float_is_exactly(distance[j + 1], 0)) {
            continue;
        }
        if ((distance[j] > 0) != (distance[j + 1] > 0)) {
            // clip point
            float fraction = distance[j] / (distance[j] - distance[j + 1]);
            for (int32_t k = 0; k < 3; k++) {
                front[flags][k] = back[second][k] =
                    vector[k] + fraction * (vector[3 + k] - vector[k]);
            }
            flags++;
            second++;
        }
    }

    assert_true(flags >= 3 && flags <= POLYGON_VERTICES_MAX + 4);
    assert_true(second >= 3 && second <= POLYGON_VERTICES_MAX + 4);
    subdivide_push(depth, second, back[0]);
    subdivide_push(depth, flags, front[0]);
}

// Cuts the polygon along the first axis that needs it, pushing the back
// half and then the front half so the front is subdivided first.  Returns
// false if the polygon needs no cut.
[[nodiscard]] static bool subdivide_cut(sub_polygon_t *current, int32_t *depth) {
    assert_true(current != nullptr && depth != nullptr);
    assert_true(current->vertices_count >= 3 && current->vertices_count <= POLYGON_VERTICES_MAX);
    assert_true(*depth >= 0 && *depth < SUBDIVIDE_STACK);
    float *vertices = current->vertices[0];
    int32_t vertices_count = current->vertices_count;

    vector_3_t minimums;
    vector_3_t maximums;
    polygon_bound(vertices_count, vertices, minimums, maximums);

    for (int32_t i = 0; i < 3; i++) {
        float middle = static_cast<float>((static_cast<double>(minimums[i] + maximums[i])) * 0.5);
        middle = static_cast<float>(
            static_cast<double>(gl_subdivide_size.value) *
            floor(static_cast<double>(middle / gl_subdivide_size.value) + 0.5)
        );
        if (maximums[i] - middle < 8) {
            continue;
        }
        if (middle - minimums[i] < 8) {
            continue;
        }

        subdivide_axis_split(vertices, vertices_count, i, middle, depth);
        return true;
    }
    return false;
}

static void polygon_subdivide(int32_t vertices_count, float *vertices) {
    assert_true(vertices != nullptr);
    assert_true(warp_face != nullptr);
    assert_true(vertices_count >= 3);
    int32_t depth = 0;

    if (vertices_count > 60) {
        system_error("numverts = %i", vertices_count);
    }
    subdivide_push(&depth, vertices_count, vertices);

    for (int32_t step = 0; step < SUBDIVIDE_STEPS_MAX; step++) {
        if (depth == 0) {
            return;
        }
        depth--;
        sub_polygon_t current = subdivide_stack[depth];
        if (current.vertices_count > 60) {
            system_error("numverts = %i", current.vertices_count);
        }
        if (subdivide_cut(&current, &depth)) {
            continue;
        }

        gl_polygon_t *polygon = static_cast<gl_polygon_t *>(hunk_allocate(
            static_cast<int32_t>(
                sizeof(gl_polygon_t) +
                static_cast<uint32_t>((current.vertices_count - 4) * VERTEX_SIZE) * sizeof(float)
            )
        ));
        assert_true(
            current.vertices_count >= 3 && current.vertices_count <= POLYGON_VERTICES_MAX + 4
        );
        assert_true(warp_face->texture_info != nullptr);
        polygon->next = warp_face->polygons;
        warp_face->polygons = polygon;
        polygon->vertices_count = current.vertices_count;
        for (int32_t i = 0; i < current.vertices_count; i++) {
            float *vertex = current.vertices[i];
            vector_copy(vertex, polygon->vertices[i]);
            float coordinate_s = vector_dot(vertex, warp_face->texture_info->vectors[0]);
            float time = vector_dot(vertex, warp_face->texture_info->vectors[1]);
            polygon->vertices[i][3] = coordinate_s;
            polygon->vertices[i][4] = time;
        }
    }
    system_error("SubdividePolygon: step limit exceeded");
}

/*
================
gl_surface_subdivide

Breaks a polygon up along axial 64 unit
boundaries so that turbulent and sky warps
can be done reasonably.
================
*/
void gl_surface_subdivide(surface_memory_t *face) {
    assert_true(face != nullptr && load_model != nullptr);
    assert_true(face->edges_count >= 3 && face->edges_count <= POLYGON_VERTICES_MAX);
    assert_true(
        face->edge_first >= 0 &&
        face->edge_first + face->edges_count <= load_model->surface_edges_count
    );
    float *vector;

    warp_face = face;

    //
    // convert edges back to a normal polygon
    //
    int32_t vertices_count = 0;
    vector_3_t vertices[64];
    for (int32_t i = 0; i < loop_bound_check(face->edges_count, MAP_SURFACE_EDGES_MAX); i++) {
        int32_t light_index = load_model->surface_edges[face->edge_first + i];

        assert_true(
            light_index > -load_model->edges_count && light_index < load_model->edges_count
        );
        if (light_index > 0) {
            vector = load_model->vertices[load_model->edges[light_index].v[0]].position;
        } else {
            vector = load_model->vertices[load_model->edges[-light_index].v[1]].position;
        }
        vector_copy(vector, vertices[vertices_count]);
        vertices_count++;
    }

    polygon_subdivide(vertices_count, vertices[0]);
}

//=========================================================

// speed up sin calculations - Ed
static float	turbulence_sin[] =
{
#include "gl_warp_sine.h"
};
constexpr double TURBULENCE_SCALE = (256.0 / (2 * M_PI));

/*
=============
water_polygons_emit

Does a water warp on the pre-fragmented gl_polygon_t chain
=============
*/
void water_polygons_emit(surface_memory_t *face) {
    assert_true(face != nullptr);
    assert_true(face->polygons != nullptr);
    float *vector;
    int32_t i;
    float coordinate_s;
    float time;

    gl_polygon_t *polygon = face->polygons;
    for (int32_t iteration = 0; loop_iteration_check(polygon, iteration, SUBDIVIDE_STEPS_MAX);
         iteration++, polygon = polygon->next) {
        glBegin(GL_POLYGON);
        for (i = 0, vector = polygon->vertices[0];
             i < loop_bound_check(polygon->vertices_count, MAP_FACE_EDGES_MAX);
             i++, vector += VERTEX_SIZE) {
            float offset_s = vector[3];
            float offset_t = vector[4];

            coordinate_s =
                offset_s +
                turbulence_sin
                    [static_cast<int32_t>(
                         (static_cast<double>(offset_t) * 0.125 + real_time) * TURBULENCE_SCALE
                     ) &
                     255];
            coordinate_s = static_cast<float>(static_cast<double>(coordinate_s) * ((1.0 / 64)));

            time = offset_t +
                   turbulence_sin
                       [static_cast<int32_t>(
                            (static_cast<double>(offset_s) * 0.125 + real_time) * TURBULENCE_SCALE
                        ) &
                        255];
            time = static_cast<float>(static_cast<double>(time) * ((1.0 / 64)));

            glTexCoord2f(coordinate_s, time);
            glVertex3fv(vector);
        }
        glEnd();
    }
}

/*
=============
sky_polygons_emit
=============
*/
void sky_polygons_emit(surface_memory_t *face) {
    assert_true(face != nullptr);
    assert_true(face->polygons != nullptr);
    float *vector;
    int32_t i;
    float coordinate_s;
    float time;
    vector_3_t direction;
    float length;

    gl_polygon_t *polygon = face->polygons;
    for (int32_t iteration = 0; loop_iteration_check(polygon, iteration, SUBDIVIDE_STEPS_MAX);
         iteration++, polygon = polygon->next) {
        glBegin(GL_POLYGON);
        for (i = 0, vector = polygon->vertices[0];
             i < loop_bound_check(polygon->vertices_count, MAP_FACE_EDGES_MAX);
             i++, vector += VERTEX_SIZE) {
            vector_subtract(vector, render_origin, direction);
            direction[2] *= 3; // flatten the sphere

            length = direction[0] * direction[0] + direction[1] * direction[1] +
                     direction[2] * direction[2];
            length = static_cast<float>(sqrt(static_cast<double>(length)));
            length = 6 * 63 / length;

            direction[0] *= length;
            direction[1] *= length;

            coordinate_s =
                static_cast<float>((static_cast<double>(speed_scale + direction[0])) * (1.0 / 128));
            time =
                static_cast<float>((static_cast<double>(speed_scale + direction[1])) * (1.0 / 128));

            glTexCoord2f(coordinate_s, time);
            glVertex3fv(vector);
        }
        glEnd();
    }
}

/*
===============
both_sky_layers_emit

Does a sky warp on the pre-fragmented gl_polygon_t chain
This will be called for brushmodels, the world
will have them chained together.
===============
*/
void both_sky_layers_emit(surface_memory_t *face) {
    assert_true(face != nullptr);
    assert_true(solid_sky_texture > 0 && alpha_sky_texture > 0);
    gl_multitexture_disable();

    gl_bind(solid_sky_texture);
    speed_scale = static_cast<float>(real_time * 8);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    sky_polygons_emit(face);

    glEnable(GL_BLEND);
    gl_bind(alpha_sky_texture);
    speed_scale = static_cast<float>(real_time * 16);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    sky_polygons_emit(face);

    glDisable(GL_BLEND);
}

/*
=================
render_sky_chain_draw
=================
*/
void render_sky_chain_draw(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(solid_sky_texture > 0 && alpha_sky_texture > 0);

    gl_multitexture_disable();

    // used when gl_texture_sort is on
    gl_bind(solid_sky_texture);
    speed_scale = static_cast<float>(real_time * 8);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    surface_memory_t *face = surface;
    for (int32_t iteration = 0; loop_iteration_check(face, iteration, MAP_FACES_MAX);
         iteration++, face = face->texture_chain) {
        sky_polygons_emit(face);
    }

    glEnable(GL_BLEND);
    gl_bind(alpha_sky_texture);
    speed_scale = static_cast<float>(real_time * 16);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    face = surface;
    for (int32_t iteration = 0; loop_iteration_check(face, iteration, MAP_FACES_MAX);
         iteration++, face = face->texture_chain) {
        sky_polygons_emit(face);
    }

    glDisable(GL_BLEND);
}

/*
=================================================================

  Quake 2 environment sky

=================================================================
*/

//===============================================================

/*
=============
render_sky_initialize

A sky texture is 256*128, with the right side being a masked overlay
==============
*/
// Uploads the solid (back) layer of the sky and returns the average color of
// that layer, used for the transparent pixels of the front layer.
[[nodiscard]] static uint32_t sky_solid_layer_upload(const uint8_t *source, uint32_t *transparent) {
    assert_true(source != nullptr && transparent != nullptr);
    assert_true(gl_solid_format > 0);
    // make an average value for the back to avoid
    // a fringe on the top level

    int32_t result = 0;
    int32_t value = 0;
    int32_t second = 0;
    for (int32_t i = 0; i < 128; i++) {
        for (int32_t j = 0; j < 128; j++) {
            const int32_t position = source[i * 256 + j + 128];
            const uint32_t *rgba = &draw_8_to_24_table[position];
            transparent[(i * 128) + j] = *rgba;
            result += (reinterpret_cast<const uint8_t *>(rgba))[0];
            value += (reinterpret_cast<const uint8_t *>(rgba))[1];
            second += (reinterpret_cast<const uint8_t *>(rgba))[2];
        }
    }

    uint32_t transparent_pixel;
    (reinterpret_cast<uint8_t *>(&transparent_pixel))[0] =
        static_cast<uint8_t>(result / (128 * 128));
    (reinterpret_cast<uint8_t *>(&transparent_pixel))[1] =
        static_cast<uint8_t>(value / (128 * 128));
    (reinterpret_cast<uint8_t *>(&transparent_pixel))[2] =
        static_cast<uint8_t>(second / (128 * 128));
    (reinterpret_cast<uint8_t *>(&transparent_pixel))[3] = 0;

    if (!solid_sky_texture) {
        solid_sky_texture = texture_extension_number++;
    }
    gl_bind(solid_sky_texture);
    glTexImage2D(
        GL_TEXTURE_2D, 0, gl_solid_format, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, transparent
    );
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return transparent_pixel;
}

void render_sky_initialize(texture_t *texture) {
    assert_true(texture != nullptr);
    assert_true(texture->width == 256 && texture->height == 128);

    const uint8_t *source = reinterpret_cast<uint8_t *>(texture) + texture->offsets[0];

    uint32_t transparent[128 * 128];
    const uint32_t transparent_pixel = sky_solid_layer_upload(source, transparent);

    for (int32_t i = 0; i < 128; i++) {
        for (int32_t j = 0; j < 128; j++) {
            const int32_t position = source[i * 256 + j];
            if (position == 0) {
                transparent[(i * 128) + j] = transparent_pixel;
            } else {
                transparent[(i * 128) + j] = draw_8_to_24_table[position];
            }
        }
    }

    if (!alpha_sky_texture) {
        alpha_sky_texture = texture_extension_number++;
    }
    gl_bind(alpha_sky_texture);
    glTexImage2D(
        GL_TEXTURE_2D, 0, gl_alpha_format, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, transparent
    );
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}
