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
#ifndef SPRITE_FORMAT_H
#define SPRITE_FORMAT_H

//
// sprite_format.h: header file for sprite generation program
//

// **********************************************************
// * This file must be identical in the spritegen directory *
// * and in the Quake directory, because it's used to       *
// * pass data from one to the other via .spr files.        *
// **********************************************************

//-------------------------------------------------------
// This program generates .spr sprite package files.
// The format of the files is as follows:
//
// sprite_disk_t file header structure
// <repeat sprite_disk_t.numframes times>
//   <if spritegroup, repeat sprite_group_disk_t.numframes times>
//     sprite_frame_disk_t frame header structure
//     sprite bitmap
//   <else (single sprite frame)>
//     sprite_frame_disk_t frame header structure
//     sprite bitmap
// <endrepeat>
//-------------------------------------------------------

constexpr int32_t SPRITE_VERSION = 1;

// sync_type_t is in model_shared.h

// TODO: shorten these?
typedef struct {
    int32_t identifier;
    int32_t version;
    int32_t type;
    float bounding_radius;
    int32_t width;
    int32_t height;
    int32_t frames_count;
    float beam_length;
    sync_type_t sync_type;
} sprite_disk_t;

constexpr int32_t SPRITE_VIEW_PLANE_PARALLEL_UPRIGHT = 0;
constexpr int32_t SPRITE_FACING_UPRIGHT = 1;
constexpr int32_t SPRITE_VIEW_PLANE_PARALLEL = 2;
constexpr int32_t SPRITE_ORIENTED = 3;
constexpr int32_t SPRITE_VIEW_PLANE_PARALLEL_ORIENTED = 4;

typedef struct {
    int32_t origin[2];
    int32_t width;
    int32_t height;
} sprite_frame_disk_t;

typedef struct {
    int32_t frames_count;
} sprite_group_disk_t;

typedef struct {
    float interval;
} sprite_interval_disk_t;

typedef enum {
    SPRITE_FRAME_TYPE_SINGLE = 0,
    SPRITE_FRAME_TYPE_GROUP
} sprite_frame_type_t;

typedef struct {
    sprite_frame_type_t type;
} sprite_frame_type_disk_t;

constexpr int32_t ID_SPRITE_HEADER = (('P' << 24) + ('S' << 16) + ('D' << 8) + 'I');
// little-endian "IDSP"

#endif // SPRITE_FORMAT_H
