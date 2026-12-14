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
//
// alias_model_format.h: header file for model generation program
//

// *********************************************************
// * This file must be identical in the modelgen directory *
// * and in the Quake directory, because it's used to      *
// * pass data from one to the other via model files.      *
// *********************************************************

#ifndef ALIAS_MODEL_FORMAT_H
#define ALIAS_MODEL_FORMAT_H

constexpr int32_t ALIAS_VERSION = 6;

constexpr int32_t ALIAS_ON_SEAM = 0x0020;

typedef enum {
    SYNC_TYPE_SYNCHRONIZED = 0,
    SYNC_TYPE_RANDOM
} sync_type_t;

typedef enum {
    ALIAS_SINGLE = 0,
    ALIAS_GROUP
} alias_frame_type_t;

typedef enum {
    ALIAS_SKIN_SINGLE = 0,
    ALIAS_SKIN_GROUP
} alias_skin_type_t;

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
} alias_model_header_disk_t;

// TODO: could be shorts

typedef struct {
    int32_t on_seam;
    int32_t s;
    int32_t t;
} texture_vertex_disk_t;

typedef struct triangle_disk_t {
    int32_t faces_front;
    int32_t vertex_index[3];
} triangle_disk_t;

constexpr int32_t DISK_TRIANGLE_FACES_FRONT = 0x0010;

// This mirrors trivert_t in trilib.h, is present so Quake knows how to
// load this data

typedef struct {
    uint8_t v[3];
    uint8_t light_normal_index;
} triangle_vertex_disk_t;

typedef struct {
    triangle_vertex_disk_t bounding_box_min; // lightnormal isn't used
    triangle_vertex_disk_t bounding_box_max; // lightnormal isn't used
    char name[16];                           // frame name from grabbing
} alias_frame_disk_t;

typedef struct {
    int32_t frames_count;
    triangle_vertex_disk_t bounding_box_min; // lightnormal isn't used
    triangle_vertex_disk_t bounding_box_max; // lightnormal isn't used
} alias_group_disk_t;

typedef struct {
    int32_t skin_count;
} alias_skin_group_disk_t;

typedef struct {
    float interval;
} alias_interval_disk_t;

typedef struct {
    float interval;
} alias_skin_interval_disk_t;

typedef struct {
    alias_frame_type_t type;
} alias_frame_type_disk_t;

typedef struct {
    alias_skin_type_t type;
} alias_skin_type_disk_t;

constexpr int32_t ID_POLYGON_HEADER = (('O' << 24) + ('P' << 16) + ('D' << 8) + 'I');
// little-endian "IDPO"

#endif
