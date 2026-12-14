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
#ifndef VIDEO_H
#define VIDEO_H

// video.h -- video driver defs

constexpr int32_t VIDEO_COLOR_BITS = 6;
constexpr int32_t VIDEO_GRADES = (1 << VIDEO_COLOR_BITS);

// a pixel can be one, two, or four bytes
typedef uint8_t pixel_t;

typedef struct view_rectangle_t {
    int32_t x, y, width, height;
    struct view_rectangle_t *next;
} view_rectangle_t;

typedef struct {
    pixel_t *buffer;        // invisible buffer
    pixel_t *color_map;     // 256 * VIDEO_GRADES size
    uint16_t *color_map_16; // 256 * VIDEO_GRADES size
    int32_t fullbright;     // index of first fullbright color
    uint32_t row_bytes;     // may be > width if displayed in a window
    uint32_t width;
    uint32_t height;
    float aspect; // width / height -- < 0 is taller than wide
    int32_t pages_count;
    bool recalculate_refresh_definition; // if true, recalc vid-based stuff
    pixel_t *console_buffer;
    int32_t console_row_bytes;
    uint32_t console_width;
    uint32_t console_height;
    int32_t warp_width_max;
    int32_t warp_height_max;
    pixel_t *direct; // direct drawing to framebuffer, if not
                     //  NULL
} video_definition_t;

extern video_definition_t video; // global video state
extern uint16_t draw_8_to_16_table[256];
extern uint32_t draw_8_to_24_table[256];

void video_palette_set(const uint8_t *palette);
// called at startup and after any gamma correction

void video_shift_palette(const uint8_t *palette);
// called for bonus and pain flashes, and for underwater color changes

void video_initialize(uint8_t *palette);
// Called at startup to set up translation tables, takes 256 8 bit RGB values
// the palette data will go away after the call, so it must be copied off if
// the video driver will need it again

void video_shutdown(void);
// Called at shutdown

void video_update(view_rectangle_t *rectangles);
// flushes the given rectangles from the view buffer to the screen

[[nodiscard]] int32_t video_mode_set(int32_t mode_number, uint8_t *palette);
// sets the mode; only used by the Quake engine for resetting to mode 0 (the
// base mode) on memory allocation failures

void video_buffer_lock(void);
void video_buffer_unlock(void);

[[nodiscard]] bool video_is_8_bit(void);

#endif // VIDEO_H
