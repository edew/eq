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

#ifndef DRAW_H
#define DRAW_H

// draw.h -- these are the only functions outside the refresh allowed
// to touch the vid buffer

extern quake_picture_t *draw_disc; // also used on status_bar

void draw_initialize(void);
void draw_character(int32_t x, int32_t y, int32_t number);
void draw_debug_character(char number);
void draw_sub_picture(
    int32_t x,
    int32_t y,
    quake_picture_t *picture,
    int32_t source_x,
    int32_t source_y,
    int32_t width,
    int32_t height
);
void draw_picture(int32_t x, int32_t y, quake_picture_t *picture);
void draw_picture_transparent(int32_t x, int32_t y, quake_picture_t *picture);
void draw_picture_transparent_translate(
    int32_t x, int32_t y, quake_picture_t *picture, const uint8_t *translation
);
void draw_console_background(int32_t lines);
void draw_disc_begin(void);
void draw_disc_end(void);
void draw_tile_clear(int32_t x, int32_t y, int32_t width, int32_t handle);
void draw_fill(int32_t x, int32_t y, int32_t width, int32_t handle, int32_t character);
void draw_fade_screen(void);
void draw_string(int32_t x, int32_t y, const char *string);
void draw_alternate_string(int32_t x, int32_t y, char *string);
[[nodiscard]] quake_picture_t *draw_picture_from_wad(const char *name);
[[nodiscard]] quake_picture_t *draw_picture_cache(const char *path);
void draw_crosshair(void);

#endif // DRAW_H
