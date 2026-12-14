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

#ifndef GL_MODEL_H
#define GL_MODEL_H

#include "model_shared.h"
#include "alias_model_format.h"
#include "sprite_format.h"

/*

d*_t structures are on-disk representations
m*_t structures are in-memory

*/

// entity effects

constexpr int32_t EFFECT_BRIGHT_FIELD = 1;
constexpr int32_t EFFECT_MUZZLE_FLASH = 2;
constexpr int32_t EFFECT_BRIGHT_LIGHT = 4;
constexpr int32_t EFFECT_DIM_LIGHT = 8;
constexpr int32_t EFFECT_FLAG_1 = 16;
constexpr int32_t EFFECT_FLAG_2 = 32;
constexpr int32_t EFFECT_BLUE = 64;
constexpr int32_t EFFECT_RED = 128;

/*
==============================================================================

BRUSH MODELS

==============================================================================
*/

//
// in memory representation
//
// !!! if this is changed, it must be changed in asm_draw.h too !!!
typedef struct {
    vector_3_t position;
} vertex_memory_t;

typedef struct texture_t {
    char name[16];
    uint32_t width, height;
    int32_t gl_texture_number;
    struct surface_memory_t *texture_chain; // for gl_texture_sort drawing
    int32_t animation_total;                // total tenths in sequence ( 0 = no)
    int32_t animation_min, animation_max;   // time for this frame min <=time< max
    struct texture_t *animation_next;       // in the animation sequence
    struct texture_t *alternate_animations; // bmodels in frmae 1 use these
    uint32_t offsets[MIPMAP_LEVELS];        // four mipmap maps stored
} texture_t;

constexpr int32_t SURFACE_PLANE_BACK = 2;
constexpr int32_t SURFACE_DRAW_SKY = 4;
constexpr int32_t SURFACE_DRAW_SPRITE = 8;
constexpr int32_t SURFACE_DRAW_TURBULENCE = 0x10;
constexpr int32_t SURFACE_DRAW_TILED = 0x20;
constexpr int32_t SURFACE_DRAW_BACKGROUND = 0x40;
constexpr int32_t SURFACE_UNDERWATER = 0x80;
constexpr int32_t SURFACE_DO_NOT_WARP = 0x100;

// !!! if this is changed, it must be changed in asm_draw.h too !!!
typedef struct {
    uint16_t v[2];
    uint32_t cached_edge_offset;
} edge_memory_t;

typedef struct {
    float vectors[2][4];
    float mipmap_adjust;
    texture_t *texture;
    int32_t flags;
} texture_info_memory_t;

constexpr int32_t VERTEX_SIZE = 7;

typedef struct gl_polygon_t {
    struct gl_polygon_t *next;
    struct gl_polygon_t *chain;
    int32_t vertices_count;
    int32_t flags;                  // for SURFACE_UNDERWATER
    float vertices[4][VERTEX_SIZE]; // variable sized (xyz s1t1 s2t2)
} gl_polygon_t;

typedef struct surface_memory_t {
    int32_t visible_frame; // should be drawn when node is crossed

    plane_memory_t *plane;
    int32_t flags;

    int32_t edge_first;  // look up in model->surfedges[], negative numbers
    int32_t edges_count; // are backwards edges

    int16_t texture_minimums[2];
    int16_t extents[2];

    int32_t light_s, light_t; // gl lightmap coordinates

    gl_polygon_t *polygons; // multiple if warped
    struct surface_memory_t *texture_chain;

    texture_info_memory_t *texture_info;

    // lighting info
    int32_t dynamic_light_frame;
    int32_t dynamic_light_bits;

    int32_t lightmap_texture_number;
    uint8_t styles[SURFACE_LIGHT_STYLES_MAX];
    int32_t cached_light[SURFACE_LIGHT_STYLES_MAX]; // values currently used in lightmap
    bool cached_dynamic_light;                      // true if dynamic light in cache
    uint8_t *samples;                               // [numstyles*surfsize]
} surface_memory_t;

typedef struct node_memory_t {
    // common with leaf
    int32_t contents;      // 0, to differentiate from leafs
    int32_t visible_frame; // node needs to be traversed if current

    float minimums_maximums[6]; // for bounding box culling

    struct node_memory_t *parent;

    // node specific
    plane_memory_t *plane;
    struct node_memory_t *children[2];

    uint16_t surface_first;
    uint16_t surfaces_count;
} node_memory_t;

typedef struct leaf_memory_t {
    // common with node
    int32_t contents;      // wil be a negative contents number
    int32_t visible_frame; // node needs to be traversed if current

    float minimums_maximums[6]; // for bounding box culling

    struct node_memory_t *parent;

    // leaf specific
    uint8_t *compressed_visibility;
    entity_fragment_t *entity_fragments;

    surface_slot_t *mark_surface_first;
    int32_t mark_surfaces_count;
    int32_t key; // BSP sequence number for leaf's contents
    uint8_t ambient_sound_level[AMBIENT_SOUNDS_COUNT];
} leaf_memory_t;

/*
==============================================================================

SPRITE MODELS

==============================================================================
*/

// FIXME: shorten these?
typedef struct sprite_frame_memory_t {
    int32_t width;
    int32_t height;
    float up, down, left, right;
    int32_t gl_texture_number;
} sprite_frame_memory_t;

typedef struct {
    int32_t frames_count;
    float *intervals;
    sprite_frame_memory_t *frames[1];
} sprite_group_memory_t;

typedef struct {
    sprite_frame_type_t type;
    sprite_frame_memory_t *frame_pointer;
} sprite_frame_description_memory_t;

typedef struct {
    int32_t type;
    int32_t width_max;
    int32_t height_max;
    int32_t frames_count;
    float beam_length; // remove?
    void *cache_spot;  // remove?
    sprite_frame_description_memory_t frames[1];
} sprite_memory_t;

/*
==============================================================================

ALIAS MODELS

Alias models are position independent, so the cache manager can move them.
==============================================================================
*/

typedef struct {
    int32_t pose_first;
    int32_t poses_count;
    float interval;
    triangle_vertex_disk_t bounding_box_min;
    triangle_vertex_disk_t bounding_box_max;
    int32_t frame;
    char name[16];
} alias_frame_description_memory_t;

typedef struct {
    triangle_vertex_disk_t bounding_box_min;
    triangle_vertex_disk_t bounding_box_max;
    int32_t frame;
} alias_group_frame_description_memory_t;

typedef struct {
    int32_t frames_count;
    int32_t intervals;
    alias_group_frame_description_memory_t frames[1];
} alias_group_memory_t;

// !!! if this is changed, it must be changed in asm_draw.h too !!!
typedef struct triangle_memory_t {
    int32_t faces_front;
    int32_t vertex_index[3];
} triangle_memory_t;

constexpr int32_t SKINS_MAX = 32;

typedef struct {
    int32_t identifier;
    int32_t version;
    vector_3_t scale;
    vector_3_t scale_origin;
    float bounding_radius;
    vector_3_t eye_position;
    int32_t skin_count;
    int32_t skin_width;
    int32_t skin_height;
    int32_t vertices_count;
    int32_t triangles_count;
    int32_t frames_count;
    sync_type_t sync_type;
    int32_t flags;
    float size;

    int32_t poses_count;
    int32_t pose_vertices;
    int32_t pose_data; // numposes*poseverts trivert_t
    int32_t commands;  // gl command list with embedded s/t
    int32_t gl_texture_number[SKINS_MAX][4];
    alias_frame_description_memory_t frames[1]; // variable sized
} alias_header_t;

constexpr int32_t ALIAS_VERTICES_MAX = 1024;
constexpr int32_t ALIAS_FRAMES_MAX = 256;
constexpr int32_t SPRITE_FRAMES_MAX = 1024;
constexpr int32_t ALIAS_TRIANGLES_MAX = 2048;
extern alias_header_t *header_pointer;
extern texture_vertex_disk_t texture_coordinate_vertices[ALIAS_VERTICES_MAX];
extern triangle_memory_t triangles[ALIAS_TRIANGLES_MAX];
extern triangle_vertex_disk_t *pose_vertices[ALIAS_FRAMES_MAX];

//===================================================================

//
// Whole model
//

typedef enum {
    MODEL_TYPE_BRUSH,
    MODEL_TYPE_SPRITE,
    MODEL_TYPE_ALIAS
} model_type_t;

constexpr int32_t EFFECT_ROCKET = 1;      // leave a trail
constexpr int32_t EFFECT_GRENADE = 2;     // leave a trail
constexpr int32_t EFFECT_GIB = 4;         // leave a trail
constexpr int32_t EFFECT_ROTATE = 8;      // rotate (bonus items)
constexpr int32_t EFFECT_TRACER = 16;     // green split trail
constexpr int32_t EFFECT_ZOMBIE_GIB = 32; // small blood trail
constexpr int32_t EFFECT_TRACER_2 = 64;   // orange split trail + rotate
constexpr int32_t EFFECT_TRACER_3 = 128;  // purple trail

typedef struct model_t {
    char name[QUAKE_PATH_MAX];
    bool need_load; // bmodels and sprites don't cache normally

    model_type_t type;
    int32_t frames_count;
    sync_type_t sync_type;

    int32_t flags;

    //
    // volume occupied by the model graphics
    //
    vector_3_t minimums, maximums;
    float radius;

    //
    // solid volume for clipping
    //
    bool clip_box;
    vector_3_t clip_minimums, clip_maximums;

    //
    // brush model
    //
    int32_t model_surface_first, model_surfaces_count;

    int32_t submodels_count;
    model_disk_t *submodels;

    int32_t planes_count;
    plane_memory_t *planes;

    int32_t leafs_count; // number of visible leafs, not counting 0
    leaf_memory_t *leafs;

    int32_t vertices_count;
    vertex_memory_t *vertices;

    int32_t edges_count;
    edge_memory_t *edges;

    int32_t nodes_count;
    node_memory_t *nodes;

    int32_t texture_info_count;
    texture_info_memory_t *texture_info;

    int32_t surfaces_count;
    surface_memory_t *surfaces;

    int32_t surface_edges_count;
    int32_t *surface_edges;

    int32_t clip_nodes_count;
    clip_node_disk_t *clip_nodes;

    int32_t mark_surfaces_count;
    surface_slot_t *mark_surfaces;

    hull_t hulls[MAP_HULLS_MAX];

    int32_t textures_count;
    texture_slot_t *textures;

    uint8_t *visibility_data;
    uint8_t *light_data;
    char *entities;

    uint32_t check_sum;
    uint32_t check_sum_2;

    //
    // additional model data
    //
    cache_user_t cache; // only access through model_extra_data

} model_t;

//============================================================================

void model_initialize(void);
void model_clear_all(void);
[[nodiscard]] model_t *model_for_name(const char *name, bool crash);
[[nodiscard]] void *model_extra_data(model_t *model); // handles caching
void model_touch(char *name);

[[nodiscard]] leaf_memory_t *model_leaf_for_point(float *vector, model_t *model);
[[nodiscard]] uint8_t *model_leaf_pvs(leaf_memory_t *leaf, model_t *model);

#endif // GL_MODEL_H

extern uint8_t player_8_bit_texels[320 * 200];
extern model_t *load_model;
extern console_variable_t gl_subdivide_size;
