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

// gl_screen.cpp -- master for refresh, status bar, console, chat, notify, etc

#include "quake_definitions.h"

/*

background clear
rendering
turtle/net/ram icons
sbar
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

screen_center_print ()
screen_print_slowly ()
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
int32_t screen_copy_everything;

float screen_console_current;
float screen_console_lines; // lines of console to display

static float old_screen_size, field_of_view_old;
console_variable_t screen_view_size = {"viewsize", "100", true};
static console_variable_t screen_field_of_view = {"fov", "90"}; // 10 - 170
static console_variable_t screen_console_speed = {"scr_conspeed", "300"};
static console_variable_t screen_center_time = {"scr_centertime", "2"};
static console_variable_t screen_show_ram = {"showram", "1"};
static console_variable_t screen_show_turtle = {"showturtle", "0"};
static console_variable_t screen_show_pause = {"showpause", "1"};
static console_variable_t screen_print_speed = {"scr_printspeed", "8"};
static console_variable_t gl_triple_buffer = {"gl_triplebuffer", "1", true};

static bool screen_initialized; // ready to draw

static quake_picture_t *screen_ram;
static quake_picture_t *screen_network;
static quake_picture_t *screen_turtle;

int32_t screen_full_update;

static int32_t clear_console;
int32_t clear_notify;

video_definition_t video; // global video state

static view_rectangle_t screen_view_rectangle;

bool screen_disabled_for_loading;
static bool screen_draw_loading;
static float screen_disabled_time;

bool block_drawing;

/*
===============================================================================

CENTER PRINTING

===============================================================================
*/

static char screen_center_string[1024];
// a line of centered text is at most this many characters wide (a 320 pixel screen of 8 pixel cells)
constexpr int32_t SCREEN_LINE_CHARACTERS_MAX = 40;
static float screen_center_time_start; // for slow victory printing
float screen_center_time_off;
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

    // the result is the destination pointer; the last byte of the static string is never written
    (void)strncpy(screen_center_string, string, sizeof(screen_center_string) - 1);
    assert_true(screen_center_string[sizeof(screen_center_string) - 1] == 0);
    screen_center_time_off = screen_center_time.value;
    screen_center_time_start = static_cast<float>(client_state.time);

    // count the number of lines for centering
    screen_center_lines = 1;
    for (int32_t scanned = 0; loop_iteration_check(*string != 0, scanned, TEXT_LENGTH_MAX);
         scanned++, string++) {
        if (*string == '\n') {
            screen_center_lines++;
        }
    }
    assert_true(screen_center_lines >= 1);
}

static void screen_center_string_draw(void) {
    assert_true(screen_center_lines >= 0);
    assert_true(screen_center_string[sizeof(screen_center_string) - 1] == 0);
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

    // every line takes at least a character or the newline out of the string
    for (int32_t line = 0; loop_iteration_check(true, line, sizeof(screen_center_string) + 1);
         line++) {
        int32_t length;
        // scan the width of the line
        for (length = 0; length < SCREEN_LINE_CHARACTERS_MAX; length++) {
            if (start[length] == '\n' || !start[length]) {
                break;
            }
        }
        assert_true(length <= SCREEN_LINE_CHARACTERS_MAX);
        int32_t x = static_cast<int32_t>((video.width - static_cast<uint32_t>(length * 8)) / 2);
        for (int32_t j = 0; j < length; j++, x += 8) {
            draw_character(x, y, start[j]);
            if (!remaining--) {
                return;
            }
        }

        y += 8;

        for (int32_t scanned = 0; loop_iteration_check(
                 (*start != 0) && *start != '\n', scanned, sizeof(screen_center_string)
             );
             scanned++, start++) {
        }

        if (!*start) {
            break;
        }
        start++; // skip the \n
    }
}

static void screen_center_string_draw_check(void) {
    assert_true(screen_erase_lines >= 0);
    assert_true(screen_center_lines >= 0);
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
    if (field_of_view_x < 1 || field_of_view_x > 179) {
        system_error("Bad fov: %f", static_cast<double>(field_of_view_x));
    }
    assert_true(width > 0.0F);
    assert_true(height >= 0.0F);

    float x = static_cast<float>(
        static_cast<double>(width) / tan(static_cast<double>(field_of_view_x / 360) * M_PI)
    );

    float angle = static_cast<float>(atan(static_cast<double>(height / x)));

    angle = static_cast<float>(static_cast<double>(angle * 360) / M_PI);

    return angle;
}

// Bounds the viewsize and field of view variables.
static void screen_view_variables_bound(void) {
    assert_true(screen_view_size.name != nullptr);
    assert_true(screen_field_of_view.name != nullptr);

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

// Picks the number of status bar lines from the view size. The intermission is always
// full screen.
static void screen_status_bar_lines_set(void) {
    assert_true(video.height > 0);
    assert_true(screen_view_size.name != nullptr);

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
}

// Fits the view rectangle: size is the fraction of the screen, height the room above the
// status bar, and full whether the view is centered at the top.
static void screen_view_rectangle_fit(float size, int32_t height, bool full) {
    assert_true(size > 0);
    assert_true(height >= 0);

    render_refresh_definition.view_rectangle.width =
        static_cast<int32_t>(static_cast<float>(video.width) * size);
    if (render_refresh_definition.view_rectangle.width < 96) {
        size = static_cast<float>(96.0 / render_refresh_definition.view_rectangle.width);
        render_refresh_definition.view_rectangle.width = 96; // min for icons
    }

    render_refresh_definition.view_rectangle.height =
        static_cast<int32_t>(static_cast<float>(video.height) * size);
    if (static_cast<uint32_t>(render_refresh_definition.view_rectangle.height) >
        video.height - static_cast<uint32_t>(status_bar_lines)) {
        render_refresh_definition.view_rectangle.height =
            static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));
    }
    if (static_cast<uint32_t>(render_refresh_definition.view_rectangle.height) > video.height) {
        render_refresh_definition.view_rectangle.height = static_cast<int32_t>(video.height);
    }
    render_refresh_definition.view_rectangle.x = static_cast<int32_t>(
        (video.width - static_cast<uint32_t>(render_refresh_definition.view_rectangle.width)) / 2
    );
    if (full) {
        render_refresh_definition.view_rectangle.y = 0;
    } else {
        render_refresh_definition.view_rectangle.y =
            (height - render_refresh_definition.view_rectangle.height) / 2;
    }
}

/*
=================
screen_refresh_definition_calculate

Must be called whenever vid changes
Internal use only
=================
*/
static void screen_refresh_definition_calculate(void) {
    assert_true(video.width > 0);
    assert_true(video.height > 0);
    bool full = false;

    screen_full_update = 0; // force a background redraw
    video.recalculate_refresh_definition = 0;

    // force the status bar to redraw
    status_bar_changed();

    screen_view_variables_bound();

    screen_status_bar_lines_set();

    float size;
    if (static_cast<double>(screen_view_size.value) >= 100.0) {
        full = true;
        size = 100.0;
    } else {
        size = screen_view_size.value;
    }
    if (client_state.intermission) {
        full = true;
        size = 100;
        status_bar_lines = 0;
    }
    size = static_cast<float>(static_cast<double>(size) / (100.0));

    int32_t height = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));

    screen_view_rectangle_fit(size, height, full);

    render_refresh_definition.field_of_view_x = screen_field_of_view.value;
    render_refresh_definition.field_of_view_y = field_of_view_calculate(
        render_refresh_definition.field_of_view_x,
        static_cast<float>(render_refresh_definition.view_rectangle.width),
        static_cast<float>(render_refresh_definition.view_rectangle.height)
    );

    assert_true(render_refresh_definition.view_rectangle.width >= 96);
    assert_true(
        static_cast<uint32_t>(render_refresh_definition.view_rectangle.height) <= video.height
    );
    screen_view_rectangle = render_refresh_definition.view_rectangle;
}

/*
=================
screen_size_up_command

Keybinding command
=================
*/
void screen_size_up_command(void) {
    assert_true(screen_initialized);
    assert_true(screen_view_size.name != nullptr);
    console_variable_value_set("viewsize", screen_view_size.value + 10);
    video.recalculate_refresh_definition = 1;
}

/*
=================
screen_size_down_command

Keybinding command
=================
*/
void screen_size_down_command(void) {
    assert_true(screen_initialized);
    assert_true(screen_view_size.name != nullptr);
    console_variable_value_set("viewsize", screen_view_size.value - 10);
    video.recalculate_refresh_definition = 1;
}

//============================================================================

/*
==================
screen_initialize
==================
*/
void screen_initialize(void) {
    assert_true(!screen_initialized);
    assert_true(screen_ram == nullptr);
    console_variable_register(&screen_field_of_view);
    console_variable_register(&screen_view_size);
    console_variable_register(&screen_console_speed);
    console_variable_register(&screen_show_ram);
    console_variable_register(&screen_show_turtle);
    console_variable_register(&screen_show_pause);
    console_variable_register(&screen_center_time);
    console_variable_register(&screen_print_speed);
    console_variable_register(&gl_triple_buffer);

    //
    // register our commands
    //
    command_add("screenshot", COMMAND_SCREEN_SCREENSHOT_COMMAND);
    command_add("sizeup", COMMAND_SCREEN_SIZE_UP_COMMAND);
    command_add("sizedown", COMMAND_SCREEN_SIZE_DOWN_COMMAND);

    screen_ram = draw_picture_from_wad("ram");
    screen_network = draw_picture_from_wad("net");
    screen_turtle = draw_picture_from_wad("turtle");
    assert_true(screen_ram != nullptr);
    assert_true(screen_network != nullptr);
    assert_true(screen_turtle != nullptr);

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
    if (real_time - static_cast<double>(client_state.last_received_message) < 0.3) {
        return;
    }
    if (client_static.demo_playback) {
        return;
    }

    draw_picture(screen_view_rectangle.x + 64, screen_view_rectangle.y, screen_network);
}

/*
==============
screen_pause_draw
==============
*/
static void screen_pause_draw(void) {
    assert_true(screen_initialized);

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
    assert_true(screen_initialized);
    assert_true(video.pages_count >= 2);
    console_resize_check();

    if (screen_draw_loading) {
        return; // never a console with loading plaque
    }

    // decide on the height of the console
    console_forced_up = (client_state.world_model == nullptr) || client_static.signon != SIGNONS;

    if (console_forced_up) {
        screen_console_lines = static_cast<float>(video.height); // full screen
        screen_console_current = screen_console_lines;
    } else if (key_destination == KEY_DESTINATION_CONSOLE) {
        // The halving is integer division in the original; the result is converted afterwards.
        // NOLINTNEXTLINE(bugprone-integer-division)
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
    assert_true(screen_initialized);
    assert_true(screen_console_current >= 0.0F);
    if (static_cast<bool>(screen_console_current)) {
        screen_copy_everything = 1;
        console_draw(static_cast<int32_t>(screen_console_current), true);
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

// The screenshot is built in a static buffer, big enough for a 4096 by 2160
// screen and its eighteen byte TGA header, so that nothing is allocated.
constexpr int32_t SCREENSHOT_WIDTH_MAX = 4096;
constexpr int32_t SCREENSHOT_HEIGHT_MAX = 2160;
constexpr int32_t SCREENSHOT_BYTES_MAX = SCREENSHOT_WIDTH_MAX * SCREENSHOT_HEIGHT_MAX * 3 + 18;
static uint8_t screenshot_buffer[SCREENSHOT_BYTES_MAX];

/* 
================== 
screen_screenshot_command
================== 
*/
void screen_screenshot_command(void) {
    char check_name[OPERATING_SYSTEM_PATH_MAX];
    assert_true(gl_width >= 0);
    assert_true(gl_height >= 0);
    //
    // find a file name to save it to
    //
    char pcx_name[80];
    string_copy(pcx_name, "quake00.tga"); // the result is the destination pointer

    int32_t i;
    for (i = 0; i <= 99; i++) {
        pcx_name[5] = static_cast<char>(i / 10 + '0');
        pcx_name[6] = static_cast<char>(i % 10 + '0');
        // a path longer than the buffer is cut, and then names no existing file
        (void)snprintf(check_name, sizeof(check_name), "%s/%s", file_game_directory, pcx_name);
        if (system_file_time(check_name) == -1) {
            break; // file doesn't exist
        }
    }
    if (i == 100) {
        console_printf("SCR_ScreenShot_f: Couldn't create a PCX file\n");
        return;
    }

    if (gl_width * gl_height * 3 + 18 > static_cast<int32_t>(sizeof(screenshot_buffer))) {
        console_printf("SCR_ScreenShot_f: the screen is too big for a screenshot\n");
        return;
    }
    uint8_t *buffer = screenshot_buffer;
    (void)memset(buffer, 0, 18); // the result is the destination pointer
    buffer[2] = 2;               // uncompressed type
    buffer[12] = gl_width & 255;
    buffer[13] = static_cast<uint8_t>(gl_width >> 8);
    buffer[14] = gl_height & 255;
    buffer[15] = static_cast<uint8_t>(gl_height >> 8);
    buffer[16] = 24; // pixel size

    glReadPixels(gl_x, gl_y, gl_width, gl_height, GL_RGB, GL_UNSIGNED_BYTE, buffer + 18);

    // swap rgb to bgr
    int32_t character = 18 + gl_width * gl_height * 3;
    for (i = 18; i < loop_bound_check(character, SCREENSHOT_BYTES_MAX); i += 3) {
        int32_t temporary = buffer[i];
        buffer[i] = buffer[i + 2];
        buffer[i + 2] = static_cast<uint8_t>(temporary);
    }
    file_write(pcx_name, buffer, gl_width * gl_height * 3 + 18);

    console_printf("Wrote %s\n", pcx_name);
}

//=============================================================================

/*
===============
screen_loading_plaque_begin

================
*/
void screen_loading_plaque_begin(void) {
    assert_true(real_time >= 0.0);
    assert_true(host_frame_time >= 0.0);
    sound_all_stop(true);

    if (client_static.state != CLIENT_CONNECTION_STATE_CONNECTED) {
        return;
    }
    if (client_static.signon != SIGNONS) {
        return;
    }

    // redraw with no console and the loading plaque
    console_notify_clear();
    screen_center_time_off = 0;
    screen_console_current = 0;

    screen_draw_loading = true;
    screen_full_update = 0;
    status_bar_changed();
    screen_update();
    screen_draw_loading = false;

    screen_disabled_for_loading = true;
    screen_disabled_time = static_cast<float>(real_time);
    screen_full_update = 0;
}

/*
===============
screen_loading_plaque_end

================
*/
void screen_loading_plaque_end(void) {
    assert_true(!screen_draw_loading);
    assert_true(screen_center_lines >= 0);
    screen_disabled_for_loading = false;
    screen_full_update = 0;
    console_notify_clear();
}

//=============================================================================

static const char *screen_notify_string;
static bool screen_draw_dialog;

static void screen_notify_string_draw(void) {
    assert_true(screen_notify_string != nullptr);
    assert_true(screen_draw_dialog);
    int32_t length;

    const char *start = screen_notify_string;

    int32_t y = static_cast<int32_t>(video.height * 0.35);

    // every line takes at least a character or the newline out of the string
    for (int32_t line = 0; loop_iteration_check(true, line, TEXT_LENGTH_MAX + 1); line++) {
        // scan the width of the line
        for (length = 0; length < SCREEN_LINE_CHARACTERS_MAX; length++) {
            if (start[length] == '\n' || !start[length]) {
                break;
            }
        }
        assert_true(length <= SCREEN_LINE_CHARACTERS_MAX);
        int32_t x = static_cast<int32_t>((video.width - static_cast<uint32_t>(length * 8)) / 2);
        for (int32_t j = 0; j < length; j++, x += 8) {
            draw_character(x, y, start[j]);
        }

        y += 8;

        for (int32_t scanned = 0;
             loop_iteration_check((*start != 0) && *start != '\n', scanned, TEXT_LENGTH_MAX);
             scanned++, start++) {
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
[[nodiscard]] int32_t screen_modal_message(const char *text) {
    assert_true(text != nullptr);
    assert_true(!screen_draw_dialog);
    // A key pressed while the dialog waits goes through the menu, which can
    // ask for another dialog.  Only one is ever open: a nested request is
    // answered no, so the nesting is at most one level deep.
    static bool in_modal;

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return 1;
    }
    if (in_modal) {
        return 0;
    }
    in_modal = true;

    screen_notify_string = text;

    // draw a fresh screen
    screen_full_update = 0;
    screen_draw_dialog = true;
    screen_update();
    screen_draw_dialog = false;

    sound_buffer_clear(); // so dma doesn't loop current sound

    for (int32_t frame = 0; loop_iteration_check(true, frame, MODAL_WAIT_FRAMES_MAX); frame++) {
        key_count = -1; // wait for a key down and up
        system_key_events_send();
        if (host_error_state.pending) {
            in_modal = false; // the guard is not part of the unwound state
            return 0;
        }
        if (key_last_press == 'y' || key_last_press == 'n' || key_last_press == KEY_ESCAPE) {
            break;
        }
    }

    in_modal = false;

    screen_full_update = 0;
    screen_update();

    return static_cast<int32_t>(key_last_press == 'y');
}

//=============================================================================

/*
===============
screen_console_bring_down

Brings the console down and fades the palettes back to normal
================
*/
void screen_console_bring_down(void) {
    assert_true(screen_console_lines >= 0.0F);
    assert_true(screen_console_current >= 0.0F);

    screen_center_time_off = 0;

    for (int32_t i = 0; i < 20 && !float_is_exactly(screen_console_lines, screen_console_current);
         i++) {
        screen_update();
    }

    client_state.color_shifts[0].percent = 0; // no area contents palette on next frame
    video_palette_set(host_base_palette);
}

static void screen_tile_clear(void) {
    assert_true(status_bar_lines >= 0);
    assert_true(static_cast<uint32_t>(status_bar_lines) <= video.height);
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

// Recalculates the refresh definition when the window, the field of view or the view size
// changed.
static void screen_refresh_definition_check(void) {
    assert_true(video.width > 0);
    assert_true(video.height > 0);

    //
    // determine size of refresh window
    //
    if (!float_is_exactly(field_of_view_old, screen_field_of_view.value)) {
        field_of_view_old = screen_field_of_view.value;
        video.recalculate_refresh_definition = 1;
    }

    if (!float_is_exactly(old_screen_size, screen_view_size.value)) {
        old_screen_size = screen_view_size.value;
        video.recalculate_refresh_definition = 1;
    }

    if (video.recalculate_refresh_definition) {
        screen_refresh_definition_calculate();
    }
}

// Draws what goes over the 3D view: a dialog, the loading plaque, the intermission
// overlays, or the heads up display.
static void screen_overlays_draw(void) {
    assert_true(screen_initialized);
    assert_true(client_state.intermission >= 0);

    if (screen_draw_dialog) {
        status_bar_draw();
        draw_fade_screen();
        screen_notify_string_draw();
        screen_copy_everything = 1;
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
            draw_character(
                screen_view_rectangle.x + screen_view_rectangle.width / 2,
                screen_view_rectangle.y + screen_view_rectangle.height / 2,
                '+'
            );
        }

        screen_ram_draw();
        screen_network_draw();
        screen_turtle_draw();
        screen_pause_draw();
        screen_center_string_draw_check();
        status_bar_draw();
        screen_console_draw();
        menu_draw();
    }
}

/*
==================
screen_update

This is called every frame, and can also be called explicitly to flush
text to the screen.

WARNING: be very careful calling this from elsewhere, because the refresh
needs almost the entire 256k of stack space!
==================
*/
void screen_update(void) {
    if (block_drawing) {
        return;
    }

    video.pages_count = static_cast<int32_t>(2 + gl_triple_buffer.value);

    screen_copy_top = 0;
    screen_copy_everything = 0;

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
    assert_true(client_state.intermission >= 0);
    assert_true(client_state.intermission <= 2);

    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);

    screen_refresh_definition_check();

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

    screen_overlays_draw();

    view_palette_update();

    gl_rendering_end();
}
