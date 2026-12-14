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
// r_surf.c: surface-related refresh code

#include "quake_definitions.h"
#include "loop_bound.h"

int32_t sky_texture_number;

static int32_t lightmap_bytes; // 1, 2, or 4

static int32_t lightmap_textures;

static uint32_t block_lights[18 * 18];

constexpr int32_t BLOCK_WIDTH = 128;
constexpr int32_t BLOCK_HEIGHT = 128;

constexpr int32_t LIGHTMAP_TEXTURES_MAX = 64;

typedef struct gl_rectangle_t {
    uint8_t l, t, w, h;
} gl_rectangle_t;

static gl_polygon_t *lightmap_polygons[LIGHTMAP_TEXTURES_MAX];
static bool lightmap_modified[LIGHTMAP_TEXTURES_MAX];
static gl_rectangle_t lightmap_rectangle_change[LIGHTMAP_TEXTURES_MAX];

static int32_t allocated[LIGHTMAP_TEXTURES_MAX][BLOCK_WIDTH];

// the lightmap texture data needs to be kept in
// main memory so texsubimage can update properly
static uint8_t lightmaps[4 * LIGHTMAP_TEXTURES_MAX * BLOCK_WIDTH * BLOCK_HEIGHT];

// For gl_texture_sort 0
static surface_memory_t *sky_chain = NULL;
static surface_memory_t *water_chain = NULL;

/*
===============
render_dynamic_lights_add
===============
*/
// Adds the contribution of one dynamic light to the surface's light block.
static void render_dynamic_light_block_add(
    const surface_memory_t *surface, int32_t light_number, int32_t s_max, int32_t t_max
) {
    assert_true(surface != nullptr && surface->texture_info != nullptr);
    assert_true(light_number >= 0 && light_number < DYNAMIC_LIGHTS_MAX);
    vector_3_t impact;
    vector_3_t local;
    const texture_info_memory_t *texture = surface->texture_info;

    float radius = client_dynamic_lights[light_number].radius;
    float distance =
        vector_dot(client_dynamic_lights[light_number].origin, surface->plane->normal) -
        surface->plane->distance;
    radius =
        static_cast<float>(static_cast<double>(radius) - (fabs(static_cast<double>(distance))));
    float light_min = client_dynamic_lights[light_number].light_min;
    if (radius < light_min) {
        return;
    }
    light_min = radius - light_min;

    for (int32_t i = 0; i < 3; i++) {
        impact[i] =
            client_dynamic_lights[light_number].origin[i] - surface->plane->normal[i] * distance;
    }

    local[0] = vector_dot(impact, texture->vectors[0]) + texture->vectors[0][3];
    local[1] = vector_dot(impact, texture->vectors[1]) + texture->vectors[1][3];

    local[0] -= static_cast<float>(surface->texture_minimums[0]);
    local[1] -= static_cast<float>(surface->texture_minimums[1]);

    for (int32_t type = 0; type < loop_bound_check(t_max, BLOCK_WIDTH); type++) {
        int32_t distance_t =
            static_cast<int32_t>(local[1] - static_cast<vector_component_t>(type * 16));
        if (distance_t < 0) {
            distance_t = -distance_t;
        }
        for (int32_t size = 0; size < loop_bound_check(s_max, BLOCK_WIDTH); size++) {
            int32_t distance_s =
                static_cast<int32_t>(local[0] - static_cast<vector_component_t>(size * 16));
            if (distance_s < 0) {
                distance_s = -distance_s;
            }
            if (distance_s > distance_t) {
                distance = static_cast<float>(distance_s + (distance_t >> 1));
            } else {
                distance = static_cast<float>(distance_t + (distance_s >> 1));
            }
            if (distance < light_min) {
                block_lights[type * s_max + size] = static_cast<uint32_t>(
                    static_cast<float>(block_lights[type * s_max + size]) +
                    ((radius - distance) * 256)
                );
            }
        }
    }
}

static void render_dynamic_lights_add(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->plane != nullptr && surface->texture_info != nullptr);
    const int32_t s_max = (surface->extents[0] >> 4) + 1;
    const int32_t t_max = (surface->extents[1] >> 4) + 1;
    assert_true(
        s_max > 0 && t_max > 0 &&
        s_max * t_max <= static_cast<int32_t>(sizeof(block_lights) / sizeof(block_lights[0]))
    );

    for (int32_t light_number = 0; light_number < DYNAMIC_LIGHTS_MAX; light_number++) {
        if (!(surface->dynamic_light_bits & (1 << light_number))) {
            continue; // not lit by this light
        }
        render_dynamic_light_block_add(surface, light_number, s_max, t_max);
    }
}

// Fills block_lights with the lightmaps and dynamic lights of one surface.
static void render_lightmap_blocks_fill(surface_memory_t *surface, int32_t size) {
    assert_true(surface != nullptr);
    assert_true(
        size > 0 && size <= static_cast<int32_t>(sizeof(block_lights) / sizeof(block_lights[0]))
    );
    uint8_t *lightmap = surface->samples;

    // set to full bright if no light data
    if (/* render_fullbright.value || */ !client_state.world_model->light_data) {
        for (int32_t i = 0; i < loop_bound_check(size, BLOCK_WIDTH * BLOCK_HEIGHT); i++) {
            block_lights[i] = 255 * 256;
        }
        return;
    }
    // clear to no light
    for (int32_t i = 0; i < loop_bound_check(size, BLOCK_WIDTH * BLOCK_HEIGHT); i++) {
        block_lights[i] = 0;
    }

    // add all the lightmaps
    if (lightmap) {
        for (int32_t maps = 0; maps < SURFACE_LIGHT_STYLES_MAX && surface->styles[maps] != 255;
             maps++) {
            const uint32_t scale =
                static_cast<uint32_t>(draw_light_style_value[surface->styles[maps]]);
            surface->cached_light[maps] = static_cast<int32_t>(scale); // 8.8 fraction
            for (int32_t i = 0; i < loop_bound_check(size, BLOCK_WIDTH * BLOCK_HEIGHT); i++) {
                block_lights[i] += lightmap[i] * scale;
            }
            lightmap += size; // skip to next lightmap
        }
    }

    // add all the dynamic lights
    if (surface->dynamic_light_frame == render_frame_count) {
        render_dynamic_lights_add(surface);
    }
}

/*
===============
render_lightmap_build

Combine and scale multiple lightmaps into the 8.8 format in blocklights
===============
*/
static void render_lightmap_build(surface_memory_t *surface, uint8_t *destination, int32_t stride) {
    assert_true(surface != nullptr && destination != nullptr);
    assert_true(stride > 0);

    surface->cached_dynamic_light = (surface->dynamic_light_frame == render_frame_count);

    const int32_t s_max = (surface->extents[0] >> 4) + 1;
    const int32_t t_max = (surface->extents[1] >> 4) + 1;
    // the extents come from the map; block_lights holds one block of the largest surface
    render_lightmap_blocks_fill(surface, s_max * t_max);

    // bound, invert, and shift
    switch (gl_lightmap_format) {
        case GL_RGBA: {
            stride -= (s_max << 2);
            const uint32_t *block = block_lights;
            for (int32_t i = 0; i < loop_bound_check(t_max, BLOCK_HEIGHT);
                 i++, destination += stride) {
                for (int32_t j = 0; j < loop_bound_check(s_max, BLOCK_WIDTH); j++) {
                    int32_t type = static_cast<int32_t>(*block++);
                    type >>= 7;
                    if (type > 255) {
                        type = 255;
                    }
                    destination[3] = static_cast<uint8_t>(255 - type);
                    destination += 4;
                }
            }
            break;
        }
        case GL_ALPHA:
        case GL_LUMINANCE:
        case GL_INTENSITY: {
            const uint32_t *block = block_lights;
            for (int32_t i = 0; i < loop_bound_check(t_max, BLOCK_HEIGHT);
                 i++, destination += stride) {
                for (int32_t j = 0; j < loop_bound_check(s_max, BLOCK_WIDTH); j++) {
                    int32_t type = static_cast<int32_t>(*block++);
                    type >>= 7;
                    if (type > 255) {
                        type = 255;
                    }
                    destination[j] = static_cast<uint8_t>(255 - type);
                }
            }
            break;
        }
        default:
            system_error("Bad lightmap format");
    }
}

/*
===============
render_texture_animation

Returns the proper texture for a given time and base texture
===============
*/
texture_t *render_texture_animation(texture_t *base) {
    assert_true(base != nullptr);
    assert_true(entity_current != nullptr);

    if (entity_current->frame) {
        if (base->alternate_animations) {
            base = base->alternate_animations;
        }
    }

    if (!base->animation_total) {
        return base;
    }

    int32_t relative = static_cast<int32_t>(client_state.time * 10) % base->animation_total;

    int32_t count = 0;
    for (int32_t iteration = 0; loop_iteration_check(
             base->animation_min > relative || base->animation_max <= relative, iteration, 100
         );
         iteration++) {
        base = base->animation_next;
        if (!base) {
            system_error("R_TextureAnimation: broken cycle");
        }
        if (++count > 100) {
            system_error("R_TextureAnimation: infinite cycle");
        }
    }

    assert_true(base != nullptr);
    return base;
}

/*
=============================================================

	BRUSH MODELS

=============================================================
*/

static void gl_water_polygon_draw(gl_polygon_t *polygon);
static void gl_water_polygon_lightmap_draw(gl_polygon_t *polygon);

static bool multitexture_enabled = false;

void gl_multitexture_disable(void) {
    assert_true(!multitexture_enabled || gl_multitexture_available);
    assert_true(lightmap_bytes >= 0 && lightmap_bytes <= 4);
    if (multitexture_enabled) {
        glDisable(GL_TEXTURE_2D);
        gl_texture_select(TEXTURE0_SGIS);
        multitexture_enabled = false;
    }
}

void gl_multitexture_enable(void) {
    assert_true(!multitexture_enabled || gl_multitexture_available);
    assert_true(lightmap_bytes >= 0 && lightmap_bytes <= 4);
    if (gl_multitexture_available) {
        gl_texture_select(TEXTURE1_SGIS);
        glEnable(GL_TEXTURE_2D);
        multitexture_enabled = true;
    }
}

/*
================
render_sequential_polygon_draw

Systems that have fast state and texture changes can
just do everything as it passes with no need to sort
================
*/
static void render_sequential_polygon_draw(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->texture_info != nullptr && surface->texture_info->texture != nullptr);

    //
    // subdivided water surface warp
    //
    if (surface->flags & SURFACE_DRAW_TURBULENCE) {
        gl_bind(surface->texture_info->texture->gl_texture_number);
        water_polygons_emit(surface);
        return;
    }

    //
    // subdivided sky warp
    //
    if (surface->flags & SURFACE_DRAW_SKY) {
        gl_bind(solid_sky_texture);
        speed_scale = static_cast<float>(real_time * 8);
        speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale));

        sky_polygons_emit(surface);

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl_bind(alpha_sky_texture);
        speed_scale = static_cast<float>(real_time * 16);
        speed_scale -= static_cast<float>(static_cast<int32_t>(speed_scale));
        sky_polygons_emit(surface);
        if (gl_lightmap_format == GL_LUMINANCE) {
            glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
        }

        glDisable(GL_BLEND);
    }

    //
    // underwater warped with lightmap
    //
    gl_polygon_t *polygon = surface->polygons;

    texture_t *texture = render_texture_animation(surface->texture_info->texture);
    gl_bind(texture->gl_texture_number);
    gl_water_polygon_draw(polygon);

    gl_bind(lightmap_textures + surface->lightmap_texture_number);
    glEnable(GL_BLEND);
    gl_water_polygon_lightmap_draw(polygon);
    glDisable(GL_BLEND);
}

/*
================
gl_water_polygon_draw

Warp the vertex coordinates
================
*/
static void gl_water_polygon_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(polygon->vertices_count > 0 && polygon->vertices_count <= MAP_FACE_EDGES_MAX);
    vector_3_t vertex_new;

    gl_multitexture_disable();

    glBegin(GL_TRIANGLE_FAN);
    float *vector = polygon->vertices[0];
    int32_t i;
    for (i = 0; i < loop_bound_check(polygon->vertices_count, MAP_FACE_EDGES_MAX);
         i++, vector += VERTEX_SIZE) {
        glTexCoord2f(vector[3], vector[4]);

        vertex_new[0] = static_cast<vector_component_t>(
            static_cast<double>(vector[0]) +
            8 * sin(static_cast<double>(vector[1]) * 0.05 + real_time) *
                sin(static_cast<double>(vector[2]) * 0.05 + real_time)
        );
        vertex_new[1] = static_cast<vector_component_t>(
            static_cast<double>(vector[1]) +
            8 * sin(static_cast<double>(vector[0]) * 0.05 + real_time) *
                sin(static_cast<double>(vector[2]) * 0.05 + real_time)
        );
        vertex_new[2] = vector[2];

        glVertex3fv(vertex_new);
    }
    glEnd();
}

static void gl_water_polygon_lightmap_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(polygon->vertices_count > 0 && polygon->vertices_count <= MAP_FACE_EDGES_MAX);
    vector_3_t vertex_new;

    gl_multitexture_disable();

    glBegin(GL_TRIANGLE_FAN);
    float *vector = polygon->vertices[0];
    int32_t i;
    for (i = 0; i < loop_bound_check(polygon->vertices_count, MAP_FACE_EDGES_MAX);
         i++, vector += VERTEX_SIZE) {
        glTexCoord2f(vector[5], vector[6]);

        vertex_new[0] = static_cast<vector_component_t>(
            static_cast<double>(vector[0]) +
            8 * sin(static_cast<double>(vector[1]) * 0.05 + real_time) *
                sin(static_cast<double>(vector[2]) * 0.05 + real_time)
        );
        vertex_new[1] = static_cast<vector_component_t>(
            static_cast<double>(vector[1]) +
            8 * sin(static_cast<double>(vector[0]) * 0.05 + real_time) *
                sin(static_cast<double>(vector[2]) * 0.05 + real_time)
        );
        vertex_new[2] = vector[2];

        glVertex3fv(vertex_new);
    }
    glEnd();
}

/*
================
gl_polygon_draw
================
*/
static void gl_polygon_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(polygon->vertices_count > 0 && polygon->vertices_count <= MAP_FACE_EDGES_MAX);

    glBegin(GL_POLYGON);
    float *vector = polygon->vertices[0];
    int32_t i;
    for (i = 0; i < loop_bound_check(polygon->vertices_count, MAP_FACE_EDGES_MAX);
         i++, vector += VERTEX_SIZE) {
        glTexCoord2f(vector[3], vector[4]);
        glVertex3fv(vector);
    }
    glEnd();
}

/*
================
render_lightmaps_blend
================
*/
// Uploads the changed rows of lightmap texture i, if it was modified.
static void render_lightmap_texture_upload(int32_t i) {
    assert_true(i >= 0 && i < LIGHTMAP_TEXTURES_MAX);
    assert_true(lightmap_bytes >= 1 && lightmap_bytes <= 4);
    if (!lightmap_modified[i]) {
        return;
    }
    lightmap_modified[i] = false;
    gl_rectangle_t *the_rectangle = &lightmap_rectangle_change[i];
    glTexSubImage2D(
        GL_TEXTURE_2D,
        0,
        0,
        the_rectangle->t,
        BLOCK_WIDTH,
        the_rectangle->h,
        static_cast<GLenum>(gl_lightmap_format),
        GL_UNSIGNED_BYTE,
        lightmaps + (i * BLOCK_HEIGHT + the_rectangle->t) * BLOCK_WIDTH * lightmap_bytes
    );
    the_rectangle->l = BLOCK_WIDTH;
    the_rectangle->t = BLOCK_HEIGHT;
    the_rectangle->h = 0;
    the_rectangle->w = 0;
}

// Draws every polygon chained on one lightmap texture.
static void render_lightmap_polygons_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(render_view_leaf != nullptr);
    for (int32_t iteration = 0; loop_iteration_check(polygon, iteration, MAP_FACES_MAX);
         iteration++, polygon = polygon->chain) {
        //			if (p->flags & SURFACE_UNDERWATER)
        //				gl_water_polygon_lightmap_draw (p);
        if (((render_view_leaf->contents == CONTENTS_EMPTY &&
              (polygon->flags & SURFACE_UNDERWATER)) ||
             (render_view_leaf->contents != CONTENTS_EMPTY &&
              !(polygon->flags & SURFACE_UNDERWATER))) &&
            !(polygon->flags & SURFACE_DO_NOT_WARP)) {
            gl_water_polygon_lightmap_draw(polygon);
        } else {
            glBegin(GL_POLYGON);
            float *vector = polygon->vertices[0];
            for (int32_t j = 0; j < loop_bound_check(polygon->vertices_count, MAP_FACE_EDGES_MAX);
                 j++, vector += VERTEX_SIZE) {
                glTexCoord2f(vector[5], vector[6]);
                glVertex3fv(vector);
            }
            glEnd();
        }
    }
}

static void render_lightmaps_blend(void) {
    assert_true(render_view_leaf != nullptr);
    assert_true(lightmap_bytes >= 1 && lightmap_bytes <= 4);
    if (!static_cast<bool>(gl_texture_sort.value)) {
        return;
    }

    glDepthMask(0); // don't bother writing Z

    if (gl_lightmap_format == GL_LUMINANCE) {
        glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
    } else if (gl_lightmap_format == GL_INTENSITY) {
        glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glColor4f(0, 0, 0, 1);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    if (!static_cast<bool>(render_lightmap.value)) {
        glEnable(GL_BLEND);
    }

    for (int32_t i = 0; i < LIGHTMAP_TEXTURES_MAX; i++) {
        gl_polygon_t *polygon = lightmap_polygons[i];
        if (!polygon) {
            continue;
        }
        gl_bind(lightmap_textures + i);
        render_lightmap_texture_upload(i);
        render_lightmap_polygons_draw(polygon);
    }

    glDisable(GL_BLEND);
    if (gl_lightmap_format == GL_LUMINANCE) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else if (gl_lightmap_format == GL_INTENSITY) {
        glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        glColor4f(1, 1, 1, 1);
    }

    glDepthMask(1); // back to normal Z buffering
}

// Rebuilds the lightmap of a face whose light styles or dynamic lights changed,
// and grows the changed rectangle of its lightmap texture to cover it.
static void render_lightmap_modified_check(surface_memory_t *face) {
    assert_true(face != nullptr);
    assert_true(
        face->lightmap_texture_number >= 0 && face->lightmap_texture_number < LIGHTMAP_TEXTURES_MAX
    );

    // check for lightmap modification
    bool light_style_changed = false;
    for (int32_t maps = 0; maps < SURFACE_LIGHT_STYLES_MAX && face->styles[maps] != 255; maps++) {
        if (draw_light_style_value[face->styles[maps]] != face->cached_light[maps]) {
            light_style_changed = true;
            break;
        }
    }

    if (light_style_changed || face->dynamic_light_frame == render_frame_count // dynamic this frame
        || face->cached_dynamic_light)                                         // dynamic previously
    {
        if (static_cast<bool>(render_dynamic.value)) {
            lightmap_modified[face->lightmap_texture_number] = true;
            gl_rectangle_t *the_rectangle =
                &lightmap_rectangle_change[face->lightmap_texture_number];
            if (face->light_t < the_rectangle->t) {
                if (the_rectangle->h) {
                    the_rectangle->h += the_rectangle->t - face->light_t;
                }
                the_rectangle->t = static_cast<uint8_t>(face->light_t);
            }
            if (face->light_s < the_rectangle->l) {
                if (the_rectangle->w) {
                    the_rectangle->w += the_rectangle->l - face->light_s;
                }
                the_rectangle->l = static_cast<uint8_t>(face->light_s);
            }
            int32_t s_max = (face->extents[0] >> 4) + 1;
            int32_t t_max = (face->extents[1] >> 4) + 1;
            if ((the_rectangle->w + the_rectangle->l) < (face->light_s + s_max)) {
                the_rectangle->w = static_cast<uint8_t>((face->light_s - the_rectangle->l) + s_max);
            }
            if ((the_rectangle->h + the_rectangle->t) < (face->light_t + t_max)) {
                the_rectangle->h = static_cast<uint8_t>((face->light_t - the_rectangle->t) + t_max);
            }
            uint8_t *base;
            base = lightmaps +
                   face->lightmap_texture_number * lightmap_bytes * BLOCK_WIDTH * BLOCK_HEIGHT;
            base += face->light_t * BLOCK_WIDTH * lightmap_bytes + face->light_s * lightmap_bytes;
            render_lightmap_build(face, base, BLOCK_WIDTH * lightmap_bytes);
        }
    }
}

/*
================
render_brush_polygon
================
*/
void render_brush_polygon(surface_memory_t *face) {
    assert_true(face != nullptr);
    assert_true(
        face->lightmap_texture_number >= 0 && face->lightmap_texture_number < LIGHTMAP_TEXTURES_MAX
    );
    assert_true(render_view_leaf != nullptr);
    brush_polygons_count++;

    if (face->flags & SURFACE_DRAW_SKY) { // warp texture, no lightmaps
        both_sky_layers_emit(face);
        return;
    }

    texture_t *texture = render_texture_animation(face->texture_info->texture);
    gl_bind(texture->gl_texture_number);

    if (face->flags & SURFACE_DRAW_TURBULENCE) { // warp texture, no lightmaps
        water_polygons_emit(face);
        return;
    }

    if (((render_view_leaf->contents == CONTENTS_EMPTY && (face->flags & SURFACE_UNDERWATER)) ||
         (render_view_leaf->contents != CONTENTS_EMPTY && !(face->flags & SURFACE_UNDERWATER))) &&
        !(face->flags & SURFACE_DO_NOT_WARP)) {
        gl_water_polygon_draw(face->polygons);
    } else {
        gl_polygon_draw(face->polygons);
    }

    // add the poly to the proper lightmap chain

    assert_true(face->polygons != nullptr);
    face->polygons->chain = lightmap_polygons[face->lightmap_texture_number];
    lightmap_polygons[face->lightmap_texture_number] = face->polygons;

    render_lightmap_modified_check(face);
}

/*
================
render_mirror_chain
================
*/
static void render_mirror_chain(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->plane != nullptr);
    if (mirror) {
        return;
    }
    mirror = true;
    mirror_plane = surface->plane;
}

/*
================
render_water_surfaces_draw
================
*/
// Draws the water chain without texture sorting, one bind per surface.
static void render_water_chain_draw(void) {
    assert_true(water_chain != nullptr);
    assert_true(client_state.world_model != nullptr);
    surface_memory_t *surface = water_chain;
    for (int32_t iteration = 0; loop_iteration_check(surface, iteration, MAP_FACES_MAX);
         iteration++, surface = surface->texture_chain) {
        gl_bind(surface->texture_info->texture->gl_texture_number);
        water_polygons_emit(surface);
    }

    water_chain = NULL;
}

// Draws the water surfaces chained on each texture of the world model.
static void render_water_textures_draw(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(client_state.world_model->textures_count >= 0);
    for (int32_t i = 0;
         i < loop_bound_check(client_state.world_model->textures_count, MAP_MIPMAP_TEXTURE_MAX);
         i++) {
        texture_t *texture = client_state.world_model->textures[i].texture;
        if (!texture) {
            continue;
        }
        surface_memory_t *surface = texture->texture_chain;
        if (!surface) {
            continue;
        }
        if (!(surface->flags & SURFACE_DRAW_TURBULENCE)) {
            continue;
        }

        // set modulate mode explicitly

        gl_bind(texture->gl_texture_number);

        for (int32_t iteration = 0; loop_iteration_check(surface, iteration, MAP_FACES_MAX);
             iteration++, surface = surface->texture_chain) {
            water_polygons_emit(surface);
        }

        texture->texture_chain = NULL;
    }
}

void render_water_surfaces_draw(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(
        client_state.world_model->textures_count >= 0 &&
        client_state.world_model->textures_count <= MAP_MIPMAP_TEXTURE_MAX
    );
    if (static_cast<double>(render_water_alpha.value) == 1.0 &&
        static_cast<bool>(gl_texture_sort.value)) {
        return;
    }

    //
    // go back to the world matrix
    //

    glLoadMatrixf(render_world_matrix);

    if (static_cast<double>(render_water_alpha.value) < 1.0) {
        glEnable(GL_BLEND);
        glColor4f(1, 1, 1, render_water_alpha.value);
        glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }

    if (!static_cast<bool>(gl_texture_sort.value)) {
        if (!water_chain) {
            return;
        }
        render_water_chain_draw();
    } else {
        render_water_textures_draw();
    }

    if (static_cast<double>(render_water_alpha.value) < 1.0) {
        glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);

        glColor4f(1, 1, 1, 1);
        glDisable(GL_BLEND);
    }
}

/*
================
texture_chains_draw
================
*/
static void texture_chains_draw(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(
        client_state.world_model->textures_count >= 0 &&
        client_state.world_model->textures_count <= MAP_MIPMAP_TEXTURE_MAX
    );

    if (!static_cast<bool>(gl_texture_sort.value)) {
        gl_multitexture_disable();

        if (sky_chain) {
            render_sky_chain_draw(sky_chain);
            sky_chain = NULL;
        }

        return;
    }

    int32_t i;
    for (i = 0;
         i < loop_bound_check(client_state.world_model->textures_count, MAP_MIPMAP_TEXTURE_MAX);
         i++) {
        texture_t *texture = client_state.world_model->textures[i].texture;
        if (!texture) {
            continue;
        }
        surface_memory_t *surface = texture->texture_chain;
        if (!surface) {
            continue;
        }
        if (i == sky_texture_number) {
            render_sky_chain_draw(surface);
        } else if (i == mirror_texture_number &&
                   static_cast<double>(render_mirror_alpha.value) != 1.0) {
            render_mirror_chain(surface);
            continue;
        } else {
            if ((surface->flags & SURFACE_DRAW_TURBULENCE) &&
                static_cast<double>(render_water_alpha.value) != 1.0) {
                continue; // draw translucent water later
            }
            for (int32_t iteration = 0; loop_iteration_check(surface, iteration, MAP_FACES_MAX);
                 iteration++, surface = surface->texture_chain) {
                render_brush_polygon(surface);
            }
        }

        texture->texture_chain = NULL;
    }
}

/*
=================
render_brush_model_draw
=================
*/
// Culls-box bounds of a brush entity.  Returns whether the entity is rotated.
[[nodiscard]] static bool
render_brush_model_bounds(const client_entity_t *entity, vector_3_t minimums, vector_3_t maximums) {
    assert_true(entity != nullptr && entity->model != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    const model_t *client_model = entity->model;
    if (static_cast<bool>(entity->angles[0]) || static_cast<bool>(entity->angles[1]) ||
        static_cast<bool>(entity->angles[2])) {
        for (int32_t i = 0; i < 3; i++) {
            minimums[i] = entity->origin[i] - client_model->radius;
            maximums[i] = entity->origin[i] + client_model->radius;
        }
        return true;
    }
    vector_add(entity->origin, client_model->minimums, minimums);
    vector_add(entity->origin, client_model->maximums, maximums);
    return false;
}

// Marks the world lights that touch a brush entity that is not instanced.
static void render_brush_model_lights_mark(const model_t *client_model) {
    assert_true(client_model != nullptr);
    assert_true(client_model->nodes != nullptr);
    // calculate dynamic lighting for bmodel if it's not an
    // instanced model
    if (client_model->model_surface_first != 0 && !static_cast<bool>(gl_flash_blend.value)) {
        for (int32_t k = 0; k < DYNAMIC_LIGHTS_MAX; k++) {
            if ((static_cast<double>(client_dynamic_lights[k].die) < client_state.time) ||
                (!static_cast<bool>(client_dynamic_lights[k].radius))) {
                continue;
            }

            render_mark_lights(
                &client_dynamic_lights[k],
                1 << k,
                client_model->nodes + client_model->hulls[0].clip_node_first
            );
        }
    }
}

// Draws the front facing surfaces of a brush entity.
static void render_brush_model_surfaces_draw(const model_t *client_model) {
    assert_true(client_model != nullptr);
    assert_true(client_model->model_surface_first >= 0 && client_model->model_surfaces_count >= 0);
    surface_memory_t *surface = &client_model->surfaces[client_model->model_surface_first];
    for (int32_t i = 0; i < loop_bound_check(client_model->model_surfaces_count, MAP_FACES_MAX);
         i++, surface++) {
        // find which side of the node we are on
        const plane_memory_t *plane = surface->plane;

        const float dot = vector_dot(model_origin, plane->normal) - plane->distance;

        // draw the polygon
        if (((surface->flags & SURFACE_PLANE_BACK) &&
             (static_cast<double>(dot) < -BACK_FACE_EPSILON)) ||
            (!(surface->flags & SURFACE_PLANE_BACK) &&
             (static_cast<double>(dot) > BACK_FACE_EPSILON))) {
            if (static_cast<bool>(gl_texture_sort.value)) {
                render_brush_polygon(surface);
            } else {
                render_sequential_polygon_draw(surface);
            }
        }
    }
}

void render_brush_model_draw(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity->model != nullptr && entity->model->surfaces != nullptr);

    entity_current = entity;
    texture_current = -1;

    model_t *client_model = entity->model;

    vector_3_t maximums;
    vector_3_t minimums;
    const bool rotated = render_brush_model_bounds(entity, minimums, maximums);

    if (render_cull_box(minimums, maximums)) {
        return;
    }

    glColor3f(1, 1, 1);
    memory_set(static_cast<void *>(lightmap_polygons), 0, sizeof(lightmap_polygons));

    vector_subtract(render_refresh_definition.view_origin, entity->origin, model_origin);
    if (rotated) {
        vector_3_t temporary;
        vector_3_t forward;
        vector_3_t right;
        vector_3_t up;

        vector_copy(model_origin, temporary);
        angle_vectors(entity->angles, forward, right, up);
        model_origin[0] = vector_dot(temporary, forward);
        model_origin[1] = -vector_dot(temporary, right);
        model_origin[2] = vector_dot(temporary, up);
    }

    render_brush_model_lights_mark(client_model);

    glPushMatrix();
    entity->angles[0] = -entity->angles[0]; // stupid quake bug
    render_rotate_for_entity(entity);
    entity->angles[0] = -entity->angles[0]; // stupid quake bug

    //
    // draw texture
    //
    render_brush_model_surfaces_draw(client_model);

    render_lightmaps_blend();

    glPopMatrix();
}

/*
=============================================================

	WORLD MODEL

=============================================================
*/

/*
================
render_recursive_world_node
================
*/
// A node whose front side is being drawn; its own surfaces and its back side
// are still pending.
struct world_node_frame_t {
    node_memory_t *node;
    double dot;
    int32_t side;
};

// The open frames are the nodes on one root-to-leaf path: at most
// MAP_NODES_MAX.  Each node is visited at most once, leaves included, so a
// walk takes at most 2 * MAP_NODES_MAX + 1 steps.
enum {
    WORLD_NODE_DEPTH_MAX = MAP_NODES_MAX,
    WORLD_NODE_STEPS_MAX = 2 * MAP_NODES_MAX + 1
};

static world_node_frame_t world_node_stack[WORLD_NODE_DEPTH_MAX];

// Draws the leaf, or says that the node is not to be walked
[[nodiscard]] static bool render_world_node_leaf(node_memory_t *node) {
    assert_true(node != nullptr);
    assert_true(render_view_leaf != nullptr);

    if (node->contents == CONTENTS_SOLID) {
        return true; // solid
    }

    if (node->visible_frame != render_visible_frame_count) {
        return true;
    }
    if (render_cull_box(node->minimums_maximums, node->minimums_maximums + 3)) {
        return true;
    }

    // if a leaf node, draw stuff
    if (node->contents < 0) {
        leaf_memory_t *leaf = reinterpret_cast<leaf_memory_t *>(node);

        surface_slot_t *mark = leaf->mark_surface_first;
        int32_t character = leaf->mark_surfaces_count;
        assert_true(character >= 0 && character <= MAP_MARK_SURFACES_MAX);

        if (character) {
            for (int32_t iteration = 0; loop_iteration_check(
                     iteration == 0 || (--character) != 0, iteration, MAP_MARK_SURFACES_MAX
                 );
                 iteration++) {
                mark->surface->visible_frame = render_frame_count;
                mark++;
            }
        }

        // deal with model fragments in this leaf
        if (leaf->entity_fragments) {
            render_entity_fragments_store(leaf->entity_fragments);
        }

        return true;
    }
    return false;
}

// The distance of the view from the node's plane
[[nodiscard]] static double render_world_node_dot(node_memory_t *node) {
    assert_true(node != nullptr && node->plane != nullptr);
    assert_true(node->contents >= 0);
    plane_memory_t *plane = node->plane;
    double dot;

    // find which side of the node we are on
    switch (plane->type) {
        case PLANE_X:
            dot = static_cast<double>(model_origin[0] - plane->distance);
            break;
        case PLANE_Y:
            dot = static_cast<double>(model_origin[1] - plane->distance);
            break;
        case PLANE_Z:
            dot = static_cast<double>(model_origin[2] - plane->distance);
            break;
        default:
            dot = static_cast<double>(vector_dot(model_origin, plane->normal) - plane->distance);
            break;
    }

    return dot;
}

// Puts one visible world surface on the chain its kind draws from, or draws it.
static void render_world_surface_queue(surface_memory_t *surface, double dot) {
    assert_true(surface != nullptr);
    assert_true(client_state.world_model != nullptr);
    // don't backface underwater surfaces, because they warp
    //				if ( !(surf->flags & SURFACE_UNDERWATER) && ( (dot < 0) ^ !!(surf->flags & SURFACE_PLANE_BACK)) )
    //					continue;		// wrong side
    if ((((render_view_leaf->contents != CONTENTS_EMPTY ||
           !(surface->flags & SURFACE_UNDERWATER)) &&
          (render_view_leaf->contents == CONTENTS_EMPTY ||
           (surface->flags & SURFACE_UNDERWATER))) ||
         (surface->flags & SURFACE_DO_NOT_WARP)) &&
        ((dot < 0) ^ ((surface->flags & SURFACE_PLANE_BACK) != 0))) {
        return; // wrong side
    }

    // if sorting by texture, just store it out
    if (static_cast<bool>(gl_texture_sort.value)) {
        if (!mirror || surface->texture_info->texture !=
                           client_state.world_model->textures[mirror_texture_number].texture) {
            surface->texture_chain = surface->texture_info->texture->texture_chain;
            surface->texture_info->texture->texture_chain = surface;
        }
    } else if (surface->flags & SURFACE_DRAW_SKY) {
        surface->texture_chain = sky_chain;
        sky_chain = surface;
    } else if (surface->flags & SURFACE_DRAW_TURBULENCE) {
        surface->texture_chain = water_chain;
        water_chain = surface;
    } else {
        render_sequential_polygon_draw(surface);
    }
}

// Draws the surfaces of the node.  Returns the side to take next, which is
// SURFACE_PLANE_BACK or 0 whenever the node has surfaces and the view is not
// within BACK_FACE_EPSILON of its plane.
[[nodiscard]] static int32_t
render_world_node_surfaces(node_memory_t *node, double dot, int32_t side) {
    assert_true(node != nullptr);
    assert_true(side == 0 || side == 1);
    assert_true(client_state.world_model != nullptr);

    // draw stuff
    int32_t character = node->surfaces_count;

    if (character) {
        surface_memory_t *surface = client_state.world_model->surfaces + node->surface_first;

        if (dot < 0 - BACK_FACE_EPSILON) {
            side = SURFACE_PLANE_BACK;
        } else if (dot > BACK_FACE_EPSILON) {
            side = 0;
        }
        for (int32_t iteration = 0; loop_iteration_check(character, iteration, MAP_FACES_MAX);
             iteration++, character--, surface++) {
            if (surface->visible_frame != render_frame_count) {
                continue;
            }
            render_world_surface_queue(surface, dot);
        }
    }
    assert_true(side == 0 || side == 1 || side == SURFACE_PLANE_BACK);
    return side;
}

static void render_recursive_world_node(node_memory_t *root) {
    assert_true(root != nullptr);
    assert_true(client_state.world_model != nullptr);
    node_memory_t *node = root;
    int32_t depth = 0;

    for (int32_t step = 0; step < WORLD_NODE_STEPS_MAX; step++) {
        assert_true(node != nullptr);
        if (render_world_node_leaf(node)) {
            // done with this node: draw the surfaces of the pending parent,
            // then its back side
            if (depth == 0) {
                return;
            }
            world_node_frame_t *frame = &world_node_stack[--depth];
            int32_t side = render_world_node_surfaces(frame->node, frame->dot, frame->side);
            node = frame->node->children[side == 0 ? 1 : 0];
            continue;
        }

        // node is just a decision point, so go down the apropriate sides

        // find which side of the node we are on
        double dot = render_world_node_dot(node);
        int32_t side = (dot >= 0) ? 0 : 1;

        // recurse down the children, front side first
        if (depth >= WORLD_NODE_DEPTH_MAX) {
            system_error("R_RecursiveWorldNode: node stack overflow");
        }
        world_node_frame_t *frame = &world_node_stack[depth++];
        frame->node = node;
        frame->dot = dot;
        frame->side = side;
        node = node->children[side];
    }
    system_error("R_RecursiveWorldNode: step limit exceeded");
}

/*
=============
render_world_draw
=============
*/
void render_world_draw(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(client_state.world_model->nodes != nullptr);
    // static: entity_current keeps pointing at it after this function returns
    static client_entity_t entity;

    memory_set(&entity, 0, sizeof(entity));
    entity.model = client_state.world_model;

    vector_copy(render_refresh_definition.view_origin, model_origin);

    entity_current = &entity;
    texture_current = -1;

    glColor3f(1, 1, 1);
    memory_set(static_cast<void *>(lightmap_polygons), 0, sizeof(lightmap_polygons));

    render_recursive_world_node(client_state.world_model->nodes);

    texture_chains_draw();

    render_lightmaps_blend();
}

/*
===============
render_mark_leaves
===============
*/
void render_mark_leaves(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(
        client_state.world_model->leafs_count >= 0 &&
        client_state.world_model->leafs_count <= MAP_LEAFS_MAX
    );

    if (render_view_leaf_old == render_view_leaf &&
        !static_cast<bool>(render_no_visibility.value)) {
        return;
    }

    if (mirror) {
        return;
    }

    render_visible_frame_count++;
    render_view_leaf_old = render_view_leaf;

    uint8_t *visibility;
    if (static_cast<bool>(render_no_visibility.value)) {
        uint8_t solid[4096];
        visibility = solid;
        memory_set(
            solid, 0xff, static_cast<size_t>((client_state.world_model->leafs_count + 7) >> 3)
        );
    } else {
        visibility = model_leaf_pvs(render_view_leaf, client_state.world_model);
    }

    for (int32_t i = 0; i < loop_bound_check(client_state.world_model->leafs_count, MAP_LEAFS_MAX);
         i++) {
        if (visibility[i >> 3] & (1 << (i & 7))) {
            node_memory_t *node =
                reinterpret_cast<node_memory_t *>(&client_state.world_model->leafs[i + 1]);
            for (int32_t iteration = 0; loop_iteration_check(
                     iteration == 0 || (node != nullptr), iteration, MAP_NODES_MAX
                 );
                 iteration++) {
                if (node->visible_frame == render_visible_frame_count) {
                    break;
                }
                node->visible_frame = render_visible_frame_count;
                node = node->parent;
            }
        }
    }
}

/*
=============================================================================

  LIGHTMAP ALLOCATION

=============================================================================
*/

// returns a texture number and the position inside it
[[nodiscard]] static int32_t block_allocate(int32_t width, int32_t handle, int32_t *x, int32_t *y) {
    assert_true(x != nullptr && y != nullptr);
    assert_true(width >= 1 && width <= BLOCK_WIDTH);
    assert_true(handle >= 1 && handle <= BLOCK_HEIGHT);
    int32_t i;
    int32_t j;

    for (int32_t texture_number = 0; texture_number < LIGHTMAP_TEXTURES_MAX; texture_number++) {
        int32_t best = BLOCK_HEIGHT;

        for (i = 0; i < loop_bound_check(BLOCK_WIDTH - width, BLOCK_WIDTH); i++) {
            int32_t best_2 = 0;

            for (j = 0; j < loop_bound_check(width, BLOCK_WIDTH); j++) {
                if (allocated[texture_number][i + j] >= best) {
                    break;
                }
                if (allocated[texture_number][i + j] > best_2) {
                    best_2 = allocated[texture_number][i + j];
                }
            }
            if (j == width) { // this is a valid spot
                *x = i;
                *y = best = best_2;
            }
        }

        if (best + handle > BLOCK_HEIGHT) {
            continue;
        }

        assert_true(*x >= 0 && *x + width <= BLOCK_WIDTH);
        for (i = 0; i < loop_bound_check(width, BLOCK_WIDTH); i++) {
            allocated[texture_number][*x + i] = best + handle;
        }

        assert_true(texture_number >= 0 && texture_number < LIGHTMAP_TEXTURES_MAX);
        return texture_number;
    }

    system_error("AllocBlock: full");
}

static vertex_memory_t *render_vertex_base_current;
static model_t *model_current;

static int32_t collinear_eliminated_count;

/*
================
surface_display_list_build
================
*/
// Sets the texture (3, 4) and lightmap (5, 6) coordinates of one polygon
// vertex, after the position in result[0..2].
static void
surface_vertex_coordinates_set(const surface_memory_t *face, const float *vector, float *result) {
    assert_true(face != nullptr && face->texture_info != nullptr);
    assert_true(vector != nullptr && result != nullptr);
    float coordinate_s =
        vector_dot(vector, face->texture_info->vectors[0]) + face->texture_info->vectors[0][3];
    coordinate_s /= static_cast<float>(face->texture_info->texture->width);

    float time =
        vector_dot(vector, face->texture_info->vectors[1]) + face->texture_info->vectors[1][3];
    time /= static_cast<float>(face->texture_info->texture->height);

    vector_copy(vector, result);
    result[3] = coordinate_s;
    result[4] = time;

    //
    // lightmap texture coordinates
    //
    coordinate_s =
        vector_dot(vector, face->texture_info->vectors[0]) + face->texture_info->vectors[0][3];
    coordinate_s -= static_cast<float>(face->texture_minimums[0]);
    coordinate_s += static_cast<float>(face->light_s * 16);
    coordinate_s += 8;
    coordinate_s /= BLOCK_WIDTH * 16; //fa->texinfo->texture->width;

    time = vector_dot(vector, face->texture_info->vectors[1]) + face->texture_info->vectors[1][3];
    time -= static_cast<float>(face->texture_minimums[1]);
    time += static_cast<float>(face->light_t * 16);
    time += 8;
    time /= BLOCK_HEIGHT * 16; //fa->texinfo->texture->height;

    result[5] = coordinate_s;
    result[6] = time;
}

// Fills the polygon's vertices with positions, texture and lightmap coordinates.
static void surface_polygon_vertices_fill(
    const surface_memory_t *face, gl_polygon_t *polygon, int32_t light_vertex_count
) {
    assert_true(face != nullptr && polygon != nullptr);
    assert_true(light_vertex_count >= 3 && light_vertex_count <= MAP_FACE_EDGES_MAX);
    const edge_memory_t *edges = model_current->edges;
    for (int32_t i = 0; i < loop_bound_check(light_vertex_count, MAP_FACE_EDGES_MAX); i++) {
        assert_true(
            face->edge_first >= 0 && face->edge_first + i < model_current->surface_edges_count
        );
        const int32_t light_index = model_current->surface_edges[face->edge_first + i];
        // the edge numbers come from the map file: reject one that names no edge
        assert_true(
            light_index > -model_current->edges_count && light_index < model_current->edges_count
        );

        const edge_memory_t *render_edge_pointer;
        const float *vector;
        if (light_index > 0) {
            render_edge_pointer = &edges[light_index];
            vector = render_vertex_base_current[render_edge_pointer->v[0]].position;
        } else {
            render_edge_pointer = &edges[-light_index];
            vector = render_vertex_base_current[render_edge_pointer->v[1]].position;
        }
        assert_true(
            render_edge_pointer->v[0] < model_current->vertices_count &&
            render_edge_pointer->v[1] < model_current->vertices_count
        );
        surface_vertex_coordinates_set(face, vector, polygon->vertices[i]);
    }
}

// Removes co-linear points from the polygon.  Returns the new vertex count.
[[nodiscard]] static int32_t
surface_polygon_collinear_remove(gl_polygon_t *polygon, int32_t light_vertex_count) {
    assert_true(polygon != nullptr);
    assert_true(light_vertex_count >= 3 && light_vertex_count <= MAP_FACE_EDGES_MAX);
    for (int32_t i = 0; i < loop_bound_check(light_vertex_count, MAP_FACE_EDGES_MAX); ++i) {
        vector_3_t vector_1;
        vector_3_t vector_2;
        float *previous = polygon->vertices[(i + light_vertex_count - 1) % light_vertex_count];
        float *this_item = polygon->vertices[i];
        float *next = polygon->vertices[(i + 1) % light_vertex_count];

        vector_subtract(this_item, previous, vector_1);
        vector_normalize_direction(vector_1);
        vector_subtract(next, previous, vector_2);
        vector_normalize_direction(vector_2);

        // skip co-linear points
        constexpr double COLLINEAR_EPSILON = 0.001;
        if ((fabs(static_cast<double>(vector_1[0] - vector_2[0])) <= COLLINEAR_EPSILON) &&
            (fabs(static_cast<double>(vector_1[1] - vector_2[1])) <= COLLINEAR_EPSILON) &&
            (fabs(static_cast<double>(vector_1[2] - vector_2[2])) <= COLLINEAR_EPSILON)) {
            for (int32_t j = i + 1; j < loop_bound_check(light_vertex_count, MAP_FACE_EDGES_MAX);
                 ++j) {
                for (int32_t k = 0; k < VERTEX_SIZE; ++k) {
                    polygon->vertices[j - 1][k] = polygon->vertices[j][k];
                }
            }
            --light_vertex_count;
            ++collinear_eliminated_count;
            // retry next vertex next time, which is now current vertex
            --i;
        }
    }
    return light_vertex_count;
}

static void surface_display_list_build(surface_memory_t *face) {
    assert_true(face != nullptr && model_current != nullptr);
    assert_true(face->edges_count >= 3 && face->edges_count <= MAP_FACE_EDGES_MAX);
    assert_true(face->texture_info != nullptr);

    // reconstruct the polygon
    int32_t light_vertex_count = face->edges_count;

    //
    // draw texture
    //
    gl_polygon_t *polygon = static_cast<gl_polygon_t *>(hunk_allocate(
        static_cast<int32_t>(
            sizeof(gl_polygon_t) +
            static_cast<uint32_t>((light_vertex_count - 4) * VERTEX_SIZE) * sizeof(float)
        )
    ));
    polygon->next = face->polygons;
    polygon->flags = face->flags;
    face->polygons = polygon;
    polygon->vertices_count = light_vertex_count;

    surface_polygon_vertices_fill(face, polygon, light_vertex_count);

    //
    // remove co-linear points - Ed
    //
    if (!static_cast<bool>(gl_keep_tjunctions.value) && !(face->flags & SURFACE_UNDERWATER)) {
        light_vertex_count = surface_polygon_collinear_remove(polygon, light_vertex_count);
    }
    polygon->vertices_count = light_vertex_count;
}

/*
========================
gl_surface_lightmap_create
========================
*/
static void gl_surface_lightmap_create(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(lightmap_bytes >= 1 && lightmap_bytes <= 4);

    if (surface->flags & (SURFACE_DRAW_SKY | SURFACE_DRAW_TURBULENCE)) {
        return;
    }

    int32_t s_max = (surface->extents[0] >> 4) + 1;
    int32_t t_max = (surface->extents[1] >> 4) + 1;

    surface->lightmap_texture_number =
        block_allocate(s_max, t_max, &surface->light_s, &surface->light_t);
    assert_true(
        surface->lightmap_texture_number >= 0 &&
        surface->lightmap_texture_number < LIGHTMAP_TEXTURES_MAX
    );
    assert_true(surface->light_s >= 0 && surface->light_s + s_max <= BLOCK_WIDTH);
    uint8_t *base;
    base =
        lightmaps + surface->lightmap_texture_number * lightmap_bytes * BLOCK_WIDTH * BLOCK_HEIGHT;
    base += (surface->light_t * BLOCK_WIDTH + surface->light_s) * lightmap_bytes;
    render_lightmap_build(surface, base, BLOCK_WIDTH * lightmap_bytes);
}

/*
==================
gl_lightmaps_build

Builds the lightmap texture
with all the surfaces from all brush models
==================
*/
// Chooses the lightmap texture format from the command line and sets the
// bytes per lightmap pixel to match.
static void gl_lightmap_format_select(void) {
    assert_true(lightmap_bytes >= 0);
    assert_true(MODELS_MAX > 1);
    gl_lightmap_format = GL_LUMINANCE;
    if (argument_find("-lm_1")) {
        gl_lightmap_format = GL_LUMINANCE;
    }
    if (argument_find("-lm_a")) {
        gl_lightmap_format = GL_ALPHA;
    }
    if (argument_find("-lm_i")) {
        gl_lightmap_format = GL_INTENSITY;
    }
    if (argument_find("-lm_2")) {
        gl_lightmap_format = GL_RGBA4;
    }
    if (argument_find("-lm_4")) {
        gl_lightmap_format = GL_RGBA;
    }

    switch (gl_lightmap_format) {
        case GL_RGBA:
            lightmap_bytes = 4;
            break;
        case GL_RGBA4:
            lightmap_bytes = 2;
            break;
        case GL_LUMINANCE:
        case GL_INTENSITY:
        case GL_ALPHA:
            lightmap_bytes = 1;
            break;
        default:
            break;
    }
}

// Uploads every lightmap texture that was filled.
static void gl_lightmaps_upload(void) {
    assert_true(lightmap_textures >= 0);
    assert_true(lightmap_bytes >= 1 && lightmap_bytes <= 4);
    for (int32_t i = 0; i < LIGHTMAP_TEXTURES_MAX; i++) {
        if (!allocated[i][0]) {
            break; // no more used
        }
        lightmap_modified[i] = false;
        lightmap_rectangle_change[i].l = BLOCK_WIDTH;
        lightmap_rectangle_change[i].t = BLOCK_HEIGHT;
        lightmap_rectangle_change[i].w = 0;
        lightmap_rectangle_change[i].h = 0;
        gl_bind(lightmap_textures + i);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            lightmap_bytes,
            BLOCK_WIDTH,
            BLOCK_HEIGHT,
            0,
            static_cast<GLenum>(gl_lightmap_format),
            GL_UNSIGNED_BYTE,
            lightmaps + i * BLOCK_WIDTH * BLOCK_HEIGHT * lightmap_bytes
        );
    }
}

void gl_lightmaps_build(void) {
    assert_true(texture_extension_number >= 0);
    assert_true(client_state.world_model != nullptr);

    memory_set(allocated, 0, sizeof(allocated));

    render_frame_count = 1; // no dlightcache

    if (!lightmap_textures) {
        lightmap_textures = texture_extension_number;
        texture_extension_number += LIGHTMAP_TEXTURES_MAX;
    }

    gl_lightmap_format_select();

    assert_true(lightmap_bytes >= 1 && lightmap_bytes <= 4);
    for (int32_t j = 1; j < MODELS_MAX; j++) {
        model_t *model = client_state.model_precache[j];
        if (!model) {
            break;
        }
        if (model->name[0] == '*') {
            continue;
        }
        render_vertex_base_current = model->vertices;
        model_current = model;
        for (int32_t i = 0; i < loop_bound_check(model->surfaces_count, MAP_FACES_MAX); i++) {
            gl_surface_lightmap_create(model->surfaces + i);
            if (model->surfaces[i].flags & SURFACE_DRAW_TURBULENCE) {
                continue;
            }
            if (model->surfaces[i].flags & SURFACE_DRAW_SKY) {
                continue;
            }
            surface_display_list_build(model->surfaces + i);
        }
    }

    if (!static_cast<bool>(gl_texture_sort.value)) {
        gl_texture_select(TEXTURE1_SGIS);
    }

    //
    // upload all lightmaps that were filled
    //
    gl_lightmaps_upload();

    if (!static_cast<bool>(gl_texture_sort.value)) {
        gl_texture_select(TEXTURE0_SGIS);
    }
}
