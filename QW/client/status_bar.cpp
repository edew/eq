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
// status_bar.cpp -- status bar code

#include "quake_definitions.h"
#include "loop_bound.h"

// the largest power of ten that fits a 32 bit integer
constexpr int32_t DECIMAL_POWER_MAX = 1000000000;
// a number is drawn as at most this many characters, sign included
constexpr int32_t STATUS_BAR_NUMBER_LENGTH_MAX = 16;

static int32_t status_bar_updates; // if >= vid.numpages, no update needed

constexpr int32_t STATISTIC_MINUS = 10; // num frame for '-' stats digit
static quake_picture_t *status_bar_numbers[2][11];
static quake_picture_t *status_bar_colon, *status_bar_slash;
static quake_picture_t *status_bar_inventory_bar;
static quake_picture_t *status_bar_background;
static quake_picture_t *status_bar_score_bar;

static quake_picture_t *status_bar_weapons[7][8]; // 0 is active, 1 is owned, 2-5 are flashes
static quake_picture_t *status_bar_ammo[4];
static quake_picture_t *status_bar_sigil[4];
static quake_picture_t *status_bar_armor[3];
static quake_picture_t *status_bar_items[32];

static quake_picture_t *status_bar_faces[7][2]; // 0 is gibbed, 1 is dead, 2-6 are alive
                                                // 0 is static, 1 is temporary animation
static quake_picture_t *status_bar_face_invisible;
static quake_picture_t *status_bar_face_quad;
static quake_picture_t *status_bar_face_invulnerable;
static quake_picture_t *status_bar_face_invisible_invulnerable;

static bool status_bar_show_scores;
static bool status_bar_show_team_scores;

int32_t status_bar_lines; // scan lines to draw

static void status_bar_deathmatch_overlay(int32_t start);
static void status_bar_team_overlay(void);
static void status_bar_mini_deathmatch_overlay(void);

static bool large_game = false;

/*
===============
status_bar_team_scores_show

Tab key down
===============
*/
void status_bar_team_scores_show(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(status_bar_lines >= 0);
    if (status_bar_show_team_scores) {
        return;
    }

    status_bar_show_team_scores = true;
    status_bar_updates = 0;
}

/*
===============
status_bar_team_scores_hide

Tab key up
===============
*/
void status_bar_team_scores_hide(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(status_bar_lines >= 0);
    status_bar_show_team_scores = false;
    status_bar_updates = 0;
}

/*
===============
status_bar_scores_show

Tab key down
===============
*/
void status_bar_scores_show(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(status_bar_lines >= 0);
    if (status_bar_show_scores) {
        return;
    }

    status_bar_show_scores = true;
    status_bar_updates = 0;
}

/*
===============
status_bar_scores_hide

Tab key up
===============
*/
void status_bar_scores_hide(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(status_bar_lines >= 0);
    status_bar_show_scores = false;
    status_bar_updates = 0;
}

/*
===============
status_bar_changed
===============
*/
void status_bar_changed(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(status_bar_lines >= 0);
    status_bar_updates = 0; // update next frame
}

static void status_bar_weapons_load(void) {
    assert_true(status_bar_updates == 0);
    assert_true(!status_bar_show_scores);
    status_bar_weapons[0][0] = draw_picture_from_wad("inv_shotgun");
    status_bar_weapons[0][1] = draw_picture_from_wad("inv_sshotgun");
    status_bar_weapons[0][2] = draw_picture_from_wad("inv_nailgun");
    status_bar_weapons[0][3] = draw_picture_from_wad("inv_snailgun");
    status_bar_weapons[0][4] = draw_picture_from_wad("inv_rlaunch");
    status_bar_weapons[0][5] = draw_picture_from_wad("inv_srlaunch");
    status_bar_weapons[0][6] = draw_picture_from_wad("inv_lightng");

    status_bar_weapons[1][0] = draw_picture_from_wad("inv2_shotgun");
    status_bar_weapons[1][1] = draw_picture_from_wad("inv2_sshotgun");
    status_bar_weapons[1][2] = draw_picture_from_wad("inv2_nailgun");
    status_bar_weapons[1][3] = draw_picture_from_wad("inv2_snailgun");
    status_bar_weapons[1][4] = draw_picture_from_wad("inv2_rlaunch");
    status_bar_weapons[1][5] = draw_picture_from_wad("inv2_srlaunch");
    status_bar_weapons[1][6] = draw_picture_from_wad("inv2_lightng");

    for (int32_t i = 0; i < 5; i++) {
        status_bar_weapons[2 + i][0] =
            draw_picture_from_wad(string_format_temporary("inva%i_shotgun", i + 1));
        status_bar_weapons[2 + i][1] =
            draw_picture_from_wad(string_format_temporary("inva%i_sshotgun", i + 1));
        status_bar_weapons[2 + i][2] =
            draw_picture_from_wad(string_format_temporary("inva%i_nailgun", i + 1));
        status_bar_weapons[2 + i][3] =
            draw_picture_from_wad(string_format_temporary("inva%i_snailgun", i + 1));
        status_bar_weapons[2 + i][4] =
            draw_picture_from_wad(string_format_temporary("inva%i_rlaunch", i + 1));
        status_bar_weapons[2 + i][5] =
            draw_picture_from_wad(string_format_temporary("inva%i_srlaunch", i + 1));
        status_bar_weapons[2 + i][6] =
            draw_picture_from_wad(string_format_temporary("inva%i_lightng", i + 1));
    }
}

static void status_bar_items_load(void) {
    assert_true(status_bar_updates == 0);
    assert_true(!status_bar_show_scores);
    status_bar_ammo[0] = draw_picture_from_wad("sb_shells");
    status_bar_ammo[1] = draw_picture_from_wad("sb_nails");
    status_bar_ammo[2] = draw_picture_from_wad("sb_rocket");
    status_bar_ammo[3] = draw_picture_from_wad("sb_cells");

    status_bar_armor[0] = draw_picture_from_wad("sb_armor1");
    status_bar_armor[1] = draw_picture_from_wad("sb_armor2");
    status_bar_armor[2] = draw_picture_from_wad("sb_armor3");

    status_bar_items[0] = draw_picture_from_wad("sb_key1");
    status_bar_items[1] = draw_picture_from_wad("sb_key2");
    status_bar_items[2] = draw_picture_from_wad("sb_invis");
    status_bar_items[3] = draw_picture_from_wad("sb_invuln");
    status_bar_items[4] = draw_picture_from_wad("sb_suit");
    status_bar_items[5] = draw_picture_from_wad("sb_quad");

    status_bar_sigil[0] = draw_picture_from_wad("sb_sigil1");
    status_bar_sigil[1] = draw_picture_from_wad("sb_sigil2");
    status_bar_sigil[2] = draw_picture_from_wad("sb_sigil3");
    status_bar_sigil[3] = draw_picture_from_wad("sb_sigil4");
}

static void status_bar_faces_load(void) {
    assert_true(status_bar_updates == 0);
    assert_true(!status_bar_show_scores);
    status_bar_faces[4][0] = draw_picture_from_wad("face1");
    status_bar_faces[4][1] = draw_picture_from_wad("face_p1");
    status_bar_faces[3][0] = draw_picture_from_wad("face2");
    status_bar_faces[3][1] = draw_picture_from_wad("face_p2");
    status_bar_faces[2][0] = draw_picture_from_wad("face3");
    status_bar_faces[2][1] = draw_picture_from_wad("face_p3");
    status_bar_faces[1][0] = draw_picture_from_wad("face4");
    status_bar_faces[1][1] = draw_picture_from_wad("face_p4");
    status_bar_faces[0][0] = draw_picture_from_wad("face5");
    status_bar_faces[0][1] = draw_picture_from_wad("face_p5");

    status_bar_face_invisible = draw_picture_from_wad("face_invis");
    status_bar_face_invulnerable = draw_picture_from_wad("face_invul2");
    status_bar_face_invisible_invulnerable = draw_picture_from_wad("face_inv2");
    status_bar_face_quad = draw_picture_from_wad("face_quad");
}

/*
===============
status_bar_initialize
===============
*/
void status_bar_initialize(void) {
    assert_true(status_bar_updates == 0);
    assert_true(!status_bar_show_scores && !status_bar_show_team_scores);
    for (int32_t i = 0; i < 10; i++) {
        status_bar_numbers[0][i] = draw_picture_from_wad(string_format_temporary("num_%i", i));
        status_bar_numbers[1][i] = draw_picture_from_wad(string_format_temporary("anum_%i", i));
    }

    status_bar_numbers[0][10] = draw_picture_from_wad("num_minus");
    status_bar_numbers[1][10] = draw_picture_from_wad("anum_minus");

    status_bar_colon = draw_picture_from_wad("num_colon");
    status_bar_slash = draw_picture_from_wad("num_slash");

    status_bar_weapons_load();
    status_bar_items_load();
    status_bar_faces_load();

    command_add("+showscores", COMMAND_STATUS_BAR_SCORES_SHOW);
    command_add("-showscores", COMMAND_STATUS_BAR_SCORES_HIDE);

    command_add("+showteamscores", COMMAND_STATUS_BAR_TEAM_SCORES_SHOW);
    command_add("-showteamscores", COMMAND_STATUS_BAR_TEAM_SCORES_HIDE);

    status_bar_background = draw_picture_from_wad("sbar");
    status_bar_inventory_bar = draw_picture_from_wad("ibar");
    status_bar_score_bar = draw_picture_from_wad("scorebar");
}

//=============================================================================

// drawing routines are reletive to the status bar location

/*
=============
status_bar_picture_draw
=============
*/
static void status_bar_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(static_cast<uint32_t>(STATUS_BAR_HEIGHT) <= video.height);
    draw_picture(
        x /* + ((vid.width - 320)>>1) */,
        static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
        picture
    );
}

/*
=============
status_bar_sub_picture_draw
=============
JACK: Draws a portion of the picture in the status bar.
*/

static void status_bar_sub_picture_draw(
    int32_t x,
    int32_t y,
    quake_picture_t *picture,
    int32_t source_x,
    int32_t source_y,
    int32_t width,
    int32_t height
) {
    assert_true(picture != nullptr);
    assert_true(width >= 0 && height >= 0);
    assert_true(static_cast<uint32_t>(STATUS_BAR_HEIGHT) <= video.height);
    draw_sub_picture(
        x,
        static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
        picture,
        source_x,
        source_y,
        width,
        height
    );
}

/*
=============
status_bar_transparent_picture_draw
=============
*/
static void status_bar_transparent_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(static_cast<uint32_t>(STATUS_BAR_HEIGHT) <= video.height);
    draw_picture_transparent(
        x /*+ ((vid.width - 320)>>1) */,
        static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
        picture
    );
}

/*
================
status_bar_character_draw

Draws one solid graphics character
================
*/
static void status_bar_character_draw(int32_t x, int32_t y, int32_t number) {
    assert_true(number >= 0 && number < 256);
    assert_true(static_cast<uint32_t>(STATUS_BAR_HEIGHT) <= video.height);
    draw_character(
        x /*+ ((vid.width - 320)>>1) */ + 4,
        static_cast<int32_t>(static_cast<uint32_t>(y) + video.height - STATUS_BAR_HEIGHT),
        number
    );
}

/*
================
status_bar_string_draw
================
*/
static void status_bar_string_draw(int32_t x, int32_t y, const char *string) {
    assert_true(string != nullptr);
    assert_true(static_cast<uint32_t>(STATUS_BAR_HEIGHT) <= video.height);
    draw_string(
        x /*+ ((vid.width - 320)>>1) */,
        static_cast<int32_t>(static_cast<uint32_t>(y) + video.height - STATUS_BAR_HEIGHT),
        string
    );
}

/*
=============
status_bar_integer_to_string
=============
*/
[[nodiscard]] static int32_t status_bar_integer_to_string(int32_t number, char *buffer) {
    assert_true(buffer != nullptr);
    assert_true(number != INT32_MIN);

    char *string = buffer;

    if (number < 0) {
        *string++ = '-';
        number = -number;
    }

    int32_t pow_10;
    for (pow_10 = 10; number >= pow_10 && pow_10 < DECIMAL_POWER_MAX; pow_10 *= 10) {
    }

    for (int32_t digit = 0; loop_iteration_check(digit == 0 || (pow_10 != 1), digit, 10); digit++) {
        pow_10 /= 10;
        int32_t digits = number / pow_10;
        *string++ = static_cast<char>('0' + digits);
        number -= digits * pow_10;
    }

    *string = 0;

    assert_true(string - buffer <= STATUS_BAR_NUMBER_LENGTH_MAX);
    return string - buffer;
}

/*
=============
status_bar_number_draw
=============
*/
static void
status_bar_number_draw(int32_t x, int32_t y, int32_t number, int32_t digits, int32_t color) {
    assert_true(digits > 0 && digits <= STATUS_BAR_NUMBER_LENGTH_MAX);
    assert_true(color == 0 || color == 1);
    char string[12];
    int32_t frame;

    int32_t length = status_bar_integer_to_string(number, string);
    char *pointer = string;
    if (length > digits) {
        pointer += (length - digits);
    }
    if (length < digits) {
        x += (digits - length) * 24;
    }

    for (int32_t iteration = 0;
         loop_iteration_check(*pointer, iteration, STATUS_BAR_NUMBER_LENGTH_MAX);
         iteration++) {
        if (*pointer == '-') {
            frame = STATISTIC_MINUS;
        } else {
            frame = *pointer - '0';
        }

        assert_true(frame >= 0 && frame <= STATISTIC_MINUS);
        status_bar_transparent_picture_draw(x, y, status_bar_numbers[color][frame]);
        x += 24;
        pointer++;
    }
}

//=============================================================================

//ZOID: this should be CLIENTS_MAX, not SCOREBOARD_MAX!!
//int		fragsort[SCOREBOARD_MAX];
static int32_t frag_sort[CLIENTS_MAX];
static int32_t scoreboard_lines;

typedef struct {
    char team[16 + 1];
    int32_t frags;
    int32_t players;
    int32_t plow, high, total;
} team_t;

static team_t teams[CLIENTS_MAX];
static int32_t team_sort[CLIENTS_MAX];
static int32_t scoreboard_teams;

/*
===============
status_bar_frags_sort
===============
*/
static void status_bar_frags_sort(bool include_spectators) {
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    assert_true(scoreboard_lines >= 0 && scoreboard_lines <= CLIENTS_MAX);

    // sort by frags
    scoreboard_lines = 0;
    int32_t i;
    for (i = 0; i < CLIENTS_MAX; i++) {
        if (client_state.players[i].name[0] &&
            (!client_state.players[i].spectator || include_spectators)) {
            frag_sort[scoreboard_lines] = i;
            scoreboard_lines++;
            if (client_state.players[i].spectator) {
                client_state.players[i].frags = -999;
            }
        }
    }

    for (i = 0; i < loop_bound_check(scoreboard_lines, CLIENTS_MAX); i++) {
        for (int32_t j = 0; j < loop_bound_check(scoreboard_lines - 1 - i, CLIENTS_MAX); j++) {
            if (client_state.players[frag_sort[j]].frags <
                client_state.players[frag_sort[j + 1]].frags) {
                int32_t k = frag_sort[j];
                frag_sort[j] = frag_sort[j + 1];
                frag_sort[j + 1] = k;
            }
        }
    }
}

// Adds one player's frags and ping to the team they are on, making the team
// when it is new.  Spectators and players without a team are skipped.
static void status_bar_team_player_add(player_info_t *player_info) {
    assert_true(player_info != nullptr);
    assert_true(scoreboard_teams >= 0 && scoreboard_teams <= CLIENTS_MAX);
    if (!player_info->name[0]) {
        return;
    }
    if (player_info->spectator) {
        return;
    }

    // find his team in the list
    char team_name[16 + 1];
    team_name[16] = 0;
    string_copy_count(team_name, info_value_get(player_info->user_info, "team"), 16);
    if (!team_name[0]) {
        return; // not on team
    }
    int32_t j;
    for (j = 0; j < loop_bound_check(scoreboard_teams, CLIENTS_MAX); j++) {
        if (!strcmp(teams[j].team, team_name)) {
            teams[j].frags += player_info->frags;
            teams[j].players++;
            break;
        }
    }
    if (j == scoreboard_teams) { // must add him
        j = scoreboard_teams++;
        string_copy(teams[j].team, team_name);
        teams[j].frags = player_info->frags;
        teams[j].players = 1;
    }
    if (teams[j].plow > player_info->ping) {
        teams[j].plow = player_info->ping;
    }
    if (teams[j].high < player_info->ping) {
        teams[j].high = player_info->ping;
    }
    teams[j].total += player_info->ping;
}

static void status_bar_teams_sort(void) {
    assert_true(scoreboard_teams >= 0 && scoreboard_teams <= CLIENTS_MAX);
    assert_true(memchr(client_state.server_info, 0, sizeof(client_state.server_info)) != nullptr);

    // request new ping times every two second
    scoreboard_teams = 0;

    const int32_t teamplay =
        string_integer_parse(info_value_get(client_state.server_info, "teamplay"));
    if (!teamplay) {
        return;
    }

    // sort the teams
    memory_set(teams, 0, sizeof(teams));
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        teams[i].plow = 999;
    }

    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        status_bar_team_player_add(&client_state.players[i]);
    }

    // sort
    for (int32_t i = 0; i < loop_bound_check(scoreboard_teams, CLIENTS_MAX); i++) {
        team_sort[i] = i;
    }

    // good 'ol bubble sort
    for (int32_t i = 0; i < loop_bound_check(scoreboard_teams - 1, CLIENTS_MAX); i++) {
        for (int32_t j = i + 1; j < loop_bound_check(scoreboard_teams, CLIENTS_MAX); j++) {
            if (teams[team_sort[i]].frags < teams[team_sort[j]].frags) {
                const int32_t k = team_sort[i];
                team_sort[i] = team_sort[j];
                team_sort[j] = k;
            }
        }
    }
}

// A shirt or pants color, forced into the palette's 14 ranges.
[[nodiscard]] static int32_t status_bar_color_clamp(int32_t color) {
    assert_true(color > -1000000 && color < 1000000);
    if (color < 0) {
        return 0;
    }
    return color > 13 ? 13 : color;
}

[[nodiscard]] static int32_t status_bar_color_for_map(int32_t mask) {
    assert_true(mask >= 0 && mask <= 13);
    mask *= 16;
    assert_true(mask >= 0 && mask <= 13 * 16);
    return mask + 8;
}

/*
===============
status_bar_solo_scoreboard
===============
*/
static void status_bar_solo_scoreboard(void) {
    assert_true(status_bar_score_bar != nullptr);
    assert_true(client_state.time >= 0.0);

    status_bar_picture_draw(0, 0, status_bar_score_bar);

    // time
    int32_t minutes = static_cast<int32_t>(client_state.time / 60);
    int32_t seconds = static_cast<int32_t>(client_state.time - 60 * minutes);
    int32_t tens = seconds / 10;
    int32_t units = seconds - 10 * tens;
    char string[80];
    string_format(string, "Time :%3i:%i%i", minutes, tens, units);
    status_bar_string_draw(184, 4, string);
}

//=============================================================================

/*
===============
status_bar_inventory_draw
===============
*/
// Weapon icons of the inventory, flashing for a second after pickup.
static void status_bar_inventory_weapons_draw(bool heads_up, bool hud_swap) {
    assert_true(status_bar_inventory_bar != nullptr);
    assert_true(video.width > 0);
    for (int32_t i = 0; i < 7; i++) {
        if (client_state.stats[STAT_ITEMS] & (ITEM_SHOTGUN << i)) {
            const float time = client_state.item_get_time[i];
            int32_t flash_on =
                static_cast<int32_t>((client_state.time - static_cast<double>(time)) * 10);
            if (flash_on < 0) {
                flash_on = 0;
            }
            if (flash_on >= 10) {
                if (client_state.stats[STATISTIC_ACTIVE_WEAPON] == (ITEM_SHOTGUN << i)) {
                    flash_on = 1;
                } else {
                    flash_on = 0;
                }
            } else {
                flash_on = (flash_on % 5) + 2;
            }
            assert_true(flash_on >= 0 && flash_on < 7);

            if (heads_up) {
                if (i || video.height > 200) {
                    status_bar_sub_picture_draw(
                        (hud_swap) ? 0 : (static_cast<int32_t>(video.width - 24)),
                        -68 - (7 - i) * 16,
                        status_bar_weapons[flash_on][i],
                        0,
                        0,
                        24,
                        16
                    );
                }

            } else {
                status_bar_picture_draw(i * 24, -16, status_bar_weapons[flash_on][i]);
            }
            //			status_bar_sub_picture_draw (0,0,20,20,i*24, -16, status_bar_weapons[flashon][i]);

            if (flash_on > 1) {
                status_bar_updates = 0; // force update to remove flash
            }
        }
    }
}

// The four ammo counts of the inventory.
static void status_bar_inventory_ammo_draw(bool heads_up, bool hud_swap) {
    assert_true(status_bar_inventory_bar != nullptr);
    assert_true(video.width > 0);
    char number[6];
    for (int32_t i = 0; i < 4; i++) {
        string_format(number, "%3i", client_state.stats[STATISTIC_SHELLS + i]);
        if (heads_up) {
            //			status_bar_sub_picture_draw(3, -24, status_bar_inventory_bar, 3, 0, 42,11);
            status_bar_sub_picture_draw(
                (hud_swap) ? 0 : (static_cast<int32_t>(video.width - 42)),
                -24 - (4 - i) * 11,
                status_bar_inventory_bar,
                3 + (i * 48),
                0,
                42,
                11
            );
            if (number[0] != ' ') {
                status_bar_character_draw(
                    (hud_swap) ? 3 : (static_cast<int32_t>(video.width - 39)),
                    -24 - (4 - i) * 11,
                    18 + number[0] - '0'
                );
            }
            if (number[1] != ' ') {
                status_bar_character_draw(
                    (hud_swap) ? 11 : (static_cast<int32_t>(video.width - 31)),
                    -24 - (4 - i) * 11,
                    18 + number[1] - '0'
                );
            }
            if (number[2] != ' ') {
                status_bar_character_draw(
                    (hud_swap) ? 19 : (static_cast<int32_t>(video.width - 23)),
                    -24 - (4 - i) * 11,
                    18 + number[2] - '0'
                );
            }
        } else {
            if (number[0] != ' ') {
                status_bar_character_draw((6 * i + 1) * 8 - 2, -24, 18 + number[0] - '0');
            }
            if (number[1] != ' ') {
                status_bar_character_draw((6 * i + 2) * 8 - 2, -24, 18 + number[1] - '0');
            }
            if (number[2] != ' ') {
                status_bar_character_draw((6 * i + 3) * 8 - 2, -24, 18 + number[2] - '0');
            }
        }
    }
}

// Draws the picture of one item, if it is owned.  A recently picked up item
// forces a status bar update for two seconds.
static void status_bar_inventory_item_draw(int32_t item_bit, int32_t x, quake_picture_t *picture) {
    assert_true(item_bit >= 17 && item_bit < 32);
    assert_true(picture != nullptr);
    if (client_state.stats[STAT_ITEMS] & (1 << item_bit)) {
        const float time = client_state.item_get_time[item_bit];
        status_bar_picture_draw(x, -16, picture);
        if (static_cast<bool>(time) && static_cast<double>(time) > client_state.time - 2) {
            status_bar_updates = 0;
        }
    }
}

static void status_bar_inventory_draw(void) {
    assert_true(status_bar_inventory_bar != nullptr);
    for (int32_t ammo = STATISTIC_SHELLS; ammo <= STATISTIC_CELLS; ammo++) {
        // three digits are drawn; a larger count could not come from a sane server
        assert_true(client_state.stats[ammo] >= -99 && client_state.stats[ammo] <= 999);
    }
    const bool heads_up =
        !static_cast<bool>(client_status_bar.value) && screen_view_size.value >= 100;
    const bool hud_swap = static_cast<bool>(client_hud_swap.value); // Get that nasty float out :)

    if (!heads_up) {
        status_bar_picture_draw(0, -24, status_bar_inventory_bar);
    }
    // weapons
    status_bar_inventory_weapons_draw(heads_up, hud_swap);

    // ammo counts
    status_bar_inventory_ammo_draw(heads_up, hud_swap);

    // items
    for (int32_t i = 0; i < 6; i++) {
        status_bar_inventory_item_draw(17 + i, 192 + i * 16, status_bar_items[i]);
    }

    // sigils
    for (int32_t i = 0; i < 4; i++) {
        status_bar_inventory_item_draw(28 + i, 320 - 32 + i * 8, status_bar_sigil[i]);
    }
}

//=============================================================================

/*
===============
status_bar_frags_draw
===============
*/
static void status_bar_frags_draw(void) {
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    assert_true(static_cast<uint32_t>(STATUS_BAR_HEIGHT) <= video.height);
    char number[12];

    status_bar_frags_sort(false);

    // draw the text
    int32_t length = scoreboard_lines <= 4 ? scoreboard_lines : 4;

    int32_t x = 23;
    //	xofs = (vid.width - 320)>>1;
    int32_t y = static_cast<int32_t>(video.height - STATUS_BAR_HEIGHT - 23);

    for (int32_t i = 0; i < loop_bound_check(length, 4); i++) {
        int32_t k = frag_sort[i];
        player_info_t *player_info = &client_state.players[k];
        if (!player_info->name[0]) {
            continue;
        }
        if (player_info->spectator) {
            continue;
        }

        // draw background
        int32_t top = player_info->top_color;
        int32_t bottom = player_info->bottom_color;
        top = status_bar_color_clamp(top);
        bottom = status_bar_color_clamp(bottom);

        top = status_bar_color_for_map(top);
        bottom = status_bar_color_for_map(bottom);

        //		draw_fill (xofs + x*8 + 10, y, 28, 4, top);
        //		draw_fill (xofs + x*8 + 10, y+4, 28, 3, bottom);
        draw_fill(x * 8 + 10, y, 28, 4, top);
        draw_fill(x * 8 + 10, y + 4, 28, 3, bottom);

        // draw number
        int32_t flags = player_info->frags;
        string_format(number, "%3i", flags);

        status_bar_character_draw((x + 1) * 8, -24, number[0]);
        status_bar_character_draw((x + 2) * 8, -24, number[1]);
        status_bar_character_draw((x + 3) * 8, -24, number[2]);

        if (k == client_state.player_number) {
            status_bar_character_draw(x * 8 + 2, -24, 16);
            status_bar_character_draw((x + 4) * 8 - 4, -24, 17);
        }
        x += 4;
    }
}

//=============================================================================

/*
===============
status_bar_face_draw
===============
*/
static void status_bar_face_draw(void) {
    assert_true(status_bar_faces[0][0] != nullptr);
    assert_true(client_state.stats[STATISTIC_HEALTH] > 0);

    if ((client_state.stats[STAT_ITEMS] & (ITEM_INVISIBILITY | ITEM_INVULNERABILITY)) ==
        (ITEM_INVISIBILITY | ITEM_INVULNERABILITY)) {
        status_bar_picture_draw(112, 0, status_bar_face_invisible_invulnerable);
        return;
    }
    if (client_state.stats[STAT_ITEMS] & ITEM_QUAD) {
        status_bar_picture_draw(112, 0, status_bar_face_quad);
        return;
    }
    if (client_state.stats[STAT_ITEMS] & ITEM_INVISIBILITY) {
        status_bar_picture_draw(112, 0, status_bar_face_invisible);
        return;
    }
    if (client_state.stats[STAT_ITEMS] & ITEM_INVULNERABILITY) {
        status_bar_picture_draw(112, 0, status_bar_face_invulnerable);
        return;
    }

    int32_t flags;
    if (client_state.stats[STATISTIC_HEALTH] >= 100) {
        flags = 4;
    } else {
        flags = client_state.stats[STATISTIC_HEALTH] / 20;
    }

    int32_t animation;
    if (client_state.time <= static_cast<double>(client_state.face_animation_time)) {
        animation = 1;
        status_bar_updates = 0; // make sure the anim gets drawn over
    } else {
        animation = 0;
    }
    assert_true(flags >= 0 && flags <= 4);
    status_bar_picture_draw(112, 0, status_bar_faces[flags][animation]);
}

/*
=============
status_bar_normal_draw
=============
*/
static void status_bar_normal_draw(void) {
    assert_true(status_bar_background != nullptr);
    assert_true(status_bar_updates >= 0);
    if (static_cast<bool>(client_status_bar.value) || screen_view_size.value < 100) {
        status_bar_picture_draw(0, 0, status_bar_background);
    }

    // armor
    if (client_state.stats[STAT_ITEMS] & ITEM_INVULNERABILITY) {
        status_bar_number_draw(24, 0, 666, 3, 1);
        status_bar_picture_draw(0, 0, draw_disc);
    } else {
        status_bar_number_draw(
            24,
            0,
            client_state.stats[STATISTIC_ARMOR],
            3,
            (client_state.stats[STATISTIC_ARMOR] <= 25) ? 1 : 0
        );
        if (client_state.stats[STAT_ITEMS] & ITEM_ARMOR_3) {
            status_bar_picture_draw(0, 0, status_bar_armor[2]);
        } else if (client_state.stats[STAT_ITEMS] & ITEM_ARMOR_2) {
            status_bar_picture_draw(0, 0, status_bar_armor[1]);
        } else if (client_state.stats[STAT_ITEMS] & ITEM_ARMOR_1) {
            status_bar_picture_draw(0, 0, status_bar_armor[0]);
        }
    }

    // face
    status_bar_face_draw();

    // health
    status_bar_number_draw(
        136,
        0,
        client_state.stats[STATISTIC_HEALTH],
        3,
        (client_state.stats[STATISTIC_HEALTH] <= 25) ? 1 : 0
    );

    // ammo icon
    if (client_state.stats[STAT_ITEMS] & ITEM_SHELLS) {
        status_bar_picture_draw(224, 0, status_bar_ammo[0]);
    } else if (client_state.stats[STAT_ITEMS] & ITEM_NAILS) {
        status_bar_picture_draw(224, 0, status_bar_ammo[1]);
    } else if (client_state.stats[STAT_ITEMS] & ITEM_ROCKETS) {
        status_bar_picture_draw(224, 0, status_bar_ammo[2]);
    } else if (client_state.stats[STAT_ITEMS] & ITEM_CELLS) {
        status_bar_picture_draw(224, 0, status_bar_ammo[3]);
    }

    status_bar_number_draw(
        248,
        0,
        client_state.stats[STATISTIC_AMMO],
        3,
        (client_state.stats[STATISTIC_AMMO] <= 10) ? 1 : 0
    );
}

// Draws the main screen deathmatch rankings; when dead, the team scores in
// team games.
static void status_bar_rankings_draw(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    // if we're dead show team scores in team games
    if (client_state.stats[STATISTIC_HEALTH] <= 0 && !client_state.spectator) {
        if (string_integer_parse(info_value_get(client_state.server_info, "teamplay")) > 0 &&
            !status_bar_show_scores) {
            status_bar_team_overlay();
        } else {
            status_bar_deathmatch_overlay(0);
        }
    } else if (status_bar_show_scores) {
        status_bar_deathmatch_overlay(0);
    } else if (status_bar_show_team_scores) {
        status_bar_team_overlay();
    }
}

// Draws the main area of the status bar: the spectator banner, the solo
// scoreboard or the normal status bar.
static void status_bar_main_area_draw(void) {
    assert_true(status_bar_lines > 0);
    assert_true(status_bar_updates >= 0);
    char text[512];
    if (client_state.spectator) {
        if (automatic_camera != CAMERA_TRACK) {
            status_bar_picture_draw(0, 0, status_bar_score_bar);
            status_bar_string_draw(160 - 7 * 8, 4, "SPECTATOR MODE");
            status_bar_string_draw(160 - 14 * 8 + 4, 12, "Press [ATTACK] for AutoCamera");
        } else {
            if (status_bar_show_scores || client_state.stats[STATISTIC_HEALTH] <= 0) {
                status_bar_solo_scoreboard();
            } else {
                status_bar_normal_draw();
            }

            //					status_bar_string_draw (160-14*8+4,4, "SPECTATOR MODE - TRACK CAMERA");
            assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
            string_format(
                text, "Tracking %-.13s, [JUMP] for next", client_state.players[spec_track].name
            );
            status_bar_string_draw(0, -8, text);
        }
    } else if (status_bar_show_scores || client_state.stats[STATISTIC_HEALTH] <= 0) {
        status_bar_solo_scoreboard();
    } else {
        status_bar_normal_draw();
    }
}

/*
===============
status_bar_draw
===============
*/
void status_bar_draw(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(status_bar_lines >= 0);
    const bool heads_up =
        !static_cast<bool>(client_status_bar.value) && screen_view_size.value >= 100;
    if ((status_bar_updates >= video.pages_count) && !heads_up) {
        return;
    }

    if (float_is_exactly(screen_console_current, static_cast<float>(video.height))) {
        return; // console is full screen
    }

    screen_copy_everything = true;
    //	screen_full_update = 0;

    status_bar_updates++;

    // top line
    if (status_bar_lines > 24) {
        if (!client_state.spectator || automatic_camera == CAMERA_TRACK) {
            status_bar_inventory_draw();
        }
        if (!heads_up || video.width < 512) {
            status_bar_frags_draw();
        }
    }

    // main area
    if (status_bar_lines > 0) {
        status_bar_main_area_draw();
    }

    status_bar_rankings_draw();

    if (status_bar_show_scores || status_bar_show_team_scores ||
        client_state.stats[STATISTIC_HEALTH] <= 0) {
        status_bar_updates = 0;
    }
    // clear unused areas in gl
    if (video.width > 320 && !heads_up) {
        draw_tile_clear(
            320,
            static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines)),
            static_cast<int32_t>(video.width - 320),
            status_bar_lines
        );
    }

    if (status_bar_lines > 0) {
        status_bar_mini_deathmatch_overlay();
    }
}

//=============================================================================

/*
==================
status_bar_intermission_number

==================
*/
[[maybe_unused]] static void status_bar_intermission_number(
    int32_t x, int32_t y, int32_t number, int32_t digits, int32_t color
) {
    assert_true(digits > 0 && digits <= STATUS_BAR_NUMBER_LENGTH_MAX);
    assert_true(color == 0 || color == 1);
    char string[12];
    char *pointer;
    int32_t length;
    int32_t frame;

    length = status_bar_integer_to_string(number, string);
    pointer = string;
    if (length > digits) {
        pointer += (length - digits);
    }
    if (length < digits) {
        x += (digits - length) * 24;
    }

    for (int32_t iteration = 0;
         loop_iteration_check(*pointer, iteration, STATUS_BAR_NUMBER_LENGTH_MAX);
         iteration++) {
        if (*pointer == '-') {
            frame = STATISTIC_MINUS;
        } else {
            frame = *pointer - '0';
        }

        assert_true(frame >= 0 && frame <= STATISTIC_MINUS);
        draw_picture_transparent(x, y, status_bar_numbers[color][frame]);
        x += 24;
        pointer++;
    }
}

/*
==================
status_bar_team_overlay

team frags
added by Zoid
==================
*/
// Draws one team row of the team overlay: pings, name, frags and players, and
// the marker when it is the local player's team.
static void status_bar_team_row_draw(const team_t *team_entry, int32_t x, int32_t y) {
    assert_true(team_entry != nullptr);
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);

    // draw pings
    int32_t plow = team_entry->plow;
    if (plow < 0 || plow > 999) {
        plow = 999;
    }
    int32_t high = team_entry->high;
    if (high < 0 || high > 999) {
        high = 999;
    }
    int32_t average;
    if (!team_entry->players) {
        average = 999;
    } else {
        average = team_entry->total / team_entry->players;
    }
    if (average < 0 || average > 999) {
        average = 999;
    }

    char number[12];
    string_format(number, "%3i/%3i/%3i", plow, average, high);
    draw_string(x, y, number);

    // draw team
    char team[5];
    team[4] = 0;
    string_copy_count(team, team_entry->team, 4);
    draw_string(x + 104, y, team);

    // draw total
    string_format(number, "%5i", team_entry->frags);
    draw_string(x + 104 + 40, y, number);

    // draw players
    string_format(number, "%5i", team_entry->players);
    draw_string(x + 104 + 88, y, number);

    if (!strncmp(
            info_value_get(client_state.players[client_state.player_number].user_info, "team"),
            team_entry->team,
            16
        )) {
        draw_character(x + 104 - 8, y, 16);
        draw_character(x + 104 + 32, y, 17);
    }
}

static void status_bar_team_overlay(void) {
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    assert_true(scoreboard_teams >= 0 && scoreboard_teams <= CLIENTS_MAX);

    // request new ping times every two second
    const int32_t teamplay =
        string_integer_parse(info_value_get(client_state.server_info, "teamplay"));

    if (!teamplay) {
        status_bar_deathmatch_overlay(0);
        return;
    }

    screen_copy_everything = true;
    screen_full_update = 0;

    quake_picture_t *picture = draw_picture_cache("gfx/ranking.lmp");
    draw_picture(160 - picture->width / 2, 0, picture);

    int32_t y = 24;
    const int32_t x = 36;
    draw_string(x, y, "low/avg/high team total players");
    y += 8;
    //	draw_string(x, y, "------------ ---- ----- -------");
    draw_string(
        x,
        y,
        "\x1d\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1f \x1d\x1e\x1e\x1f \x1d\x1e\x1e\x1e\x1f "
        "\x1d\x1e\x1e\x1e\x1e\x1e\x1f"
    );
    y += 8;

    // sort the teams
    status_bar_teams_sort();

    // draw the text

    for (int32_t i = 0; i < loop_bound_check(scoreboard_teams, CLIENTS_MAX) &&
                        static_cast<uint32_t>(y) <= video.height - 10;
         i++) {
        status_bar_team_row_draw(teams + team_sort[i], x, y);
        y += 8;
    }
    y += 8;
    status_bar_deathmatch_overlay(y);
}

/*
==================
status_bar_deathmatch_overlay

ping time frags name
==================
*/
// Draws the time, color bar, frags and local player marker of a player row.
static void status_bar_deathmatch_score_draw(
    const player_info_t *player_info, int32_t k, int32_t x, int32_t y
) {
    assert_true(player_info != nullptr);
    assert_true(k >= 0 && k < CLIENTS_MAX);
    char number[12];

    // draw time
    int32_t total;
    if (client_state.intermission) {
        total = static_cast<int32_t>(
            static_cast<float>(client_state.completed_time) - player_info->enter_time
        );
    } else {
        total = static_cast<int32_t>(real_time - static_cast<double>(player_info->enter_time));
    }
    const int32_t minutes = total / 60;
    string_format(number, "%4i", minutes);
    draw_string(x + 64, y, number);

    // draw background
    const int32_t top = status_bar_color_for_map(player_info->top_color);
    const int32_t bottom = status_bar_color_for_map(player_info->bottom_color);

    if (large_game) {
        draw_fill(x + 104, y + 1, 40, 3, top);
    } else {
        draw_fill(x + 104, y, 40, 4, top);
    }
    draw_fill(x + 104, y + 4, 40, 4, bottom);

    // draw number
    string_format(number, "%3i", player_info->frags);

    draw_character(x + 112, y, number[0]);
    draw_character(x + 120, y, number[1]);
    draw_character(x + 128, y, number[2]);

    if (k == client_state.player_number) {
        draw_character(x + 104, y, 16);
        draw_character(x + 136, y, 17);
    }
}

// Draws one player row of the deathmatch overlay.  k is the player number.
static void status_bar_deathmatch_row_draw(
    player_info_t *player_info, int32_t k, int32_t x, int32_t y, bool teamplay
) {
    assert_true(player_info != nullptr);
    assert_true(k >= 0 && k < CLIENTS_MAX);
    char number[12];

    // draw ping
    int32_t position = player_info->ping;
    if (position < 0 || position > 999) {
        position = 999;
    }
    string_format(number, "%4i", position);
    draw_string(x, y, number);

    // draw pl
    position = player_info->packet_loss;
    string_format(number, "%3i", position);
    if (position > 25) {
        draw_alternate_string(x + 32, y, number);
    } else {
        draw_string(x + 32, y, number);
    }

    if (player_info->spectator) {
        draw_string(x + 40, y, "(spectator)");
        // draw name
        if (teamplay) {
            draw_string(x + 152 + 40, y, player_info->name);
        } else {
            draw_string(x + 152, y, player_info->name);
        }
        return;
    }

    status_bar_deathmatch_score_draw(player_info, k, x, y);

    // team
    if (teamplay) {
        char team[5];
        team[4] = 0;
        string_copy_count(team, info_value_get(player_info->user_info, "team"), 4);
        draw_string(x + 152, y, team);
    }

    // draw name
    if (teamplay) {
        draw_string(x + 152 + 40, y, player_info->name);
    } else {
        draw_string(x + 152, y, player_info->name);
    }
}

// Draws the column headings of the deathmatch overlay at x and *y, and moves *y below them.
static void status_bar_deathmatch_header_draw(int32_t x, int32_t *y, bool teamplay) {
    assert_true(y != nullptr);
    assert_true(x >= 0);
    if (teamplay) {
        //                            0    40 64   104   152  192
        draw_string(x, *y, "ping pl time frags team name");
        *y += 8;
        //		draw_string ( x , y, "---- -- ---- ----- ---- ----------------");
        draw_string(
            x,
            *y,
            "\x1d\x1e\x1e\x1f \x1d\x1f \x1d\x1e\x1e\x1f \x1d\x1e\x1e\x1e\x1f \x1d\x1e\x1e\x1f "
            "\x1d\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1f"
        );
        *y += 8;
    } else {
        //                            0    40 64   104   152
        draw_string(x, *y, "ping pl time frags name");
        *y += 8;
        //		draw_string ( x , y, "---- -- ---- ----- ----------------");
        draw_string(
            x,
            *y,
            "\x1d\x1e\x1e\x1f \x1d\x1f \x1d\x1e\x1e\x1f \x1d\x1e\x1e\x1e\x1f "
            "\x1d\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1e\x1f"
        );
        *y += 8;
    }
}

static void status_bar_deathmatch_overlay(int32_t start) {
    assert_true(start >= 0);
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    int32_t skip = 10;

    if (large_game) {
        skip = 8;
    }

    // request new ping times every two second
    if (real_time - client_state.ping_request_last > 2) {
        client_state.ping_request_last = real_time;
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        sized_buffer_print(&client_static.network_channel.message, "pings");
    }

    const bool teamplay =
        string_integer_parse(info_value_get(client_state.server_info, "teamplay")) != 0;

    screen_copy_everything = true;
    screen_full_update = 0;

    if (!start) {
        quake_picture_t *picture = draw_picture_cache("gfx/ranking.lmp");
        draw_picture(160 - picture->width / 2, 0, picture);
    }

    // scores
    status_bar_frags_sort(true);

    // draw the text
    const int32_t length = scoreboard_lines;

    int32_t y;
    if (start) {
        y = start;
    } else {
        y = 24;
    }
    const int32_t x = teamplay ? 4 : 16;
    status_bar_deathmatch_header_draw(x, &y, teamplay);

    for (int32_t i = 0;
         i < loop_bound_check(length, CLIENTS_MAX) && static_cast<uint32_t>(y) <= video.height - 10;
         i++) {
        const int32_t k = frag_sort[i];
        player_info_t *player_info = &client_state.players[k];
        if (!player_info->name[0]) {
            continue;
        }
        status_bar_deathmatch_row_draw(player_info, k, x, y, teamplay);
        y += skip;
    }

    if (static_cast<uint32_t>(y) >= video.height - 10) { // we ran over the screen size, squish
        large_game = true;
    }
}

/*
==================
status_bar_mini_deathmatch_overlay

frags name
frags team name
displayed to right of status bar if there's room
==================
*/
// Draws one player row of the mini scoreboard beside the status bar.
static void status_bar_mini_player_draw(
    player_info_t *player_info, int32_t k, int32_t x, int32_t y, bool teamplay
) {
    assert_true(player_info != nullptr);
    assert_true(k >= 0 && k < CLIENTS_MAX);
    char number[12];
    char team[5];
    char name[16 + 1];

    // draw ping
    const int32_t top = status_bar_color_for_map(player_info->top_color);
    const int32_t bottom = status_bar_color_for_map(player_info->bottom_color);

    draw_fill(x, y + 1, 40, 3, top);
    draw_fill(x, y + 4, 40, 4, bottom);

    // draw number
    string_format(number, "%3i", player_info->frags);

    draw_character(x + 8, y, number[0]);
    draw_character(x + 16, y, number[1]);
    draw_character(x + 24, y, number[2]);

    if (k == client_state.player_number) {
        draw_character(x, y, 16);
        draw_character(x + 32, y, 17);
    }

    // team
    if (teamplay) {
        team[4] = 0;
        string_copy_count(team, info_value_get(player_info->user_info, "team"), 4);
        draw_string(x + 48, y, team);
    }

    // draw name
    name[16] = 0;
    string_copy_count(name, player_info->name, 16);
    if (teamplay) {
        draw_string(x + 48 + 40, y, name);
    } else {
        draw_string(x + 48, y, name);
    }
}

// Draws the team totals with a separator, right of the mini scoreboard.
static void status_bar_mini_teams_draw(int32_t x) {
    assert_true(x >= 0);
    assert_true(scoreboard_teams >= 0 && scoreboard_teams <= CLIENTS_MAX);
    char number[12];
    char team[5];
    // draw seperator
    x += 208;
    for (int32_t row = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));
         row < IMAGE_DIMENSION_MAX && static_cast<uint32_t>(row) < video.height - 6;
         row += 2) {
        draw_character(x, row, 14);
    }

    x += 16;

    int32_t y = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));
    for (int32_t i = 0; i < loop_bound_check(scoreboard_teams, CLIENTS_MAX) &&
                        static_cast<uint32_t>(y) <= video.height;
         i++) {
        const team_t *team_entry = teams + team_sort[i];

        // draw pings
        team[4] = 0;
        string_copy_count(team, team_entry->team, 4);
        draw_string(x, y, team);

        // draw total
        string_format(number, "%5i", team_entry->frags);
        draw_string(x + 40, y, number);

        if (!strncmp(
                info_value_get(client_state.players[client_state.player_number].user_info, "team"),
                team_entry->team,
                16
            )) {
            draw_character(x - 8, y, 16);
            draw_character(x + 32, y, 17);
        }

        y += 8;
    }
}

// Index in frag_sort of the first player the mini scoreboard shows, centered
// on the local player when they are listed.
[[nodiscard]] static int32_t status_bar_mini_first_get(int32_t lines_count) {
    assert_true(lines_count >= 3);
    assert_true(scoreboard_lines > 0 && scoreboard_lines <= CLIENTS_MAX);
    // find us
    int32_t i;
    for (i = 0; i < loop_bound_check(scoreboard_lines, CLIENTS_MAX); i++) {
        if (frag_sort[i] == client_state.player_number) {
            break;
        }
    }

    if (i == scoreboard_lines) { // we're not there, we are probably a spectator, just display top
        i = 0;
    } else { // figure out start
        i = i - lines_count / 2;
    }

    if (i > scoreboard_lines - lines_count) {
        i = scoreboard_lines - lines_count;
    }
    if (i < 0) {
        i = 0;
    }
    return i;
}

static void status_bar_mini_deathmatch_overlay(void) {
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    assert_true(status_bar_lines >= 0);

    if (video.width < 512 || !status_bar_lines) {
        return; // not enuff room
    }

    const bool teamplay =
        string_integer_parse(info_value_get(client_state.server_info, "teamplay")) != 0;

    screen_copy_everything = true;
    screen_full_update = 0;

    // scores
    status_bar_frags_sort(false);
    if (video.width >= 640) {
        status_bar_teams_sort();
    }

    if (!scoreboard_lines) {
        return; // no one there?
    }

    // draw the text
    int32_t y = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines) - 1);
    const int32_t lines_count = status_bar_lines / 8;
    if (lines_count < 3) {
        return; // not enough room
    }

    int32_t i = status_bar_mini_first_get(lines_count);

    const int32_t x = 324;

    for (/* */; i < loop_bound_check(scoreboard_lines, CLIENTS_MAX) &&
                static_cast<uint32_t>(y) < video.height - 8 + 1;
         i++) {
        const int32_t k = frag_sort[i];
        player_info_t *player_info = &client_state.players[k];
        if (!player_info->name[0]) {
            continue;
        }
        status_bar_mini_player_draw(player_info, k, x, y, teamplay);
        y += 8;
    }

    // draw teams if room
    if (video.width < 640 || !teamplay) {
        return;
    }
    status_bar_mini_teams_draw(x);
}

/*
==================
status_bar_intermission_overlay

==================
*/
void status_bar_intermission_overlay(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    screen_copy_everything = true;
    screen_full_update = 0;

    if (string_integer_parse(info_value_get(client_state.server_info, "teamplay")) > 0 &&
        !status_bar_show_scores) {
        status_bar_team_overlay();
    } else {
        status_bar_deathmatch_overlay(0);
    }
}

/*
==================
status_bar_finale_overlay

==================
*/
void status_bar_finale_overlay(void) {
    assert_true(status_bar_updates >= 0);
    assert_true(video.width > 0);

    screen_copy_everything = true;

    quake_picture_t *picture = draw_picture_cache("gfx/finale.lmp");
    draw_picture_transparent(
        static_cast<int32_t>((video.width - static_cast<uint32_t>(picture->width)) / 2), 16, picture
    );
}
