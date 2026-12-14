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

#ifndef GL_QUAKE_H
#define GL_QUAKE_H

#include <GL/gl.h>

void gl_rendering_begin(int32_t *x, int32_t *y, int32_t *width, int32_t *height);
void gl_rendering_end(void);

extern int32_t texture_extension_number;
extern int32_t texture_mode;

extern float gl_depth_min, gl_depth_max;

void gl_upload_32(uint32_t *data, int32_t width, int32_t height, bool mipmap, bool alpha);
void gl_upload_8(uint8_t *data, int32_t width, int32_t height, bool mipmap, bool alpha);
void gl_upload_8_extension(uint8_t *data, int32_t width, int32_t height, bool mipmap);
[[nodiscard]] int32_t gl_texture_load(
    const char *identifier, int32_t width, int32_t height, uint8_t *data, bool mipmap, bool alpha
);
[[nodiscard]] int32_t gl_texture_find(char *identifier);

typedef struct {
    float x, y, z;
    float s, t;
    float r, g, b;
} gl_vertex_t;

extern gl_vertex_t gl_vertex;

extern int32_t gl_x, gl_y, gl_width, gl_height;

// render_local.h -- private refresh defs

constexpr double ALIAS_BASE_SIZE_RATIO = (1.0 / 11.0);
// normalizing factor so player model works out to about
//  1 pixel per triangle
constexpr int32_t INTERLEAVED_BITMAP_HEIGHT_MAX = 480;

constexpr int32_t TILE_SIZE = 128; // size of textures generated for tiled surfaces

constexpr int32_t SKY_SHIFT = 7;
constexpr int32_t SKY_SIZE = (1 << SKY_SHIFT);
constexpr int32_t SKY_MASK = (SKY_SIZE - 1);

constexpr double BACK_FACE_EPSILON = 0.01;

constexpr int32_t VERTEX_NORMALS_COUNT = 162;

[[nodiscard]] texture_t *render_texture_animation(texture_t *base);

typedef struct surface_cache_t {
    struct surface_cache_t *next;
    int32_t light_adjust[SURFACE_LIGHT_STYLES_MAX]; // checked for strobe flush
    int32_t dynamic_light;
    int32_t size; // including header
    uint32_t width;
    uint32_t height; // DEBUG only needed for debug
    float mipmap_scale;
    struct texture_t *texture; // checked for animating textures
    uint8_t data[4];           // width*height elements
} surface_cache_t;

typedef struct {
    pixel_t *surface_data;     // destination for generated surface
    int32_t row_bytes;         // destination logical width in bytes
    surface_memory_t *surface; // description for surface to generate
    fixed_8_t light_adjust[SURFACE_LIGHT_STYLES_MAX];
    // adjust for lightmap levels for dynamic lighting
    texture_t *texture;     // corrected for animating textures
    int32_t surface_mipmap; // mipmapped ratio of surface texels / world pixels
    int32_t surface_width;  // in mipmapped texels
    int32_t surface_height; // in mipmapped texels
} draw_surface_t;

typedef enum {
    PARTICLE_TYPE_STATIC,
    PARTICLE_TYPE_GRAVITY,
    PARTICLE_TYPE_SLOW_GRAVITY,
    PARTICLE_TYPE_FIRE,
    PARTICLE_TYPE_EXPLODE,
    PARTICLE_TYPE_EXPLODE_2,
    PARTICLE_TYPE_BLOB,
    PARTICLE_TYPE_BLOB_2
} particle_type_t;

// !!! if this is changed, it must be changed in d_ifacea.h too !!!
typedef struct particle_t {
    // driver-usable fields
    vector_3_t origin;
    float color;
    // drivers never touch the following fields
    struct particle_t *next;
    vector_3_t velocity;
    float ramp;
    float die;
    particle_type_t type;
} particle_t;

//====================================================

extern vector_3_t model_origin;
extern vector_3_t render_entity_origin;
extern client_entity_t *entity_current;
extern int32_t render_visible_frame_count; // ??? what difs?
extern int32_t render_frame_count;
extern plane_memory_t frustum[4];
extern int32_t brush_polygons_count, alias_polygons_count;

//
// view origin
//

//
// screen size info
//
extern leaf_memory_t *render_view_leaf, *render_view_leaf_old;
extern int32_t draw_light_style_value[256]; // 8.8 fraction of base light value

extern bool environment_map;
extern int32_t texture_current;
extern int32_t textures_count[2];
extern int32_t particle_texture;
extern int32_t network_graph_texture; // netgraph texture
extern int32_t player_textures;

extern int32_t sky_texture_number; // index in the loaded model, not gl texture object

extern console_variable_t render_no_refresh;
extern console_variable_t render_draw_entities;
extern console_variable_t render_draw_world;
extern console_variable_t render_draw_view_model;
extern console_variable_t render_speeds;
extern console_variable_t render_water_warp;
extern console_variable_t render_fullbright;
extern console_variable_t render_lightmap;
extern console_variable_t render_shadows;
extern console_variable_t render_mirror_alpha;
extern console_variable_t render_water_alpha;
extern console_variable_t render_dynamic;
extern console_variable_t render_no_visibility;
extern console_variable_t render_network_graph;

extern console_variable_t gl_clear;
extern console_variable_t gl_cull;
extern console_variable_t gl_polygon_enabled;
extern console_variable_t gl_texture_sort;
extern console_variable_t gl_smooth_models;
extern console_variable_t gl_affine_models;
extern console_variable_t gl_polygon_blend;
extern console_variable_t gl_keep_tjunctions;
extern console_variable_t gl_report_tjunctions;
extern console_variable_t gl_flash_blend;
extern console_variable_t gl_no_colors;
extern console_variable_t gl_finish;

extern int32_t gl_lightmap_format;
extern int32_t gl_solid_format;
extern int32_t gl_alpha_format;

extern console_variable_t gl_size_max;
extern console_variable_t gl_player_mipmap;

extern int32_t mirror_texture_number; // quake texturenum, not gltexturenum
extern bool mirror;
extern plane_memory_t *mirror_plane;

extern float render_world_matrix[16];

extern const char *gl_vendor;
extern const char *gl_renderer;
extern const char *gl_version;
extern const char *gl_extensions;

void render_player_skin_translate(int32_t player_number);
void gl_bind(int32_t texture_number);

// Multitexture
constexpr int32_t TEXTURE0_SGIS = 0x835E;
constexpr int32_t TEXTURE1_SGIS = 0x835F;

extern bool gl_multitexture_available;

void gl_multitexture_disable(void);
void gl_multitexture_enable(void);

//
// gl_warp.c
//
void gl_surface_subdivide(surface_memory_t *face);
void both_sky_layers_emit(surface_memory_t *face);
void water_polygons_emit(surface_memory_t *face);
void sky_polygons_emit(surface_memory_t *face);
void render_sky_chain_draw(surface_memory_t *surface);

//
// gl_draw.c
//
[[nodiscard]] int32_t gl_picture_texture_load(quake_picture_t *picture);
void gl_two_dimensional_set(void);

//
// gl_render_main.cpp
//
[[nodiscard]] bool render_cull_box(vector_3_t minimums, vector_3_t maximums);
void render_rotate_for_entity(client_entity_t *entity);

//
// gl_render_light.cpp
//
void render_mark_lights(dynamic_light_t *light, int32_t bit, node_memory_t *root);
void render_animate_light(void);
void render_dynamic_lights(void);
[[nodiscard]] int32_t render_light_point(vector_3_t vector);

//
// gl_entity_fragments.cpp
//
void render_entity_fragments_store(entity_fragment_t *entity_fragment_first);

//
// gl_mesh.c
//
void gl_alias_model_display_lists_make(model_t *model, alias_header_t *header);

//
// gl_render_surface.cpp
//
void render_brush_model_draw(client_entity_t *entity);
void render_world_draw(void);
void gl_lightmaps_build(void);

//
// gl_network_graph.cpp
//
void render_network_graph_draw(void);

// Defined across the GL renderer modules.

void render_brush_polygon(surface_memory_t *face);

void gl_texture_select(GLenum target);
extern uint8_t *draw_characters;
extern vector_3_t light_spot;
void render_bubble_initialize();
void render_mark_leaves(void);
extern uint8_t draw_15_to_8_table[65536];
extern console_variable_t gl_z_trick;
extern int32_t solid_sky_texture;
extern int32_t alpha_sky_texture;
extern float speed_scale;

#endif // GL_QUAKE_H
