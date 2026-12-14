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
// gl_render_surface.cpp: surface-related refresh code

#include "quake_definitions.h"

int32_t sky_texture_number;

static int32_t lightmap_bytes; // 1, 2, or 4

static int32_t lightmap_textures;

// A surface's lightmap is at most 18 samples on a side (extents up to 16 * 17 texels).
constexpr int32_t LIGHTMAP_BLOCK_SIDE_MAX = 18;
static uint32_t block_lights[LIGHTMAP_BLOCK_SIDE_MAX * LIGHTMAP_BLOCK_SIDE_MAX];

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

static void render_dynamic_lightmaps(surface_memory_t *surface);

/*
===============
render_dynamic_lights_add
===============
*/
static void render_dynamic_light_block_add(
    const float *local, float radius, float light_min, int32_t s_max, int32_t t_max
) {
    assert_true(local != nullptr);
    assert_true(t_max >= 0 && t_max <= LIGHTMAP_BLOCK_SIDE_MAX);
    assert_true(s_max >= 0 && s_max <= LIGHTMAP_BLOCK_SIDE_MAX);
    for (int32_t row = 0; row < t_max; row++) {
        int32_t distance_t =
            static_cast<int32_t>(local[1] - static_cast<vector_component_t>(row * 16));
        if (distance_t < 0) {
            distance_t = -distance_t;
        }
        for (int32_t index = 0; index < s_max; index++) {
            int32_t distance_s =
                static_cast<int32_t>(local[0] - static_cast<vector_component_t>(index * 16));
            if (distance_s < 0) {
                distance_s = -distance_s;
            }
            float distance;
            if (distance_s > distance_t) {
                distance = static_cast<float>(distance_s + (distance_t >> 1));
            } else {
                distance = static_cast<float>(distance_t + (distance_s >> 1));
            }
            if (distance < light_min) {
                block_lights[row * s_max + index] = static_cast<uint32_t>(
                    static_cast<float>(block_lights[row * s_max + index]) +
                    ((radius - distance) * 256)
                );
            }
        }
    }
}

static void render_dynamic_light_add(
    const surface_memory_t *surface, int32_t light_number, int32_t s_max, int32_t t_max
) {
    assert_true(surface != nullptr);
    assert_true(light_number >= 0 && light_number < DYNAMIC_LIGHTS_MAX);
    assert_true(t_max >= 0);
    assert_true(t_max <= LIGHTMAP_BLOCK_SIDE_MAX);
    assert_true(s_max >= 0);
    assert_true(s_max <= LIGHTMAP_BLOCK_SIDE_MAX);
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

    vector_3_t impact;
    for (int32_t i = 0; i < 3; i++) {
        impact[i] =
            client_dynamic_lights[light_number].origin[i] - surface->plane->normal[i] * distance;
    }

    vector_3_t local;
    local[0] = vector_dot(impact, texture->vectors[0]) + texture->vectors[0][3];
    local[1] = vector_dot(impact, texture->vectors[1]) + texture->vectors[1][3];

    local[0] -= static_cast<float>(surface->texture_minimums[0]);
    local[1] -= static_cast<float>(surface->texture_minimums[1]);

    render_dynamic_light_block_add(local, radius, light_min, s_max, t_max);
}

static void render_dynamic_lights_add(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    int32_t s_max = (surface->extents[0] >> 4) + 1;
    int32_t t_max = (surface->extents[1] >> 4) + 1;

    for (int32_t light_number = 0; light_number < DYNAMIC_LIGHTS_MAX; light_number++) {
        if (!(surface->dynamic_light_bits & (1 << light_number))) {
            continue; // not lit by this light
        }

        render_dynamic_light_add(surface, light_number, s_max, t_max);
    }
}

/*
===============
render_lightmap_build

Combine and scale multiple lightmaps into the 8.8 format in blocklights
===============
*/
static void render_lightmap_blocks_fill(surface_memory_t *surface, int32_t size) {
    assert_true(surface != nullptr);
    assert_true(size >= 0);
    assert_true(size <= array_count(block_lights));
    const uint8_t *lightmap = surface->samples;

    // set to full bright if no light data
    if (static_cast<bool>(render_fullbright.value) || !client_state.world_model->light_data) {
        for (int32_t i = 0; i < size; i++) {
            block_lights[i] = 255 * 256;
        }
        return;
    }

    // clear to no light
    for (int32_t i = 0; i < size; i++) {
        block_lights[i] = 0;
    }

    // add all the lightmaps
    if (lightmap) {
        for (int32_t maps = 0; maps < SURFACE_LIGHT_STYLES_MAX && surface->styles[maps] != 255;
             maps++) {
            uint32_t scale = static_cast<uint32_t>(draw_light_style_value[surface->styles[maps]]);
            surface->cached_light[maps] = static_cast<int32_t>(scale); // 8.8 fraction
            for (int32_t i = 0; i < size; i++) {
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

static void render_lightmap_build(surface_memory_t *surface, uint8_t *destination, int32_t stride) {
    assert_true(surface != nullptr);
    assert_true(destination != nullptr);

    surface->cached_dynamic_light = (surface->dynamic_light_frame == render_frame_count);

    int32_t s_max = (surface->extents[0] >> 4) + 1;
    int32_t t_max = (surface->extents[1] >> 4) + 1;
    assert_true(t_max >= 0);
    assert_true(t_max <= LIGHTMAP_BLOCK_SIDE_MAX);
    assert_true(s_max >= 0);
    assert_true(s_max <= LIGHTMAP_BLOCK_SIDE_MAX);
    render_lightmap_blocks_fill(surface, s_max * t_max);

    // bound, invert, and shift
    switch (gl_lightmap_format) {
        case GL_RGBA:
            stride -= (s_max << 2);
            {
                const uint32_t *block = block_lights;
                for (int32_t i = 0; i < t_max; i++, destination += stride) {
                    for (int32_t j = 0; j < s_max; j++) {
                        int32_t row = static_cast<int32_t>(*block++);
                        row >>= 7;
                        if (row > 255) {
                            row = 255;
                        }
                        destination[3] = static_cast<uint8_t>(255 - row);
                        destination += 4;
                    }
                }
            }
            break;
        case GL_ALPHA:
        case GL_LUMINANCE:
        case GL_INTENSITY: {
            const uint32_t *block = block_lights;
            for (int32_t i = 0; i < t_max; i++, destination += stride) {
                for (int32_t j = 0; j < s_max; j++) {
                    int32_t row = static_cast<int32_t>(*block++);
                    row >>= 7;
                    if (row > 255) {
                        row = 255;
                    }
                    destination[j] = static_cast<uint8_t>(255 - row);
                }
            }
        } break;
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
[[nodiscard]] texture_t *render_texture_animation(texture_t *base) {
    assert_true(base != nullptr);
    assert_true(entity_current != nullptr);
    int32_t relative;
    int32_t count;

    if (entity_current->frame) {
        if (base->alternate_animations) {
            base = base->alternate_animations;
        }
    }

    if (!base->animation_total) {
        return base;
    }

    relative = static_cast<int32_t>(client_state.time * 10) % base->animation_total;

    for (count = 0;
         count <= 100 && (base->animation_min > relative || base->animation_max <= relative);
         count++) {
        base = base->animation_next;
        if (!base) {
            system_error("R_TextureAnimation: broken cycle");
        }
    }
    if (count > 100) {
        system_error("R_TextureAnimation: infinite cycle");
    }

    return base;
}

/*
=============================================================

	BRUSH MODELS

=============================================================
*/

static void gl_water_polygon_draw(gl_polygon_t *polygon);
static void gl_water_polygon_lightmap_draw(gl_polygon_t *polygon);

gl_multitexture_coordinate_function_t gl_multitexture_coordinate_2f_sgis = NULL;
gl_select_texture_function_t gl_select_texture_sgis = NULL;

static bool multitexture_enabled = false;

void gl_multitexture_disable(void) {
    assert_true(!multitexture_enabled || gl_multitexture_available);
    assert_true(texture_current >= -1);
    if (multitexture_enabled) {
        glDisable(GL_TEXTURE_2D);
        gl_texture_select(TEXTURE0_SGIS);
        multitexture_enabled = false;
    }
}

void gl_multitexture_enable(void) {
    assert_true(!multitexture_enabled || gl_multitexture_available);
    assert_true(texture_current >= -1);
    if (gl_multitexture_available) {
        gl_texture_select(TEXTURE1_SGIS);
        glEnable(GL_TEXTURE_2D);
        multitexture_enabled = true;
    }
}

// Uploads the changed rows of a lightmap block to the currently bound texture.
static void render_lightmap_modified_upload(int32_t lightmap_index) {
    assert_true(lightmap_index >= 0);
    assert_true(lightmap_index < array_count(lightmap_rectangle_change));
    if (lightmap_modified[lightmap_index]) {
        lightmap_modified[lightmap_index] = false;
        gl_rectangle_t *the_rectangle = &lightmap_rectangle_change[lightmap_index];
        glTexSubImage2D(
            GL_TEXTURE_2D,
            0,
            0,
            the_rectangle->t,
            BLOCK_WIDTH,
            the_rectangle->h,
            static_cast<GLenum>(gl_lightmap_format),
            GL_UNSIGNED_BYTE,
            lightmaps +
                (lightmap_index * BLOCK_HEIGHT + the_rectangle->t) * BLOCK_WIDTH * lightmap_bytes
        );
        the_rectangle->l = BLOCK_WIDTH;
        the_rectangle->t = BLOCK_HEIGHT;
        the_rectangle->h = 0;
        the_rectangle->w = 0;
    }
}

static void render_surface_lightmapped_multitexture_draw(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->polygons->vertices_count <= MAP_SURFACE_EDGES_MAX);
    assert_true(gl_multitexture_available);
    gl_polygon_t *polygon = surface->polygons;

    texture_t *texture = render_texture_animation(surface->texture_info->texture);
    // Binds world to texture env 0
    gl_texture_select(TEXTURE0_SGIS);
    gl_bind(texture->gl_texture_number);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    // Binds lightmap to texenv 1
    gl_multitexture_enable(); // Same as gl_texture_select (TEXTURE1)
    gl_bind(lightmap_textures + surface->lightmap_texture_number);
    render_lightmap_modified_upload(surface->lightmap_texture_number);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_BLEND);
    glBegin(GL_POLYGON);
    float *vertex = polygon->vertices[0];
    for (int32_t i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        gl_multitexture_coordinate_2f_sgis(TEXTURE0_SGIS, vertex[3], vertex[4]);
        gl_multitexture_coordinate_2f_sgis(TEXTURE1_SGIS, vertex[5], vertex[6]);
        glVertex3fv(vertex);
    }
    glEnd();
}

static void render_surface_lightmapped_blend_draw(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->polygons->vertices_count <= MAP_SURFACE_EDGES_MAX);
    assert_true(!gl_multitexture_available);
    gl_polygon_t *polygon = surface->polygons;

    texture_t *texture = render_texture_animation(surface->texture_info->texture);
    gl_bind(texture->gl_texture_number);
    glBegin(GL_POLYGON);
    float *vertex = polygon->vertices[0];
    for (int32_t i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        glTexCoord2f(vertex[3], vertex[4]);
        glVertex3fv(vertex);
    }
    glEnd();

    gl_bind(lightmap_textures + surface->lightmap_texture_number);
    glEnable(GL_BLEND);
    glBegin(GL_POLYGON);
    vertex = polygon->vertices[0];
    for (int32_t i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        glTexCoord2f(vertex[5], vertex[6]);
        glVertex3fv(vertex);
    }
    glEnd();

    glDisable(GL_BLEND);
}

static void render_surface_sky_draw(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true((surface->flags & SURFACE_DRAW_SKY) != 0);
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

static void render_surface_underwater_multitexture_draw(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->polygons->vertices_count <= MAP_SURFACE_EDGES_MAX);
    assert_true(gl_multitexture_available);
    gl_polygon_t *polygon = surface->polygons;

    texture_t *texture = render_texture_animation(surface->texture_info->texture);
    gl_texture_select(TEXTURE0_SGIS);
    gl_bind(texture->gl_texture_number);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    gl_multitexture_enable();
    gl_bind(lightmap_textures + surface->lightmap_texture_number);
    render_lightmap_modified_upload(surface->lightmap_texture_number);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_BLEND);
    glBegin(GL_TRIANGLE_FAN);
    float *vertex = polygon->vertices[0];
    for (int32_t i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        gl_multitexture_coordinate_2f_sgis(TEXTURE0_SGIS, vertex[3], vertex[4]);
        gl_multitexture_coordinate_2f_sgis(TEXTURE1_SGIS, vertex[5], vertex[6]);

        vector_3_t vertex_new;
        vertex_new[0] = static_cast<vector_component_t>(
            static_cast<double>(vertex[0]) +
            8 * sin(static_cast<double>(vertex[1]) * 0.05 + real_time) *
                sin(static_cast<double>(vertex[2]) * 0.05 + real_time)
        );
        vertex_new[1] = static_cast<vector_component_t>(
            static_cast<double>(vertex[1]) +
            8 * sin(static_cast<double>(vertex[0]) * 0.05 + real_time) *
                sin(static_cast<double>(vertex[2]) * 0.05 + real_time)
        );
        vertex_new[2] = vertex[2];

        glVertex3fv(vertex_new);
    }
    glEnd();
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

    //
    // normal lightmaped poly
    //

    if (!(surface->flags & (SURFACE_DRAW_SKY | SURFACE_DRAW_TURBULENCE | SURFACE_UNDERWATER))) {
        render_dynamic_lightmaps(surface);
        if (gl_multitexture_available) {
            render_surface_lightmapped_multitexture_draw(surface);
        } else {
            render_surface_lightmapped_blend_draw(surface);
        }

        return;
    }

    //
    // subdivided water surface warp
    //

    if (surface->flags & SURFACE_DRAW_TURBULENCE) {
        gl_multitexture_disable();
        gl_bind(surface->texture_info->texture->gl_texture_number);
        water_polygons_emit(surface);
        return;
    }

    //
    // subdivided sky warp
    //
    if (surface->flags & SURFACE_DRAW_SKY) {
        render_surface_sky_draw(surface);
        return;
    }

    //
    // underwater warped with lightmap
    //
    render_dynamic_lightmaps(surface);
    if (gl_multitexture_available) {
        render_surface_underwater_multitexture_draw(surface);
    } else {
        gl_polygon_t *polygon = surface->polygons;

        texture_t *texture = render_texture_animation(surface->texture_info->texture);
        gl_bind(texture->gl_texture_number);
        gl_water_polygon_draw(polygon);

        gl_bind(lightmap_textures + surface->lightmap_texture_number);
        glEnable(GL_BLEND);
        gl_water_polygon_lightmap_draw(polygon);
        glDisable(GL_BLEND);
    }
}

/*
================
gl_water_polygon_draw

Warp the vertex coordinates
================
*/
void gl_water_polygon_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(polygon->vertices_count >= 0);
    assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);

    int32_t i;
    float *vertex;
    vector_3_t vertex_new;

    gl_multitexture_disable();

    glBegin(GL_TRIANGLE_FAN);
    vertex = polygon->vertices[0];
    for (i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        glTexCoord2f(vertex[3], vertex[4]);

        vertex_new[0] = static_cast<vector_component_t>(
            static_cast<double>(vertex[0]) +
            8 * sin(static_cast<double>(vertex[1]) * 0.05 + real_time) *
                sin(static_cast<double>(vertex[2]) * 0.05 + real_time)
        );
        vertex_new[1] = static_cast<vector_component_t>(
            static_cast<double>(vertex[1]) +
            8 * sin(static_cast<double>(vertex[0]) * 0.05 + real_time) *
                sin(static_cast<double>(vertex[2]) * 0.05 + real_time)
        );
        vertex_new[2] = vertex[2];

        glVertex3fv(vertex_new);
    }
    glEnd();
}

void gl_water_polygon_lightmap_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(polygon->vertices_count >= 0);
    assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);

    int32_t i;
    float *vertex;
    vector_3_t vertex_new;

    gl_multitexture_disable();

    glBegin(GL_TRIANGLE_FAN);
    vertex = polygon->vertices[0];
    for (i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        glTexCoord2f(vertex[5], vertex[6]);

        vertex_new[0] = static_cast<vector_component_t>(
            static_cast<double>(vertex[0]) +
            8 * sin(static_cast<double>(vertex[1]) * 0.05 + real_time) *
                sin(static_cast<double>(vertex[2]) * 0.05 + real_time)
        );
        vertex_new[1] = static_cast<vector_component_t>(
            static_cast<double>(vertex[1]) +
            8 * sin(static_cast<double>(vertex[0]) * 0.05 + real_time) *
                sin(static_cast<double>(vertex[2]) * 0.05 + real_time)
        );
        vertex_new[2] = vertex[2];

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
    assert_true(polygon->vertices_count >= 0);
    assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);

    int32_t i;
    float *vertex;

    glBegin(GL_POLYGON);
    vertex = polygon->vertices[0];
    for (i = 0; i < polygon->vertices_count; i++, vertex += VERTEX_SIZE) {
        glTexCoord2f(vertex[3], vertex[4]);
        glVertex3fv(vertex);
    }
    glEnd();
}

/*
================
render_lightmaps_blend
================
*/
static void render_lightmap_chain_draw(gl_polygon_t *polygon) {
    assert_true(polygon != nullptr);
    assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);
    for (int32_t walked = 0; loop_iteration_check(polygon != nullptr, walked, MAP_FACES_MAX);
         walked++, polygon = polygon->chain) {
        if (polygon->flags & SURFACE_UNDERWATER) {
            gl_water_polygon_lightmap_draw(polygon);
        } else {
            glBegin(GL_POLYGON);
            float *vertex = polygon->vertices[0];
            assert_true(polygon->vertices_count <= MAP_SURFACE_EDGES_MAX);
            for (int32_t j = 0; j < polygon->vertices_count; j++, vertex += VERTEX_SIZE) {
                glTexCoord2f(vertex[5], vertex[6]);
                glVertex3fv(vertex);
            }
            glEnd();
        }
    }
}

static void render_lightmaps_blend(void) {
    assert_true(lightmap_textures >= 0);
    assert_true(texture_extension_number >= lightmap_textures);

    if (static_cast<bool>(render_fullbright.value)) {
        return;
    }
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
        render_lightmap_modified_upload(i);
        render_lightmap_chain_draw(polygon);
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

static void render_surface_lightmap_refresh(surface_memory_t *surface) {
    assert_true(surface != nullptr);
    assert_true(surface->lightmap_texture_number >= 0);
    assert_true(surface->lightmap_texture_number < array_count(lightmap_rectangle_change));
    // check for lightmap modification
    bool light_style_changed = false;
    for (int32_t maps = 0; maps < SURFACE_LIGHT_STYLES_MAX && surface->styles[maps] != 255;
         maps++) {
        if (draw_light_style_value[surface->styles[maps]] != surface->cached_light[maps]) {
            light_style_changed = true;
            break;
        }
    }

    if (light_style_changed ||
        surface->dynamic_light_frame == render_frame_count // dynamic this frame
        || surface->cached_dynamic_light)                  // dynamic previously
    {
        if (static_cast<bool>(render_dynamic.value)) {
            lightmap_modified[surface->lightmap_texture_number] = true;
            gl_rectangle_t *the_rectangle =
                &lightmap_rectangle_change[surface->lightmap_texture_number];
            if (surface->light_t < the_rectangle->t) {
                if (the_rectangle->h) {
                    the_rectangle->h += the_rectangle->t - surface->light_t;
                }
                the_rectangle->t = static_cast<uint8_t>(surface->light_t);
            }
            if (surface->light_s < the_rectangle->l) {
                if (the_rectangle->w) {
                    the_rectangle->w += the_rectangle->l - surface->light_s;
                }
                the_rectangle->l = static_cast<uint8_t>(surface->light_s);
            }
            int32_t s_max = (surface->extents[0] >> 4) + 1;
            int32_t t_max = (surface->extents[1] >> 4) + 1;
            if ((the_rectangle->w + the_rectangle->l) < (surface->light_s + s_max)) {
                the_rectangle->w =
                    static_cast<uint8_t>((surface->light_s - the_rectangle->l) + s_max);
            }
            if ((the_rectangle->h + the_rectangle->t) < (surface->light_t + t_max)) {
                the_rectangle->h =
                    static_cast<uint8_t>((surface->light_t - the_rectangle->t) + t_max);
            }
            uint8_t *base = lightmaps + surface->lightmap_texture_number * lightmap_bytes *
                                            BLOCK_WIDTH * BLOCK_HEIGHT;
            base +=
                surface->light_t * BLOCK_WIDTH * lightmap_bytes + surface->light_s * lightmap_bytes;
            render_lightmap_build(surface, base, BLOCK_WIDTH * lightmap_bytes);
        }
    }
}

/*
================
render_brush_polygon
================
*/
void render_brush_polygon(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    brush_polygons_count++;

    if (surface->flags & SURFACE_DRAW_SKY) { // warp texture, no lightmaps
        both_sky_layers_emit(surface);
        return;
    }

    texture_t *texture = render_texture_animation(surface->texture_info->texture);
    gl_bind(texture->gl_texture_number);

    if (surface->flags & SURFACE_DRAW_TURBULENCE) { // warp texture, no lightmaps
        water_polygons_emit(surface);
        return;
    }

    if (surface->flags & SURFACE_UNDERWATER) {
        gl_water_polygon_draw(surface->polygons);
    } else {
        gl_polygon_draw(surface->polygons);
    }

    // add the poly to the proper lightmap chain

    surface->polygons->chain = lightmap_polygons[surface->lightmap_texture_number];
    lightmap_polygons[surface->lightmap_texture_number] = surface->polygons;

    render_surface_lightmap_refresh(surface);
}

/*
================
render_dynamic_lightmaps
Multitexture
================
*/
void render_dynamic_lightmaps(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    brush_polygons_count++;

    if (surface->flags & (SURFACE_DRAW_SKY | SURFACE_DRAW_TURBULENCE)) {
        return;
    }

    surface->polygons->chain = lightmap_polygons[surface->lightmap_texture_number];
    lightmap_polygons[surface->lightmap_texture_number] = surface->polygons;

    render_surface_lightmap_refresh(surface);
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

static void render_water_texture_chains_draw(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(client_state.world_model->textures_count <= MAP_TEXTURES_MAX);
    for (int32_t i = 0; i < client_state.world_model->textures_count; i++) {
        texture_t *texture = client_state.world_model->textures[i];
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

        for (int32_t walked = 0; loop_iteration_check(surface != nullptr, walked, MAP_FACES_MAX);
             walked++, surface = surface->texture_chain) {
            water_polygons_emit(surface);
        }

        texture->texture_chain = NULL;
    }
}

/*
================
render_water_surfaces_draw
================
*/
void render_water_surfaces_draw(void) {
    assert_true(client_state.world_model != nullptr);
    surface_memory_t *surface;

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

        surface = water_chain;
        for (int32_t walked = 0; loop_iteration_check(surface != nullptr, walked, MAP_FACES_MAX);
             walked++, surface = surface->texture_chain) {
            gl_bind(surface->texture_info->texture->gl_texture_number);
            water_polygons_emit(surface);
        }

        water_chain = NULL;
    } else {
        render_water_texture_chains_draw();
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
    int32_t i;
    surface_memory_t *surface;
    texture_t *texture;

    if (!static_cast<bool>(gl_texture_sort.value)) {
        gl_multitexture_disable();

        if (sky_chain) {
            render_sky_chain_draw(sky_chain);
            sky_chain = NULL;
        }

        return;
    }

    assert_true(client_state.world_model->textures_count <= MAP_TEXTURES_MAX);
    for (i = 0; i < client_state.world_model->textures_count; i++) {
        texture = client_state.world_model->textures[i];
        if (!texture) {
            continue;
        }
        surface = texture->texture_chain;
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
            for (int32_t walked = 0;
                 loop_iteration_check(surface != nullptr, walked, MAP_FACES_MAX);
                 walked++, surface = surface->texture_chain) {
                render_brush_polygon(surface);
            }
        }

        texture->texture_chain = NULL;
    }
}

// Computes the culling box of a brush model; returns whether the model is rotated.
[[nodiscard]] static bool
render_brush_model_bounds(const client_entity_t *entity, float *minimums, float *maximums) {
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

/*
=================
render_brush_model_draw
=================
*/
// Marks the dynamic lights that touch a brush model that is not instanced.
static void render_brush_model_lights_mark(const model_t *client_model) {
    assert_true(client_model != nullptr);
    assert_true(client_model->nodes != nullptr);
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

static void render_brush_model_surfaces_draw(model_t *client_model) {
    assert_true(client_model != nullptr);
    assert_true(client_model->model_surfaces_count <= MAP_FACES_MAX);
    surface_memory_t *surface = &client_model->surfaces[client_model->model_surface_first];
    for (int32_t i = 0; i < client_model->model_surfaces_count; i++, surface++) {
        // find which side of the node we are on
        plane_memory_t *plane = surface->plane;

        float dot = vector_dot(model_origin, plane->normal) - plane->distance;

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

    entity_current = entity;
    texture_current = -1;

    model_t *client_model = entity->model;

    vector_3_t minimums;
    vector_3_t maximums;
    bool rotated = render_brush_model_bounds(entity, minimums, maximums);
    if (render_cull_box(minimums, maximums)) {
        return;
    }

    glColor3f(1, 1, 1);
    // the result is the destination pointer
    (void)memset(static_cast<void *>(lightmap_polygons), 0, sizeof(lightmap_polygons));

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

    // calculate dynamic lighting for bmodel if it's not an
    // instanced model
    if (client_model->model_surface_first != 0 && !static_cast<bool>(gl_flash_blend.value)) {
        render_brush_model_lights_mark(client_model);
    }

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

    leaf_memory_t *leaf;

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
        leaf = reinterpret_cast<leaf_memory_t *>(node);

        model_t *world_model = client_state.world_model;
        assert_true(leaf->mark_surfaces_count <= MAP_MARK_SURFACES_MAX);
        for (int32_t i = 0; i < leaf->mark_surfaces_count; i++) {
            int32_t surface_index = world_model->mark_surfaces[leaf->mark_surface_first + i];
            world_model->surfaces[surface_index].visible_frame = render_frame_count;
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
    assert_true(node != nullptr);
    assert_true(node->plane != nullptr);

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

// Draws the surfaces of the node.  Returns the side to take next, which is
// SURFACE_PLANE_BACK or 0 whenever the node has surfaces and the view is not
// within BACK_FACE_EPSILON of its plane.
[[nodiscard]] static int32_t
render_world_node_surfaces(node_memory_t *node, double dot, int32_t side) {
    assert_true(node != nullptr);
    assert_true(side == 0 || side == 1);
    assert_true(
        node->surface_first + node->surfaces_count <= client_state.world_model->surfaces_count
    );

    int32_t character;
    surface_memory_t *surface;

    // draw stuff
    character = node->surfaces_count;

    if (character) {
        surface = client_state.world_model->surfaces + node->surface_first;

        if (dot < 0 - BACK_FACE_EPSILON) {
            side = SURFACE_PLANE_BACK;
        } else if (dot > BACK_FACE_EPSILON) {
            side = 0;
        }
        {
            for (; character > 0; character--, surface++) {
                if (surface->visible_frame != render_frame_count) {
                    continue;
                }

                // don't backface underwater surfaces, because they warp
                if (!(surface->flags & SURFACE_UNDERWATER) &&
                    ((dot < 0) ^ !((surface->flags & SURFACE_PLANE_BACK) == 0))) {
                    continue; // wrong side
                }

                // if sorting by texture, just store it out
                if (static_cast<bool>(gl_texture_sort.value)) {
                    if (!mirror || surface->texture_info->texture !=
                                       client_state.world_model->textures[mirror_texture_number]) {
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
        }
    }
    return side;
}

static void render_recursive_world_node(node_memory_t *root) {
    assert_true(root != nullptr);
    assert_true(client_state.world_model != nullptr);
    node_memory_t *node = root;
    int32_t depth = 0;

    for (int32_t step = 0; step < WORLD_NODE_STEPS_MAX; step++) {
        if (render_world_node_leaf(node)) {
            // done with this node: draw the surfaces of the pending parent,
            // then its back side
            if (depth == 0) {
                return;
            }
            world_node_frame_t *frame_1 = &world_node_stack[--depth];
            int32_t side = render_world_node_surfaces(frame_1->node, frame_1->dot, frame_1->side);
            node = frame_1->node->children[side == 0];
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
        world_node_frame_t *frame_1 = &world_node_stack[depth++];
        frame_1->node = node;
        frame_1->dot = dot;
        frame_1->side = side;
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
    // static: entity_current points at it for the rest of the frame
    static client_entity_t entity;

    // the result is the destination pointer
    (void)memset(&entity, 0, sizeof(entity));
    entity.model = client_state.world_model;

    vector_copy(render_refresh_definition.view_origin, model_origin);

    entity_current = &entity;
    texture_current = -1;

    glColor3f(1, 1, 1);
    // the result is the destination pointer
    (void)memset(static_cast<void *>(lightmap_polygons), 0, sizeof(lightmap_polygons));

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
    assert_true(render_view_leaf != nullptr);
    uint8_t *visibility;
    node_memory_t *node;
    int32_t i;
    uint8_t solid[4096];

    if (render_view_leaf_old == render_view_leaf &&
        !static_cast<bool>(render_no_visibility.value)) {
        return;
    }

    if (mirror) {
        return;
    }

    render_visible_frame_count++;
    render_view_leaf_old = render_view_leaf;

    if (static_cast<bool>(render_no_visibility.value)) {
        visibility = solid;
        // the result is the destination pointer
        (void)memset(
            solid, 0xff, static_cast<size_t>((client_state.world_model->leafs_count + 7) >> 3)
        );
    } else {
        visibility = model_leaf_pvs(render_view_leaf, client_state.world_model);
    }

    assert_true(client_state.world_model->leafs_count <= MAP_LEAFS_MAX);
    for (i = 0; i < client_state.world_model->leafs_count; i++) {
        if (visibility[i >> 3] & (1 << (i & 7))) {
            node = reinterpret_cast<node_memory_t *>(&client_state.world_model->leafs[i + 1]);
            // the parents lead up the tree, which has at most MAP_NODES_MAX + 1 levels
            for (int32_t depth = 0; loop_iteration_check(
                     node != NULL, depth, static_cast<uint32_t>(MAP_NODES_MAX) + 1
                 );
                 depth++) {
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
[[nodiscard]] static int32_t block_allocate(int32_t width, int32_t height, int32_t *x, int32_t *y) {
    assert_true(width >= 0);
    assert_true(height >= 0);
    assert_true(x != nullptr);
    assert_true(y != nullptr);

    int32_t i;
    int32_t j;
    int32_t best;
    int32_t best_2;
    int32_t texture_number;

    for (texture_number = 0; texture_number < LIGHTMAP_TEXTURES_MAX; texture_number++) {
        best = BLOCK_HEIGHT;

        for (i = 0; i < BLOCK_WIDTH - width; i++) {
            best_2 = 0;

            for (j = 0; j < width; j++) {
                if (allocated[texture_number][i + j] >= best) {
                    break;
                }
                if (allocated[texture_number][i + j] > best_2) {
                    assert_true((i + j) >= 0);
                    assert_true((i + j) < array_count(allocated[texture_number]));
                    best_2 = allocated[texture_number][i + j];
                }
            }
            if (j == width) { // this is a valid spot
                *x = i;
                *y = best = best_2;
            }
        }

        if (best + height > BLOCK_HEIGHT) {
            continue;
        }

        for (i = 0; i < width; i++) {
            allocated[texture_number][*x + i] = best + height;
        }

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
static void surface_polygon_vertices_build(
    const surface_memory_t *surface, gl_polygon_t *polygon, int32_t line_vertex_count
) {
    assert_true(surface != nullptr);
    assert_true(polygon != nullptr);
    assert_true(line_vertex_count >= 3);
    assert_true(line_vertex_count <= MAP_SURFACE_EDGES_MAX);
    const edge_memory_t *edges = model_current->edges;
    for (int32_t i = 0; i < line_vertex_count; i++) {
        int32_t line_index = model_current->surface_edges[surface->edge_first + i];

        const edge_memory_t *edge_current;
        const float *vector;
        if (line_index > 0) {
            edge_current = &edges[line_index];
            vector = render_vertex_base_current[edge_current->v[0]].position;
        } else {
            edge_current = &edges[-line_index];
            vector = render_vertex_base_current[edge_current->v[1]].position;
        }
        float string = vector_dot(vector, surface->texture_info->vectors[0]) +
                       surface->texture_info->vectors[0][3];
        string /= static_cast<float>(surface->texture_info->texture->width);

        float coordinate_t = vector_dot(vector, surface->texture_info->vectors[1]) +
                             surface->texture_info->vectors[1][3];
        coordinate_t /= static_cast<float>(surface->texture_info->texture->height);

        vector_copy(vector, polygon->vertices[i]);
        polygon->vertices[i][3] = string;
        polygon->vertices[i][4] = coordinate_t;

        //
        // lightmap texture coordinates
        //
        string = vector_dot(vector, surface->texture_info->vectors[0]) +
                 surface->texture_info->vectors[0][3];
        string -= static_cast<float>(surface->texture_minimums[0]);
        string += static_cast<float>(surface->light_s * 16);
        string += 8;
        string /= BLOCK_WIDTH * 16; //fa->texinfo->texture->width;

        coordinate_t = vector_dot(vector, surface->texture_info->vectors[1]) +
                       surface->texture_info->vectors[1][3];
        coordinate_t -= static_cast<float>(surface->texture_minimums[1]);
        coordinate_t += static_cast<float>(surface->light_t * 16);
        coordinate_t += 8;
        coordinate_t /= BLOCK_HEIGHT * 16; //fa->texinfo->texture->height;

        polygon->vertices[i][5] = string;
        polygon->vertices[i][6] = coordinate_t;
    }
}

// Removes vertices that lie on the line between their neighbors; returns the new vertex count.
[[nodiscard]] static int32_t
surface_polygon_collinear_remove(gl_polygon_t *polygon, int32_t line_vertex_count) {
    assert_true(polygon != nullptr);
    assert_true(line_vertex_count >= 3);
    assert_true(line_vertex_count <= MAP_SURFACE_EDGES_MAX);
    //
    // remove co-linear points - Ed
    //
    // each pass moves on to the next vertex or removes one, so twice the
    // original count of passes is enough
    const int32_t vertices_count_initial = line_vertex_count;
    int32_t i = 0;
    assert_true(vertices_count_initial <= MAP_SURFACE_EDGES_MAX);
    for (int32_t pass = 0; pass < 2 * vertices_count_initial; pass++) {
        if (i >= line_vertex_count) {
            break;
        }
        vector_3_t vector_1;
        vector_3_t vector_2;
        float *previous;
        float *this_item;
        float *next;

        previous = polygon->vertices[(i + line_vertex_count - 1) % line_vertex_count];
        this_item = polygon->vertices[i];
        next = polygon->vertices[(i + 1) % line_vertex_count];

        vector_subtract(this_item, previous, vector_1);
        // only the direction is needed, not the length
        (void)vector_normalize(vector_1);
        vector_subtract(next, previous, vector_2);
        // only the direction is needed, not the length
        (void)vector_normalize(vector_2);

        // skip co-linear points
        constexpr double COLLINEAR_EPSILON = 0.001;
        if ((fabs(static_cast<double>(vector_1[0] - vector_2[0])) <= COLLINEAR_EPSILON) &&
            (fabs(static_cast<double>(vector_1[1] - vector_2[1])) <= COLLINEAR_EPSILON) &&
            (fabs(static_cast<double>(vector_1[2] - vector_2[2])) <= COLLINEAR_EPSILON)) {
            int32_t j;
            for (j = i + 1; j < line_vertex_count; ++j) {
                int32_t k;
                for (k = 0; k < VERTEX_SIZE; ++k) {
                    polygon->vertices[j - 1][k] = polygon->vertices[j][k];
                }
            }
            --line_vertex_count;
            ++collinear_eliminated_count;
            // retry next vertex next time, which is now current vertex
        } else {
            ++i;
        }
    }
    return line_vertex_count;
}

static void surface_display_list_build(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    // reconstruct the polygon
    int32_t line_vertex_count = surface->edges_count;

    //
    // draw texture
    //
    gl_polygon_t *polygon = static_cast<gl_polygon_t *>(hunk_allocate(
        static_cast<int32_t>(
            sizeof(gl_polygon_t) +
            static_cast<uint32_t>((line_vertex_count - 4) * VERTEX_SIZE) * sizeof(float)
        )
    ));
    polygon->next = surface->polygons;
    polygon->flags = surface->flags;
    surface->polygons = polygon;
    polygon->vertices_count = line_vertex_count;

    surface_polygon_vertices_build(surface, polygon, line_vertex_count);

    //
    // remove co-linear points - Ed
    //
    if (!static_cast<bool>(gl_keep_tjunctions.value) && !(surface->flags & SURFACE_UNDERWATER)) {
        line_vertex_count = surface_polygon_collinear_remove(polygon, line_vertex_count);
    }
    polygon->vertices_count = line_vertex_count;
}

/*
========================
gl_surface_lightmap_create
========================
*/
static void gl_surface_lightmap_create(surface_memory_t *surface) {
    assert_true(surface != nullptr);

    int32_t s_max;
    int32_t t_max;
    uint8_t *base;

    if (surface->flags & (SURFACE_DRAW_SKY | SURFACE_DRAW_TURBULENCE)) {
        return;
    }

    s_max = (surface->extents[0] >> 4) + 1;
    t_max = (surface->extents[1] >> 4) + 1;

    surface->lightmap_texture_number =
        block_allocate(s_max, t_max, &surface->light_s, &surface->light_t);
    assert_true(surface->lightmap_texture_number >= 0);
    assert_true(surface->lightmap_texture_number < LIGHTMAP_TEXTURES_MAX);
    base =
        lightmaps + surface->lightmap_texture_number * lightmap_bytes * BLOCK_WIDTH * BLOCK_HEIGHT;
    base += (surface->light_t * BLOCK_WIDTH + surface->light_s) * lightmap_bytes;
    render_lightmap_build(surface, base, BLOCK_WIDTH * lightmap_bytes);
}

static void gl_lightmap_format_choose(void) {
    assert_true(lightmap_textures >= 0);
    assert_true(texture_extension_number >= 1);
    gl_lightmap_format = GL_LUMINANCE;
    // default differently on the Permedia
    if (is_permedia) {
        gl_lightmap_format = GL_RGBA;
    }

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

static void gl_model_surfaces_build(void) {
    assert_true(texture_extension_number >= 1);
    assert_true(lightmap_textures >= 0);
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
        assert_true(model->surfaces_count <= MAP_FACES_MAX);
        for (int32_t i = 0; i < model->surfaces_count; i++) {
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
}

// Uploads all lightmaps that were filled.
static void gl_lightmaps_upload(void) {
    assert_true(lightmap_textures >= 0);
    assert_true(lightmap_bytes >= 1);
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

/*
==================
gl_lightmaps_build

Builds the lightmap texture
with all the surfaces from all brush models
==================
*/
void gl_lightmaps_build(void) {
    assert_true(texture_extension_number >= 1);
    assert_true(lightmap_textures >= 0);

    // the result is the destination pointer
    (void)memset(allocated, 0, sizeof(allocated));

    render_frame_count = 1; // no dlightcache

    if (!lightmap_textures) {
        lightmap_textures = texture_extension_number;
        texture_extension_number += LIGHTMAP_TEXTURES_MAX;
    }

    gl_lightmap_format_choose();

    gl_model_surfaces_build();

    if (!static_cast<bool>(gl_texture_sort.value)) {
        gl_texture_select(TEXTURE1_SGIS);
    }

    gl_lightmaps_upload();

    if (!static_cast<bool>(gl_texture_sort.value)) {
        gl_texture_select(TEXTURE0_SGIS);
    }
}
