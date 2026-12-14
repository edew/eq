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
#include "quake_definitions.h"
#include "loop_bound.h"

// every key code the key subsystem delivers (one per key_bindings entry)
constexpr int32_t MENU_KEYS_MAX = 256;
constexpr int32_t MENU_TEXT_BOX_COLUMNS_MAX = 64;
constexpr int32_t MENU_TEXT_BOX_LINES_MAX = 64; // a text box is drawn on the 200 pixel screen

enum menu_state_t {
    MENU_STATE_NONE,
    MENU_STATE_MAIN,
    MENU_STATE_SINGLE_PLAYER,
    MENU_STATE_LOAD,
    MENU_STATE_SAVE,
    MENU_STATE_MULTIPLAYER,
    MENU_STATE_SETUP,
    MENU_STATE_NETWORK,
    MENU_STATE_OPTIONS,
    MENU_STATE_VIDEO,
    MENU_STATE_KEYS,
    MENU_STATE_HELP,
    MENU_STATE_QUIT,
    MENU_STATE_SERIAL_CONFIGURATION,
    MENU_STATE_MODEM_CONFIGURATION,
    MENU_STATE_LOCAL_NETWORK_CONFIGURATION,
    MENU_STATE_GAME_OPTIONS,
    MENU_STATE_SEARCH,
    MENU_STATE_SERVER_LIST
};

static menu_state_t menu_state;

static void menu_single_player_command(void);
void menu_load_command(void);
void menu_save_command(void);
static void menu_multi_player_command(void);
void menu_setup_command(void);
void menu_network_command(void);

void menu_serial_configuration_command(void);
void menu_modem_configuration_command(void);
void menu_local_network_configuration_command(void);
void menu_game_options_command(void);
void menu_search_command(void);
void menu_server_list_command(void);

static void menu_main_draw(void);
static void menu_single_player_draw(void);
void menu_load_draw(void);
void menu_save_draw(void);
static void menu_multi_player_draw(void);
void menu_setup_draw(void);
void menu_network_draw(void);
static void menu_options_draw(void);
static void menu_keys_draw(void);
static void menu_video_draw(void);
static void menu_help_draw(void);
static void menu_quit_draw(void);
static void menu_state_draw(void);
static void menu_tail_draw(void);
void menu_serial_configuration_draw(void);
void menu_modem_configuration_draw(void);
void menu_local_network_configuration_draw(void);
void menu_game_options_draw(void);
void menu_search_draw(void);
void menu_server_list_draw(void);

static void menu_main_key(int32_t key);
static void menu_single_player_key(int32_t key);
void menu_load_key(int32_t key);
void menu_save_key(int32_t key);
static void menu_multi_player_key(int32_t key);
void menu_setup_key(int32_t key);
void menu_network_key(int32_t key);
static void menu_options_key(int32_t key);
static void menu_keys_key(int32_t key);
static void menu_video_key(int32_t key);
static void menu_help_key(int32_t key);
static void menu_quit_key(int32_t key);
void menu_serial_configuration_key(int32_t key);
void menu_modem_configuration_key(int32_t key);
void menu_local_network_configuration_key(int32_t key);
void menu_game_options_key(int32_t key);
void menu_search_key(int32_t key);
void menu_server_list_key(int32_t key);

static bool menu_enter_sound; // play after drawing a frame, so caching
                              // won't disrupt the sound
static bool menu_recursive_draw;

void menu_network_subsystem_configure(void);

//=============================================================================
/* Support Routines */

/*
================
menu_character_draw

Draws one solid graphics character
================
*/
static void menu_character_draw(int32_t x, int32_t line, int32_t number) {
    assert_true(video.width > 0);
    assert_true(number >= 0 && number < 256);
    draw_character(
        static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)), line, number
    );
}

static void menu_print(int32_t x, int32_t y, const char *string) {
    assert_true(string != nullptr);
    assert_true(video.width > 0);
    for (int32_t iteration = 0; loop_iteration_check(*string, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        menu_character_draw(x, y, (*string) + 128);
        string++;
        x += 8;
    }
}

static void menu_white_print(int32_t x, int32_t y, const char *string) {
    assert_true(string != nullptr);
    assert_true(video.width > 0);
    for (int32_t iteration = 0; loop_iteration_check(*string, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        menu_character_draw(x, y, *string);
        string++;
        x += 8;
    }
}

static void menu_transparent_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(video.width > 0);
    draw_picture_transparent(
        static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)), y, picture
    );
}

static void menu_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(video.width > 0);
    draw_picture(
        static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)), y, picture
    );
}

void menu_text_box_draw(int32_t x, int32_t y, int32_t width, int32_t lines) {
    assert_true(lines >= 0 && lines <= MENU_TEXT_BOX_LINES_MAX);
    assert_true(width >= 0 && width <= MENU_TEXT_BOX_COLUMNS_MAX * 2);
    assert_true(video.width > 0);
    quake_picture_t *picture;
    int32_t cursor_x;
    int32_t cursor_y;
    int32_t count;

    // draw left side
    cursor_x = x;
    cursor_y = y;
    picture = draw_picture_cache("gfx/box_tl.lmp");
    menu_transparent_picture_draw(cursor_x, cursor_y, picture);
    picture = draw_picture_cache("gfx/box_ml.lmp");
    for (count = 0; count < loop_bound_check(lines, MENU_TEXT_BOX_LINES_MAX); count++) {
        cursor_y += 8;
        menu_transparent_picture_draw(cursor_x, cursor_y, picture);
    }
    picture = draw_picture_cache("gfx/box_bl.lmp");
    menu_transparent_picture_draw(cursor_x, cursor_y + 8, picture);

    // draw middle
    cursor_x += 8;
    for (int32_t iteration = 0;
         loop_iteration_check(width > 0, iteration, MENU_TEXT_BOX_COLUMNS_MAX);
         iteration++) {
        cursor_y = y;
        picture = draw_picture_cache("gfx/box_tm.lmp");
        menu_transparent_picture_draw(cursor_x, cursor_y, picture);
        picture = draw_picture_cache("gfx/box_mm.lmp");
        for (count = 0; count < loop_bound_check(lines, MENU_TEXT_BOX_LINES_MAX); count++) {
            cursor_y += 8;
            if (count == 1) {
                picture = draw_picture_cache("gfx/box_mm2.lmp");
            }
            menu_transparent_picture_draw(cursor_x, cursor_y, picture);
        }
        picture = draw_picture_cache("gfx/box_bm.lmp");
        menu_transparent_picture_draw(cursor_x, cursor_y + 8, picture);
        width -= 2;
        cursor_x += 16;
    }

    // draw right side
    cursor_y = y;
    picture = draw_picture_cache("gfx/box_tr.lmp");
    menu_transparent_picture_draw(cursor_x, cursor_y, picture);
    picture = draw_picture_cache("gfx/box_mr.lmp");
    for (count = 0; count < loop_bound_check(lines, MENU_TEXT_BOX_LINES_MAX); count++) {
        cursor_y += 8;
        menu_transparent_picture_draw(cursor_x, cursor_y, picture);
    }
    picture = draw_picture_cache("gfx/box_br.lmp");
    menu_transparent_picture_draw(cursor_x, cursor_y + 8, picture);
}

//=============================================================================

static int32_t menu_save_demo_number;

/*
================
menu_toggle_command
================
*/
void menu_toggle_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    menu_enter_sound = true;

    if (key_destination == KEY_DESTINATION_MENU) {
        if (menu_state != MENU_STATE_MAIN) {
            menu_main_command();
            return;
        }
        key_destination = KEY_DESTINATION_GAME;
        menu_state = MENU_STATE_NONE;
        return;
    }
    if (key_destination == KEY_DESTINATION_CONSOLE) {
        console_toggle_command();
    } else {
        menu_main_command();
    }
}

//=============================================================================
/* MAIN MENU */

static int32_t menu_main_cursor;
constexpr int32_t MAIN_ITEMS = 5;

void menu_main_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    assert_true(menu_main_cursor >= 0 && menu_main_cursor < MAIN_ITEMS);
    if (key_destination != KEY_DESTINATION_MENU) {
        menu_save_demo_number = client_static.demo_number;
        client_static.demo_number = -1;
    }
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_MAIN;
    menu_enter_sound = true;
}

static void menu_main_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(menu_main_cursor >= 0 && menu_main_cursor < MAIN_ITEMS);
    int32_t flags;
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/ttl_main.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    menu_transparent_picture_draw(72, 32, draw_picture_cache("gfx/mainmenu.lmp"));

    flags = static_cast<int32_t>(real_time * 10) % 6;
    assert_true(flags >= 0 && flags < 6);

    menu_transparent_picture_draw(
        54,
        32 + menu_main_cursor * 20,
        draw_picture_cache(string_format_temporary("gfx/menudot%i.lmp", flags + 1))
    );
}

static void menu_main_key(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(menu_main_cursor >= 0 && menu_main_cursor < MAIN_ITEMS);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    switch (key) {
        case KEY_ESCAPE:
            key_destination = KEY_DESTINATION_GAME;
            menu_state = MENU_STATE_NONE;
            client_static.demo_number = menu_save_demo_number;
            if (client_static.demo_number != -1 && !client_static.demo_playback &&
                client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED) {
                client_demo_next();
            }
            break;

        case KEY_DOWN_ARROW:
            sound_local_play("misc/menu1.wav");
            if (++menu_main_cursor >= MAIN_ITEMS) {
                menu_main_cursor = 0;
            }
            break;

        case KEY_UP_ARROW:
            sound_local_play("misc/menu1.wav");
            if (--menu_main_cursor < 0) {
                menu_main_cursor = MAIN_ITEMS - 1;
            }
            break;

        case KEY_ENTER:
            menu_enter_sound = true;

            switch (menu_main_cursor) {
                case 0:
                    menu_single_player_command();
                    break;

                case 1:
                    menu_multi_player_command();
                    break;

                case 2:
                    menu_options_command();
                    break;

                case 3:
                    menu_help_command();
                    break;

                case 4:
                    menu_quit_command();
                    break;
                default:
                    break;
            }
            break;
        default:
            break;
    }
}

//=============================================================================
/* OPTIONS MENU */

constexpr int32_t OPTIONS_ITEMS = 16;

constexpr int32_t SLIDER_RANGE = 10;

static int32_t options_cursor;

void menu_options_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_OPTIONS;
    menu_enter_sound = true;
}

// Options items 6 and 7: the music and sound effect volumes.
static void menu_volume_adjust(int32_t direction) {
    assert_true(direction == 1 || direction == -1);
    assert_true(options_cursor == 6 || options_cursor == 7);
    switch (options_cursor) {
        case 6: // music volume
            background_music_volume.value = static_cast<float>(
                static_cast<double>(background_music_volume.value) + (direction * 0.1)
            );
            if (background_music_volume.value < 0) {
                console_variable_float_set(&background_music_volume, 0);
            }
            if (background_music_volume.value > 1) {
                console_variable_float_set(&background_music_volume, 1);
            }
            console_variable_value_set("bgmvolume", background_music_volume.value);
            break;
        case 7: // sfx volume
            sound_volume.value =
                static_cast<float>(static_cast<double>(sound_volume.value) + (direction * 0.1));
            if (sound_volume.value < 0) {
                console_variable_float_set(&sound_volume, 0);
            }
            if (sound_volume.value > 1) {
                console_variable_float_set(&sound_volume, 1);
            }
            console_variable_value_set("volume", sound_volume.value);
            break;
        default:
            break;
    }
}

// Options items 3 to 7: the cvars adjusted in steps within a range.
static void menu_slider_values_adjust(int32_t direction) {
    assert_true(direction == 1 || direction == -1);
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);

    switch (options_cursor) {
        case 3: // screen size
            screen_view_size.value += static_cast<float>(direction * 10);
            if (screen_view_size.value < 30) {
                console_variable_float_set(&screen_view_size, 30);
            }
            if (screen_view_size.value > 120) {
                console_variable_float_set(&screen_view_size, 120);
            }
            console_variable_value_set("viewsize", screen_view_size.value);
            break;
        case 4: // gamma
            console_variable_float_set(
                &view_gamma,
                static_cast<float>(static_cast<double>(view_gamma.value) - (direction * 0.05))
            );
            if (static_cast<double>(view_gamma.value) < 0.5) {
                console_variable_float_set(&view_gamma, 0.5);
            }
            if (view_gamma.value > 1) {
                console_variable_float_set(&view_gamma, 1);
            }
            console_variable_value_set("gamma", view_gamma.value);
            break;
        case 5: // mouse speed
            sensitivity.value =
                static_cast<float>(static_cast<double>(sensitivity.value) + (direction * 0.5));
            if (sensitivity.value < 1) {
                console_variable_float_set(&sensitivity, 1);
            }
            if (sensitivity.value > 11) {
                console_variable_float_set(&sensitivity, 11);
            }
            console_variable_value_set("sensitivity", sensitivity.value);
            break;
        case 6: // music volume
        case 7: // sfx volume
            menu_volume_adjust(direction);
            break;
        default:
            break;
    }
}

// Options items 8 to 15: the cvars toggled on and off.
static void menu_toggles_adjust(void) {
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    assert_true(options_cursor >= 8);

    switch (options_cursor) {
        case 8: // allways run
            if (client_forward_speed.value > 200) {
                console_variable_value_set("cl_forwardspeed", 200);
                console_variable_value_set("cl_backspeed", 200);
            } else {
                console_variable_value_set("cl_forwardspeed", 400);
                console_variable_value_set("cl_backspeed", 400);
            }
            break;

        case 9: // invert mouse
            console_variable_value_set("m_pitch", -mouse_pitch.value);
            break;

        case 10: // lookspring
            console_variable_value_set(
                "lookspring", static_cast<float>(!static_cast<bool>(look_spring.value))
            );
            break;

        case 11: // lookstrafe
            console_variable_value_set(
                "lookstrafe", static_cast<float>(!static_cast<bool>(look_strafe.value))
            );
            break;

        case 12:
            console_variable_value_set(
                "cl_sbar", static_cast<float>(!static_cast<bool>(client_status_bar.value))
            );
            break;

        case 13:
            console_variable_value_set(
                "cl_hudswap", static_cast<float>(!static_cast<bool>(client_hud_swap.value))
            );
            // As in the original: the hudswap item also toggles windowed_mouse.
            [[fallthrough]];

        case 15: // windowed_mouse
            console_variable_value_set(
                "_windowed_mouse", static_cast<float>(!static_cast<bool>(windowed_mouse.value))
            );
            break;
        default:
            break;
    }
}

static void menu_sliders_adjust(int32_t direction) {
    assert_true(direction == 1 || direction == -1);
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    sound_local_play("misc/menu3.wav");

    if (options_cursor >= 3 && options_cursor <= 7) {
        menu_slider_values_adjust(direction);
    } else if (options_cursor >= 8) {
        menu_toggles_adjust();
    }
}

static void menu_slider_draw(int32_t x, int32_t y, float range) {
    assert_true(video.width > 0);
    int32_t i;

    if (range < 0) {
        range = 0;
    }
    if (range > 1) {
        range = 1;
    }
    assert_true(range >= 0.0F && range <= 1.0F); // also rejects NaN
    menu_character_draw(x - 8, y, 128);
    for (i = 0; i < SLIDER_RANGE; i++) {
        menu_character_draw(x + i * 8, y, 129);
    }
    menu_character_draw(x + i * 8, y, 130);
    menu_character_draw(
        static_cast<int32_t>(static_cast<float>(x) + (SLIDER_RANGE - 1) * 8 * range), y, 131
    );
}

static void menu_checkbox_draw(int32_t x, int32_t y, bool enabled) {
    assert_true(video.width > 0);
    assert_true(x >= 0 && y >= 0);
    if (enabled) {
        menu_print(x, y, "on");
    } else {
        menu_print(x, y, "off");
    }
}

static void menu_options_draw(void) {
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    float ratio;
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/p_option.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    menu_print(16, 32, "    Customize controls");
    menu_print(16, 40, "         Go to console");
    menu_print(16, 48, "     Reset to defaults");

    menu_print(16, 56, "           Screen size");
    ratio = (screen_view_size.value - 30) / (120 - 30);
    menu_slider_draw(220, 56, ratio);

    menu_print(16, 64, "            Brightness");
    ratio = static_cast<float>((1.0 - static_cast<double>(view_gamma.value)) / 0.5);
    menu_slider_draw(220, 64, ratio);

    menu_print(16, 72, "           Mouse Speed");
    ratio = (sensitivity.value - 1) / 10;
    menu_slider_draw(220, 72, ratio);

    menu_print(16, 80, "       CD Music Volume");
    ratio = background_music_volume.value;
    menu_slider_draw(220, 80, ratio);

    menu_print(16, 88, "          Sound Volume");
    ratio = sound_volume.value;
    menu_slider_draw(220, 88, ratio);

    menu_print(16, 96, "            Always Run");
    menu_checkbox_draw(220, 96, client_forward_speed.value > 200);

    menu_print(16, 104, "          Invert Mouse");
    menu_checkbox_draw(220, 104, mouse_pitch.value < 0);

    menu_print(16, 112, "            Lookspring");
    menu_checkbox_draw(220, 112, static_cast<int32_t>(look_spring.value) != 0);

    menu_print(16, 120, "            Lookstrafe");
    menu_checkbox_draw(220, 120, static_cast<int32_t>(look_strafe.value) != 0);

    menu_print(16, 128, "    Use old status bar");
    menu_checkbox_draw(220, 128, static_cast<int32_t>(client_status_bar.value) != 0);

    menu_print(16, 136, "      HUD on left side");
    menu_checkbox_draw(220, 136, static_cast<int32_t>(client_hud_swap.value) != 0);

    menu_print(16, 152, "             Use Mouse");
    menu_checkbox_draw(220, 152, static_cast<int32_t>(windowed_mouse.value) != 0);

    // cursor
    menu_character_draw(
        200, 32 + options_cursor * 8, 12 + (static_cast<int32_t>(real_time * 4) & 1)
    );
}

// Activates the highlighted options item.
static void menu_options_enter(void) {
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    assert_true(menu_enter_sound);
    switch (options_cursor) {
        case 0:
            menu_keys_command();
            break;
        case 1:
            menu_state = MENU_STATE_NONE;
            console_toggle_command();
            break;
        case 2:
            command_buffer_text_add("exec default.cfg\n");
            break;
        case 14:
            menu_video_command();
            break;
        default:
            menu_sliders_adjust(1);
            break;
    }
}

// Steps the cursor over the unused items 14 and 15, in the direction it moved.
static void menu_options_cursor_skip(int32_t k) {
    assert_true(k >= 0 && k < MENU_KEYS_MAX);
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    if (options_cursor == 14) {
        if (k == KEY_UP_ARROW) {
            options_cursor = 13;
        } else {
            options_cursor = 0;
        }
    }

    if (options_cursor == 15) {
        if (k == KEY_UP_ARROW) {
            options_cursor = 14;
        } else {
            options_cursor = 0;
        }
    }
}

static void menu_options_key(int32_t k) {
    assert_true(k >= 0 && k < MENU_KEYS_MAX);
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    switch (k) {
        case KEY_ESCAPE:
            menu_main_command();
            break;

        case KEY_ENTER:
            menu_enter_sound = true;
            menu_options_enter();
            return;

        case KEY_UP_ARROW:
            sound_local_play("misc/menu1.wav");
            options_cursor--;
            if (options_cursor < 0) {
                options_cursor = OPTIONS_ITEMS - 1;
            }
            break;

        case KEY_DOWN_ARROW:
            sound_local_play("misc/menu1.wav");
            options_cursor++;
            if (options_cursor >= OPTIONS_ITEMS) {
                options_cursor = 0;
            }
            break;

        case KEY_LEFT_ARROW:
            menu_sliders_adjust(-1);
            break;

        case KEY_RIGHT_ARROW:
            menu_sliders_adjust(1);
            break;
        default:
            break;
    }

    menu_options_cursor_skip(k);
}

//=============================================================================
/* KEYS MENU */

static const char *bind_names[][2] = {
    {"+attack", "attack"},
    {"impulse 10", "change weapon"},
    {"+jump", "jump / swim up"},
    {"+forward", "walk forward"},
    {"+back", "backpedal"},
    {"+left", "turn left"},
    {"+right", "turn right"},
    {"+speed", "run"},
    {"+moveleft", "step left"},
    {"+moveright", "step right"},
    {"+strafe", "sidestep"},
    {"+lookup", "look up"},
    {"+lookdown", "look down"},
    {"centerview", "center view"},
    {"+mlook", "mouse look"},
    {"+klook", "keyboard look"},
    {"+moveup", "swim up"},
    {"+movedown", "swim down"}
};

constexpr int32_t COMMANDS_COUNT = static_cast<int32_t>(sizeof(bind_names) / sizeof(bind_names[0]));

static int32_t keys_cursor;
static bool bind_grab;

void menu_keys_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(keys_cursor >= 0 && keys_cursor < COMMANDS_COUNT);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_KEYS;
    menu_enter_sound = true;
}

static void menu_keys_for_command_find(const char *command, int32_t *two_keys) {
    assert_true(command != nullptr);
    assert_true(two_keys != nullptr);
    int32_t count;
    int32_t j;
    int32_t length;
    char *second;

    two_keys[0] = two_keys[1] = -1;
    length = static_cast<int32_t>(strlen(command));
    count = 0;

    for (j = 0; j < 256; j++) {
        second = key_bindings[j];
        if (!second) {
            continue;
        }
        if (!strncmp(second, command, static_cast<size_t>(length))) {
            two_keys[count] = j;
            count++;
            if (count == 2) {
                break;
            }
        }
    }
}

static void menu_command_unbind(const char *command) {
    assert_true(command != nullptr);
    assert_true(command[0] != 0); // an empty prefix would unbind every key
    int32_t j;
    int32_t length;
    char *second;

    length = static_cast<int32_t>(strlen(command));

    for (j = 0; j < 256; j++) {
        second = key_bindings[j];
        if (!second) {
            continue;
        }
        if (!strncmp(second, command, static_cast<size_t>(length))) {
            key_binding_set(j, "");
        }
    }
}

static void menu_keys_draw(void) {
    assert_true(keys_cursor >= 0 && keys_cursor < COMMANDS_COUNT);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    int32_t i;
    int32_t keys[2];
    const char *name;
    int32_t x;
    int32_t y;
    quake_picture_t *picture;

    picture = draw_picture_cache("gfx/ttl_cstm.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    if (bind_grab) {
        menu_print(12, 32, "Press a key or button for this action");
    } else {
        menu_print(18, 32, "Enter to change, backspace to clear");
    }

    // search for known bindings
    for (i = 0; i < COMMANDS_COUNT; i++) {
        y = 48 + 8 * i;

        menu_print(16, y, bind_names[i][1]);

        (void)strlen(bind_names[i][0]);

        menu_keys_for_command_find(bind_names[i][0], keys);

        if (keys[0] == -1) {
            menu_print(140, y, "???");
        } else {
            name = key_number_to_string(keys[0]);
            menu_print(140, y, name);
            x = static_cast<int32_t>(strlen(name) * 8);
            if (keys[1] != -1) {
                menu_print(140 + x + 8, y, "or");
                menu_print(140 + x + 32, y, key_number_to_string(keys[1]));
            }
        }
    }

    if (bind_grab) {
        menu_character_draw(130, 48 + keys_cursor * 8, '=');
    } else {
        menu_character_draw(
            130, 48 + keys_cursor * 8, 12 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }
}

// Binds the grabbed key to the highlighted command, or cancels on escape.
static void menu_key_bind_grab(int32_t k) {
    assert_true(k >= 0 && k < MENU_KEYS_MAX);
    assert_true(keys_cursor >= 0 && keys_cursor < COMMANDS_COUNT);
    sound_local_play("misc/menu1.wav");
    if (k != KEY_ESCAPE && k != '`') {
        char command[80];
        string_format(
            command, "bind %s \"%s\"\n", key_number_to_string(k), bind_names[keys_cursor][0]
        );
        command_buffer_text_insert(command);
    }

    bind_grab = false;
}

static void menu_keys_key(int32_t k) {
    assert_true(k >= 0 && k < MENU_KEYS_MAX);
    assert_true(keys_cursor >= 0 && keys_cursor < COMMANDS_COUNT);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    if (bind_grab) { // defining a key
        menu_key_bind_grab(k);
        return;
    }

    switch (k) {
        case KEY_ESCAPE:
            menu_options_command();
            break;

        case KEY_LEFT_ARROW:
        case KEY_UP_ARROW:
            sound_local_play("misc/menu1.wav");
            keys_cursor--;
            if (keys_cursor < 0) {
                keys_cursor = COMMANDS_COUNT - 1;
            }
            break;

        case KEY_DOWN_ARROW:
        case KEY_RIGHT_ARROW:
            sound_local_play("misc/menu1.wav");
            keys_cursor++;
            if (keys_cursor >= COMMANDS_COUNT) {
                keys_cursor = 0;
            }
            break;

        case KEY_ENTER: { // go into bind mode
            int32_t keys[2];
            menu_keys_for_command_find(bind_names[keys_cursor][0], keys);
            sound_local_play("misc/menu2.wav");
            if (keys[1] != -1) {
                menu_command_unbind(bind_names[keys_cursor][0]);
            }
            bind_grab = true;
            break;
        }

        case KEY_BACKSPACE: // delete bindings
        case KEY_DELETE:    // delete bindings
            sound_local_play("misc/menu2.wav");
            menu_command_unbind(bind_names[keys_cursor][0]);
            break;
        default:
            break;
    }
}

//=============================================================================
/* VIDEO MENU */

void menu_video_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_VIDEO;
    menu_enter_sound = true;
}

// The GL port has no video options screen: the menu draws nothing.
static void menu_video_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(video.width > 0);
}

static void menu_video_key(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    if (key == KEY_ESCAPE) {
        menu_options_command();
    }
}

//=============================================================================
/* HELP MENU */

static int32_t help_page;
constexpr int32_t HELP_PAGES_COUNT = 6;

void menu_help_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_HELP;
    menu_enter_sound = true;
    help_page = 0;
}

static void menu_help_draw(void) {
    assert_true(help_page >= 0 && help_page < HELP_PAGES_COUNT);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    menu_picture_draw(
        0, 0, draw_picture_cache(string_format_temporary("gfx/help%i.lmp", help_page))
    );
}

static void menu_help_key(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(help_page >= 0 && help_page < HELP_PAGES_COUNT);
    switch (key) {
        case KEY_ESCAPE:
            menu_main_command();
            break;

        case KEY_UP_ARROW:
        case KEY_RIGHT_ARROW:
            menu_enter_sound = true;
            if (++help_page >= HELP_PAGES_COUNT) {
                help_page = 0;
            }
            break;

        case KEY_DOWN_ARROW:
        case KEY_LEFT_ARROW:
            menu_enter_sound = true;
            if (--help_page < 0) {
                help_page = HELP_PAGES_COUNT - 1;
            }
            break;
        default:
            break;
    }
}

//=============================================================================
/* QUIT MENU */

static int32_t message_number;
static menu_state_t menu_quit_previous_state;
static bool was_in_menus;

[[maybe_unused]] static const char *quit_message[] = {
    /* .........1.........2.... */
    "  Are you gonna quit    ", "  this game just like   ",
    "   everything else?     ", "                        ",

    " Milord, methinks that  ", "   thou art a lowly     ",
    " quitter. Is this true? ", "                        ",

    " Do I need to bust your ", "  face open for trying  ",
    "        to quit?        ", "                        ",

    " Man, I oughta smack you", "   for trying to quit!  ",
    "     Press Y to get     ", "      smacked out.      ",

    " Press Y to quit like a ", "   big loser in life.   ",
    "  Press N to stay proud ", "    and successful!     ",

    "   If you press Y to    ", "  quit, I will summon   ",
    "  Satan all over your   ", "      hard drive!       ",

    "  Um, Asmodeus dislikes ", " his children trying to ",
    " quit. Press Y to return", "   to your Tinkertoys.  ",

    "  If you quit now, I'll ", "  throw a blanket-party ",
    "   for you next time!   ", "                        "
};

void menu_quit_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    assert_true(message_number >= 0 && message_number < 8);
    if (menu_state == MENU_STATE_QUIT) {
        return;
    }
    was_in_menus = (key_destination == KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_quit_previous_state = menu_state;
    menu_state = MENU_STATE_QUIT;
    menu_enter_sound = true;
    message_number = random_next() & 7;
}

static void menu_quit_key(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(
        menu_quit_previous_state >= MENU_STATE_NONE &&
        menu_quit_previous_state <= MENU_STATE_SERVER_LIST
    );
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    switch (key) {
        case KEY_ESCAPE:
        case 'n':
        case 'N':
            if (was_in_menus) {
                menu_state = menu_quit_previous_state;
                menu_enter_sound = true;
            } else {
                key_destination = KEY_DESTINATION_GAME;
                menu_state = MENU_STATE_NONE;
            }
            break;

        case 'Y':
        case 'y':
            key_destination = KEY_DESTINATION_CONSOLE;
            client_disconnect();
            system_quit();

        default:
            break;
    }
}

static void menu_single_player_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    menu_state = MENU_STATE_SINGLE_PLAYER;
}

static void menu_single_player_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(video.width > 0);
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    //	menu_transparent_picture_draw (16, 4, draw_picture_cache ("gfx/qplaque.lmp") );
    picture = draw_picture_cache("gfx/ttl_sgl.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    //	menu_transparent_picture_draw (72, 32, draw_picture_cache ("gfx/sp_menu.lmp") );

    menu_text_box_draw(60, 10 * 8, 23, 4);
    menu_white_print(92, 12 * 8, "QuakeWorld is for");
    menu_white_print(88, 13 * 8, "Internet play only");
}

static void menu_single_player_key(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    if (key == KEY_ESCAPE || key == KEY_ENTER) {
        menu_state = MENU_STATE_MAIN;
    }
}

static void menu_multi_player_command(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    menu_state = MENU_STATE_MULTIPLAYER;
}

static void menu_multi_player_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(video.width > 0);
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    //	menu_transparent_picture_draw (16, 4, draw_picture_cache ("gfx/qplaque.lmp") );
    picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    //	menu_transparent_picture_draw (72, 32, draw_picture_cache ("gfx/sp_menu.lmp") );

    menu_text_box_draw(46, 8 * 8, 27, 9);
    menu_white_print(72, 10 * 8, "If you want to find QW  ");
    menu_white_print(72, 11 * 8, "games, head on over to: ");
    menu_print(72, 12 * 8, "   www.quakeworld.net   ");
    menu_white_print(72, 13 * 8, "          or            ");
    menu_print(72, 14 * 8, "   www.quakespy.com     ");
    menu_white_print(72, 15 * 8, "For pointers on getting ");
    menu_white_print(72, 16 * 8, "        started!        ");
}

static void menu_multi_player_key(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    if (key == KEY_ESCAPE || key == KEY_ENTER) {
        menu_state = MENU_STATE_MAIN;
    }
}

static void menu_quit_draw(void) {
    assert_true(message_number >= 0 && message_number < 8);
    assert_true(menu_state == MENU_STATE_QUIT);
    assert_true(video.width > 0);
    const char *command_message[] = {
        //    0123456789012345678901234567890123456789
        "0            QuakeWorld",
        "1    version 2.40 by id Software",
        "0Programming",
        "1 John Carmack    Michael Abrash",
        "1 John Cash       Christian Antkow",
        "0Additional Programming",
        "1 Dave 'Zoid' Kirsch",
        "1 Jack 'morbid' Mathews",
        "0Id Software is not responsible for",
        "0providing technical support for",
        "0QUAKEWORLD(tm). (c)1996 Id Software,",
        "0Inc.  All Rights Reserved.",
        "0QUAKEWORLD(tm) is a trademark of Id",
        "0Software, Inc.",
        "1NOTICE: THE COPYRIGHT AND TRADEMARK",
        "1NOTICES APPEARING  IN YOUR COPY OF",
        "1QUAKE(r) ARE NOT MODIFIED BY THE USE",
        "1OF QUAKEWORLD(tm) AND REMAIN IN FULL",
        "1FORCE.",
        "0NIN(r) is a registered trademark",
        "0licensed to Nothing Interactive, Inc.",
        "0All rights reserved. Press y to exit",
        NULL
    };
    int32_t y;

    if (was_in_menus) {
        menu_state = menu_quit_previous_state;
        // draw the screen under the quit box: menu_draw without the quit box
        menu_recursive_draw = true;
        if (menu_state != MENU_STATE_NONE && key_destination == KEY_DESTINATION_MENU) {
            menu_recursive_draw = false;
            menu_state_draw();
            menu_tail_draw();
        }
        menu_state = MENU_STATE_QUIT;
    }
    menu_text_box_draw(0, 0, 38, 23);
    y = 12;
    for (int32_t line = 0;
         line < static_cast<int32_t>(sizeof(command_message) / sizeof(command_message[0])) &&
         command_message[line];
         line++, y += 8) {
        if (command_message[line][0] == '0') {
            menu_white_print(16, y, command_message[line] + 1);
        } else {
            menu_print(16, y, command_message[line] + 1);
        }
    }
}

//=============================================================================
/* Menu Subsystem */

void menu_initialize(void) {
    assert_true(menu_state == MENU_STATE_NONE);
    assert_true(!menu_recursive_draw);
    command_add("togglemenu", COMMAND_MENU_TOGGLE_COMMAND);

    command_add("menu_main", COMMAND_MENU_MAIN_COMMAND);
    command_add("menu_options", COMMAND_MENU_OPTIONS_COMMAND);
    command_add("menu_keys", COMMAND_MENU_KEYS_COMMAND);
    command_add("menu_video", COMMAND_MENU_VIDEO_COMMAND);
    command_add("help", COMMAND_MENU_HELP_COMMAND);
    command_add("menu_quit", COMMAND_MENU_QUIT_COMMAND);
}

// Draws the menu screen of the current state, except the quit box: that
// one draws the previous screen first, through here, so it is not in the switch.
static void menu_state_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(menu_state != MENU_STATE_QUIT);
    switch (menu_state) {
        case MENU_STATE_MAIN:
            menu_main_draw();
            break;

        case MENU_STATE_SINGLE_PLAYER:
            menu_single_player_draw();
            break;

        case MENU_STATE_MULTIPLAYER:
            menu_multi_player_draw();
            break;

        case MENU_STATE_OPTIONS:
            menu_options_draw();
            break;

        case MENU_STATE_KEYS:
            menu_keys_draw();
            break;

        case MENU_STATE_VIDEO:
            menu_video_draw();
            break;

        case MENU_STATE_HELP:
            menu_help_draw();
            break;

        default: // the other states have no screen of their own
            break;
    }
}

static void menu_tail_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(video.width > 0);
    if (menu_enter_sound) {
        sound_local_play("misc/menu2.wav");
        menu_enter_sound = false;
    }

    video_buffer_unlock();
    sound_extra_update();
    video_buffer_lock();
}

void menu_draw(void) {
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    assert_true(key_destination >= KEY_DESTINATION_GAME && key_destination <= KEY_DESTINATION_MENU);
    if (menu_state == MENU_STATE_NONE || key_destination != KEY_DESTINATION_MENU) {
        return;
    }

    if (!menu_recursive_draw) {
        screen_copy_everything = true;

        if (static_cast<bool>(screen_console_current)) {
            draw_console_background(static_cast<int32_t>(video.height));
            video_buffer_unlock();
            sound_extra_update();
            video_buffer_lock();
        } else {
            draw_fade_screen();
        }

        screen_full_update = 0;
    } else {
        menu_recursive_draw = false;
    }

    if (menu_state == MENU_STATE_QUIT) {
        menu_quit_draw();
    } else {
        menu_state_draw();
    }

    menu_tail_draw();
}

void menu_key_down(int32_t key) {
    assert_true(key >= 0 && key < MENU_KEYS_MAX);
    assert_true(menu_state >= MENU_STATE_NONE && menu_state <= MENU_STATE_SERVER_LIST);
    switch (menu_state) {
        case MENU_STATE_MAIN:
            menu_main_key(key);
            return;

        case MENU_STATE_SINGLE_PLAYER:
            menu_single_player_key(key);
            return;

        case MENU_STATE_MULTIPLAYER:
            menu_multi_player_key(key);
            return;

        case MENU_STATE_OPTIONS:
            menu_options_key(key);
            return;

        case MENU_STATE_KEYS:
            menu_keys_key(key);
            return;

        case MENU_STATE_VIDEO:
            menu_video_key(key);
            return;

        case MENU_STATE_HELP:
            menu_help_key(key);
            return;

        case MENU_STATE_QUIT:
            menu_quit_key(key);
            return;

        default:
            break;
    }
}
