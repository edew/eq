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

menu_state_t menu_state;

static void menu_network_command(void);

static void menu_serial_configuration_command(void);
static void menu_modem_configuration_command(void);
static void menu_lan_configuration_command(void);
static void menu_game_options_command(void);
static void menu_search_command(void);
static void menu_server_list_command(void);

static void menu_main_draw(void);
static void menu_single_player_draw(void);
static void menu_load_draw(void);
static void menu_save_draw(void);
static void menu_multi_player_draw(void);
static void menu_setup_draw(void);
static void menu_network_draw(void);
static void menu_options_draw(void);
static void menu_keys_draw(void);
static void menu_video_draw(void);
static void menu_help_draw(void);
static void menu_quit_draw(void);
static void menu_state_draw(void);
static void menu_tail_draw(void);
static void menu_serial_configuration_draw(void);
static void menu_modem_configuration_draw(void);
static void menu_lan_configuration_draw(void);
static void menu_game_options_draw(void);
static void menu_search_draw(void);
static void menu_server_list_draw(void);

static void menu_main_key(int32_t key);
static void menu_single_player_key(int32_t key);
static void menu_load_key(int32_t key);
static void menu_save_key(int32_t key);
static void menu_multi_player_key(int32_t key);
static void menu_setup_key(int32_t key);
static void menu_network_key(int32_t key);
static void menu_options_key(int32_t key);
static void menu_keys_key(int32_t key);
static void menu_video_key(int32_t key);
static void menu_help_key(int32_t key);
static void menu_quit_key(int32_t key);
static void menu_serial_configuration_key(int32_t key);
static void menu_modem_configuration_key(int32_t key);
static void menu_lan_configuration_key(int32_t key);
static void menu_game_options_key(int32_t key);
static void menu_search_key(int32_t key);
static void menu_server_list_key(int32_t key);

static bool menu_enter_sound; // play after drawing a frame, so caching
                              // won't disrupt the sound
static bool menu_recursive_draw;

menu_state_t menu_return_state;
bool menu_return_on_error;
char menu_return_reason[32];

static void menu_network_subsystem_configure(void);

/*
================
menu_character_draw

Draws one solid graphics character
================
*/
static void menu_character_draw(int32_t center_x, int32_t line, int32_t number) {
    assert_true(video.width >= 320);
    assert_true(video.width <= IMAGE_DIMENSION_MAX);
    draw_character(
        static_cast<int32_t>(static_cast<uint32_t>(center_x) + ((video.width - 320) >> 1)),
        line,
        number
    );
}

// Plays the cursor sound and moves a menu cursor one row, wrapping around.
static void menu_cursor_move(int32_t *cursor, int32_t count, int32_t direction) {
    assert_true(cursor != nullptr);
    assert_true(count > 0);
    assert_true(direction == -1 || direction == 1);
    sound_local_play("misc/menu1.wav");
    *cursor += direction;
    if (*cursor < 0) {
        *cursor = count - 1;
    }
    if (*cursor >= count) {
        *cursor = 0;
    }
}

static void menu_print(int32_t center_x, int32_t center_y, const char *string) {
    assert_true(video.width >= 320);
    assert_true(string != nullptr);

    for (int32_t printed = 0; loop_iteration_check(*string != 0, printed, TEXT_LENGTH_MAX);
         printed++, string++, center_x += 8) {
        menu_character_draw(center_x, center_y, (*string) + 128);
    }
}

static void menu_white_print(int32_t center_x, int32_t center_y, const char *string) {
    assert_true(video.width >= 320);
    assert_true(string != nullptr);

    for (int32_t printed = 0; loop_iteration_check(*string != 0, printed, TEXT_LENGTH_MAX);
         printed++, string++, center_x += 8) {
        menu_character_draw(center_x, center_y, *string);
    }
}

static void menu_transparent_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(video.width >= 320);
    assert_true(video.width <= IMAGE_DIMENSION_MAX);
    draw_picture_transparent(
        static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)), y, picture
    );
}

void menu_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(video.width >= 320);
    assert_true(video.width <= IMAGE_DIMENSION_MAX);
    draw_picture(
        static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)), y, picture
    );
}

static uint8_t identity_table[256];
static uint8_t translation_table[256];

static void menu_translation_table_build(int32_t top, int32_t bottom) {
    assert_true(top >= 0);
    assert_true(top <= 240);
    assert_true(bottom >= 0);
    assert_true(bottom <= 240);
    int32_t j;
    uint8_t *destination;
    uint8_t *source;

    for (j = 0; j < 256; j++) {
        identity_table[j] = static_cast<uint8_t>(j);
    }
    destination = translation_table;
    source = identity_table;
    // the result is the destination pointer
    (void)memcpy(destination, source, 256);

    if (top < 128) { // the artists made some backwards ranges.  sigh.
        // the result is the destination pointer
        (void)memcpy(destination + TOP_RANGE, source + top, 16);
    } else {
        for (j = 0; j < 16; j++) {
            destination[TOP_RANGE + j] = source[top + 15 - j];
        }
    }

    if (bottom < 128) {
        // the result is the destination pointer
        (void)memcpy(destination + BOTTOM_RANGE, source + bottom, 16);
    } else {
        for (j = 0; j < 16; j++) {
            destination[BOTTOM_RANGE + j] = source[bottom + 15 - j];
        }
    }
}

static void
menu_transparent_picture_translate_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(video.width >= 320);
    assert_true(video.width <= IMAGE_DIMENSION_MAX);
    draw_picture_transparent_translate(
        static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)),
        y,
        picture,
        translation_table
    );
}

static void menu_text_box_draw(int32_t x, int32_t y, int32_t width, int32_t lines) {
    assert_true(width >= 0);
    assert_true(lines >= 0);

    quake_picture_t *picture;
    int32_t center_x;
    int32_t center_y;
    int32_t count;

    // draw left side
    center_x = x;
    center_y = y;
    picture = draw_picture_cache("gfx/box_tl.lmp");
    menu_transparent_picture_draw(center_x, center_y, picture);
    picture = draw_picture_cache("gfx/box_ml.lmp");
    for (count = 0; count < lines; count++) {
        center_y += 8;
        menu_transparent_picture_draw(center_x, center_y, picture);
    }
    picture = draw_picture_cache("gfx/box_bl.lmp");
    menu_transparent_picture_draw(center_x, center_y + 8, picture);

    // draw middle
    center_x += 8;
    for (; width > 0; width -= 2) {
        center_y = y;
        picture = draw_picture_cache("gfx/box_tm.lmp");
        menu_transparent_picture_draw(center_x, center_y, picture);
        picture = draw_picture_cache("gfx/box_mm.lmp");
        for (count = 0; count < lines; count++) {
            center_y += 8;
            if (count == 1) {
                picture = draw_picture_cache("gfx/box_mm2.lmp");
            }
            menu_transparent_picture_draw(center_x, center_y, picture);
        }
        picture = draw_picture_cache("gfx/box_bm.lmp");
        menu_transparent_picture_draw(center_x, center_y + 8, picture);
        center_x += 16;
    }

    // draw right side
    center_y = y;
    picture = draw_picture_cache("gfx/box_tr.lmp");
    menu_transparent_picture_draw(center_x, center_y, picture);
    picture = draw_picture_cache("gfx/box_mr.lmp");
    for (count = 0; count < lines; count++) {
        center_y += 8;
        menu_transparent_picture_draw(center_x, center_y, picture);
    }
    picture = draw_picture_cache("gfx/box_br.lmp");
    menu_transparent_picture_draw(center_x, center_y + 8, picture);
}

//=============================================================================

static int32_t menu_save_demo_number;

/*
================
menu_toggle_command
================
*/
void menu_toggle_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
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
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    if (key_destination != KEY_DESTINATION_MENU) {
        menu_save_demo_number = client_static.demo_number;
        client_static.demo_number = -1;
    }
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_MAIN;
    menu_enter_sound = true;
}

void menu_main_draw(void) {
    assert_true(menu_state == MENU_STATE_MAIN);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_main_cursor >= 0);
    assert_true(menu_main_cursor < MAIN_ITEMS);
    int32_t frame;
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/ttl_main.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    menu_transparent_picture_draw(72, 32, draw_picture_cache("gfx/mainmenu.lmp"));

    frame = static_cast<int32_t>(host_time * 10) % 6;

    menu_transparent_picture_draw(
        54,
        32 + menu_main_cursor * 20,
        draw_picture_cache(string_format_temporary("gfx/menudot%i.lmp", frame + 1))
    );
}

static void menu_main_escape(void) {
    assert_true(menu_state == MENU_STATE_MAIN);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_GAME;
    menu_state = MENU_STATE_NONE;
    client_static.demo_number = menu_save_demo_number;
    if (client_static.demo_number != -1 && !client_static.demo_playback &&
        client_static.state != CLIENT_CONNECTION_STATE_CONNECTED) {
        client_demo_next();
    }
}

static void menu_main_enter(void) {
    assert_true(menu_main_cursor >= 0);
    assert_true(menu_main_cursor < MAIN_ITEMS);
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
}

void menu_main_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_MAIN);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_main_cursor >= 0);
    assert_true(menu_main_cursor < MAIN_ITEMS);
    switch (key) {
        case KEY_ESCAPE:
            menu_main_escape();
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
            menu_main_enter();
            break;
        default:
            break;
    }
}

//=============================================================================
/* SINGLE PLAYER MENU */

static int32_t menu_single_player_cursor;
constexpr int32_t SINGLE_PLAYER_ITEMS = 3;

void menu_single_player_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_SINGLE_PLAYER;
    menu_enter_sound = true;
}

void menu_single_player_draw(void) {
    assert_true(menu_state == MENU_STATE_SINGLE_PLAYER);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_single_player_cursor >= 0);
    assert_true(menu_single_player_cursor < SINGLE_PLAYER_ITEMS);
    int32_t frame;
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/ttl_sgl.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    menu_transparent_picture_draw(72, 32, draw_picture_cache("gfx/sp_menu.lmp"));

    frame = static_cast<int32_t>(host_time * 10) % 6;

    menu_transparent_picture_draw(
        54,
        32 + menu_single_player_cursor * 20,
        draw_picture_cache(string_format_temporary("gfx/menudot%i.lmp", frame + 1))
    );
}

void menu_single_player_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_SINGLE_PLAYER);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_single_player_cursor >= 0);
    assert_true(menu_single_player_cursor < SINGLE_PLAYER_ITEMS);
    switch (key) {
        case KEY_ESCAPE:
            menu_main_command();
            break;

        case KEY_DOWN_ARROW:
            sound_local_play("misc/menu1.wav");
            if (++menu_single_player_cursor >= SINGLE_PLAYER_ITEMS) {
                menu_single_player_cursor = 0;
            }
            break;

        case KEY_UP_ARROW:
            sound_local_play("misc/menu1.wav");
            if (--menu_single_player_cursor < 0) {
                menu_single_player_cursor = SINGLE_PLAYER_ITEMS - 1;
            }
            break;

        case KEY_ENTER:
            menu_enter_sound = true;

            switch (menu_single_player_cursor) {
                case 0:
                    if (server.active) {
                        if (!screen_modal_message(
                                "Are you sure you want to\nstart a new game?\n"
                            )) {
                            break;
                        }
                    }
                    key_destination = KEY_DESTINATION_GAME;
                    if (server.active) {
                        command_buffer_text_add("disconnect\n");
                    }
                    command_buffer_text_add("maxplayers 1\n");
                    command_buffer_text_add("map start\n");
                    break;

                case 1:
                    menu_load_command();
                    break;

                case 2:
                    menu_save_command();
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
/* LOAD/SAVE MENU */

static int32_t load_cursor; // 0 < load_cursor < SAVE_GAMES_MAX

constexpr int32_t SAVE_GAMES_MAX = 12;
static char menu_file_names[SAVE_GAMES_MAX][SAVE_GAME_COMMENT_LENGTH + 1];
static int32_t loadable[SAVE_GAMES_MAX];

static void menu_saves_scan(void) {
    assert_true(menu_state == MENU_STATE_LOAD || menu_state == MENU_STATE_SAVE);
    assert_true(strlen(file_game_directory) + 16 < OPERATING_SYSTEM_PATH_MAX);
    int32_t i;
    int32_t j;
    char name[OPERATING_SYSTEM_PATH_MAX];
    FILE *file;
    int32_t version;

    for (i = 0; i < SAVE_GAMES_MAX; i++) {
        string_copy(menu_file_names[i], "--- UNUSED SLOT ---");
        loadable[i] = 0;
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(name, sizeof(name), "%s/s%i.sav", file_game_directory, i);
        file = fopen(name, "r");
        if (!file) {
            continue;
        }
        // a damaged save leaves the file name as the label of the slot
        // The result is checked; this reads a text format whose fields the caller validates.
        // NOLINTNEXTLINE(cert-err34-c)
        if (fscanf(file, "%i\n", &version) == 1 && fscanf(file, "%79s\n", name) != 1) {
            (void)snprintf(name, sizeof(name), "%s/s%i.sav", file_game_directory, i);
        }
        // the result is the destination pointer
        (void)strncpy(menu_file_names[i], name, sizeof(menu_file_names[i]) - 1);

        // change _ back to space
        for (j = 0; j < SAVE_GAME_COMMENT_LENGTH; j++) {
            if (menu_file_names[i][j] == '_') {
                menu_file_names[i][j] = ' ';
            }
        }
        loadable[i] = 1;
        // the file was only read, so nothing is lost if closing fails
        (void)fclose(file);
    }
}

void menu_load_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    menu_enter_sound = true;
    menu_state = MENU_STATE_LOAD;
    key_destination = KEY_DESTINATION_MENU;
    menu_saves_scan();
}

void menu_save_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    if (!server.active) {
        return;
    }
    if (client_state.intermission) {
        return;
    }
    if (server_static.clients_max != 1) {
        return;
    }
    menu_enter_sound = true;
    menu_state = MENU_STATE_SAVE;
    key_destination = KEY_DESTINATION_MENU;
    menu_saves_scan();
}

void menu_load_draw(void) {
    assert_true(menu_state == MENU_STATE_LOAD);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(load_cursor >= 0);
    assert_true(load_cursor < SAVE_GAMES_MAX);
    int32_t i;
    quake_picture_t *picture;

    picture = draw_picture_cache("gfx/p_load.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    for (i = 0; i < SAVE_GAMES_MAX; i++) {
        menu_print(16, 32 + 8 * i, menu_file_names[i]);
    }

    // line cursor
    menu_character_draw(8, 32 + load_cursor * 8, 12 + (static_cast<int32_t>(real_time * 4) & 1));
}

void menu_save_draw(void) {
    assert_true(menu_state == MENU_STATE_SAVE);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(load_cursor >= 0);
    assert_true(load_cursor < SAVE_GAMES_MAX);
    int32_t i;
    quake_picture_t *picture;

    picture = draw_picture_cache("gfx/p_save.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    for (i = 0; i < SAVE_GAMES_MAX; i++) {
        menu_print(16, 32 + 8 * i, menu_file_names[i]);
    }

    // line cursor
    menu_character_draw(8, 32 + load_cursor * 8, 12 + (static_cast<int32_t>(real_time * 4) & 1));
}

void menu_load_key(int32_t k) {
    assert_true(menu_state == MENU_STATE_LOAD);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(load_cursor >= 0);
    assert_true(load_cursor < SAVE_GAMES_MAX);
    switch (k) {
        case KEY_ESCAPE:
            menu_single_player_command();
            break;

        case KEY_ENTER:
            sound_local_play("misc/menu2.wav");
            if (!loadable[load_cursor]) {
                return;
            }
            menu_state = MENU_STATE_NONE;
            key_destination = KEY_DESTINATION_GAME;

            // host_game_load_command can't bring up the loading plaque because too much
            // stack space has been used, so do it now
            screen_loading_plaque_begin();

            // issue the load command
            command_buffer_text_add(string_format_temporary("load s%i\n", load_cursor));
            return;

        case KEY_UP_ARROW:
        case KEY_LEFT_ARROW:
            menu_cursor_move(&load_cursor, SAVE_GAMES_MAX, -1);
            break;

        case KEY_DOWN_ARROW:
        case KEY_RIGHT_ARROW:
            menu_cursor_move(&load_cursor, SAVE_GAMES_MAX, 1);
            break;
        default:
            break;
    }
}

void menu_save_key(int32_t k) {
    assert_true(menu_state == MENU_STATE_SAVE);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(load_cursor >= 0);
    assert_true(load_cursor < SAVE_GAMES_MAX);
    switch (k) {
        case KEY_ESCAPE:
            menu_single_player_command();
            break;

        case KEY_ENTER:
            menu_state = MENU_STATE_NONE;
            key_destination = KEY_DESTINATION_GAME;
            command_buffer_text_add(string_format_temporary("save s%i\n", load_cursor));
            return;

        case KEY_UP_ARROW:
        case KEY_LEFT_ARROW:
            menu_cursor_move(&load_cursor, SAVE_GAMES_MAX, -1);
            break;

        case KEY_DOWN_ARROW:
        case KEY_RIGHT_ARROW:
            menu_cursor_move(&load_cursor, SAVE_GAMES_MAX, 1);
            break;
        default:
            break;
    }
}

//=============================================================================
/* MULTIPLAYER MENU */

static int32_t menu_multi_player_cursor;
constexpr int32_t MULTI_PLAYER_ITEMS = 3;

void menu_multi_player_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_MULTIPLAYER;
    menu_enter_sound = true;
}

void menu_multi_player_draw(void) {
    assert_true(menu_state == MENU_STATE_MULTIPLAYER);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_multi_player_cursor >= 0);
    assert_true(menu_multi_player_cursor < MULTI_PLAYER_ITEMS);
    int32_t frame;
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    menu_transparent_picture_draw(72, 32, draw_picture_cache("gfx/mp_menu.lmp"));

    frame = static_cast<int32_t>(host_time * 10) % 6;

    menu_transparent_picture_draw(
        54,
        32 + menu_multi_player_cursor * 20,
        draw_picture_cache(string_format_temporary("gfx/menudot%i.lmp", frame + 1))
    );

    if (serial_available || ipx_available || tcp_ip_available) {
        return;
    }
    menu_white_print((320 / 2) - ((27 * 8) / 2), 148, "No Communications Available");
}

void menu_multi_player_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_MULTIPLAYER);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_multi_player_cursor >= 0);
    assert_true(menu_multi_player_cursor < MULTI_PLAYER_ITEMS);
    switch (key) {
        case KEY_ESCAPE:
            menu_main_command();
            break;

        case KEY_DOWN_ARROW:
            sound_local_play("misc/menu1.wav");
            if (++menu_multi_player_cursor >= MULTI_PLAYER_ITEMS) {
                menu_multi_player_cursor = 0;
            }
            break;

        case KEY_UP_ARROW:
            sound_local_play("misc/menu1.wav");
            if (--menu_multi_player_cursor < 0) {
                menu_multi_player_cursor = MULTI_PLAYER_ITEMS - 1;
            }
            break;

        case KEY_ENTER:
            menu_enter_sound = true;
            switch (menu_multi_player_cursor) {
                case 0:
                case 1:
                    if (serial_available || ipx_available || tcp_ip_available) {
                        menu_network_command();
                    }
                    break;

                case 2:
                    menu_setup_command();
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
/* SETUP MENU */

static int32_t setup_cursor = 4;
static int32_t setup_cursor_table[] = {40, 56, 80, 104, 140};

static char setup_host_name[16];
static char setup_player_name[16];
static int32_t setup_old_top;
static int32_t setup_old_bottom;
static int32_t setup_top;
static int32_t setup_bottom;

constexpr int32_t SETUP_COMMANDS_COUNT = 5;

void menu_setup_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_SETUP;
    menu_enter_sound = true;
    string_copy(setup_player_name, client_name.string);
    string_copy(setup_host_name, host_name.string);
    setup_top = setup_old_top = (static_cast<int32_t>(client_color.value)) >> 4;
    setup_bottom = setup_old_bottom = (static_cast<int32_t>(client_color.value)) & 15;
}

void menu_setup_draw(void) {
    quake_picture_t *picture;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    menu_print(64, 40, "Hostname");
    menu_text_box_draw(160, 32, 16, 1);
    menu_print(168, 40, setup_host_name);

    menu_print(64, 56, "Your name");
    menu_text_box_draw(160, 48, 16, 1);
    menu_print(168, 56, setup_player_name);

    menu_print(64, 80, "Shirt color");
    menu_print(64, 104, "Pants color");

    menu_text_box_draw(64, 140 - 8, 14, 1);
    menu_print(72, 140, "Accept Changes");

    picture = draw_picture_cache("gfx/bigbox.lmp");
    menu_transparent_picture_draw(160, 64, picture);
    picture = draw_picture_cache("gfx/menuplyr.lmp");
    menu_translation_table_build(setup_top * 16, setup_bottom * 16);
    menu_transparent_picture_translate_draw(172, 72, picture);

    assert_true(setup_cursor >= 0);
    assert_true(setup_cursor < array_count(setup_cursor_table));
    menu_character_draw(
        56, setup_cursor_table[setup_cursor], 12 + (static_cast<int32_t>(real_time * 4) & 1)
    );

    if (setup_cursor == 0) {
        menu_character_draw(
            static_cast<int32_t>(168 + 8 * strlen(setup_host_name)),
            setup_cursor_table[setup_cursor],
            10 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }

    if (setup_cursor == 1) {
        menu_character_draw(
            static_cast<int32_t>(168 + 8 * strlen(setup_player_name)),
            setup_cursor_table[setup_cursor],
            10 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }
}

// Steps the selected setup color forward.
static void menu_forward_setup(void) {
    assert_true(menu_state == MENU_STATE_SETUP);
    assert_true(setup_cursor >= 0);
    assert_true(setup_cursor < SETUP_COMMANDS_COUNT);
    sound_local_play("misc/menu3.wav");
    if (setup_cursor == 2) {
        setup_top = setup_top + 1;
    }
    if (setup_cursor == 3) {
        setup_bottom = setup_bottom + 1;
    }
}

static void menu_setup_accept(void) {
    assert_true(setup_cursor == 4);
    assert_true(menu_state == MENU_STATE_SETUP);
    if (string_compare(client_name.string, setup_player_name) != 0) {
        command_buffer_text_add(string_format_temporary("name \"%s\"\n", setup_player_name));
    }
    if (string_compare(host_name.string, setup_host_name) != 0) {
        console_variable_set("hostname", setup_host_name);
    }
    if (setup_top != setup_old_top || setup_bottom != setup_old_bottom) {
        command_buffer_text_add(string_format_temporary("color %i %i\n", setup_top, setup_bottom));
    }
    menu_enter_sound = true;
    menu_multi_player_command();
}

static void menu_setup_text_edit(char *text, int32_t key, bool backspace) {
    assert_true(text != nullptr);
    assert_true(text == setup_host_name || text == setup_player_name);
    int32_t length = static_cast<int32_t>(strlen(text));
    if (backspace) {
        if (length != 0) {
            text[length - 1] = 0;
        }
    } else if (length < 15) {
        text[length + 1] = 0;
        text[length] = static_cast<char>(key);
    }
}

// Runs after every setup key, including Enter, which may already have left the
// setup menu, so it must not assume the menu state.
static void menu_setup_colors_wrap(void) {
    assert_true(setup_cursor >= 0);
    if (setup_top > 13) {
        setup_top = 0;
    }
    if (setup_top < 0) {
        setup_top = 13;
    }
    if (setup_bottom > 13) {
        setup_bottom = 0;
    }
    if (setup_bottom < 0) {
        setup_bottom = 13;
    }
    assert_true(setup_top >= 0 && setup_top <= 13);
    assert_true(setup_bottom >= 0 && setup_bottom <= 13);
}

static void menu_setup_color_backward(void) {
    assert_true(setup_cursor >= 2);
    assert_true(setup_cursor < SETUP_COMMANDS_COUNT);
    sound_local_play("misc/menu3.wav");
    if (setup_cursor == 2) {
        setup_top = setup_top - 1;
    }
    if (setup_cursor == 3) {
        setup_bottom = setup_bottom - 1;
    }
}

static void menu_setup_text_edit_current(int32_t key, bool backspace) {
    assert_true(setup_cursor >= 0);
    assert_true(setup_cursor < SETUP_COMMANDS_COUNT);
    if (setup_cursor == 0) {
        menu_setup_text_edit(setup_host_name, key, backspace);
    }
    if (setup_cursor == 1) {
        menu_setup_text_edit(setup_player_name, key, backspace);
    }
}

void menu_setup_key(int32_t k) {
    assert_true(menu_state == MENU_STATE_SETUP);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(setup_cursor >= 0);
    assert_true(setup_cursor < SETUP_COMMANDS_COUNT);

    switch (k) {
        case KEY_ESCAPE:
            menu_multi_player_command();
            break;

        case KEY_UP_ARROW:
            menu_cursor_move(&setup_cursor, SETUP_COMMANDS_COUNT, -1);
            break;

        case KEY_DOWN_ARROW:
            menu_cursor_move(&setup_cursor, SETUP_COMMANDS_COUNT, 1);
            break;

        case KEY_LEFT_ARROW:
            if (setup_cursor < 2) {
                return;
            }
            menu_setup_color_backward();
            break;
        case KEY_RIGHT_ARROW:
            if (setup_cursor < 2) {
                return;
            }
            menu_forward_setup();
            break;

        case KEY_ENTER:
            if (setup_cursor == 0 || setup_cursor == 1) {
                return;
            }

            if (setup_cursor == 2 || setup_cursor == 3) {
                menu_forward_setup();
                break;
            }

            menu_setup_accept();
            break;

        case KEY_BACKSPACE:
            menu_setup_text_edit_current(k, true);
            break;

        default:
            if (k < 32 || k > 127) {
                break;
            }
            menu_setup_text_edit_current(k, false);
    }

    menu_setup_colors_wrap();
}

//=============================================================================
/* NET MENU */

static int32_t menu_network_cursor;
static int32_t menu_network_items;

[[nodiscard]] static bool menu_is_starting_game(void) {
    assert_true(menu_multi_player_cursor >= 0);
    assert_true(menu_multi_player_cursor < MULTI_PLAYER_ITEMS);
    return menu_multi_player_cursor == 1;
}

[[nodiscard]] static bool menu_is_joining_game(void) {
    assert_true(menu_multi_player_cursor >= 0);
    assert_true(menu_multi_player_cursor < MULTI_PLAYER_ITEMS);
    return menu_multi_player_cursor == 0;
}

[[nodiscard]] static bool menu_is_serial_configuration(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true(menu_network_cursor < menu_network_items);
    return menu_network_cursor == 0;
}

[[nodiscard]] static bool menu_is_direct_configuration(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true(menu_network_cursor < menu_network_items);
    return menu_network_cursor == 1;
}

[[nodiscard]] static bool menu_is_ipx_configuration(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true(menu_network_cursor < menu_network_items);
    return menu_network_cursor == 2;
}

[[nodiscard]] static bool menu_is_tcp_ip_configuration(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true(menu_network_cursor < menu_network_items);
    return menu_network_cursor == 3;
}

static const char *network_help_message[] = {
    /* .........1.........2.... */
    "                        ",
    " Two computers connected",
    "   through two modems.  ",
    "                        ",

    "                        ",
    " Two computers connected",
    " by a null-modem cable. ",
    "                        ",

    " Novell network LANs    ",
    " or Windows 95 DOS-box. ",
    "                        ",
    "(LAN=Local Area Network)",

    " Commonly used to play  ",
    " over the Internet, but ",
    " also used on a Local   ",
    " Area Network.          "
};

void menu_network_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_NETWORK;
    menu_enter_sound = true;
    menu_network_items = 4;

    if (menu_network_cursor >= menu_network_items) {
        menu_network_cursor = 0;
    }
    menu_network_cursor--;
    menu_network_key(KEY_DOWN_ARROW);
}

static void menu_network_help_draw(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true((menu_network_cursor * 4 + 3) < array_count(network_help_message));
    int32_t x = (320 - 26 * 8) / 2;
    menu_text_box_draw(x, 134, 24, 4);
    x += 8;
    for (int32_t line = 0; line < 4; line++) {
        menu_print(x, 142 + line * 8, network_help_message[menu_network_cursor * 4 + line]);
    }
}

static void menu_network_item_draw(
    int32_t line, bool available, const char *available_name, const char *dimmed_name
) {
    assert_true(line >= 32);
    assert_true(available_name != nullptr && dimmed_name != nullptr);
    quake_picture_t *picture = draw_picture_cache(available ? available_name : dimmed_name);
    if (picture) {
        menu_transparent_picture_draw(72, line, picture);
    }
}

void menu_network_draw(void) {
    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    quake_picture_t *picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    menu_network_item_draw(32, serial_available, "gfx/netmen1.lmp", "gfx/dim_modm.lmp");
    menu_network_item_draw(51, serial_available, "gfx/netmen2.lmp", "gfx/dim_drct.lmp");
    menu_network_item_draw(70, ipx_available, "gfx/netmen3.lmp", "gfx/dim_ipx.lmp");
    menu_network_item_draw(89, tcp_ip_available, "gfx/netmen4.lmp", "gfx/dim_tcp.lmp");

    if (menu_network_items == 5) // JDC, could just be removed
    {
        menu_transparent_picture_draw(72, 108, draw_picture_cache("gfx/netmen5.lmp"));
    }

    menu_network_help_draw();

    int32_t frame = static_cast<int32_t>(host_time * 10) % 6;
    menu_transparent_picture_draw(
        54,
        32 + menu_network_cursor * 20,
        draw_picture_cache(string_format_temporary("gfx/menudot%i.lmp", frame + 1))
    );
}

static void menu_network_key_once(int32_t k) {
    assert_true(menu_network_items > 0);
    assert_true(menu_network_items <= 5);
    assert_true(menu_network_cursor < menu_network_items);
    switch (k) {
        case KEY_ESCAPE:
            menu_multi_player_command();
            break;

        case KEY_DOWN_ARROW:
            sound_local_play("misc/menu1.wav");
            if (++menu_network_cursor >= menu_network_items) {
                menu_network_cursor = 0;
            }
            break;

        case KEY_UP_ARROW:
            sound_local_play("misc/menu1.wav");
            if (--menu_network_cursor < 0) {
                menu_network_cursor = menu_network_items - 1;
            }
            break;

        case KEY_ENTER:
            menu_enter_sound = true;

            switch (menu_network_cursor) {
                case 0:
                case 1:
                    menu_serial_configuration_command();
                    break;

                case 2:
                case 3:
                    menu_lan_configuration_command();
                    break;

                default:
                    break; // case 4 is multiprotocol, which has no menu
            }
            break;
        default:
            break;
    }
}

// True when the network menu item under the cursor cannot be used.
[[nodiscard]] static bool menu_network_cursor_unavailable(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true(menu_network_cursor < menu_network_items);
    return (menu_network_cursor == 0 && !serial_available) ||
           (menu_network_cursor == 1 && !serial_available) ||
           (menu_network_cursor == 2 && !ipx_available) ||
           (menu_network_cursor == 3 && !tcp_ip_available);
}

void menu_network_key(int32_t k) {
    assert_true(menu_state == MENU_STATE_NETWORK);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    int32_t pass;

    // Repeat the key until the cursor rests on a usable item: each pass moves
    // it one item, so this takes at most one pass per item.
    for (pass = 0; pass <= loop_bound_check(menu_network_items, 5); pass++) {
        menu_network_key_once(k);
        if (!menu_network_cursor_unavailable()) {
            return;
        }
    }
}

//=============================================================================
/* OPTIONS MENU */

constexpr int32_t OPTIONS_ITEMS = 13;

constexpr int32_t SLIDER_RANGE = 10;

static int32_t options_cursor;

void menu_options_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_OPTIONS;
    menu_enter_sound = true;
}

static void
menu_console_variable_clamp(console_variable_t *variable, float minimum, float maximum) {
    assert_true(variable != nullptr);
    assert_true(minimum <= maximum);
    if (variable->value < minimum) {
        console_variable_float_set(variable, minimum);
    }
    if (variable->value > maximum) {
        console_variable_float_set(variable, maximum);
    }
}

static void menu_slider_value_adjust(int32_t direction) {
    assert_true(direction == -1 || direction == 1);
    assert_true(options_cursor >= 3 && options_cursor <= 7);
    switch (options_cursor) {
        case 3: // screen size
            screen_view_size.value += static_cast<float>(direction * 10);
            menu_console_variable_clamp(&screen_view_size, 30, 120);
            console_variable_value_set("viewsize", screen_view_size.value);
            break;
        case 4: // gamma
            console_variable_float_set(
                &view_gamma,
                static_cast<float>(static_cast<double>(view_gamma.value) - (direction * 0.05))
            );
            menu_console_variable_clamp(&view_gamma, 0.5F, 1);
            console_variable_value_set("gamma", view_gamma.value);
            break;
        case 5: // mouse speed
            sensitivity.value =
                static_cast<float>(static_cast<double>(sensitivity.value) + (direction * 0.5));
            menu_console_variable_clamp(&sensitivity, 1, 11);
            console_variable_value_set("sensitivity", sensitivity.value);
            break;
        case 6: // music volume
            background_music_volume.value = static_cast<float>(
                static_cast<double>(background_music_volume.value) + (direction * 0.1)
            );
            menu_console_variable_clamp(&background_music_volume, 0, 1);
            console_variable_value_set("bgmvolume", background_music_volume.value);
            break;
        case 7: // sfx volume
            sound_volume.value =
                static_cast<float>(static_cast<double>(sound_volume.value) + (direction * 0.1));
            menu_console_variable_clamp(&sound_volume, 0, 1);
            console_variable_value_set("volume", sound_volume.value);
            break;
        default:
            break;
    }
}

static void menu_sliders_adjust(int32_t direction) {
    assert_true(direction == -1 || direction == 1);
    assert_true(options_cursor >= 0);
    assert_true(options_cursor < OPTIONS_ITEMS);
    sound_local_play("misc/menu3.wav");

    switch (options_cursor) {
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
            menu_slider_value_adjust(direction);
            break;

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
        default:
            break;
    }
}

static void menu_slider_draw(int32_t x, int32_t y, float range) {
    assert_true(x >= 8);
    assert_true(y >= 0);
    int32_t i;

    if (range < 0) {
        range = 0;
    }
    if (range > 1) {
        range = 1;
    }
    menu_character_draw(x - 8, y, 128);
    for (i = 0; i < SLIDER_RANGE; i++) {
        menu_character_draw(x + i * 8, y, 129);
    }
    menu_character_draw(x + i * 8, y, 130);
    menu_character_draw(
        static_cast<int32_t>(static_cast<float>(x) + (SLIDER_RANGE - 1) * 8 * range), y, 131
    );
}

static void menu_checkbox_draw(int32_t x, int32_t y, int32_t enabled_2) {
    assert_true(x >= 0);
    assert_true(y >= 0);
    if (enabled_2) {
        menu_print(x, y, "on");
    } else {
        menu_print(x, y, "off");
    }
}

void menu_options_draw(void) {
    assert_true(menu_state == MENU_STATE_OPTIONS);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(options_cursor >= 0);
    assert_true(options_cursor < OPTIONS_ITEMS);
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
    menu_checkbox_draw(220, 96, static_cast<int32_t>(client_forward_speed.value > 200));

    menu_print(16, 104, "          Invert Mouse");
    menu_checkbox_draw(220, 104, static_cast<int32_t>(mouse_pitch.value < 0));

    menu_print(16, 112, "            Lookspring");
    menu_checkbox_draw(220, 112, static_cast<int32_t>(look_spring.value));

    menu_print(16, 120, "            Lookstrafe");
    menu_checkbox_draw(220, 120, static_cast<int32_t>(look_strafe.value));

    // cursor
    menu_character_draw(
        200, 32 + options_cursor * 8, 12 + (static_cast<int32_t>(real_time * 4) & 1)
    );
}

static void menu_options_enter(void) {
    assert_true(menu_state == MENU_STATE_OPTIONS);
    assert_true(options_cursor >= 0 && options_cursor < OPTIONS_ITEMS);
    menu_enter_sound = true;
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
        case 12:
            menu_video_command();
            break;
        default:
            menu_sliders_adjust(1);
            break;
    }
}

void menu_options_key(int32_t k) {
    assert_true(menu_state == MENU_STATE_OPTIONS);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(options_cursor >= 0);
    assert_true(options_cursor < OPTIONS_ITEMS);
    switch (k) {
        case KEY_ESCAPE:
            menu_main_command();
            break;

        case KEY_ENTER:
            menu_options_enter();
            return;

        case KEY_UP_ARROW:
            menu_cursor_move(&options_cursor, OPTIONS_ITEMS, -1);
            break;

        case KEY_DOWN_ARROW:
            menu_cursor_move(&options_cursor, OPTIONS_ITEMS, 1);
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

    if (options_cursor == 12) {
        if (k == KEY_UP_ARROW) {
            options_cursor = 11;
        } else {
            options_cursor = 0;
        }
    }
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

constexpr size_t COMMANDS_COUNT = (sizeof(bind_names) / sizeof(bind_names[0]));

static int32_t keys_cursor;
static int32_t bind_grab;

void menu_keys_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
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
    char *value;

    two_keys[0] = two_keys[1] = -1;
    length = static_cast<int32_t>(strlen(command));
    count = 0;

    for (j = 0; j < 256; j++) {
        value = key_bindings[j];
        if (!value) {
            continue;
        }
        if (!strncmp(value, command, static_cast<size_t>(length))) {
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
    assert_true(command[0] != 0);

    int32_t j;
    int32_t length;
    char *value;

    length = static_cast<int32_t>(strlen(command));

    for (j = 0; j < 256; j++) {
        value = key_bindings[j];
        if (!value) {
            continue;
        }
        if (!strncmp(value, command, static_cast<size_t>(length))) {
            key_binding_set(j, "");
        }
    }
}

void menu_keys_draw(void) {
    assert_true(menu_state == MENU_STATE_KEYS);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(keys_cursor >= 0);
    assert_true(keys_cursor < array_count(bind_names));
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
    for (i = 0; static_cast<uint32_t>(i) < COMMANDS_COUNT; i++) {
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

static void menu_keys_bind_grab(int32_t k) {
    assert_true(bind_grab != 0);
    assert_true(keys_cursor >= 0);
    assert_true(keys_cursor < array_count(bind_names));
    sound_local_play("misc/menu1.wav");
    if (k == KEY_ESCAPE) {
        bind_grab = 0;
    } else if (k != '`') {
        char command[80];
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(
            command,
            sizeof(command),
            "bind \"%s\" \"%s\"\n",
            key_number_to_string(k),
            bind_names[keys_cursor][0]
        );
        command_buffer_text_insert(command);
    }

    bind_grab = 0;
}

void menu_keys_key(int32_t k) {
    assert_true(menu_state == MENU_STATE_KEYS);
    assert_true(keys_cursor >= 0 && keys_cursor < array_count(bind_names));
    if (bind_grab) { // defining a key
        menu_keys_bind_grab(k);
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
            if (static_cast<uint32_t>(keys_cursor) >= COMMANDS_COUNT) {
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
            bind_grab = 1;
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
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_VIDEO;
    menu_enter_sound = true;
}

// The GL port has no video options screen: the menu draws nothing.
void menu_video_draw(void) {
    assert_true(menu_state == MENU_STATE_VIDEO);
    assert_true(key_destination == KEY_DESTINATION_MENU);
}

void menu_video_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_VIDEO);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    if (key == KEY_ESCAPE) {
        menu_options_command();
    }
}

//=============================================================================
/* HELP MENU */

static int32_t help_page;
constexpr int32_t HELP_PAGES_COUNT = 6;

void menu_help_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_HELP;
    menu_enter_sound = true;
    help_page = 0;
}

void menu_help_draw(void) {
    assert_true(menu_state == MENU_STATE_HELP);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    menu_picture_draw(
        0, 0, draw_picture_cache(string_format_temporary("gfx/help%i.lmp", help_page))
    );
}

void menu_help_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_HELP);
    assert_true(key_destination == KEY_DESTINATION_MENU);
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

static const char *quit_message[] = {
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
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    if (menu_state == MENU_STATE_QUIT) {
        return;
    }
    was_in_menus = (key_destination == KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_quit_previous_state = menu_state;
    menu_state = MENU_STATE_QUIT;
    menu_enter_sound = true;
    message_number = random_integer() & 7;
}

void menu_quit_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_QUIT);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(key >= 0);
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
            host_quit_command();
            break;

        default:
            break;
    }
}

void menu_quit_draw(void) {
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

    menu_text_box_draw(56, 76, 24, 4);
    assert_true((message_number * 4 + 0) >= 0);
    assert_true((message_number * 4 + 0) < array_count(quit_message));
    menu_print(64, 84, quit_message[message_number * 4 + 0]);
    assert_true((message_number * 4 + 1) >= 0);
    assert_true((message_number * 4 + 1) < array_count(quit_message));
    menu_print(64, 92, quit_message[message_number * 4 + 1]);
    assert_true((message_number * 4 + 2) >= 0);
    assert_true((message_number * 4 + 2) < array_count(quit_message));
    menu_print(64, 100, quit_message[message_number * 4 + 2]);
    assert_true((message_number * 4 + 3) >= 0);
    assert_true((message_number * 4 + 3) < array_count(quit_message));
    menu_print(64, 108, quit_message[message_number * 4 + 3]);
}

//=============================================================================

/* SERIAL CONFIG MENU */

static int32_t serial_configuration_cursor;
static int32_t serial_configuration_cursor_table[] = {48, 64, 80, 96, 112, 132};
constexpr int32_t SERIAL_CONFIGURATION_COMMANDS_COUNT = 6;

static int32_t serial_port_addresses[] = {0x3f8, 0x2f8, 0x3e8, 0x2e8};
static int32_t serial_port_interrupt_requests[] = {4, 3, 4, 3};
static int32_t serial_configuration_baud_rate[] = {9600, 14400, 19200, 28800, 38400, 57600};

static int32_t serial_configuration_comport;
static int32_t serial_configuration_interrupt_request;
static int32_t serial_configuration_baud;
static char serial_configuration_phone[16];

void menu_serial_configuration_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    int32_t count;
    int32_t port;
    int32_t baud_rate;
    bool use_modem;

    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_SERIAL_CONFIGURATION;
    menu_enter_sound = true;
    if (menu_is_joining_game() && menu_is_serial_configuration()) {
        serial_configuration_cursor = 4;
    } else {
        serial_configuration_cursor = 5;
    }

    serial_port_configuration_get(
        0, &port, &serial_configuration_interrupt_request, &baud_rate, &use_modem
    );

    // map uart's port to COMx
    for (count = 0; count < 4; count++) {
        if (serial_port_addresses[count] == port) {
            break;
        }
    }
    if (count == 4) {
        count = 0;
        serial_configuration_interrupt_request = 4;
    }
    serial_configuration_comport = count + 1;

    // map baudrate to index
    for (count = 0; count < 6; count++) {
        if (serial_configuration_baud_rate[count] == baud_rate) {
            break;
        }
    }
    if (count == 6) {
        count = 5;
    }
    serial_configuration_baud = count;

    menu_return_on_error = false;
    menu_return_reason[0] = 0;
}

static void menu_serial_configuration_fields_draw(int32_t base_x) {
    assert_true(base_x >= 0);
    assert_true(serial_configuration_baud >= 0);
    menu_print(base_x, serial_configuration_cursor_table[0], "Port");
    menu_text_box_draw(160, 40, 4, 1);
    menu_print(
        168,
        serial_configuration_cursor_table[0],
        string_format_temporary("COM%u", serial_configuration_comport)
    );

    menu_print(base_x, serial_configuration_cursor_table[1], "IRQ");
    menu_text_box_draw(160, serial_configuration_cursor_table[1] - 8, 1, 1);
    menu_print(
        168,
        serial_configuration_cursor_table[1],
        string_format_temporary("%u", serial_configuration_interrupt_request)
    );

    menu_print(base_x, serial_configuration_cursor_table[2], "Baud");
    menu_text_box_draw(160, serial_configuration_cursor_table[2] - 8, 5, 1);
    assert_true(serial_configuration_baud < array_count(serial_configuration_baud_rate));
    menu_print(
        168,
        serial_configuration_cursor_table[2],
        string_format_temporary("%u", serial_configuration_baud_rate[serial_configuration_baud])
    );

    if (menu_is_serial_configuration()) {
        menu_print(base_x, serial_configuration_cursor_table[3], "Modem Setup...");
        if (menu_is_joining_game()) {
            menu_print(base_x, serial_configuration_cursor_table[4], "Phone number");
            menu_text_box_draw(160, serial_configuration_cursor_table[4] - 8, 16, 1);
            menu_print(168, serial_configuration_cursor_table[4], serial_configuration_phone);
        }
    }
}

void menu_serial_configuration_draw(void) {
    quake_picture_t *picture;
    int32_t base_x;
    const char *start_join;
    const char *direct_modem;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/p_multi.lmp");
    base_x = (320 - picture->width) / 2;
    menu_picture_draw(base_x, 4, picture);

    if (menu_is_starting_game()) {
        start_join = "New Game";
    } else {
        start_join = "Join Game";
    }
    if (menu_is_serial_configuration()) {
        direct_modem = "Modem";
    } else {
        direct_modem = "Direct Connect";
    }
    menu_print(base_x, 32, string_format_temporary("%s - %s", start_join, direct_modem));
    base_x += 8;

    menu_serial_configuration_fields_draw(base_x);

    if (menu_is_joining_game()) {
        menu_text_box_draw(base_x, serial_configuration_cursor_table[5] - 8, 7, 1);
        menu_print(base_x + 8, serial_configuration_cursor_table[5], "Connect");
    } else {
        menu_text_box_draw(base_x, serial_configuration_cursor_table[5] - 8, 2, 1);
        menu_print(base_x + 8, serial_configuration_cursor_table[5], "OK");
    }

    assert_true(serial_configuration_cursor >= 0);
    assert_true(serial_configuration_cursor < array_count(serial_configuration_cursor_table));
    menu_character_draw(
        base_x - 8,
        serial_configuration_cursor_table[serial_configuration_cursor],
        12 + (static_cast<int32_t>(real_time * 4) & 1)
    );

    if (serial_configuration_cursor == 4) {
        menu_character_draw(
            static_cast<int32_t>(168 + 8 * strlen(serial_configuration_phone)),
            serial_configuration_cursor_table[serial_configuration_cursor],
            10 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }

    if (*menu_return_reason) {
        menu_white_print(base_x, 148, menu_return_reason);
    }
}

// Steps the selected serial setting forward.
static void menu_serial_configuration_forward(void) {
    sound_local_play("misc/menu3.wav");

    if (serial_configuration_cursor == 0) {
        serial_configuration_comport++;
        if (serial_configuration_comport > 4) {
            serial_configuration_comport = 1;
        }
        assert_true((serial_configuration_comport - 1) >= 0);
        assert_true(
            (serial_configuration_comport - 1) < array_count(serial_port_interrupt_requests)
        );
        serial_configuration_interrupt_request =
            serial_port_interrupt_requests[serial_configuration_comport - 1];
    }

    if (serial_configuration_cursor == 1) {
        serial_configuration_interrupt_request++;
        if (serial_configuration_interrupt_request == 6) {
            serial_configuration_interrupt_request = 7;
        }
        if (serial_configuration_interrupt_request == 8) {
            serial_configuration_interrupt_request = 2;
        }
    }

    if (serial_configuration_cursor == 2) {
        serial_configuration_baud++;
        if (serial_configuration_baud > 5) {
            serial_configuration_baud = 0;
        }
    }
}

// Steps the selected serial setting backward.
static void menu_serial_configuration_backward(void) {
    assert_true(serial_configuration_cursor >= 0);
    assert_true(serial_configuration_cursor <= 2);
    if (serial_configuration_cursor == 0) {
        serial_configuration_comport--;
        if (serial_configuration_comport == 0) {
            serial_configuration_comport = 4;
        }
        assert_true((serial_configuration_comport - 1) >= 0);
        assert_true(
            (serial_configuration_comport - 1) < array_count(serial_port_interrupt_requests)
        );
        serial_configuration_interrupt_request =
            serial_port_interrupt_requests[serial_configuration_comport - 1];
    }

    if (serial_configuration_cursor == 1) {
        serial_configuration_interrupt_request--;
        if (serial_configuration_interrupt_request == 6) {
            serial_configuration_interrupt_request = 5;
        }
        if (serial_configuration_interrupt_request == 1) {
            serial_configuration_interrupt_request = 7;
        }
    }

    if (serial_configuration_cursor == 2) {
        serial_configuration_baud--;
        if (serial_configuration_baud < 0) {
            serial_configuration_baud = 5;
        }
    }
}

static void menu_serial_configuration_enter(void) {
    assert_true(serial_configuration_cursor >= 3);
    assert_true(serial_configuration_cursor < SERIAL_CONFIGURATION_COMMANDS_COUNT);
    menu_enter_sound = true;

    if (serial_configuration_cursor == 3) {
        assert_true((serial_configuration_comport - 1) >= 0);
        assert_true((serial_configuration_comport - 1) < array_count(serial_port_addresses));
        assert_true(serial_configuration_baud >= 0);
        assert_true(serial_configuration_baud < array_count(serial_configuration_baud_rate));
        serial_port_configuration_set(
            0,
            serial_port_addresses[serial_configuration_comport - 1],
            serial_configuration_interrupt_request,
            serial_configuration_baud_rate[serial_configuration_baud],
            menu_is_serial_configuration()
        );

        menu_modem_configuration_command();
        return;
    }

    if (serial_configuration_cursor == 4) {
        serial_configuration_cursor = 5;
        return;
    }

    // serial_configuration_cursor == 5 (OK/CONNECT)
    serial_port_configuration_set(
        0,
        serial_port_addresses[serial_configuration_comport - 1],
        serial_configuration_interrupt_request,
        serial_configuration_baud_rate[serial_configuration_baud],
        menu_is_serial_configuration()
    );

    menu_network_subsystem_configure();

    if (menu_is_starting_game()) {
        menu_game_options_command();
        return;
    }

    menu_return_state = menu_state;
    menu_return_on_error = true;
    key_destination = KEY_DESTINATION_GAME;
    menu_state = MENU_STATE_NONE;

    if (menu_is_serial_configuration()) {
        command_buffer_text_add(
            string_format_temporary("connect \"%s\"\n", serial_configuration_phone)
        );
    } else {
        command_buffer_text_add("connect\n");
    }
}

static void menu_serial_configuration_phone_edit(int32_t key, bool backspace) {
    assert_true(serial_configuration_cursor == 4);
    assert_true(key >= 0);
    int32_t length = static_cast<int32_t>(strlen(serial_configuration_phone));
    if (backspace) {
        if (length != 0) {
            serial_configuration_phone[length - 1] = 0;
        }
    } else if (length < 15) {
        serial_configuration_phone[length + 1] = 0;
        serial_configuration_phone[length] = static_cast<char>(key);
    }
}

// Skips the cursor over rows that this kind of connection does not show.
static void menu_serial_configuration_cursor_skip(int32_t key) {
    assert_true(serial_configuration_cursor >= 0);
    assert_true(serial_configuration_cursor < SERIAL_CONFIGURATION_COMMANDS_COUNT);
    if (menu_is_direct_configuration() &&
        (serial_configuration_cursor == 3 || serial_configuration_cursor == 4)) {
        if (key == KEY_UP_ARROW) {
            serial_configuration_cursor = 2;
        } else {
            serial_configuration_cursor = 5;
        }
    }

    if (menu_is_serial_configuration() && menu_is_starting_game() &&
        serial_configuration_cursor == 4) {
        if (key == KEY_UP_ARROW) {
            serial_configuration_cursor = 3;
        } else {
            serial_configuration_cursor = 5;
        }
    }
}

void menu_serial_configuration_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_SERIAL_CONFIGURATION);
    switch (key) {
        case KEY_ESCAPE:
            menu_network_command();
            break;

        case KEY_UP_ARROW:
            menu_cursor_move(&serial_configuration_cursor, SERIAL_CONFIGURATION_COMMANDS_COUNT, -1);
            break;

        case KEY_DOWN_ARROW:
            menu_cursor_move(&serial_configuration_cursor, SERIAL_CONFIGURATION_COMMANDS_COUNT, 1);
            break;

        case KEY_LEFT_ARROW:
            if (serial_configuration_cursor > 2) {
                break;
            }
            sound_local_play("misc/menu3.wav");

            menu_serial_configuration_backward();
            break;

        case KEY_RIGHT_ARROW:
            if (serial_configuration_cursor > 2) {
                break;
            }
            menu_serial_configuration_forward();
            break;

        case KEY_ENTER:
            if (serial_configuration_cursor < 3) {
                menu_serial_configuration_forward();
                break;
            }

            menu_serial_configuration_enter();
            break;

        case KEY_BACKSPACE:
            if (serial_configuration_cursor == 4) {
                menu_serial_configuration_phone_edit(key, true);
            }
            break;

        default:
            if (key < 32 || key > 127) {
                break;
            }
            if (serial_configuration_cursor == 4) {
                menu_serial_configuration_phone_edit(key, false);
            }
    }

    menu_serial_configuration_cursor_skip(key);
}

//=============================================================================
/* MODEM CONFIG MENU */

static int32_t modem_configuration_cursor;
static int32_t modem_configuration_cursor_table[] = {40, 56, 88, 120, 156};
constexpr int32_t MODEM_CONFIGURATION_COMMANDS_COUNT = 5;

static char modem_configuration_dialing;
static char modem_configuration_clear[16];
static char modem_configuration_initialize[32];
static char modem_configuration_hang_up[16];

// Removes the last character of an editable menu text field.
static void menu_text_backspace(char *text) {
    assert_true(text != nullptr);
    size_t length = strlen(text);
    assert_true(length < 64);
    if (length != 0) {
        text[length - 1] = 0;
    }
}

// Appends a character to an editable menu text field shorter than length_limit.
static void menu_text_append(char *text, int32_t length_limit, int32_t key) {
    assert_true(text != nullptr);
    assert_true(length_limit > 0);
    int32_t length = static_cast<int32_t>(strlen(text));
    if (length < length_limit) {
        text[length + 1] = 0;
        text[length] = static_cast<char>(key);
    }
}

void menu_modem_configuration_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_MODEM_CONFIGURATION;
    menu_enter_sound = true;
    modem_configuration_get(
        0,
        &modem_configuration_dialing,
        modem_configuration_clear,
        modem_configuration_initialize,
        modem_configuration_hang_up
    );
}

static void menu_modem_field_draw(
    int32_t base_x, int32_t index, const char *label, int32_t box_width, const char *text
) {
    assert_true(index >= 1 && index <= 3);
    assert_true(text != nullptr);
    menu_print(base_x, modem_configuration_cursor_table[index], label);
    menu_text_box_draw(base_x, modem_configuration_cursor_table[index] + 4, box_width, 1);
    menu_print(base_x + 8, modem_configuration_cursor_table[index] + 12, text);
    if (modem_configuration_cursor == index) {
        menu_character_draw(
            static_cast<int32_t>(static_cast<size_t>(base_x + 8) + 8 * strlen(text)),
            modem_configuration_cursor_table[index] + 12,
            10 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }
}

void menu_modem_configuration_draw(void) {
    quake_picture_t *picture;
    int32_t base_x;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/p_multi.lmp");
    base_x = (320 - picture->width) / 2;
    menu_picture_draw(base_x, 4, picture);
    base_x += 8;

    if (modem_configuration_dialing == 'P') {
        menu_print(base_x, modem_configuration_cursor_table[0], "Pulse Dialing");
    } else {
        menu_print(base_x, modem_configuration_cursor_table[0], "Touch Tone Dialing");
    }

    menu_modem_field_draw(base_x, 1, "Clear", 16, modem_configuration_clear);
    menu_modem_field_draw(base_x, 2, "Init", 30, modem_configuration_initialize);
    menu_modem_field_draw(base_x, 3, "Hangup", 16, modem_configuration_hang_up);

    menu_text_box_draw(base_x, modem_configuration_cursor_table[4] - 8, 2, 1);
    menu_print(base_x + 8, modem_configuration_cursor_table[4], "OK");

    assert_true(modem_configuration_cursor >= 0);
    assert_true(modem_configuration_cursor < array_count(modem_configuration_cursor_table));
    menu_character_draw(
        base_x - 8,
        modem_configuration_cursor_table[modem_configuration_cursor],
        12 + (static_cast<int32_t>(real_time * 4) & 1)
    );
}

static void menu_modem_text_edit(int32_t key, bool backspace) {
    assert_true(modem_configuration_cursor >= 0);
    assert_true(modem_configuration_cursor < MODEM_CONFIGURATION_COMMANDS_COUNT);
    if (modem_configuration_cursor == 1) {
        if (backspace) {
            menu_text_backspace(modem_configuration_clear);
        } else {
            menu_text_append(modem_configuration_clear, 15, key);
        }
    }

    if (modem_configuration_cursor == 2) {
        if (backspace) {
            menu_text_backspace(modem_configuration_initialize);
        } else {
            menu_text_append(modem_configuration_initialize, 29, key);
        }
    }

    if (modem_configuration_cursor == 3) {
        if (backspace) {
            menu_text_backspace(modem_configuration_hang_up);
        } else {
            menu_text_append(modem_configuration_hang_up, 15, key);
        }
    }
}

static void menu_modem_dialing_toggle(void) {
    assert_true(modem_configuration_cursor == 0);
    assert_true(menu_state == MENU_STATE_MODEM_CONFIGURATION);
    if (modem_configuration_dialing == 'P') {
        modem_configuration_dialing = 'T';
    } else {
        modem_configuration_dialing = 'P';
    }
}

void menu_modem_configuration_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_MODEM_CONFIGURATION);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(modem_configuration_cursor >= 0);
    assert_true(modem_configuration_cursor < MODEM_CONFIGURATION_COMMANDS_COUNT);

    switch (key) {
        case KEY_ESCAPE:
            menu_serial_configuration_command();
            break;

        case KEY_UP_ARROW:
            menu_cursor_move(&modem_configuration_cursor, MODEM_CONFIGURATION_COMMANDS_COUNT, -1);
            break;

        case KEY_DOWN_ARROW:
            menu_cursor_move(&modem_configuration_cursor, MODEM_CONFIGURATION_COMMANDS_COUNT, 1);
            break;

        case KEY_LEFT_ARROW:
        case KEY_RIGHT_ARROW:
            if (modem_configuration_cursor == 0) {
                menu_modem_dialing_toggle();
                sound_local_play("misc/menu1.wav");
            }
            break;

        case KEY_ENTER:
            if (modem_configuration_cursor == 0) {
                menu_modem_dialing_toggle();
                menu_enter_sound = true;
            }

            if (modem_configuration_cursor == 4) {
                modem_configuration_set(
                    0,
                    string_format_temporary("%c", modem_configuration_dialing),
                    modem_configuration_clear,
                    modem_configuration_initialize,
                    modem_configuration_hang_up
                );
                menu_enter_sound = true;
                menu_serial_configuration_command();
            }
            break;

        case KEY_BACKSPACE:
            menu_modem_text_edit(key, true);
            break;

        default:
            if (key < 32 || key > 127) {
                break;
            }

            menu_modem_text_edit(key, false);
    }
}

//=============================================================================
/* LAN CONFIG MENU */

static int32_t lan_configuration_cursor = -1;
static int32_t lan_configuration_cursor_table[] = {72, 92, 124};
constexpr int32_t LAN_CONFIGURATION_COMMANDS_COUNT = 3;

static int32_t lan_configuration_port;
static char lan_configuration_port_name[6];
static char lan_configuration_join_name[22];

void menu_lan_configuration_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_LAN_CONFIGURATION;
    menu_enter_sound = true;
    if (lan_configuration_cursor == -1) {
        if (menu_is_joining_game() && menu_is_tcp_ip_configuration()) {
            lan_configuration_cursor = 2;
        } else {
            lan_configuration_cursor = 1;
        }
    }
    if (menu_is_starting_game() && lan_configuration_cursor == 2) {
        lan_configuration_cursor = 1;
    }
    lan_configuration_port = default_network_host_port;
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(
        lan_configuration_port_name,
        sizeof(lan_configuration_port_name),
        "%u",
        static_cast<uint32_t>(lan_configuration_port)
    );

    menu_return_on_error = false;
    menu_return_reason[0] = 0;
}

static void menu_lan_configuration_cursor_draw(int32_t base_x) {
    assert_true(base_x >= 0);
    assert_true(lan_configuration_cursor >= 0);
    assert_true(lan_configuration_cursor < array_count(lan_configuration_cursor_table));
    menu_character_draw(
        base_x - 8,
        lan_configuration_cursor_table[lan_configuration_cursor],
        12 + (static_cast<int32_t>(real_time * 4) & 1)
    );

    if (lan_configuration_cursor == 0) {
        menu_character_draw(
            static_cast<int32_t>(
                static_cast<size_t>(base_x + 9 * 8) + 8 * strlen(lan_configuration_port_name)
            ),
            lan_configuration_cursor_table[0],
            10 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }

    if (lan_configuration_cursor == 2) {
        menu_character_draw(
            static_cast<int32_t>(
                static_cast<size_t>(base_x + 16) + 8 * strlen(lan_configuration_join_name)
            ),
            lan_configuration_cursor_table[2],
            10 + (static_cast<int32_t>(real_time * 4) & 1)
        );
    }
}

void menu_lan_configuration_draw(void) {
    quake_picture_t *picture;
    int32_t base_x;
    const char *start_join;
    const char *protocol;

    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    picture = draw_picture_cache("gfx/p_multi.lmp");
    base_x = (320 - picture->width) / 2;
    menu_picture_draw(base_x, 4, picture);

    if (menu_is_starting_game()) {
        start_join = "New Game";
    } else {
        start_join = "Join Game";
    }
    if (menu_is_ipx_configuration()) {
        protocol = "IPX";
    } else {
        protocol = "TCP/IP";
    }
    menu_print(base_x, 32, string_format_temporary("%s - %s", start_join, protocol));
    base_x += 8;

    menu_print(base_x, 52, "Address:");
    if (menu_is_ipx_configuration()) {
        menu_print(base_x + 9 * 8, 52, my_ipx_address);
    } else {
        menu_print(base_x + 9 * 8, 52, my_tcp_ip_address);
    }

    menu_print(base_x, lan_configuration_cursor_table[0], "Port");
    menu_text_box_draw(base_x + 8 * 8, lan_configuration_cursor_table[0] - 8, 6, 1);
    menu_print(base_x + 9 * 8, lan_configuration_cursor_table[0], lan_configuration_port_name);

    if (menu_is_joining_game()) {
        menu_print(base_x, lan_configuration_cursor_table[1], "Search for local games...");
        menu_print(base_x, 108, "Join game at:");
        menu_text_box_draw(base_x + 8, lan_configuration_cursor_table[2] - 8, 22, 1);
        menu_print(base_x + 16, lan_configuration_cursor_table[2], lan_configuration_join_name);
    } else {
        menu_text_box_draw(base_x, lan_configuration_cursor_table[1] - 8, 2, 1);
        menu_print(base_x + 8, lan_configuration_cursor_table[1], "OK");
    }

    menu_lan_configuration_cursor_draw(base_x);

    if (*menu_return_reason) {
        menu_white_print(base_x, 148, menu_return_reason);
    }
}

static void menu_lan_configuration_enter(void) {
    assert_true(lan_configuration_cursor > 0);
    assert_true(lan_configuration_cursor < LAN_CONFIGURATION_COMMANDS_COUNT);
    menu_enter_sound = true;

    menu_network_subsystem_configure();

    if (lan_configuration_cursor == 1) {
        if (menu_is_starting_game()) {
            menu_game_options_command();
            return;
        }
        menu_search_command();
        return;
    }

    if (lan_configuration_cursor == 2) {
        menu_return_state = menu_state;
        menu_return_on_error = true;
        key_destination = KEY_DESTINATION_GAME;
        menu_state = MENU_STATE_NONE;
        command_buffer_text_add(
            string_format_temporary("connect \"%s\"\n", lan_configuration_join_name)
        );
    }
}

static void menu_lan_text_edit(int32_t key, bool backspace) {
    assert_true(lan_configuration_cursor >= 0);
    assert_true(lan_configuration_cursor < LAN_CONFIGURATION_COMMANDS_COUNT);
    if (backspace) {
        if (lan_configuration_cursor == 0) {
            menu_text_backspace(lan_configuration_port_name);
        }

        if (lan_configuration_cursor == 2) {
            menu_text_backspace(lan_configuration_join_name);
        }
        return;
    }

    if (lan_configuration_cursor == 2) {
        menu_text_append(lan_configuration_join_name, 21, key);
    }

    if (key < '0' || key > '9') {
        return;
    }
    if (lan_configuration_cursor == 0) {
        menu_text_append(lan_configuration_port_name, 5, key);
    }
}

void menu_lan_configuration_key(int32_t key) {
    assert_true(menu_state == MENU_STATE_LAN_CONFIGURATION);
    assert_true(key_destination == KEY_DESTINATION_MENU);

    switch (key) {
        case KEY_ESCAPE:
            menu_network_command();
            break;

        case KEY_UP_ARROW:
            menu_cursor_move(&lan_configuration_cursor, LAN_CONFIGURATION_COMMANDS_COUNT, -1);
            break;

        case KEY_DOWN_ARROW:
            menu_cursor_move(&lan_configuration_cursor, LAN_CONFIGURATION_COMMANDS_COUNT, 1);
            break;

        case KEY_ENTER:
            if (lan_configuration_cursor == 0) {
                break;
            }

            menu_lan_configuration_enter();
            break;

        case KEY_BACKSPACE:
            menu_lan_text_edit(key, true);
            break;

        default:
            if (key < 32 || key > 127) {
                break;
            }

            menu_lan_text_edit(key, false);
    }

    if (menu_is_starting_game() && lan_configuration_cursor == 2) {
        if (key == KEY_UP_ARROW) {
            lan_configuration_cursor = 1;
        } else {
            lan_configuration_cursor = 0;
        }
    }

    int32_t length = string_to_integer(lan_configuration_port_name);
    if (length <= 65535) {
        lan_configuration_port = length;
    }
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(
        lan_configuration_port_name,
        sizeof(lan_configuration_port_name),
        "%u",
        static_cast<uint32_t>(lan_configuration_port)
    );
}

//=============================================================================
/* GAME OPTIONS MENU */

typedef struct {
    const char *name;
    const char *description;
} level_t;

static level_t levels[] = {
    {"start", "Entrance"}, // 0

    {"e1m1", "Slipgate Complex"}, // 1
    {"e1m2", "Castle of the Damned"},
    {"e1m3", "The Necropolis"},
    {"e1m4", "The Grisly Grotto"},
    {"e1m5", "Gloom Keep"},
    {"e1m6", "The Door To Chthon"},
    {"e1m7", "The House of Chthon"},
    {"e1m8", "Ziggurat Vertigo"},

    {"e2m1", "The Installation"}, // 9
    {"e2m2", "Ogre Citadel"},
    {"e2m3", "Crypt of Decay"},
    {"e2m4", "The Ebon Fortress"},
    {"e2m5", "The Wizard's Manse"},
    {"e2m6", "The Dismal Oubliette"},
    {"e2m7", "Underearth"},

    {"e3m1", "Termination Central"}, // 16
    {"e3m2", "The Vaults of Zin"},
    {"e3m3", "The Tomb of Terror"},
    {"e3m4", "Satan's Dark Delight"},
    {"e3m5", "Wind Tunnels"},
    {"e3m6", "Chambers of Torment"},
    {"e3m7", "The Haunted Halls"},

    {"e4m1", "The Sewage System"}, // 23
    {"e4m2", "The Tower of Despair"},
    {"e4m3", "The Elder God Shrine"},
    {"e4m4", "The Palace of Hate"},
    {"e4m5", "Hell's Atrium"},
    {"e4m6", "The Pain Maze"},
    {"e4m7", "Azure Agony"},
    {"e4m8", "The Nameless City"},

    {"end", "Shub-Niggurath's Pit"}, // 31

    {"dm1", "Place of Two Deaths"}, // 32
    {"dm2", "Claustrophobopolis"},
    {"dm3", "The Abandoned Base"},
    {"dm4", "The Bad Place"},
    {"dm5", "The Cistern"},
    {"dm6", "The Dark Zone"}
};

//MED 01/06/97 added hipnotic levels
static level_t hipnotic_levels[] = {
    {"start", "Command HQ"}, // 0

    {"hip1m1", "The Pumping Station"}, // 1
    {"hip1m2", "Storage Facility"},
    {"hip1m3", "The Lost Mine"},
    {"hip1m4", "Research Facility"},
    {"hip1m5", "Military Complex"},

    {"hip2m1", "Ancient Realms"}, // 6
    {"hip2m2", "The Black Cathedral"},
    {"hip2m3", "The Catacombs"},
    {"hip2m4", "The Crypt"},
    {"hip2m5", "Mortum's Keep"},
    {"hip2m6", "The Gremlin's Domain"},

    {"hip3m1", "Tur Torment"}, // 12
    {"hip3m2", "Pandemonium"},
    {"hip3m3", "Limbo"},
    {"hip3m4", "The Gauntlet"},

    {"hipend", "Armagon's Lair"}, // 16

    {"hipdm1", "The Edge of Oblivion"} // 17
};

//PGM 01/07/97 added rogue levels
//PGM 03/02/97 added dmatch level
static level_t rogue_levels[] = {
    {"start", "Split Decision"},
    {"r1m1", "Deviant's Domain"},
    {"r1m2", "Dread Portal"},
    {"r1m3", "Judgement Call"},
    {"r1m4", "Cave of Death"},
    {"r1m5", "Towers of Wrath"},
    {"r1m6", "Temple of Pain"},
    {"r1m7", "Tomb of the Overlord"},
    {"r2m1", "Tempus Fugit"},
    {"r2m2", "Elemental Fury I"},
    {"r2m3", "Elemental Fury II"},
    {"r2m4", "Curse of Osiris"},
    {"r2m5", "Wizard's Keep"},
    {"r2m6", "Blood Sacrifice"},
    {"r2m7", "Last Bastion"},
    {"r2m8", "Source of Evil"},
    {"ctf1", "Division of Change"}
};

typedef struct {
    const char *description;
    int32_t first_level;
    int32_t levels;
} episode_t;

static episode_t episodes[] = {
    {"Welcome to Quake", 0, 1},
    {"Doomed Dimension", 1, 8},
    {"Realm of Black Magic", 9, 7},
    {"Netherworld", 16, 7},
    {"The Elder World", 23, 8},
    {"Final Level", 31, 1},
    {"Deathmatch Arena", 32, 6}
};

//MED 01/06/97  added hipnotic episodes
static episode_t hipnotic_episodes[] = {
    {"Scourge of Armagon", 0, 1},
    {"Fortress of the Dead", 1, 5},
    {"Dominion of Darkness", 6, 6},
    {"The Rift", 12, 4},
    {"Final Level", 16, 1},
    {"Deathmatch Arena", 17, 1}
};

//PGM 01/07/97 added rogue episodes
//PGM 03/02/97 added dmatch episode
static episode_t rogue_episodes[] = {
    {"Introduction", 0, 1},
    {"Hell's Fortress", 1, 7},
    {"Corridors of Time", 8, 8},
    {"Deathmatch Arena", 16, 1}
};

static int32_t start_episode;
static int32_t start_level;
static int32_t players_max;
static bool menu_server_info_message = false;
static double menu_server_info_message_time;

void menu_game_options_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_GAME_OPTIONS;
    menu_enter_sound = true;
    if (players_max == 0) {
        players_max = server_static.clients_max;
    }
    if (players_max < 2) {
        players_max = server_static.clients_max_limit;
    }
}

static int32_t game_options_cursor_table[] = {40, 56, 64, 72, 80, 88, 96, 112, 120};
constexpr int32_t GAME_OPTIONS_COUNT = 9;
static int32_t game_options_cursor;

[[nodiscard]] static const episode_t *menu_episode_current(void) {
    assert_true(start_episode >= 0);
    if (hipnotic) {
        assert_true(start_episode < array_count(hipnotic_episodes));
        return &hipnotic_episodes[start_episode];
    }
    if (rogue) {
        assert_true(start_episode < array_count(rogue_episodes));
        return &rogue_episodes[start_episode];
    }
    assert_true(start_episode < array_count(episodes));
    return &episodes[start_episode];
}

[[nodiscard]] static const level_t *menu_level_current(void) {
    const episode_t *episode = menu_episode_current();
    int32_t index = episode->first_level + start_level;
    assert_true(index >= 0);
    if (hipnotic) {
        assert_true(index < array_count(hipnotic_levels));
        return &hipnotic_levels[index];
    }
    if (rogue) {
        assert_true(index < array_count(rogue_levels));
        return &rogue_levels[index];
    }
    assert_true(index < array_count(levels));
    return &levels[index];
}

[[nodiscard]] static const char *menu_team_play_text(void) {
    assert_true(menu_state == MENU_STATE_GAME_OPTIONS);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    if (rogue) {
        switch (static_cast<int32_t>(team_play.value)) {
            case 1:
                return "No Friendly Fire";
            case 2:
                return "Friendly Fire";
            case 3:
                return "Tag";
            case 4:
                return "Capture the Flag";
            case 5:
                return "One Flag CTF";
            case 6:
                return "Three Team CTF";
            default:
                return "Off";
        }
    }
    switch (static_cast<int32_t>(team_play.value)) {
        case 1:
            return "No Friendly Fire";
        case 2:
            return "Friendly Fire";
        default:
            return "Off";
    }
}

static void menu_game_options_settings_draw(void) {
    assert_true(menu_state == MENU_STATE_GAME_OPTIONS);
    assert_true(players_max >= 0);
    menu_text_box_draw(152, 32, 10, 1);
    menu_print(160, 40, "begin game");

    menu_print(0, 56, "      Max players");
    menu_print(160, 56, string_format_temporary("%i", players_max));

    menu_print(0, 64, "        Game Type");
    if (static_cast<bool>(cooperative.value)) {
        menu_print(160, 64, "Cooperative");
    } else {
        menu_print(160, 64, "Deathmatch");
    }

    menu_print(0, 72, "        Teamplay");
    menu_print(160, 72, menu_team_play_text());

    menu_print(0, 80, "            Skill");
    if (skill.integer == 0) {
        menu_print(160, 80, "Easy difficulty");
    } else if (skill.integer == 1) {
        menu_print(160, 80, "Normal difficulty");
    } else if (skill.integer == 2) {
        menu_print(160, 80, "Hard difficulty");
    } else {
        menu_print(160, 80, "Nightmare difficulty");
    }

    menu_print(0, 88, "       Frag Limit");
    if (frag_limit.integer == 0) {
        menu_print(160, 88, "none");
    } else {
        menu_print(
            160, 88, string_format_temporary("%i frags", static_cast<int32_t>(frag_limit.value))
        );
    }

    menu_print(0, 96, "       Time Limit");
    if (time_limit.integer == 0) {
        menu_print(160, 96, "none");
    } else {
        menu_print(
            160, 96, string_format_temporary("%i minutes", static_cast<int32_t>(time_limit.value))
        );
    }
}

static void menu_server_info_message_draw(void) {
    assert_true(menu_server_info_message);
    assert_true(menu_state == MENU_STATE_GAME_OPTIONS);
    if ((real_time - menu_server_info_message_time) < 5.0) {
        int32_t x = (320 - 26 * 8) / 2;
        menu_text_box_draw(x, 138, 24, 4);
        x += 8;
        menu_print(x, 146, "  More than 4 players   ");
        menu_print(x, 154, " requires using command ");
        menu_print(x, 162, "line parameters; please ");
        menu_print(x, 170, "   see techinfo.txt.    ");
    } else {
        menu_server_info_message = false;
    }
}

void menu_game_options_draw(void) {
    menu_transparent_picture_draw(16, 4, draw_picture_cache("gfx/qplaque.lmp"));
    quake_picture_t *picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);

    menu_game_options_settings_draw();

    menu_print(0, 112, "         Episode");
    menu_print(160, 112, menu_episode_current()->description);

    menu_print(0, 120, "           Level");
    const level_t *level = menu_level_current();
    menu_print(160, 120, level->description);
    menu_print(160, 128, level->name);

    // line cursor
    assert_true(game_options_cursor >= 0);
    assert_true(game_options_cursor < array_count(game_options_cursor_table));
    menu_character_draw(
        144,
        game_options_cursor_table[game_options_cursor],
        12 + (static_cast<int32_t>(real_time * 4) & 1)
    );

    if (menu_server_info_message) {
        menu_server_info_message_draw();
    }
}

// Steps a numeric console variable by delta and wraps it between zero and maximum.
static void menu_console_variable_cycle(
    const char *variable_name, const console_variable_t *variable, float delta, float maximum
) {
    assert_true(variable_name != nullptr);
    assert_true(variable != nullptr);
    console_variable_value_set(variable_name, variable->value + delta);
    if (variable->value > maximum) {
        console_variable_value_set(variable_name, 0);
    } else if (variable->value < 0) {
        console_variable_value_set(variable_name, maximum);
    }
}

[[nodiscard]] static int32_t menu_episode_count(void) {
    assert_true(menu_state == MENU_STATE_GAME_OPTIONS);
    assert_true(start_episode >= 0);
    //MED 01/06/97 added hipnotic count
    if (hipnotic) {
        return 6;
    }
    //PGM 01/07/97 added rogue count
    //PGM 03/02/97 added 1 for dmatch episode
    if (rogue) {
        return 4;
    }
    if (static_cast<bool>(registered.value)) {
        return 7;
    }
    return 2;
}

static void menu_players_max_change(int32_t direction) {
    assert_true(direction == -1 || direction == 1);
    assert_true(server_static.clients_max_limit > 0);
    players_max += direction;
    if (players_max > server_static.clients_max_limit) {
        players_max = server_static.clients_max_limit;
        menu_server_info_message = true;
        menu_server_info_message_time = real_time;
    }
    if (players_max < 2) {
        players_max = 2;
    }
}

static void menu_episode_change(int32_t direction) {
    assert_true(direction == -1 || direction == 1);
    start_episode += direction;
    int32_t count = menu_episode_count();
    if (start_episode < 0) {
        start_episode = count - 1;
    }

    if (start_episode >= count) {
        start_episode = 0;
    }

    start_level = 0;
}

static void menu_level_change(int32_t direction) {
    assert_true(direction == -1 || direction == 1);
    start_level += direction;
    int32_t count = menu_episode_current()->levels;
    if (start_level < 0) {
        start_level = count - 1;
    }

    if (start_level >= count) {
        start_level = 0;
    }
}

static void menu_network_start_change(int32_t direction) {
    assert_true(direction == -1 || direction == 1);
    assert_true(game_options_cursor >= 0 && game_options_cursor < GAME_OPTIONS_COUNT);
    switch (game_options_cursor) {
        case 1:
            menu_players_max_change(direction);
            break;

        case 2:
            console_variable_value_set("coop", static_cast<bool>(cooperative.value) ? 0 : 1);
            break;

        case 3:
            menu_console_variable_cycle(
                "teamplay", &team_play, static_cast<float>(direction), rogue ? 6.0F : 2.0F
            );
            break;

        case 4:
            menu_console_variable_cycle("skill", &skill, static_cast<float>(direction), 3.0F);
            break;

        case 5:
            menu_console_variable_cycle(
                "fraglimit", &frag_limit, static_cast<float>(direction * 10), 100.0F
            );
            break;

        case 6:
            menu_console_variable_cycle(
                "timelimit", &time_limit, static_cast<float>(direction * 5), 60.0F
            );
            break;

        case 7:
            menu_episode_change(direction);
            break;

        case 8:
            menu_level_change(direction);
            break;
        default:
            break;
    }
}

// Starts the game chosen in the game options menu.
static void menu_game_options_begin(void) {
    assert_true(game_options_cursor == 0);
    assert_true(players_max > 0);
    if (server.active) {
        command_buffer_text_add("disconnect\n");
    }
    command_buffer_text_add("listen 0\n"); // so default_network_host_port will be re-examined
    command_buffer_text_add(string_format_temporary("maxplayers %u\n", players_max));
    screen_loading_plaque_begin();

    command_buffer_text_add(string_format_temporary("map %s\n", menu_level_current()->name));
}

void menu_game_options_key(int32_t key) {
    switch (key) {
        case KEY_ESCAPE:
            menu_network_command();
            break;

        case KEY_UP_ARROW:
            menu_cursor_move(&game_options_cursor, GAME_OPTIONS_COUNT, -1);
            break;

        case KEY_DOWN_ARROW:
            menu_cursor_move(&game_options_cursor, GAME_OPTIONS_COUNT, 1);
            break;

        case KEY_LEFT_ARROW:
            if (game_options_cursor == 0) {
                break;
            }
            sound_local_play("misc/menu3.wav");
            menu_network_start_change(-1);
            break;

        case KEY_RIGHT_ARROW:
            if (game_options_cursor == 0) {
                break;
            }
            sound_local_play("misc/menu3.wav");
            menu_network_start_change(1);
            break;

        case KEY_ENTER:
            sound_local_play("misc/menu2.wav");
            if (game_options_cursor == 0) {
                menu_game_options_begin();
                return;
            }

            menu_network_start_change(1);
            break;
        default:
            break;
    }
}

//=============================================================================
/* SEARCH MENU */

static bool search_complete = false;
static double search_complete_time;

void menu_search_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_SEARCH;
    menu_enter_sound = false;
    slist_silent = true;
    slist_local = false;
    search_complete = false;
    network_slist_command();
}

void menu_search_draw(void) {
    assert_true(menu_state == MENU_STATE_SEARCH);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    quake_picture_t *picture;
    int32_t x;

    picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    x = (320 / 2) - ((12 * 8) / 2) + 4;
    menu_text_box_draw(x - 8, 32, 12, 1);
    menu_print(x, 40, "Searching...");

    if (slist_in_progress) {
        network_poll();
        return;
    }

    if (!search_complete) {
        search_complete = true;
        search_complete_time = real_time;
    }

    if (host_cache_count) {
        menu_server_list_command();
        return;
    }

    menu_white_print((320 / 2) - ((22 * 8) / 2), 64, "No Quake servers found");
    if ((real_time - search_complete_time) < 3.0) {
        return;
    }

    menu_lan_configuration_command();
}

void menu_search_key(int32_t /* key */) {
    assert_true(menu_state == MENU_STATE_SEARCH);
    assert_true(key_destination == KEY_DESTINATION_MENU);
}

//=============================================================================
/* SLIST MENU */

static int32_t slist_cursor;
static bool slist_sorted;

void menu_server_list_command(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    key_destination = KEY_DESTINATION_MENU;
    menu_state = MENU_STATE_SLIST;
    menu_enter_sound = true;
    slist_cursor = 0;
    menu_return_on_error = false;
    menu_return_reason[0] = 0;
    slist_sorted = false;
}

void menu_server_list_draw(void) {
    assert_true(menu_state == MENU_STATE_SLIST);
    assert_true(key_destination == KEY_DESTINATION_MENU);
    int32_t count;
    char string[64];
    quake_picture_t *picture;

    if (!slist_sorted) {
        if (host_cache_count > 1) {
            int32_t i;
            int32_t j;
            host_cache_entry_t temporary;
            for (i = 0; i < loop_bound_check(host_cache_count, HOST_CACHE_SIZE); i++) {
                for (j = i + 1; j < loop_bound_check(host_cache_count, HOST_CACHE_SIZE); j++) {
                    if (strcmp(host_cache[j].name, host_cache[i].name) < 0) {
                        memory_copy(&temporary, &host_cache[j], sizeof(host_cache_entry_t));
                        memory_copy(&host_cache[j], &host_cache[i], sizeof(host_cache_entry_t));
                        memory_copy(&host_cache[i], &temporary, sizeof(host_cache_entry_t));
                    }
                }
            }
        }
        slist_sorted = true;
    }

    picture = draw_picture_cache("gfx/p_multi.lmp");
    menu_picture_draw((320 - picture->width) / 2, 4, picture);
    for (count = 0; count < loop_bound_check(host_cache_count, HOST_CACHE_SIZE); count++) {
        if (host_cache[count].users_max) {
            // the text is cut to the buffer size; the length is not needed
            (void)snprintf(
                string,
                sizeof(string),
                "%-15.15s %-15.15s %2u/%2u\n",
                host_cache[count].name,
                host_cache[count].map,
                static_cast<uint32_t>(host_cache[count].users),
                static_cast<uint32_t>(host_cache[count].users_max)
            );
        } else {
            // the text is cut to the buffer size; the length is not needed
            (void)snprintf(
                string,
                sizeof(string),
                "%-15.15s %-15.15s\n",
                host_cache[count].name,
                host_cache[count].map
            );
        }
        menu_print(16, 32 + 8 * count, string);
    }
    menu_character_draw(0, 32 + slist_cursor * 8, 12 + (static_cast<int32_t>(real_time * 4) & 1));

    if (*menu_return_reason) {
        menu_white_print(16, 148, menu_return_reason);
    }
}

void menu_server_list_key(int32_t k) {
    switch (k) {
        case KEY_ESCAPE:
            menu_lan_configuration_command();
            break;

        case KEY_SPACE:
            menu_search_command();
            break;

        case KEY_UP_ARROW:
        case KEY_LEFT_ARROW:
            sound_local_play("misc/menu1.wav");
            slist_cursor--;
            if (slist_cursor < 0) {
                slist_cursor = host_cache_count - 1;
            }
            break;

        case KEY_DOWN_ARROW:
        case KEY_RIGHT_ARROW:
            sound_local_play("misc/menu1.wav");
            slist_cursor++;
            if (slist_cursor >= host_cache_count) {
                slist_cursor = 0;
            }
            break;

        case KEY_ENTER:
            sound_local_play("misc/menu2.wav");
            menu_return_state = menu_state;
            menu_return_on_error = true;
            slist_sorted = false;
            key_destination = KEY_DESTINATION_GAME;
            menu_state = MENU_STATE_NONE;
            assert_true(slist_cursor >= 0);
            assert_true(slist_cursor < array_count(host_cache));
            command_buffer_text_add(
                string_format_temporary("connect \"%s\"\n", host_cache[slist_cursor].name_compact)
            );
            break;

        default:
            break;
    }
}

//=============================================================================
/* Menu Subsystem */

void menu_initialize(void) {
    assert_true(menu_state == MENU_STATE_NONE);
    assert_true(key_destination != KEY_DESTINATION_MENU);
    command_add("togglemenu", COMMAND_MENU_TOGGLE_COMMAND);

    command_add("menu_main", COMMAND_MENU_MAIN_COMMAND);
    command_add("menu_singleplayer", COMMAND_MENU_SINGLE_PLAYER_COMMAND);
    command_add("menu_load", COMMAND_MENU_LOAD_COMMAND);
    command_add("menu_save", COMMAND_MENU_SAVE_COMMAND);
    command_add("menu_multiplayer", COMMAND_MENU_MULTI_PLAYER_COMMAND);
    command_add("menu_setup", COMMAND_MENU_SETUP_COMMAND);
    command_add("menu_options", COMMAND_MENU_OPTIONS_COMMAND);
    command_add("menu_keys", COMMAND_MENU_KEYS_COMMAND);
    command_add("menu_video", COMMAND_MENU_VIDEO_COMMAND);
    command_add("help", COMMAND_MENU_HELP_COMMAND);
    command_add("menu_quit", COMMAND_MENU_QUIT_COMMAND);
}

// Draws the menu screen of the current state, except the quit box: that
// one draws the previous screen first, through here, so it is not in the switch.
static void menu_state_draw_local(void) {
    assert_true(menu_state < MENU_STATE_SERIAL_CONFIGURATION);
    assert_true(menu_state != MENU_STATE_QUIT);
    switch (menu_state) {
        case MENU_STATE_NONE:
            break;

        case MENU_STATE_MAIN:
            menu_main_draw();
            break;

        case MENU_STATE_SINGLE_PLAYER:
            menu_single_player_draw();
            break;

        case MENU_STATE_LOAD:
            menu_load_draw();
            break;

        case MENU_STATE_SAVE:
            menu_save_draw();
            break;

        case MENU_STATE_MULTIPLAYER:
            menu_multi_player_draw();
            break;

        case MENU_STATE_SETUP:
            menu_setup_draw();
            break;

        case MENU_STATE_NETWORK:
            menu_network_draw();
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
        default:
            break;
    }
}

static void menu_state_draw_network(void) {
    assert_true(menu_state >= MENU_STATE_SERIAL_CONFIGURATION);
    assert_true(menu_state <= MENU_STATE_SLIST);
    switch (menu_state) {
        case MENU_STATE_SERIAL_CONFIGURATION:
            menu_serial_configuration_draw();
            break;

        case MENU_STATE_MODEM_CONFIGURATION:
            menu_modem_configuration_draw();
            break;

        case MENU_STATE_LAN_CONFIGURATION:
            menu_lan_configuration_draw();
            break;

        case MENU_STATE_GAME_OPTIONS:
            menu_game_options_draw();
            break;

        case MENU_STATE_SEARCH:
            menu_search_draw();
            break;

        case MENU_STATE_SLIST:
            menu_server_list_draw();
            break;
        default:
            break;
    }
}

static void menu_state_draw(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(menu_state != MENU_STATE_QUIT);
    if (menu_state < MENU_STATE_SERIAL_CONFIGURATION) {
        menu_state_draw_local();
    } else {
        menu_state_draw_network();
    }
}

static void menu_tail_draw(void) {
    assert_true(key_destination == KEY_DESTINATION_MENU);
    assert_true(menu_state != MENU_STATE_NONE);
    if (menu_enter_sound) {
        sound_local_play("misc/menu2.wav");
        menu_enter_sound = false;
    }

    sound_extra_update();
}

void menu_draw(void) {
    assert_true(menu_state <= MENU_STATE_SLIST);
    assert_true(key_destination <= KEY_DESTINATION_MENU);
    if (menu_state == MENU_STATE_NONE || key_destination != KEY_DESTINATION_MENU) {
        return;
    }

    if (!menu_recursive_draw) {
        screen_copy_everything = 1;

        if (static_cast<bool>(screen_console_current)) {
            draw_console_background(static_cast<int32_t>(video.height));
            sound_extra_update();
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

static void menu_key_down_local(int32_t key) {
    assert_true(key >= 0);
    assert_true(menu_state < MENU_STATE_SERIAL_CONFIGURATION);
    switch (menu_state) {
        case MENU_STATE_NONE:
            return;

        case MENU_STATE_MAIN:
            menu_main_key(key);
            return;

        case MENU_STATE_SINGLE_PLAYER:
            menu_single_player_key(key);
            return;

        case MENU_STATE_LOAD:
            menu_load_key(key);
            return;

        case MENU_STATE_SAVE:
            menu_save_key(key);
            return;

        case MENU_STATE_MULTIPLAYER:
            menu_multi_player_key(key);
            return;

        case MENU_STATE_SETUP:
            menu_setup_key(key);
            return;

        case MENU_STATE_NETWORK:
            menu_network_key(key);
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

static void menu_key_down_network(int32_t key) {
    assert_true(key >= 0);
    assert_true(menu_state >= MENU_STATE_SERIAL_CONFIGURATION);
    switch (menu_state) {
        case MENU_STATE_SERIAL_CONFIGURATION:
            menu_serial_configuration_key(key);
            return;

        case MENU_STATE_MODEM_CONFIGURATION:
            menu_modem_configuration_key(key);
            return;

        case MENU_STATE_LAN_CONFIGURATION:
            menu_lan_configuration_key(key);
            return;

        case MENU_STATE_GAME_OPTIONS:
            menu_game_options_key(key);
            return;

        case MENU_STATE_SEARCH:
            menu_search_key(key);
            break;

        case MENU_STATE_SLIST:
            menu_server_list_key(key);
            return;
        default:
            break;
    }
}

void menu_key_down(int32_t key) {
    assert_true(key >= 0);
    assert_true(menu_state <= MENU_STATE_SLIST);
    if (menu_state < MENU_STATE_SERIAL_CONFIGURATION) {
        menu_key_down_local(key);
    } else {
        menu_key_down_network(key);
    }
}

void menu_network_subsystem_configure(void) {
    assert_true(menu_network_cursor >= 0);
    assert_true(menu_network_cursor < menu_network_items);
    // enable/disable net systems to match desired config

    command_buffer_text_add("stopdemo\n");
    if (menu_is_serial_configuration() || menu_is_direct_configuration()) {
        command_buffer_text_add("com1 enable\n");
    }

    if (menu_is_ipx_configuration() || menu_is_tcp_ip_configuration()) {
        network_host_port = lan_configuration_port;
    }
}
