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
// common_server.cpp -- the parts of common.cpp that differ in qwsv

#include "quakeworld_server_definitions.h"

void common_shareware_check(bool files_modified) {
    (void)files_modified; // the server runs with any data files
}

void common_disc_icon_begin(void) {
}

void common_disc_icon_end(void) {
}

int32_t info_character_filter(const char *key, int32_t character) {
    assert_true(key != nullptr);
    assert_true(character >= 0 && character <= 255);
    (void)key;
    if (!static_cast<bool>(server_high_characters.value)) {
        character &= 127;
        if (character < 32 || character > 127) {
            return -1;
        }
    }
    assert_true(character >= -1 && character <= 255);
    return character;
}
