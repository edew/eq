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
#ifndef WAD_H
#define WAD_H

// wad.h

//===============
//   TYPES
//===============

constexpr int32_t COMPRESSION_NONE = 0;
constexpr int32_t COMPRESSION_LZSS = 1;

constexpr int32_t WAD_TYPE_NONE = 0;
constexpr int32_t WAD_TYPE_LABEL = 1;

constexpr int32_t WAD_TYPE_LUMPY = 64; // 64 + grab command number
constexpr int32_t WAD_TYPE_PALETTE = 64;
constexpr int32_t WAD_TYPE_QUAKE_TEXTURE = 65;
constexpr int32_t WAD_TYPE_QUAKE_PICTURE = 66;
constexpr int32_t WAD_TYPE_SOUND = 67;
constexpr int32_t WAD_TYPE_MIPMAP_TEXTURE = 68;

typedef struct {
    int32_t width, height;
    uint8_t data[4]; // variably sized
} quake_picture_t;

typedef struct {
    char identification[4]; // should be WAD2 or 2DAW
    int32_t lumps_count;
    int32_t info_table_offset;
} wad_info_t;

typedef struct {
    int32_t file_position;
    int32_t disk_size;
    int32_t size; // uncompressed
    char type;
    char compression;
    char pad_1, pad_2;
    char name[16]; // must be null terminated
} lump_info_t;

extern int32_t wad_lumps_count;
extern lump_info_t *wad_lumps;
extern uint8_t *wad_base;

void wad_file_load(const char *file_name);
void wad_name_cleanup(const char *input, char *output);
[[nodiscard]] lump_info_t *wad_lump_info_get(const char *name);
[[nodiscard]] void *wad_lump_name_get(const char *name);
[[nodiscard]] void *wad_lump_number_get(int32_t number);

void picture_swap(quake_picture_t *picture);

#endif // WAD_H
