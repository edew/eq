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
// wad.c

#include "quake_definitions.h"
#include "loop_bound.h"

int32_t wad_lumps_count;
// the lump table of gfx.wad has a few hundred entries
constexpr int32_t WAD_LUMPS_MAX = 4096;
lump_info_t *wad_lumps;
uint8_t *wad_base;

/*
==================
wad_name_cleanup

Lowercases name and pads with spaces and a terminating 0 to the length of
lump_info_t->name.
Used so lumpname lookups can proceed rapidly by comparing 4 chars at a time
Space padding is so names can be printed nicely in tables.
Can safely be performed in place.
==================
*/
void wad_name_cleanup(const char *input, char *output) {
    assert_true(input != nullptr);
    assert_true(output != nullptr);
    int32_t i;
    int32_t character;

    for (i = 0; i < 16; i++) {
        character = character_sign_extend(input[i]);
        if (!character) {
            break;
        }

        if (character >= 'A' && character <= 'Z') {
            character += ('a' - 'A');
        }
        output[i] = static_cast<char>(character);
    }

    for (; i < 16; i++) {
        output[i] = 0;
    }
}

/*
====================
wad_file_load
====================
*/
void wad_file_load(const char *file_name) {
    assert_true(file_name != nullptr);
    assert_true(file_name[0] != 0);
    lump_info_t *lump_cursor;
    wad_info_t *header;
    uint32_t i;
    int32_t info_table_offset;

    wad_base = file_hunk_load(file_name);
    if (!wad_base) {
        system_error("W_LoadWadFile: couldn't load %s", file_name);
    }

    header = reinterpret_cast<wad_info_t *>(wad_base);

    if (header->identification[0] != 'W' || header->identification[1] != 'A' ||
        header->identification[2] != 'D' || header->identification[3] != '2') {
        system_error("Wad file %s doesn't have WAD2 id\n", file_name);
    }

    wad_lumps_count = endian_little_long(header->lumps_count);
    info_table_offset = endian_little_long(header->info_table_offset);
    assert_true(wad_lumps_count >= 0 && wad_lumps_count <= WAD_LUMPS_MAX);
    assert_true(info_table_offset >= static_cast<int32_t>(sizeof(wad_info_t)));
    wad_lumps = reinterpret_cast<lump_info_t *>(wad_base + info_table_offset);

    for (i = 0, lump_cursor = wad_lumps;
         i < static_cast<uint32_t>(loop_bound_check(wad_lumps_count, WAD_LUMPS_MAX));
         i++, lump_cursor++) {
        lump_cursor->file_position = endian_little_long(lump_cursor->file_position);
        lump_cursor->size = endian_little_long(lump_cursor->size);
        wad_name_cleanup(lump_cursor->name, lump_cursor->name);
        if (lump_cursor->type == WAD_TYPE_QUAKE_PICTURE) {
            picture_swap(
                reinterpret_cast<quake_picture_t *>(wad_base + lump_cursor->file_position)
            );
        }
    }
}

/*
=============
wad_lump_info_get
=============
*/
lump_info_t *wad_lump_info_get(const char *name) {
    assert_true(name != nullptr);
    assert_true(wad_lumps != nullptr); // wad_file_load ran
    int32_t i;
    lump_info_t *lump_cursor;
    char clean[16];

    wad_name_cleanup(name, clean);

    for (lump_cursor = wad_lumps, i = 0; i < loop_bound_check(wad_lumps_count, WAD_LUMPS_MAX);
         i++, lump_cursor++) {
        if (!strcmp(clean, lump_cursor->name)) {
            assert_true(lump_cursor >= wad_lumps && lump_cursor < wad_lumps + wad_lumps_count);
            return lump_cursor;
        }
    }

    system_error("W_GetLumpinfo: %s not found", name);
    return NULL;
}

void *wad_lump_name_get(const char *name) {
    assert_true(name != nullptr);
    assert_true(wad_base != nullptr);
    lump_info_t *lump;

    lump = wad_lump_info_get(name);

    return wad_base + lump->file_position;
}

void *wad_lump_number_get(int32_t number) {
    assert_true(wad_base != nullptr);
    lump_info_t *lump;

    if (number < 0 || number > wad_lumps_count) {
        system_error("W_GetLumpNum: bad number: %i", number);
    }

    assert_true(number < wad_lumps_count); // the check above lets number == wad_lumps_count through
    lump = wad_lumps + number;

    return wad_base + lump->file_position;
}

/*
=============================================================================

automatic byte swapping

=============================================================================
*/

void picture_swap(quake_picture_t *picture) {
    assert_true(picture != nullptr);
    picture->width = endian_little_long(picture->width);
    picture->height = endian_little_long(picture->height);
}
