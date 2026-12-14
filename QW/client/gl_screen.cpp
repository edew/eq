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

// screen.c -- master for refresh, status bar, console, chat, notify, etc

#include "quake_definitions.h"
#include "loop_bound.h"

#include <time.h>

// Screenshots read the frame buffer into one static buffer: nothing is
// allocated at runtime, and a screen larger than 4K UHD is refused.
constexpr int32_t SCREENSHOT_PIXELS_MAX = 4096 * 2304;
static uint8_t screenshot_buffer[SCREENSHOT_PIXELS_MAX * 3 + 18];

/*

background clear
rendering
turtle/net/ram icons
status_bar
centerprint / slow centerprint
notify lines
intermission / finale overlay
loading plaque
console
menu

required background clears
required update regions


syncronous draw mode or async
One off screen buffer, with updates either copied or xblited
Need to double buffer?


async draw will require the refresh area to be cleared, because it will be
xblited, but sync draw can just ignore it.

sync
draw

CenterPrint ()
SlowPrint ()
screen_update ();
console_printf ();

net 
turn off messages option

the refresh is allways rendered, unless the console is full screen


console is:
	notify lines
	half
	full
	

*/

int32_t gl_x, gl_y, gl_width, gl_height;

// only the refresh window will be updated unless these variables are flagged
int32_t screen_copy_top;
bool screen_copy_everything;

float screen_console_current;
float screen_console_lines; // lines of console to display

static float field_of_view_old;
console_variable_t screen_view_size = {"viewsize", "100", true};
static console_variable_t screen_field_of_view = {"fov", "90"}; // 10 - 170
static console_variable_t screen_console_speed = {"scr_conspeed", "300"};
static console_variable_t screen_center_time = {"scr_centertime", "2"};
static console_variable_t screen_show_ram = {"showram", "1"};
static console_variable_t screen_show_turtle = {"showturtle", "0"};
static console_variable_t screen_show_pause = {"showpause", "1"};
static console_variable_t screen_print_speed = {"scr_printspeed", "8"};
static console_variable_t screen_allow_snap = {"scr_allowsnap", "1"};
static console_variable_t gl_triple_buffer = {"gl_triplebuffer", "1", true};

static bool screen_initialized; // ready to draw
bool screen_skip_update;
bool block_drawing;

static quake_picture_t *screen_ram;
static quake_picture_t *screen_network;
static quake_picture_t *screen_turtle;

int32_t screen_full_update;

static int32_t clear_console;
int32_t clear_notify;

video_definition_t video; // global video state

view_rectangle_t screen_view_rectangle;

bool screen_disabled_for_loading;
static bool screen_draw_loading;
static float screen_disabled_time;

/*
===============================================================================

CENTER PRINTING

===============================================================================
*/

static char screen_center_string[1024];
static float screen_center_time_start; // for slow victory printing
static float screen_center_time_off;
static int32_t screen_center_lines;
static int32_t screen_erase_lines;
static int32_t screen_erase_center;

/*
==============
screen_center_print

Called for important messages that should stay in the center of the screen
for a few moments
==============
*/
void screen_center_print(char *string) {
    assert_true(string != nullptr);
    assert_true(screen_center_lines >= 0);
    string_copy_count(screen_center_string, string, sizeof(screen_center_string) - 1);
    screen_center_time_off = screen_center_time.value;
    screen_center_time_start = static_cast<float>(client_state.time);

    // count the number of lines for centering
    screen_center_lines = 1;
    for (int32_t iteration = 0; loop_iteration_check(*string, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        if (*string == '\n') {
            screen_center_lines++;
        }
        string++;
    }
}

static void screen_center_string_draw(void) {
    assert_true(screen_center_lines >= 1);
    assert_true(screen_center_string[sizeof(screen_center_string) - 1] == 0);
    int32_t length;
    int32_t j;
    int32_t remaining;

    // the finale prints the characters one at a time
    if (client_state.intermission) {
        remaining = static_cast<int32_t>(
            static_cast<double>(screen_print_speed.value) *
            (client_state.time - static_cast<double>(screen_center_time_start))
        );
    } else {
        remaining = 9999;
    }

    screen_erase_center = 0;
    char *start = screen_center_string;

    int32_t y;
    if (screen_center_lines <= 4) {
        y = static_cast<int32_t>(video.height * 0.35);
    } else {
        y = 48;
    }

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        // scan the width of the line
        for (length = 0; length < 40; length++) {
            if (start[length] == '\n' || !start[length]) {
                break;
            }
        }
        int32_t x = static_cast<int32_t>((video.width - static_cast<uint32_t>(length * 8)) / 2);
        for (j = 0; j < loop_bound_check(length, 40); j++, x += 8) {
            draw_character(x, y, start[j]);
            if (!remaining--) {
                return;
            }
        }

        y += 8;

        for (int32_t scanned = 0;
             loop_iteration_check(*start != 0 && *start != '\n', scanned, TEXT_LENGTH_MAX);
             scanned++) {
            start++;
        }

        if (!*start) {
            break;
        }
        start++; // skip the \n
    }
}

static void screen_center_string_draw_check(void) {
    assert_true(screen_center_lines >= 0);
    assert_true(screen_erase_lines >= 0);
    screen_copy_top = 1;
    if (screen_center_lines > screen_erase_lines) {
        screen_erase_lines = screen_center_lines;
    }

    screen_center_time_off =
        static_cast<float>(static_cast<double>(screen_center_time_off) - (host_frame_time));

    if (screen_center_time_off <= 0 && !client_state.intermission) {
        return;
    }
    if (key_destination != KEY_DESTINATION_GAME) {
        return;
    }

    screen_center_string_draw();
}

//=============================================================================

/*
====================
field_of_view_calculate
====================
*/
[[nodiscard]] static float
field_of_view_calculate(float field_of_view_x, float width, float height) {
    assert_true(width > 0.0F);
    assert_true(height > 0.0F);

    if (field_of_view_x < 1 || field_of_view_x > 179) {
        system_error("Bad fov: %f", static_cast<double>(field_of_view_x));
    }

    float x;
    x = static_cast<float>(
        static_cast<double>(width) / tan(static_cast<double>(field_of_view_x / 360) * M_PI)
    );

    float first = static_cast<float>(atan(static_cast<double>(height / x)));

    first = static_cast<float>(static_cast<double>(first * 360) / M_PI);

    assert_true(first > 0.0F);
    return first;
}

/*
=================
screen_refresh_definition_calculate

Must be called whenever vid changes
Internal use only
=================
*/
static void screen_variables_bound(void) {
    assert_true(video.width > 0 && video.height > 0);
    assert_true(client_state.intermission >= 0);
    // bound viewsize
    if (screen_view_size.value < 30) {
        console_variable_set("viewsize", "30");
    }
    if (screen_view_size.value > 120) {
        console_variable_set("viewsize", "120");
    }

    // bound field of view
    if (screen_field_of_view.value < 10) {
        console_variable_set("fov", "10");
    }
    if (screen_field_of_view.value > 170) {
        console_variable_set("fov", "170");
    }
}

// Sets the status bar height for the view size.  Returns the view size as a
// fraction of the screen, and whether the view is full screen.
[[nodiscard]] static float screen_view_size_calculate(bool *full) {
    assert_true(full != nullptr);
    assert_true(client_state.intermission >= 0);
    *full = false;

    // intermission is always full screen
    float size;
    if (client_state.intermission) {
        size = 120;
    } else {
        size = screen_view_size.value;
    }

    if (size >= 120) {
        status_bar_lines = 0; // no status bar at all
    } else if (size >= 110) {
        status_bar_lines = 24; // no inventory
    } else {
        status_bar_lines = 24 + 16 + 8;
    }

    if (static_cast<double>(screen_view_size.value) >= 100.0) {
        *full = true;
        size = 100.0;
    } else {
        size = screen_view_size.value;
    }
    if (client_state.intermission) {
        *full = true;
        size = 100.0;
        status_bar_lines = 0;
    }
    size = static_cast<float>(static_cast<double>(size) / (100.0));

    return size;
}

// Sets the view rectangle and field of view from the full screen state.
static void screen_view_rectangle_calculate(void) {
    assert_true(video.width > 0 && video.height > 0);
    assert_true(client_state.intermission >= 0);
    bool full;
    float size = screen_view_size_calculate(&full);

    int32_t handle;
    if (!static_cast<bool>(client_status_bar.value) && full) {
        handle = static_cast<int32_t>(video.height);
    } else {
        handle = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));
    }

    render_refresh_definition.view_rectangle.width =
        static_cast<int32_t>(static_cast<float>(video.width) * size);
    if (render_refresh_definition.view_rectangle.width < 96) {
        size = static_cast<float>(96.0 / render_refresh_definition.view_rectangle.width);
        render_refresh_definition.view_rectangle.width = 96; // min for icons
    }

    render_refresh_definition.view_rectangle.height =
        static_cast<int32_t>(static_cast<float>(video.height) * size);
    if (static_cast<bool>(client_status_bar.value) || !full) {
        if (static_cast<uint32_t>(render_refresh_definition.view_rectangle.height) >
            video.height - static_cast<uint32_t>(status_bar_lines)) {
            render_refresh_definition.view_rectangle.height =
                static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));
        }
    } else if (static_cast<uint32_t>(render_refresh_definition.view_rectangle.height) >
               video.height) {
        render_refresh_definition.view_rectangle.height = static_cast<int32_t>(video.height);
    }
    render_refresh_definition.view_rectangle.x = static_cast<int32_t>(
        (video.width - static_cast<uint32_t>(render_refresh_definition.view_rectangle.width)) / 2
    );
    if (full) {
        render_refresh_definition.view_rectangle.y = 0;
    } else {
        render_refresh_definition.view_rectangle.y =
            (handle - render_refresh_definition.view_rectangle.height) / 2;
    }

    render_refresh_definition.field_of_view_x = screen_field_of_view.value;
    render_refresh_definition.field_of_view_y = field_of_view_calculate(
        render_refresh_definition.field_of_view_x,
        static_cast<float>(render_refresh_definition.view_rectangle.width),
        static_cast<float>(render_refresh_definition.view_rectangle.height)
    );

    assert_true(render_refresh_definition.view_rectangle.width >= 96);
    assert_true(
        render_refresh_definition.view_rectangle.height >= 0 &&
        static_cast<uint32_t>(render_refresh_definition.view_rectangle.height) <= video.height
    );
    screen_view_rectangle = render_refresh_definition.view_rectangle;
}

static void screen_refresh_definition_calculate(void) {
    assert_true(video.width > 0 && video.height > 0);
    assert_true(client_state.intermission >= 0);
    screen_full_update = 0; // force a background redraw
    video.recalculate_refresh_definition = false;

    // force the status bar to redraw
    status_bar_changed();

    //========================================

    screen_variables_bound();
    screen_view_rectangle_calculate();
}

/*
=================
screen_size_up_command

Keybinding command
=================
*/
void screen_size_up_command(void) {
    assert_true(screen_initialized);
    assert_true(video.height > 0);
    console_variable_value_set("viewsize", screen_view_size.value + 10);
    video.recalculate_refresh_definition = true;
}

/*
=================
screen_size_down_command

Keybinding command
=================
*/
void screen_size_down_command(void) {
    assert_true(screen_initialized);
    assert_true(video.height > 0);
    console_variable_value_set("viewsize", screen_view_size.value - 10);
    video.recalculate_refresh_definition = true;
}

//============================================================================

/*
==================
screen_initialize
==================
*/
void screen_initialize(void) {
    assert_true(!screen_initialized);
    assert_true(screen_ram == nullptr && screen_network == nullptr && screen_turtle == nullptr);
    console_variable_register(&screen_field_of_view);
    console_variable_register(&screen_view_size);
    console_variable_register(&screen_console_speed);
    console_variable_register(&screen_show_ram);
    console_variable_register(&screen_show_turtle);
    console_variable_register(&screen_show_pause);
    console_variable_register(&screen_center_time);
    console_variable_register(&screen_print_speed);
    console_variable_register(&screen_allow_snap);
    console_variable_register(&gl_triple_buffer);

    //
    // register our commands
    //
    command_add("screenshot", COMMAND_SCREEN_SCREENSHOT_COMMAND);
    command_add("snap", COMMAND_SCREEN_REMOTE_SCREENSHOT_COMMAND);
    command_add("sizeup", COMMAND_SCREEN_SIZE_UP_COMMAND);
    command_add("sizedown", COMMAND_SCREEN_SIZE_DOWN_COMMAND);

    screen_ram = draw_picture_from_wad("ram");
    screen_network = draw_picture_from_wad("net");
    screen_turtle = draw_picture_from_wad("turtle");

    assert_true(screen_ram != nullptr && screen_network != nullptr && screen_turtle != nullptr);
    screen_initialized = true;
}

/*
==============
screen_ram_draw
==============
*/
static void screen_ram_draw(void) {
    assert_true(screen_initialized);
    assert_true(screen_ram != nullptr);
    if (!static_cast<bool>(screen_show_ram.value)) {
        return;
    }

    if (!render_cache_thrash) {
        return;
    }

    draw_picture(screen_view_rectangle.x + 32, screen_view_rectangle.y, screen_ram);
}

/*
==============
screen_turtle_draw
==============
*/
static void screen_turtle_draw(void) {
    assert_true(screen_initialized);
    assert_true(screen_turtle != nullptr);
    static int32_t count;

    if (!static_cast<bool>(screen_show_turtle.value)) {
        return;
    }

    if (host_frame_time < 0.1) {
        count = 0;
        return;
    }

    count++;
    if (count < 3) {
        return;
    }

    draw_picture(screen_view_rectangle.x, screen_view_rectangle.y, screen_turtle);
}

/*
==============
screen_network_draw
==============
*/
static void screen_network_draw(void) {
    assert_true(screen_initialized);
    assert_true(screen_network != nullptr);
    if (client_static.network_channel.outgoing_sequence -
            client_static.network_channel.incoming_acknowledged <
        UPDATE_BACKUP - 1) {
        return;
    }
    if (client_static.demo_playback) {
        return;
    }

    draw_picture(screen_view_rectangle.x + 64, screen_view_rectangle.y, screen_network);
}

static void screen_frames_per_second_draw(void) {
    assert_true(frames_per_second_count >= 0);
    assert_true(status_bar_lines >= 0 && static_cast<uint32_t>(status_bar_lines) <= video.height);
    static double frame_time_last;
    static int32_t frames_per_second_last;

    if (!static_cast<bool>(show_frames_per_second.value)) {
        return;
    }

    double time = system_double_time();
    if ((time - frame_time_last) >= 1.0) {
        frames_per_second_last = frames_per_second_count;
        frames_per_second_count = 0;
        frame_time_last = time;
    }

    char text[80];
    string_format(text, "%3d FPS", frames_per_second_last);
    int32_t x = static_cast<int32_t>(video.width - strlen(text) * 8 - 8);
    int32_t y = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines) - 8);
    //	draw_tile_clear(x, y, strlen(st) * 8, 8);
    draw_string(x, y, text);
}

/*
==============
DrawPause
==============
*/
static void screen_pause_draw(void) {
    assert_true(screen_initialized);
    assert_true(video.height > 48);

    if (!static_cast<bool>(screen_show_pause.value)) { // turn off for screenshots
        return;
    }

    if (!client_state.paused) {
        return;
    }

    quake_picture_t *picture = draw_picture_cache("gfx/pause.lmp");
    assert_true(picture != nullptr);
    draw_picture(
        static_cast<int32_t>((video.width - static_cast<uint32_t>(picture->width)) / 2),
        static_cast<int32_t>((video.height - 48 - static_cast<uint32_t>(picture->height)) / 2),
        picture
    );
}

/*
==============
screen_loading_draw
==============
*/
static void screen_loading_draw(void) {
    assert_true(screen_initialized);
    assert_true(video.height > 48);

    if (!screen_draw_loading) {
        return;
    }

    quake_picture_t *picture = draw_picture_cache("gfx/loading.lmp");
    assert_true(picture != nullptr);
    draw_picture(
        static_cast<int32_t>((video.width - static_cast<uint32_t>(picture->width)) / 2),
        static_cast<int32_t>((video.height - 48 - static_cast<uint32_t>(picture->height)) / 2),
        picture
    );
}

//=============================================================================

/*
==================
screen_console_draw_prepare
==================
*/
static void screen_console_draw_prepare(void) {
    assert_true(clear_console >= 0 && clear_notify >= 0);
    assert_true(video.height > 0);
    console_resize_check();

    if (screen_draw_loading) {
        return; // never a console with loading plaque
    }

    // decide on the height of the console
    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
        screen_console_lines = static_cast<float>(video.height); // full screen
        screen_console_current = screen_console_lines;
    } else if (key_destination == KEY_DESTINATION_CONSOLE) {
        // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
        screen_console_lines = static_cast<float>(video.height / 2); // half screen
    } else {
        screen_console_lines = 0; // none visible
    }

    if (screen_console_lines < screen_console_current) {
        screen_console_current = static_cast<float>(
            static_cast<double>(screen_console_current) -
            (static_cast<double>(screen_console_speed.value) * host_frame_time)
        );
        if (screen_console_lines > screen_console_current) {
            screen_console_current = screen_console_lines;
        }

    } else if (screen_console_lines > screen_console_current) {
        screen_console_current = static_cast<float>(
            static_cast<double>(screen_console_current) +
            (static_cast<double>(screen_console_speed.value) * host_frame_time)
        );
        if (screen_console_lines < screen_console_current) {
            screen_console_current = screen_console_lines;
        }
    }

    if (clear_console++ < video.pages_count) {
        status_bar_changed();
    } else if (clear_notify++ < video.pages_count) {
    } else {
        console_notify_lines = 0;
    }
}

/*
==================
screen_console_draw
==================
*/
static void screen_console_draw(void) {
    assert_true(screen_console_current >= 0.0F);
    assert_true(clear_console >= 0);
    if (static_cast<bool>(screen_console_current)) {
        screen_copy_everything = true;
        console_draw(static_cast<int32_t>(screen_console_current));
        clear_console = 0;
    } else {
        if (key_destination == KEY_DESTINATION_GAME || key_destination == KEY_DESTINATION_MESSAGE) {
            console_notify_draw(); // only draw notify in game
        }
    }
}

/* 
============================================================================== 
 
						SCREEN SHOTS 
 
============================================================================== 
*/

typedef struct tga_header_t {
    uint8_t identifier_length, color_map_type, image_type;
    uint16_t color_map_index, color_map_length;
    uint8_t color_map_size;
    uint16_t x_origin, y_origin, width, height;
    uint8_t pixel_size, attributes;
} tga_header_t;

/* 
================== 
screen_screenshot_command
================== 
*/
void screen_screenshot_command(void) {
    assert_true(screen_initialized);
    assert_true(gl_width >= 0 && gl_height >= 0);
    char pcx_name[80];
    char check_name[OPERATING_SYSTEM_PATH_MAX];
    //
    // find a file name to save it to
    //
    string_copy(pcx_name, "quake00.tga");

    int32_t i;
    for (i = 0; i <= 99; i++) {
        pcx_name[5] = static_cast<char>(i / 10 + '0');
        pcx_name[6] = static_cast<char>(i % 10 + '0');
        string_format(check_name, "%s/%s", file_game_directory, pcx_name);
        if (system_file_time(check_name) == -1) {
            break; // file doesn't exist
        }
    }
    if (i == 100) {
        console_printf("SCR_ScreenShot_f: Couldn't create a PCX file\n");
        return;
    }

    if (gl_width * gl_height > SCREENSHOT_PIXELS_MAX) {
        console_printf("SCR_ScreenShot_f: the screen is too large for a screenshot\n");
        return;
    }
    uint8_t *buffer = screenshot_buffer;
    memory_set(buffer, 0, 18);
    buffer[2] = 2; // uncompressed type
    buffer[12] = gl_width & 255;
    buffer[13] = static_cast<uint8_t>(gl_width >> 8);
    buffer[14] = gl_height & 255;
    buffer[15] = static_cast<uint8_t>(gl_height >> 8);
    buffer[16] = 24; // pixel size

    glReadPixels(gl_x, gl_y, gl_width, gl_height, GL_RGB, GL_UNSIGNED_BYTE, buffer + 18);

    // swap rgb to bgr
    int32_t character = 18 + gl_width * gl_height * 3;
    for (i = 18; i < loop_bound_check(character, IMAGE_PIXELS_MAX); i += 3) {
        int32_t temporary = buffer[i];
        buffer[i] = buffer[i + 2];
        buffer[i + 2] = static_cast<uint8_t>(temporary);
    }
    file_write(pcx_name, buffer, gl_width * gl_height * 3 + 18);

    console_printf("Wrote %s\n", pcx_name);
}

// Fills in the PCX header for a width by height, 256 color, run length image.
static void pcx_header_fill(pcx_t *pcx, int32_t width, int32_t height) {
    assert_true(pcx != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    pcx->manufacturer = 0x0a; // PCX id
    pcx->version = 5;         // 256 color
    pcx->encoding = 1;        // uncompressed
    pcx->bits_per_pixel = 8;  // 256 color
    pcx->x_min = 0;
    pcx->y_min = 0;
    pcx->x_max = static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(width - 1)));
    pcx->y_max = static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(height - 1)));
    pcx->horizontal_resolution =
        static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(width)));
    pcx->vertical_resolution =
        static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(height)));
    memory_set(pcx->palette, 0, sizeof(pcx->palette));
    pcx->color_planes = 1; // chunky image
    pcx->bytes_per_line = static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(width)));
    pcx->palette_type = static_cast<uint16_t>(endian_little_short(2)); // not a grey scale
    memory_set(pcx->filler, 0, sizeof(pcx->filler));
}

/* 
============== 
pcx_file_write 
============== 
*/
static void pcx_file_write(
    char *file_name,
    uint8_t *data,
    int32_t width,
    int32_t height,
    int32_t row_bytes,
    uint8_t *palette,
    bool upload
) {
    assert_true(file_name != nullptr && data != nullptr && palette != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    assert_true(row_bytes >= width);
    pcx_t *pcx = static_cast<pcx_t *>(hunk_temporary_allocate(width * height * 2 + 1000));
    if (pcx == NULL) {
        console_printf("SCR_ScreenShot_f: not enough memory\n");
        return;
    }

    pcx_header_fill(pcx, width, height);

    // pack the image
    uint8_t *pack = reinterpret_cast<uint8_t *>(pcx) + offsetof(pcx_t, data);

    data += row_bytes * (height - 1);

    for (int32_t i = 0; i < loop_bound_check(height, IMAGE_DIMENSION_MAX); i++) {
        for (int32_t j = 0; j < loop_bound_check(width, IMAGE_DIMENSION_MAX); j++) {
            if ((*data & 0xc0) != 0xc0) {
                *pack++ = *data++;
            } else {
                *pack++ = 0xc1;
                *pack++ = *data++;
            }
        }

        data += row_bytes - width;
        data -= row_bytes * 2;
    }

    // write the palette
    *pack++ = 0x0c; // palette ID byte
    for (int32_t i = 0; i < 768; i++) {
        *pack++ = *palette++;
    }

    // write output file
    const int32_t length = static_cast<int32_t>(pack - reinterpret_cast<uint8_t *>(pcx));

    if (upload) {
        client_upload_start(reinterpret_cast<uint8_t *>(pcx), length);
    } else {
        file_write(file_name, pcx, length);
    }
}

/*
Find closest color in the palette for named color
*/
[[nodiscard]] static int32_t mipmap_color(int32_t result, int32_t value, int32_t second) {
    assert_true(result >= 0 && result <= 255);
    assert_true(value >= 0 && value <= 255 && second >= 0 && second <= 255);
    int32_t best = 0;
    static int32_t red_last = -1;
    static int32_t green_last = -1;
    static int32_t blue_last = -1;
    static int32_t best_last;

    if (result == red_last && value == green_last && second == blue_last) {
        return best_last;
    }

    float best_distance = 256 * 256 * 3;

    for (int32_t i = 0; i < 256; i++) {
        int32_t red_1 = host_base_palette[i * 3] - result;
        int32_t green_1 = host_base_palette[i * 3 + 1] - value;
        int32_t blue_1 = host_base_palette[i * 3 + 2] - second;
        float distance = static_cast<float>(red_1 * red_1 + green_1 * green_1 + blue_1 * blue_1);
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    red_last = result;
    green_last = value;
    blue_last = second;
    best_last = best;
    assert_true(best >= 0 && best < 256);
    return best;
}

// from gl_draw.c

static void screen_char_to_snap_draw(int32_t number, uint8_t *destination, int32_t width) {
    assert_true(number >= 0 && number < 256);
    assert_true(destination != nullptr);
    assert_true(width > 0);

    int32_t row = number >> 4;
    int32_t column = number & 15;
    uint8_t *source = draw_characters + (row << 10) + (column << 3);

    for (int32_t draw_line = 0; draw_line < 8; draw_line++) {
        for (int32_t pixel_column = 0; pixel_column < 8; pixel_column++) {
            if (source[pixel_column]) {
                destination[pixel_column] = source[pixel_column];
            } else {
                destination[pixel_column] = 98;
            }
        }
        source += 128;
        destination -= width;
    }
}

static void screen_string_to_snap_draw(
    const char *string, uint8_t *buffer, int32_t x, int32_t y, int32_t width
) {
    assert_true(string != nullptr && buffer != nullptr);
    assert_true(width > 0 && y >= 0);
    uint8_t *destination;
    const uint8_t *cursor;

    destination = buffer + ((y * width) + x);

    cursor = reinterpret_cast<const uint8_t *>(string);
    for (int32_t iteration = 0; loop_iteration_check(*cursor, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        screen_char_to_snap_draw(*cursor++, destination, width);
        destination += 8;
    }
}

/* 
================== 
screen_remote_screenshot_command
================== 
*/
// Box-filters the gl_width x gl_height RGB capture in buffer_new down to
// width x handle pixels, in place.
static void screen_snap_downsample(uint8_t *buffer_new, int32_t width, int32_t handle) {
    assert_true(buffer_new != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(handle > 0 && handle <= IMAGE_DIMENSION_MAX);
    const float fraction_width = static_cast<float>(gl_width) / static_cast<float>(width);
    const float fraction_height = static_cast<float>(gl_height) / static_cast<float>(handle);

    for (int32_t row = 0; row < loop_bound_check(handle, IMAGE_DIMENSION_MAX); row++) {
        uint8_t *destination = buffer_new + (width * 3 * row);

        for (int32_t column = 0; column < loop_bound_check(width, IMAGE_DIMENSION_MAX); column++) {
            int32_t result = 0;
            int32_t value = 0;
            int32_t second = 0;

            int32_t start_x = static_cast<int32_t>(static_cast<float>(column) * fraction_width);
            int32_t delta_x =
                static_cast<int32_t>((static_cast<float>(column + 1)) * fraction_width);
            if (delta_x == start_x) {
                delta_x++; // at least one
            }
            int32_t start_y = static_cast<int32_t>(static_cast<float>(row) * fraction_height);
            int32_t delta_y = static_cast<int32_t>((static_cast<float>(row + 1)) * fraction_height);
            if (delta_y == start_y) {
                delta_y++; // at least one
            }

            int32_t count = 0;
            for (/* */; start_y < loop_bound_check(delta_y, IMAGE_DIMENSION_MAX); start_y++) {
                const uint8_t *source = buffer_new + (gl_width * 3 * start_y) + start_x * 3;
                for (int32_t source_column = start_x;
                     source_column < loop_bound_check(delta_x, IMAGE_DIMENSION_MAX);
                     source_column++) {
                    result += *source++;
                    value += *source++;
                    second += *source++;
                    count++;
                }
            }
            assert_true(count > 0);
            result /= count;
            value /= count;
            second /= count;
            *destination++ = static_cast<uint8_t>(result);
            *destination++ = static_cast<uint8_t>(second);
            *destination++ = static_cast<uint8_t>(value);
        }
    }
}

// Writes the time, server name and player name into the bottom right corner.
static void screen_snap_captions_draw(uint8_t *buffer_new, int32_t width, int32_t handle) {
    assert_true(buffer_new != nullptr);
    assert_true(width > 0 && handle > 0);
    time_t now;

    // the time is also stored through the argument.
    (void)time(&now);
    char text[80];
    string_copy(text, ctime(&now));
    text[strlen(text) - 1] = 0;
    screen_string_to_snap_draw(
        text,
        buffer_new,
        static_cast<int32_t>(static_cast<size_t>(width) - strlen(text) * 8),
        handle - 1,
        width
    );

    string_copy_count(text, client_static.server_name, sizeof(text));
    text[sizeof(text) - 1] = 0;
    screen_string_to_snap_draw(
        text,
        buffer_new,
        static_cast<int32_t>(static_cast<size_t>(width) - strlen(text) * 8),
        handle - 11,
        width
    );

    string_copy_count(text, client_name.string, sizeof(text));
    text[sizeof(text) - 1] = 0;
    screen_string_to_snap_draw(
        text,
        buffer_new,
        static_cast<int32_t>(static_cast<size_t>(width) - strlen(text) * 8),
        handle - 21,
        width
    );
}

void screen_remote_screenshot_command(void) {
    assert_true(screen_initialized);
    assert_true(gl_width >= 0 && gl_height >= 0);

    if (client_upload_is_active()) {
        return; // already one pending
    }

    if (client_static.state < CLIENT_CONNECTION_STATE_ON_SERVER) {
        return; // gotta be connected
    }

    console_printf("Remote screen shot requested.\n");

    //
    // save the pcx file
    //
    if (gl_width * gl_height > SCREENSHOT_PIXELS_MAX) {
        console_printf("Remote screen shot: the screen is too large\n");
        return;
    }
    uint8_t *buffer_new = screenshot_buffer;

    glReadPixels(gl_x, gl_y, gl_width, gl_height, GL_RGB, GL_UNSIGNED_BYTE, buffer_new);

    const int32_t width =
        (video.width < REMOTE_SCREENSHOT_WIDTH) ? gl_width : REMOTE_SCREENSHOT_WIDTH;
    const int32_t handle =
        (video.height < REMOTE_SCREENSHOT_HEIGHT) ? gl_height : REMOTE_SCREENSHOT_HEIGHT;

    screen_snap_downsample(buffer_new, width, handle);

    // convert to eight bit
    for (int32_t row = 0; row < loop_bound_check(handle, IMAGE_DIMENSION_MAX); row++) {
        const uint8_t *source = buffer_new + (width * 3 * row);
        uint8_t *destination = buffer_new + (width * row);

        for (int32_t column = 0; column < loop_bound_check(width, IMAGE_DIMENSION_MAX); column++) {
            *destination++ = static_cast<uint8_t>(mipmap_color(source[0], source[1], source[2]));
            source += 3;
        }
    }

    screen_snap_captions_draw(buffer_new, width, handle);

    char pcx_name[80];
    pcx_file_write(pcx_name, buffer_new, width, handle, width, host_base_palette, true);

    console_printf("Wrote %s\n", pcx_name);
}

//=============================================================================

//=============================================================================

static const char *screen_notify_string;
static bool screen_draw_dialog;

static void screen_notify_string_draw(void) {
    assert_true(screen_notify_string != nullptr);
    assert_true(video.height > 0);
    int32_t length;
    int32_t j;

    const char *start = screen_notify_string;

    int32_t y = static_cast<int32_t>(video.height * 0.35);

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        // scan the width of the line
        for (length = 0; length < 40; length++) {
            if (start[length] == '\n' || !start[length]) {
                break;
            }
        }
        int32_t x = static_cast<int32_t>((video.width - static_cast<uint32_t>(length * 8)) / 2);
        for (j = 0; j < loop_bound_check(length, 40); j++, x += 8) {
            draw_character(x, y, start[j]);
        }

        y += 8;

        for (int32_t scanned = 0;
             loop_iteration_check(*start != 0 && *start != '\n', scanned, TEXT_LENGTH_MAX);
             scanned++) {
            start++;
        }

        if (!*start) {
            break;
        }
        start++; // skip the \n
    }
}

/*
==================
screen_modal_message

Displays a text string in the center of the screen and waits for a Y or N
keypress.  
==================
*/
bool screen_modal_message(const char *text) {
    assert_true(text != nullptr);
    assert_true(!screen_draw_dialog);
    screen_notify_string = text;

    // draw a fresh screen
    screen_full_update = 0;
    screen_draw_dialog = true;
    screen_update();
    screen_draw_dialog = false;

    sound_buffer_clear(); // so dma doesn't loop current sound

    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 ||
                 (key_last_press != 'y' && key_last_press != 'n' && key_last_press != KEY_ESCAPE),
             iteration,
             MODAL_POLLS_MAX
         );
         iteration++) {
        key_count = -1; // wait for a key down and up
        system_key_events_send();
    }

    screen_full_update = 0;
    screen_update();

    return key_last_press == 'y';
}

//=============================================================================

/*
===============
screen_console_bring_down

Brings the console down and fades the palettes back to normal
================
*/
void screen_console_bring_down(void) {
    assert_true(screen_initialized);
    assert_true(video.height > 0);

    screen_center_time_off = 0;

    for (int32_t i = 0; i < 20 && !float_is_exactly(screen_console_lines, screen_console_current);
         i++) {
        screen_update();
    }

    client_state.color_shifts[0].percent = 0; // no area contents palette on next frame
    video_palette_set(host_base_palette);
}

static void screen_tile_clear(void) {
    assert_true(status_bar_lines >= 0 && static_cast<uint32_t>(status_bar_lines) <= video.height);
    assert_true(render_refresh_definition.view_rectangle.x >= 0);
    if (render_refresh_definition.view_rectangle.x > 0) {
        // left
        draw_tile_clear(
            0,
            0,
            render_refresh_definition.view_rectangle.x,
            static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines))
        );
        // right
        draw_tile_clear(
            render_refresh_definition.view_rectangle.x +
                render_refresh_definition.view_rectangle.width,
            0,
            static_cast<int32_t>(
                video.width - static_cast<uint32_t>(render_refresh_definition.view_rectangle.x) +
                static_cast<uint32_t>(render_refresh_definition.view_rectangle.width)
            ),
            static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines))
        );
    }
    if (render_refresh_definition.view_rectangle.y > 0) {
        // top
        draw_tile_clear(
            render_refresh_definition.view_rectangle.x,
            0,
            render_refresh_definition.view_rectangle.x +
                render_refresh_definition.view_rectangle.width,
            render_refresh_definition.view_rectangle.y
        );
        // bottom
        draw_tile_clear(
            render_refresh_definition.view_rectangle.x,
            render_refresh_definition.view_rectangle.y +
                render_refresh_definition.view_rectangle.height,
            render_refresh_definition.view_rectangle.width,
            static_cast<int32_t>(
                video.height - static_cast<uint32_t>(status_bar_lines) -
                (static_cast<uint32_t>(
                    render_refresh_definition.view_rectangle.height +
                    render_refresh_definition.view_rectangle.y
                ))
            )
        );
    }
}

static float status_bar_old = 0;

/*
==================
screen_update

This is called every frame, and can also be called explicitly to flush
text to the screen.

WARNING: be very careful calling this from elsewhere, because the refresh
needs almost the entire 256k of stack space!
==================
*/
// Draws the 2D layer: a dialog, the loading plaque, an intermission or the
// normal heads up elements.
static void screen_overlays_draw(void) {
    assert_true(client_state.intermission >= 0);
    assert_true(screen_initialized);

    if (screen_draw_dialog) {
        status_bar_draw();
        draw_fade_screen();
        screen_notify_string_draw();
        screen_copy_everything = true;
    } else if (screen_draw_loading) {
        screen_loading_draw();
        status_bar_draw();
    } else if (client_state.intermission == 1 && key_destination == KEY_DESTINATION_GAME) {
        status_bar_intermission_overlay();
    } else if (client_state.intermission == 2 && key_destination == KEY_DESTINATION_GAME) {
        status_bar_finale_overlay();
        screen_center_string_draw_check();
    } else {
        if (static_cast<bool>(crosshair.value)) {
            draw_crosshair();
        }

        screen_ram_draw();
        screen_network_draw();
        screen_frames_per_second_draw();
        screen_turtle_draw();
        screen_pause_draw();
        screen_center_string_draw_check();
        status_bar_draw();
        screen_console_draw();
        menu_draw();
    }
}

// Recalculates the refresh window when the field of view or video changed.
static void screen_refresh_definition_update(void) {
    assert_true(screen_initialized);
    assert_true(console_initialized);
    //
    // determine size of refresh window
    //
    if (!float_is_exactly(field_of_view_old, screen_field_of_view.value)) {
        field_of_view_old = screen_field_of_view.value;
        video.recalculate_refresh_definition = true;
    }

    if (video.recalculate_refresh_definition) {
        screen_refresh_definition_calculate();
    }
}

void screen_update(void) {
    assert_true(!screen_draw_dialog || screen_notify_string != nullptr);
    assert_true(clear_console >= 0 && clear_notify >= 0);
    if (block_drawing) {
        return;
    }

    video.pages_count = static_cast<int32_t>(2 + gl_triple_buffer.value);

    screen_copy_top = 0;
    screen_copy_everything = false;

    if (screen_disabled_for_loading) {
        if (real_time - static_cast<double>(screen_disabled_time) > 60) {
            screen_disabled_for_loading = false;
            console_printf("load failed.\n");
        } else {
            return;
        }
    }

    if (!screen_initialized || !console_initialized) {
        return; // not initialized yet
    }

    if (!float_is_exactly(status_bar_old, client_status_bar.value)) {
        status_bar_old = client_status_bar.value;
        video.recalculate_refresh_definition = true;
    }

    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);

    screen_refresh_definition_update();

    //
    // do 3D refresh drawing, and then update the screen
    //
    screen_console_draw_prepare();

    view_render();

    gl_two_dimensional_set();

    //
    // draw any areas not covered by the refresh
    //
    screen_tile_clear();

    if (static_cast<bool>(render_network_graph.value)) {
        render_network_graph_draw();
    }

    screen_overlays_draw();

    view_palette_update();

    gl_rendering_end();
}
