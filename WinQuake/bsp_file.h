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

// upper design bounds

#ifndef BSP_FILE_H
#define BSP_FILE_H

constexpr int32_t MAP_HULLS_MAX = 4;

constexpr int32_t MAP_MODELS_MAX = 256;
constexpr int32_t MAP_BRUSHES_MAX = 4096;
constexpr int32_t MAP_ENTITIES_MAX = 1024;
constexpr int32_t MAP_ENTITY_STRING_MAX = 65536;

constexpr int32_t MAP_PLANES_MAX = 32767;
constexpr int32_t MAP_NODES_MAX = 32767;      // because negative shorts are contents
constexpr int32_t MAP_CLIP_NODES_MAX = 32767; //
constexpr int32_t MAP_LEAFS_MAX = 8192;
constexpr int32_t MAP_VERTICES_MAX = 65535;
constexpr int32_t MAP_FACES_MAX = 65535;
constexpr int32_t MAP_MARK_SURFACES_MAX = 65535;
constexpr int32_t MAP_TEXTURE_INFO_MAX = 4096;
constexpr int32_t MAP_EDGES_MAX = 256000;
constexpr int32_t MAP_SURFACE_EDGES_MAX = 512000;
constexpr int32_t MAP_TEXTURES_MAX = 512;
constexpr int32_t MAP_MIP_TEXTURE_MAX = 0x200000;
constexpr int32_t MAP_LIGHTING_MAX = 0x100000;
constexpr int32_t MAP_VISIBILITY_MAX = 0x100000;

constexpr int32_t MAP_PORTALS_MAX = 65536;

// key / value pair sizes

constexpr int32_t KEY_MAX = 32;
constexpr int32_t VALUE_MAX = 1024;

//=============================================================================

constexpr int32_t BSP_VERSION = 29;

typedef struct {
    int32_t file_offset, file_length;
} lump_t;

constexpr int32_t LUMP_ENTITIES = 0;
constexpr int32_t LUMP_PLANES = 1;
constexpr int32_t LUMP_TEXTURES = 2;
constexpr int32_t LUMP_VERTICES = 3;
constexpr int32_t LUMP_VISIBILITY = 4;
constexpr int32_t LUMP_NODES = 5;
constexpr int32_t LUMP_TEXTURE_INFO = 6;
constexpr int32_t LUMP_FACES = 7;
constexpr int32_t LUMP_LIGHTING = 8;
constexpr int32_t LUMP_CLIP_NODES = 9;
constexpr int32_t LUMP_LEAFS = 10;
constexpr int32_t LUMP_MARK_SURFACES = 11;
constexpr int32_t LUMP_EDGES = 12;
constexpr int32_t LUMP_SURFACE_EDGES = 13;
constexpr int32_t LUMP_MODELS = 14;

constexpr int32_t HEADER_LUMPS = 15;

typedef struct {
    float minimums[3], maximums[3];
    float origin[3];
    int32_t head_node[MAP_HULLS_MAX];
    int32_t visible_leafs; // not including the solid leaf 0
    int32_t face_first, faces_count;
} model_disk_t;

typedef struct {
    int32_t version;
    lump_t lumps[HEADER_LUMPS];
} bsp_header_disk_t;

typedef struct {
    int32_t mip_texture_count;
    int32_t data_offset[4]; // [nummiptex]
} mip_texture_lump_disk_t;

constexpr int32_t MIP_LEVELS = 4;

typedef struct mip_texture_t {
    char name[16];
    uint32_t width, height;
    uint32_t offsets[MIP_LEVELS]; // four mip maps stored
} mip_texture_t;

typedef struct {
    float point[3];
} vertex_disk_t;

// 0-2 are axial planes
constexpr int32_t PLANE_X = 0;
constexpr int32_t PLANE_Y = 1;
constexpr int32_t PLANE_Z = 2;

// 3-5 are non-axial planes snapped to the nearest
constexpr int32_t PLANE_ANY_X = 3;
constexpr int32_t PLANE_ANY_Y = 4;
constexpr int32_t PLANE_ANY_Z = 5;

typedef struct {
    float normal[3];
    float distance;
    int32_t type; // PLANE_X - PLANE_ANY_Z ?remove? trivial to regenerate
} plane_disk_t;

constexpr int32_t CONTENTS_EMPTY = -1;
constexpr int32_t CONTENTS_SOLID = -2;
constexpr int32_t CONTENTS_WATER = -3;
constexpr int32_t CONTENTS_SLIME = -4;
constexpr int32_t CONTENTS_LAVA = -5;
constexpr int32_t CONTENTS_SKY = -6;
constexpr int32_t CONTENTS_ORIGIN = -7; // removed at csg time
constexpr int32_t CONTENTS_CLIP = -8;   // changed to contents_solid

constexpr int32_t CONTENTS_CURRENT_0 = -9;
constexpr int32_t CONTENTS_CURRENT_90 = -10;
constexpr int32_t CONTENTS_CURRENT_180 = -11;
constexpr int32_t CONTENTS_CURRENT_270 = -12;
constexpr int32_t CONTENTS_CURRENT_UP = -13;
constexpr int32_t CONTENTS_CURRENT_DOWN = -14;

typedef struct {
    int32_t plane_number;
    int16_t children[2]; // negative numbers are -(leafs+1), not nodes
    int16_t minimums[3]; // for sphere culling
    int16_t maximums[3];
    uint16_t face_first;
    uint16_t faces_count; // counting both sides
} node_disk_t;

typedef struct {
    int32_t plane_number;
    int16_t children[2]; // negative numbers are contents
} clip_node_disk_t;

typedef struct texture_info_t {
    float vectors[2][4]; // [s/t][xyz offset]
    int32_t mip_texture;
    int32_t flags;
} texture_info_t;

constexpr int32_t TEXTURE_SPECIAL = 1; // sky or slime, no lightmap or 256 subdivision

// note that edge 0 is never used, because negative edge nums are used for
// counterclockwise use of the edge in a face
typedef struct {
    uint16_t v[2]; // vertex numbers
} edge_disk_t;

constexpr int32_t SURFACE_LIGHT_STYLES_MAX = 4;

typedef struct {
    int16_t plane_number;
    int16_t side;

    int32_t edge_first; // we must support > 64k edges
    int16_t edges_count;
    int16_t texture_info;

    // lighting info
    uint8_t styles[SURFACE_LIGHT_STYLES_MAX];
    int32_t light_offset; // start of [numstyles*surfsize] samples
} face_disk_t;

constexpr int32_t AMBIENT_WATER = 0;
constexpr int32_t AMBIENT_SKY = 1;
constexpr int32_t AMBIENT_SLIME = 2;
constexpr int32_t AMBIENT_LAVA = 3;

constexpr int32_t AMBIENT_SOUNDS_COUNT = 4; // automatic ambient sounds

// leaf 0 is the generic CONTENTS_SOLID leaf, used for all solid areas
// all other leafs need visibility info
typedef struct {
    int32_t contents;
    int32_t visibility_offset; // -1 = no visibility info

    int16_t minimums[3]; // for frustum culling
    int16_t maximums[3];

    uint16_t mark_surface_first;
    uint16_t mark_surfaces_count;

    uint8_t ambient_level[AMBIENT_SOUNDS_COUNT];
} leaf_disk_t;

//============================================================================

#endif
