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
// gl_warp.cpp -- sky and water polygons

#include "quake_definitions.h"

int32_t solid_sky_texture;
int32_t alpha_sky_texture;
float speed_scale; // for top sky and bottom sky

static surface_memory_t *warp_face;

static void
polygon_bound(int32_t vertices_count, float *vertices, vector_3_t minimums, vector_3_t maximums) {
    assert_true(vertices_count >= 0);
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);

    int32_t i;
    int32_t j;
    float *vertex;

    minimums[0] = minimums[1] = minimums[2] = 9999;
    maximums[0] = maximums[1] = maximums[2] = -9999;
    vertex = vertices;
    for (i = 0; i < vertices_count; i++) {
        for (j = 0; j < 3; j++, vertex++) {
            if (*vertex < minimums[j]) {
                minimums[j] = *vertex;
            }
            if (*vertex > maximums[j]) {
                maximums[j] = *vertex;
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

struct sub_polygon_t {
    int32_t vertices_count;
    vector_3_t vertices[64];
};

static sub_polygon_t subdivide_stack[SUBDIVIDE_STACK];

static void subdivide_push(int32_t *depth, int32_t vertices_count, float *vertices) {
    assert_true(depth != nullptr);
    assert_true(vertices_count >= 0);

    if (*depth >= SUBDIVIDE_STACK) {
        system_error("SubdividePolygon: polygon stack overflow");
    }
    assert_true((*depth) >= 0);
    assert_true((*depth) < array_count(subdivide_stack));
    sub_polygon_t *value = &subdivide_stack[*depth];
    (*depth)++;
    value->vertices_count = vertices_count;
    for (int32_t i = 0; i < vertices_count; i++) {
        vector_copy(vertices + 3 * i, value->vertices[i]);
    }
}

constexpr int32_t SUBDIVIDE_VERTICES_MAX = 64;

// Splits the polygon at value on the axis into the front and the back part.
static void subdivide_split(
    float *vertices,
    int32_t vertices_count,
    int32_t axis,
    float value_1,
    vector_3_t *front,
    vector_3_t *back,
    int32_t *front_count,
    int32_t *back_count
) {
    assert_true(vertices != nullptr && front != nullptr && back != nullptr);
    assert_true(front_count != nullptr && back_count != nullptr && axis >= 0 && axis < 3);
    float distance[SUBDIVIDE_VERTICES_MAX];
    int32_t j;
    float *vertex = vertices + axis;
    assert_true(vertices_count > 0);
    assert_true(vertices_count < SUBDIVIDE_VERTICES_MAX);
    for (j = 0; j < vertices_count; j++, vertex += 3) {
        distance[j] = *vertex - value_1;
    }

    // wrap cases
    distance[j] = distance[0];
    vertex -= axis;
    vector_copy(vertices, vertex);

    int32_t frame = 0;
    int32_t value_2 = 0;
    vertex = vertices;
    for (j = 0; j < vertices_count; j++, vertex += 3) {
        if (distance[j] >= 0) {
            assert_true(frame >= 0 && frame < SUBDIVIDE_VERTICES_MAX);
            vector_copy(vertex, front[frame]);
            frame++;
        }
        if (distance[j] <= 0) {
            assert_true(value_2 >= 0 && value_2 < SUBDIVIDE_VERTICES_MAX);
            vector_copy(vertex, back[value_2]);
            value_2++;
        }
        if (float_is_exactly(distance[j], 0) || float_is_exactly(distance[j + 1], 0)) {
            continue;
        }
        if ((distance[j] > 0) != (distance[j + 1] > 0)) {
            // clip point
            assert_true((j + 1) >= 0);
            assert_true((j + 1) < array_count(distance));
            float fraction = distance[j] / (distance[j] - distance[j + 1]);
            for (int32_t k = 0; k < 3; k++) {
                front[frame][k] = back[value_2][k] =
                    vertex[k] + fraction * (vertex[3 + k] - vertex[k]);
            }
            frame++;
            value_2++;
        }
    }
    *front_count = frame;
    *back_count = value_2;
}

// Cuts the polygon along the first axis that needs it, pushing the back
// half and then the front half so the front is subdivided first.  Returns
// false if the polygon needs no cut.
[[nodiscard]] static bool subdivide_cut(sub_polygon_t *current, int32_t *depth) {
    assert_true(current != nullptr);

    float *vertices = current->vertices[0];
    int32_t vertices_count = current->vertices_count;

    vector_3_t minimums;
    vector_3_t maximums;
    polygon_bound(vertices_count, vertices, minimums, maximums);

    for (int32_t i = 0; i < 3; i++) {
        float value_1 = static_cast<float>((static_cast<double>(minimums[i] + maximums[i])) * 0.5);
        value_1 = static_cast<float>(
            static_cast<double>(gl_subdivide_size.value) *
            floor(static_cast<double>(value_1 / gl_subdivide_size.value) + 0.5)
        );
        if (maximums[i] - value_1 < 8) {
            continue;
        }
        if (value_1 - minimums[i] < 8) {
            continue;
        }

        // cut it
        vector_3_t front[64];
        vector_3_t back[64];
        int32_t frame = 0;
        int32_t value_2 = 0;
        subdivide_split(vertices, vertices_count, i, value_1, front, back, &frame, &value_2);

        subdivide_push(depth, value_2, back[0]);
        subdivide_push(depth, frame, front[0]);
        return true;
    }
    return false;
}

static void polygon_subdivide(int32_t vertices_count, float *vertices) {
    assert_true(vertices_count >= 0);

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
        assert_true(depth >= 0);
        assert_true(depth < array_count(subdivide_stack));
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
        polygon->next = warp_face->polygons;
        warp_face->polygons = polygon;
        polygon->vertices_count = current.vertices_count;
        for (int32_t i = 0; i < current.vertices_count; i++) {
            float *vertex = current.vertices[i];
            vector_copy(vertex, polygon->vertices[i]);
            float string = vector_dot(vertex, warp_face->texture_info->vectors[0]);
            float coordinate_t = vector_dot(vertex, warp_face->texture_info->vectors[1]);
            polygon->vertices[i][3] = string;
            polygon->vertices[i][4] = coordinate_t;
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
void gl_surface_subdivide(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    vector_3_t vertices[64];
    int32_t vertices_count;
    int32_t i;
    int32_t line_index;
    float *vector;

    warp_face = surface;

    //
    // convert edges back to a normal polygon
    //
    vertices_count = 0;
    for (i = 0; i < surface->edges_count; i++) {
        line_index = load_model->surface_edges[surface->edge_first + i];

        if (line_index > 0) {
            vector = load_model->vertices[load_model->edges[line_index].v[0]].position;
        } else {
            vector = load_model->vertices[load_model->edges[-line_index].v[1]].position;
        }
        assert_true(vertices_count >= 0);
        assert_true(vertices_count < array_count(vertices));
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
void water_polygons_emit(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    gl_polygon_t *polygon;
    float *vertex;
    int32_t i;
    float string;
    float coordinate_t;
    float offset_s;
    float offset_t;

    polygon = surface->polygons;
    for (int32_t walked = 0;
         loop_iteration_check(polygon != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, polygon = polygon->next) {
        glBegin(GL_POLYGON);
        assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);
        for (i = 0, vertex = polygon->vertices[0]; i < polygon->vertices_count;
             i++, vertex += VERTEX_SIZE) {
            offset_s = vertex[3];
            offset_t = vertex[4];

            string = offset_s +
                     turbulence_sin
                         [static_cast<int32_t>(
                              (static_cast<double>(offset_t) * 0.125 + real_time) * TURBULENCE_SCALE
                          ) &
                          255];
            string = static_cast<float>(static_cast<double>(string) * ((1.0 / 64)));

            coordinate_t =
                offset_t +
                turbulence_sin
                    [static_cast<int32_t>(
                         (static_cast<double>(offset_s) * 0.125 + real_time) * TURBULENCE_SCALE
                     ) &
                     255];
            coordinate_t = static_cast<float>(static_cast<double>(coordinate_t) * ((1.0 / 64)));

            glTexCoord2f(string, coordinate_t);
            glVertex3fv(vertex);
        }
        glEnd();
    }
}

/*
=============
sky_polygons_emit
=============
*/
void sky_polygons_emit(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    gl_polygon_t *polygon;
    float *vertex;
    int32_t i;
    float string;
    float coordinate_t;
    vector_3_t direction;
    float length;

    polygon = surface->polygons;
    for (int32_t walked = 0;
         loop_iteration_check(polygon != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, polygon = polygon->next) {
        glBegin(GL_POLYGON);
        assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);
        for (i = 0, vertex = polygon->vertices[0]; i < polygon->vertices_count;
             i++, vertex += VERTEX_SIZE) {
            vector_subtract(vertex, render_origin, direction);
            direction[2] *= 3; // flatten the sphere

            length = direction[0] * direction[0] + direction[1] * direction[1] +
                     direction[2] * direction[2];
            length = static_cast<float>(sqrt(static_cast<double>(length)));
            length = 6 * 63 / length;

            direction[0] *= length;
            direction[1] *= length;

            string =
                static_cast<float>((static_cast<double>(speed_scale + direction[0])) * (1.0 / 128));
            coordinate_t =
                static_cast<float>((static_cast<double>(speed_scale + direction[1])) * (1.0 / 128));

            glTexCoord2f(string, coordinate_t);
            glVertex3fv(vertex);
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
void both_sky_layers_emit(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(solid_sky_texture >= 0);
    assert_true(alpha_sky_texture >= 0);
    gl_multitexture_disable();

    gl_bind(solid_sky_texture);
    speed_scale = static_cast<float>(real_time * 8);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    sky_polygons_emit(surface);

    glEnable(GL_BLEND);
    gl_bind(alpha_sky_texture);
    speed_scale = static_cast<float>(real_time * 16);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    sky_polygons_emit(surface);

    glDisable(GL_BLEND);
}

/*
=================
render_sky_chain_draw
=================
*/
void render_sky_chain_draw(surface_memory_t *surface_1) {
    assert_true(solid_sky_texture >= 0);
    assert_true(alpha_sky_texture >= 0);
    surface_memory_t *surface_2;

    gl_multitexture_disable();

    // used when gl_texture_sort is on
    gl_bind(solid_sky_texture);
    speed_scale = static_cast<float>(real_time * 8);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    surface_2 = surface_1;
    for (int32_t walked = 0; loop_iteration_check(surface_2 != nullptr, walked, MAP_FACES_MAX);
         walked++, surface_2 = surface_2->texture_chain) {
        sky_polygons_emit(surface_2);
    }

    glEnable(GL_BLEND);
    gl_bind(alpha_sky_texture);
    speed_scale = static_cast<float>(real_time * 16);
    speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale) & ~127);

    surface_2 = surface_1;
    for (int32_t walked = 0; loop_iteration_check(surface_2 != nullptr, walked, MAP_FACES_MAX);
         walked++, surface_2 = surface_2->texture_chain) {
        sky_polygons_emit(surface_2);
    }

    glDisable(GL_BLEND);
}

/*
=================================================================

  Quake 2 environment sky

=================================================================
*/

//===============================================================

// Uploads the masked right half of the sky texture, with the average color for the holes.
static void
sky_alpha_texture_upload(const uint8_t *source, uint32_t *transparent, uint32_t transparent_pixel) {
    assert_true(source != nullptr && transparent != nullptr);
    assert_true(alpha_sky_texture >= 0);
    for (int32_t i = 0; i < 128; i++) {
        for (int32_t j = 0; j < 128; j++) {
            int32_t value_1 = source[i * 256 + j];
            if (value_1 == 0) {
                transparent[(i * 128) + j] = transparent_pixel;
            } else {
                transparent[(i * 128) + j] = draw_8_to_24_table[value_1];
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

/*
=============
render_sky_initialize

A sky texture is 256*128, with the right side being a masked overlay
==============
*/
void render_sky_initialize(texture_t *mip_texture) {
    assert_true(mip_texture != nullptr);

    int32_t i;
    int32_t j;
    int32_t value_1;
    uint8_t *source;
    uint32_t transparent[128 * 128];
    uint32_t transparent_pixel;
    int32_t result;
    int32_t green;
    int32_t value_2;
    uint32_t *rgba;

    source = reinterpret_cast<uint8_t *>(mip_texture) + mip_texture->offsets[0];

    // make an average value for the back to avoid
    // a fringe on the top level

    result = green = value_2 = 0;
    for (i = 0; i < 128; i++) {
        for (j = 0; j < 128; j++) {
            value_1 = source[i * 256 + j + 128];
            assert_true(value_1 >= 0);
            assert_true(value_1 < array_count(draw_8_to_24_table));
            rgba = &draw_8_to_24_table[value_1];
            transparent[(i * 128) + j] = *rgba;
            result += (reinterpret_cast<uint8_t *>(rgba))[0];
            green += (reinterpret_cast<uint8_t *>(rgba))[1];
            value_2 += (reinterpret_cast<uint8_t *>(rgba))[2];
        }
    }

    (reinterpret_cast<uint8_t *>(&transparent_pixel))[0] =
        static_cast<uint8_t>(result / (128 * 128));
    (reinterpret_cast<uint8_t *>(&transparent_pixel))[1] =
        static_cast<uint8_t>(green / (128 * 128));
    (reinterpret_cast<uint8_t *>(&transparent_pixel))[2] =
        static_cast<uint8_t>(value_2 / (128 * 128));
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

    sky_alpha_texture_upload(source, transparent, transparent_pixel);
}
