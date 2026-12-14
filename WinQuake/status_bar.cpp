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

int32_t status_bar_lines; // scan lines to draw

static quake_picture_t *rogue_status_bar_inventory_bar[2];
static quake_picture_t *rogue_status_bar_weapons[5];
static quake_picture_t *rogue_status_bar_items[2];
static quake_picture_t *rogue_status_bar_ammo[3];
static quake_picture_t *rogue_status_bar_team_border; // PGM 01/19/97 - team color border

//MED 01/04/97 added two more weapons + 3 alternates for grenade launcher
static quake_picture_t
    *hipnotic_status_bar_weapons[7][5]; // 0 is active, 1 is owned, 2-5 are flashes
//MED 01/04/97 added array to simplify weapon parsing
static int32_t hipnotic_weapons[4] = {
    HIPNOTIC_ITEM_LASER_CANNON_BIT, HIPNOTIC_ITEM_MJOLNIR_BIT, 4, HIPNOTIC_ITEM_PROXIMITY_GUN_BIT
};
//MED 01/04/97 added hipnotic items array
static quake_picture_t *hipnotic_status_bar_items[2];

static void status_bar_mini_deathmatch_overlay(void);
static void status_bar_deathmatch_overlay(void);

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

static void status_bar_numbers_weapons_load(void) {
    assert_true(wad_lumps != nullptr);
    assert_true(wad_lumps_count > 0);
    for (int32_t i = 0; i < 10; i++) {
        status_bar_numbers[0][i] = draw_picture_from_wad(string_format_temporary("num_%i", i));
        status_bar_numbers[1][i] = draw_picture_from_wad(string_format_temporary("anum_%i", i));
    }

    status_bar_numbers[0][10] = draw_picture_from_wad("num_minus");
    status_bar_numbers[1][10] = draw_picture_from_wad("anum_minus");

    status_bar_colon = draw_picture_from_wad("num_colon");
    status_bar_slash = draw_picture_from_wad("num_slash");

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

static void status_bar_items_faces_load(void) {
    assert_true(wad_lumps != nullptr);
    assert_true(wad_lumps_count > 0);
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

static void status_bar_hipnotic_load(void) {
    assert_true(hipnotic);
    assert_true(wad_lumps != nullptr);
    hipnotic_status_bar_weapons[0][0] = draw_picture_from_wad("inv_laser");
    hipnotic_status_bar_weapons[0][1] = draw_picture_from_wad("inv_mjolnir");
    hipnotic_status_bar_weapons[0][2] = draw_picture_from_wad("inv_gren_prox");
    hipnotic_status_bar_weapons[0][3] = draw_picture_from_wad("inv_prox_gren");
    hipnotic_status_bar_weapons[0][4] = draw_picture_from_wad("inv_prox");

    hipnotic_status_bar_weapons[1][0] = draw_picture_from_wad("inv2_laser");
    hipnotic_status_bar_weapons[1][1] = draw_picture_from_wad("inv2_mjolnir");
    hipnotic_status_bar_weapons[1][2] = draw_picture_from_wad("inv2_gren_prox");
    hipnotic_status_bar_weapons[1][3] = draw_picture_from_wad("inv2_prox_gren");
    hipnotic_status_bar_weapons[1][4] = draw_picture_from_wad("inv2_prox");

    for (int32_t i = 0; i < 5; i++) {
        hipnotic_status_bar_weapons[2 + i][0] =
            draw_picture_from_wad(string_format_temporary("inva%i_laser", i + 1));
        hipnotic_status_bar_weapons[2 + i][1] =
            draw_picture_from_wad(string_format_temporary("inva%i_mjolnir", i + 1));
        hipnotic_status_bar_weapons[2 + i][2] =
            draw_picture_from_wad(string_format_temporary("inva%i_gren_prox", i + 1));
        hipnotic_status_bar_weapons[2 + i][3] =
            draw_picture_from_wad(string_format_temporary("inva%i_prox_gren", i + 1));
        hipnotic_status_bar_weapons[2 + i][4] =
            draw_picture_from_wad(string_format_temporary("inva%i_prox", i + 1));
    }

    hipnotic_status_bar_items[0] = draw_picture_from_wad("sb_wsuit");
    hipnotic_status_bar_items[1] = draw_picture_from_wad("sb_eshld");
}

static void status_bar_rogue_load(void) {
    assert_true(rogue);
    assert_true(wad_lumps != nullptr);
    rogue_status_bar_inventory_bar[0] = draw_picture_from_wad("r_invbar1");
    rogue_status_bar_inventory_bar[1] = draw_picture_from_wad("r_invbar2");

    rogue_status_bar_weapons[0] = draw_picture_from_wad("r_lava");
    rogue_status_bar_weapons[1] = draw_picture_from_wad("r_superlava");
    rogue_status_bar_weapons[2] = draw_picture_from_wad("r_gren");
    rogue_status_bar_weapons[3] = draw_picture_from_wad("r_multirock");
    rogue_status_bar_weapons[4] = draw_picture_from_wad("r_plasma");

    rogue_status_bar_items[0] = draw_picture_from_wad("r_shield1");
    rogue_status_bar_items[1] = draw_picture_from_wad("r_agrav1");

    // PGM 01/19/97 - team color border
    rogue_status_bar_team_border = draw_picture_from_wad("r_teambord");
    // PGM 01/19/97 - team color border

    rogue_status_bar_ammo[0] = draw_picture_from_wad("r_ammolava");
    rogue_status_bar_ammo[1] = draw_picture_from_wad("r_ammomulti");
    rogue_status_bar_ammo[2] = draw_picture_from_wad("r_ammoplasma");
}

/*
===============
status_bar_initialize
===============
*/
void status_bar_initialize(void) {
    assert_true(wad_lumps != nullptr);
    assert_true(wad_lumps_count > 0);

    status_bar_numbers_weapons_load();
    status_bar_items_faces_load();

    command_add("+showscores", COMMAND_STATUS_BAR_SCORES_SHOW);
    command_add("-showscores", COMMAND_STATUS_BAR_SCORES_HIDE);

    status_bar_background = draw_picture_from_wad("sbar");
    status_bar_inventory_bar = draw_picture_from_wad("ibar");
    status_bar_score_bar = draw_picture_from_wad("scorebar");

    if (hipnotic) {
        status_bar_hipnotic_load();
    }

    if (rogue) {
        status_bar_rogue_load();
    }
}

//=============================================================================

// drawing routines are relative to the status bar location

/*
=============
status_bar_picture_draw
=============
*/
static void status_bar_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(video.width >= 320);
    assert_true(video.height >= STATUS_BAR_HEIGHT);
    assert_true(picture != nullptr);
    if (client_state.game_type == GAME_DEATHMATCH) {
        draw_picture(
            x /* + ((vid.width - 320)>>1)*/,
            static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
            picture
        );
    } else {
        draw_picture(
            static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)),
            static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
            picture
        );
    }
}

/*
=============
status_bar_transparent_picture_draw
=============
*/
static void status_bar_transparent_picture_draw(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(video.width >= 320);
    assert_true(video.height >= STATUS_BAR_HEIGHT);
    assert_true(picture != nullptr);
    if (client_state.game_type == GAME_DEATHMATCH) {
        draw_picture_transparent(
            x /*+ ((vid.width - 320)>>1)*/,
            static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
            picture
        );
    } else {
        draw_picture_transparent(
            static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)),
            static_cast<int32_t>(static_cast<uint32_t>(y) + (video.height - STATUS_BAR_HEIGHT)),
            picture
        );
    }
}

/*
================
status_bar_character_draw

Draws one solid graphics character
================
*/
static void status_bar_character_draw(int32_t x, int32_t y, int32_t number) {
    assert_true(video.width >= 320);
    assert_true(video.height >= STATUS_BAR_HEIGHT);
    if (client_state.game_type == GAME_DEATHMATCH) {
        draw_character(
            x /*+ ((vid.width - 320)>>1) */ + 4,
            static_cast<int32_t>(static_cast<uint32_t>(y) + video.height - STATUS_BAR_HEIGHT),
            number
        );
    } else {
        draw_character(
            static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1) + 4),
            static_cast<int32_t>(static_cast<uint32_t>(y) + video.height - STATUS_BAR_HEIGHT),
            number
        );
    }
}

/*
================
status_bar_string_draw
================
*/
static void status_bar_string_draw(int32_t x, int32_t y, const char *string) {
    assert_true(video.width >= 320);
    assert_true(video.height >= STATUS_BAR_HEIGHT);
    assert_true(string != nullptr);
    if (client_state.game_type == GAME_DEATHMATCH) {
        draw_string(
            x /*+ ((vid.width - 320)>>1)*/,
            static_cast<int32_t>(static_cast<uint32_t>(y) + video.height - STATUS_BAR_HEIGHT),
            string
        );
    } else {
        draw_string(
            static_cast<int32_t>(static_cast<uint32_t>(x) + ((video.width - 320) >> 1)),
            static_cast<int32_t>(static_cast<uint32_t>(y) + video.height - STATUS_BAR_HEIGHT),
            string
        );
    }
}

/*
=============
status_bar_integer_to_string
=============
*/
[[nodiscard]] static int32_t status_bar_integer_to_string(int32_t number, char *buffer) {
    assert_true(buffer != nullptr);
    assert_true(number != INT32_MIN);
    char *string;
    int64_t pow_10;
    int32_t digits;

    string = buffer;

    if (number < 0) {
        *string++ = '-';
        number = -number;
    }

    // an int32_t has at most ten digits, so pow_10 reaches 10^10 at the latest
    pow_10 = 10;
    for (int32_t places = 0; places < 9 && number >= pow_10; places++) {
        pow_10 *= 10;
    }

    for (int32_t places = 0; places < 10; places++) {
        pow_10 /= 10;
        digits = static_cast<int32_t>(number / pow_10);
        *string++ = static_cast<char>('0' + digits);
        number -= static_cast<int32_t>(digits * pow_10);
        if (pow_10 == 1) {
            break;
        }
    }

    *string = 0;

    return string - buffer;
}

/*
=============
status_bar_number_draw
=============
*/
static void
status_bar_number_draw(int32_t x, int32_t y, int32_t number, int32_t digits, int32_t color) {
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

    for (int32_t drawn = 0; loop_iteration_check(*pointer != 0, drawn, sizeof(string));
         drawn++, pointer++, x += 24) {
        if (*pointer == '-') {
            frame = STATISTIC_MINUS;
        } else {
            frame = *pointer - '0';
        }

        assert_true(color >= 0);
        assert_true(color < array_count(status_bar_numbers));
        assert_true(frame >= 0);
        assert_true(frame < array_count(status_bar_numbers[color]));
        status_bar_transparent_picture_draw(x, y, status_bar_numbers[color][frame]);
    }
}

//=============================================================================

static int32_t frag_sort[SCOREBOARD_MAX];

static char scoreboard_text[SCOREBOARD_MAX][20];
static int32_t scoreboard_top[SCOREBOARD_MAX];
static int32_t scoreboard_bottom[SCOREBOARD_MAX];
static int32_t scoreboard_lines;

/*
===============
status_bar_frags_sort
===============
*/
static void status_bar_frags_sort(void) {
    assert_true(client_state.clients_max >= 0);
    assert_true(client_state.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    int32_t j;
    int32_t k;

    // sort by frags
    scoreboard_lines = 0;
    for (i = 0; i < loop_bound_check(client_state.clients_max, SCOREBOARD_MAX); i++) {
        if (client_state.scores[i].name[0]) {
            frag_sort[scoreboard_lines] = i;
            scoreboard_lines++;
        }
    }

    for (i = 0; i < loop_bound_check(scoreboard_lines, SCOREBOARD_MAX); i++) {
        for (j = 0; j < loop_bound_check(scoreboard_lines - 1 - i, SCOREBOARD_MAX); j++) {
            if (client_state.scores[frag_sort[j]].frags <
                client_state.scores[frag_sort[j + 1]].frags) {
                k = frag_sort[j];
                frag_sort[j] = frag_sort[j + 1];
                frag_sort[j + 1] = k;
            }
        }
    }
}

[[nodiscard]] static int32_t status_bar_color_for_map(int32_t value) {
    assert_true(value >= 0);
    assert_true(value <= 240);
    return value + 8;
}

/*
===============
status_bar_scoreboard_update
===============
*/
[[maybe_unused]] static void status_bar_scoreboard_update(void) {
    assert_true(client_state.clients_max >= 0);
    assert_true(client_state.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    int32_t k;
    int32_t top;
    int32_t bottom;
    scoreboard_t *score;

    status_bar_frags_sort();

    // draw the text
    // the result is the destination pointer
    (void)memset(scoreboard_text, 0, sizeof(scoreboard_text));

    for (i = 0; i < loop_bound_check(scoreboard_lines, SCOREBOARD_MAX); i++) {
        k = frag_sort[i];
        score = &client_state.scores[k];
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(
            &scoreboard_text[i][1],
            sizeof(scoreboard_text[i]) - 1,
            "%3i %s",
            score->frags,
            score->name
        );

        top = score->colors & 0xf0;
        bottom = (score->colors & 15) << 4;
        scoreboard_top[i] = status_bar_color_for_map(top);
        scoreboard_bottom[i] = status_bar_color_for_map(bottom);
    }
}

/*
===============
status_bar_solo_scoreboard
===============
*/
static void status_bar_solo_scoreboard(void) {
    char string[80];
    int32_t minutes;
    int32_t seconds;
    int32_t tens;
    int32_t units;
    int32_t length;

    assert_true(STATISTIC_MONSTERS >= 0);
    assert_true(STATISTIC_MONSTERS < array_count(client_state.stats));
    assert_true(STATISTIC_TOTAL_MONSTERS >= 0);
    assert_true(STATISTIC_TOTAL_MONSTERS < array_count(client_state.stats));
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(
        string,
        sizeof(string),
        "Monsters:%3i /%3i",
        client_state.stats[STATISTIC_MONSTERS],
        client_state.stats[STATISTIC_TOTAL_MONSTERS]
    );
    status_bar_string_draw(8, 4, string);

    assert_true(STATISTIC_SECRETS >= 0);
    assert_true(STATISTIC_SECRETS < array_count(client_state.stats));
    assert_true(STATISTIC_TOTAL_SECRETS >= 0);
    assert_true(STATISTIC_TOTAL_SECRETS < array_count(client_state.stats));
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(
        string,
        sizeof(string),
        "Secrets :%3i /%3i",
        client_state.stats[STATISTIC_SECRETS],
        client_state.stats[STATISTIC_TOTAL_SECRETS]
    );
    status_bar_string_draw(8, 12, string);

    // time
    minutes = static_cast<int32_t>(client_state.time / 60);
    seconds = static_cast<int32_t>(client_state.time - 60 * minutes);
    tens = seconds / 10;
    units = seconds - 10 * tens;
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(string, sizeof(string), "Time :%3i:%i%i", minutes, tens, units);
    status_bar_string_draw(184, 4, string);

    // draw level name
    length = static_cast<int32_t>(strlen(client_state.level_name));
    status_bar_string_draw(232 - length * 4, 12, client_state.level_name);
}

/*
===============
status_bar_scoreboard_draw
===============
*/
static void status_bar_scoreboard_draw(void) {
    assert_true(client_state.clients_max <= SCOREBOARD_MAX);
    assert_true(scoreboard_lines >= 0);
    status_bar_solo_scoreboard();
    if (client_state.game_type == GAME_DEATHMATCH) {
        status_bar_deathmatch_overlay();
    }
}

//=============================================================================

// Frame of the pickup flash for a weapon got at `time`: 0 and 1 are the
// steady unselected and selected pictures, 2..6 the flashing ones.
[[nodiscard]] static int32_t status_bar_weapon_flash(float time, bool selected) {
    assert_true(client_state.time >= 0.0);
    assert_true(array_count(status_bar_weapons) >= 7);
    int32_t flash_on = static_cast<int32_t>((client_state.time - static_cast<double>(time)) * 10);
    if (flash_on >= 10) {
        flash_on = selected ? 1 : 0;
    } else {
        flash_on = (flash_on % 5) + 2;
    }
    return flash_on;
}

static void status_bar_weapons_draw(void) {
    assert_true(array_count(client_state.item_get_time) >= 7);
    assert_true(array_count(status_bar_weapons) >= 7);
    for (int32_t i = 0; i < 7; i++) {
        if (client_state.items & (ITEM_SHOTGUN << i)) {
            int32_t flash_on = status_bar_weapon_flash(
                client_state.item_get_time[i],
                client_state.stats[STATISTIC_ACTIVE_WEAPON] == (ITEM_SHOTGUN << i)
            );

            assert_true(flash_on >= 0);
            assert_true(flash_on < array_count(status_bar_weapons));
            status_bar_picture_draw(i * 24, -16, status_bar_weapons[flash_on][i]);

            if (flash_on > 1) {
                status_bar_updates = 0; // force update to remove flash
            }
        }
    }
}

// Draws one hipnotic weapon slot; grenade_flashing tells the proximity slot
// that the grenade launcher already draws over it.
static void
status_bar_hipnotic_weapon_draw(int32_t i, int32_t flash_on, int32_t *grenade_flashing) {
    assert_true(i >= 0 && i < 4);
    assert_true(grenade_flashing != nullptr);
    if (i == 2) {
        if ((client_state.items & HIPNOTIC_ITEM_PROXIMITY_GUN) && flash_on) {
            *grenade_flashing = 1;
            assert_true(flash_on >= 0);
            assert_true(flash_on < array_count(hipnotic_status_bar_weapons));
            status_bar_picture_draw(96, -16, hipnotic_status_bar_weapons[flash_on][2]);
        }
    } else if (i == 3) {
        if (client_state.items & (ITEM_SHOTGUN << 4)) {
            if (flash_on && !*grenade_flashing) {
                status_bar_picture_draw(96, -16, hipnotic_status_bar_weapons[flash_on][3]);
            } else if (!*grenade_flashing) {
                status_bar_picture_draw(96, -16, hipnotic_status_bar_weapons[0][3]);
            }
        } else {
            status_bar_picture_draw(96, -16, hipnotic_status_bar_weapons[flash_on][4]);
        }
    } else {
        status_bar_picture_draw(176 + (i * 24), -16, hipnotic_status_bar_weapons[flash_on][i]);
    }
}

// MED 01/04/97 hipnotic weapons
static void status_bar_hipnotic_weapons_draw(void) {
    assert_true(hipnotic);
    assert_true(array_count(hipnotic_weapons) == 4);
    int32_t grenade_flashing = 0;
    for (int32_t i = 0; i < 4; i++) {
        if (client_state.items & (1 << hipnotic_weapons[i])) {
            assert_true(hipnotic_weapons[i] >= 0);
            assert_true(hipnotic_weapons[i] < array_count(client_state.item_get_time));
            int32_t flash_on = status_bar_weapon_flash(
                client_state.item_get_time[hipnotic_weapons[i]],
                client_state.stats[STATISTIC_ACTIVE_WEAPON] == (1 << hipnotic_weapons[i])
            );
            status_bar_hipnotic_weapon_draw(i, flash_on, &grenade_flashing);
            if (flash_on > 1) {
                status_bar_updates = 0; // force update to remove flash
            }
        }
    }
}

static void status_bar_rogue_weapons_draw(void) {
    assert_true(rogue);
    assert_true(array_count(rogue_status_bar_weapons) == 5);
    // check for powered up weapon.
    if (client_state.stats[STATISTIC_ACTIVE_WEAPON] >= ROGUE_ITEM_LAVA_NAIL_GUN) {
        for (int32_t i = 0; i < 5; i++) {
            if (client_state.stats[STATISTIC_ACTIVE_WEAPON] == (ROGUE_ITEM_LAVA_NAIL_GUN << i)) {
                status_bar_picture_draw((i + 2) * 24, -16, rogue_status_bar_weapons[i]);
            }
        }
    }
}

static void status_bar_ammo_counts_draw(void) {
    assert_true(STATISTIC_SHELLS >= 0);
    assert_true((STATISTIC_SHELLS + 4) <= array_count(client_state.stats));
    char number[6];
    for (int32_t i = 0; i < 4; i++) {
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(number, sizeof(number), "%3i", client_state.stats[STATISTIC_SHELLS + i]);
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

// Draws the item with bit `bit` of client_state.items at x, if it is held.
// A recently picked up item forces a redraw of the bar.  The flash frame of
// the original is never on, so the picture is always drawn when `visible`.
static void status_bar_item_draw(int32_t bit, int32_t x, quake_picture_t *picture, bool visible) {
    assert_true(bit >= 0);
    assert_true(bit < array_count(client_state.item_get_time));
    if (client_state.items & (1 << bit)) {
        float time = client_state.item_get_time[bit];
        bool recent = static_cast<bool>(time) && static_cast<double>(time) > client_state.time - 2;
        if (visible) {
            status_bar_picture_draw(x, -16, picture);
        }
        if (recent) {
            status_bar_updates = 0;
        }
    }
}

static void status_bar_items_draw(void) {
    assert_true(array_count(status_bar_items) >= 6);
    assert_true(array_count(status_bar_sigil) >= 4);
    for (int32_t i = 0; i < 6; i++) {
        //MED 01/04/97 changed keys
        status_bar_item_draw(17 + i, 192 + i * 16, status_bar_items[i], !hipnotic || (i > 1));
    }
    //MED 01/04/97 added hipnotic items
    if (hipnotic) {
        for (int32_t i = 0; i < 2; i++) {
            status_bar_item_draw(24 + i, 288 + i * 16, hipnotic_status_bar_items[i], true);
        }
    }

    if (rogue) {
        // new rogue items
        for (int32_t i = 0; i < 2; i++) {
            status_bar_item_draw(29 + i, 288 + i * 16, rogue_status_bar_items[i], true);
        }
    } else {
        // sigils
        for (int32_t i = 0; i < 4; i++) {
            status_bar_item_draw(28 + i, 320 - 32 + i * 8, status_bar_sigil[i], true);
        }
    }
}

/*
===============
status_bar_inventory_draw
===============
*/
static void status_bar_inventory_draw(void) {
    assert_true(array_count(client_state.stats) > STATISTIC_ACTIVE_WEAPON);
    assert_true(video.width > 0);
    if (rogue) {
        if (client_state.stats[STATISTIC_ACTIVE_WEAPON] >= ROGUE_ITEM_LAVA_NAIL_GUN) {
            status_bar_picture_draw(0, -24, rogue_status_bar_inventory_bar[0]);
        } else {
            status_bar_picture_draw(0, -24, rogue_status_bar_inventory_bar[1]);
        }
    } else {
        status_bar_picture_draw(0, -24, status_bar_inventory_bar);
    }

    status_bar_weapons_draw();
    if (hipnotic) {
        status_bar_hipnotic_weapons_draw();
    }
    if (rogue) {
        status_bar_rogue_weapons_draw();
    }
    status_bar_ammo_counts_draw();
    status_bar_items_draw();
}

//=============================================================================

/*
===============
status_bar_frags_draw
===============
*/
static void status_bar_frags_draw(void) {
    assert_true(client_state.clients_max <= SCOREBOARD_MAX);
    assert_true(video.width >= 320);
    int32_t i;
    int32_t k;
    int32_t length;
    int32_t x;
    int32_t y;
    int32_t x_offset;
    char number[12];
    scoreboard_t *score;

    status_bar_frags_sort();

    // draw the text
    length = scoreboard_lines <= 4 ? scoreboard_lines : 4;

    x = 23;
    if (client_state.game_type == GAME_DEATHMATCH) {
        x_offset = 0;
    } else {
        x_offset = static_cast<int32_t>((video.width - 320) >> 1);
    }
    y = static_cast<int32_t>(video.height - STATUS_BAR_HEIGHT - 23);

    for (i = 0; i < loop_bound_check(length, SCOREBOARD_MAX); i++) {
        k = frag_sort[i];
        score = &client_state.scores[k];
        if (!score->name[0]) {
            continue;
        }

        // draw background
        int32_t top = status_bar_color_for_map(score->colors & 0xf0);
        int32_t bottom = status_bar_color_for_map((score->colors & 15) << 4);

        draw_fill(x_offset + x * 8 + 10, y, 28, 4, top);
        draw_fill(x_offset + x * 8 + 10, y + 4, 28, 3, bottom);

        // draw number
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(number, sizeof(number), "%3i", score->frags);

        status_bar_character_draw((x + 1) * 8, -24, number[0]);
        status_bar_character_draw((x + 2) * 8, -24, number[1]);
        status_bar_character_draw((x + 3) * 8, -24, number[2]);

        if (k == client_state.view_entity - 1) {
            status_bar_character_draw(x * 8 + 2, -24, 16);
            status_bar_character_draw((x + 4) * 8 - 4, -24, 17);
        }
        x += 4;
    }
}

//=============================================================================

// PGM 01/19/97 - team color drawing
static void status_bar_team_colors_draw(void) {
    assert_true(rogue);
    assert_true(client_state.view_entity >= 1);
    scoreboard_t *score = &client_state.scores[client_state.view_entity - 1];
    // draw background
    int32_t top = status_bar_color_for_map(score->colors & 0xf0);
    int32_t bottom = status_bar_color_for_map((score->colors & 15) << 4);

    int32_t x_offset = 113;
    if (client_state.game_type != GAME_DEATHMATCH) {
        x_offset = static_cast<int32_t>(((video.width - 320) >> 1) + 113);
    }

    status_bar_picture_draw(112, 0, rogue_status_bar_team_border);
    draw_fill(x_offset, static_cast<int32_t>(video.height - STATUS_BAR_HEIGHT + 3), 22, 9, top);
    draw_fill(x_offset, static_cast<int32_t>(video.height - STATUS_BAR_HEIGHT + 12), 22, 9, bottom);

    // draw number
    char number[12];
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(number, sizeof(number), "%3i", score->frags);

    if (top == 8) {
        if (number[0] != ' ') {
            status_bar_character_draw(109, 3, 18 + number[0] - '0');
        }
        if (number[1] != ' ') {
            status_bar_character_draw(116, 3, 18 + number[1] - '0');
        }
        if (number[2] != ' ') {
            status_bar_character_draw(123, 3, 18 + number[2] - '0');
        }
    } else {
        status_bar_character_draw(109, 3, number[0]);
        status_bar_character_draw(116, 3, number[1]);
        status_bar_character_draw(123, 3, number[2]);
    }
}

/*
===============
status_bar_face_draw
===============
*/
static void status_bar_face_draw(void) {
    assert_true(client_state.view_entity >= 0);
    assert_true(array_count(status_bar_faces) == 7);

    // PGM 01/19/97 - team color drawing
    // PGM 03/02/97 - fixed so color swatch only appears in CTF modes
    if (rogue && (client_state.clients_max != 1) && (team_play.value > 3) &&
        (team_play.value < 7)) {
        status_bar_team_colors_draw();
        return;
    }
    // PGM 01/19/97 - team color drawing

    if ((client_state.items & (ITEM_INVISIBILITY | ITEM_INVULNERABILITY)) ==
        (ITEM_INVISIBILITY | ITEM_INVULNERABILITY)) {
        status_bar_picture_draw(112, 0, status_bar_face_invisible_invulnerable);
        return;
    }
    if (client_state.items & ITEM_QUAD) {
        status_bar_picture_draw(112, 0, status_bar_face_quad);
        return;
    }
    if (client_state.items & ITEM_INVISIBILITY) {
        status_bar_picture_draw(112, 0, status_bar_face_invisible);
        return;
    }
    if (client_state.items & ITEM_INVULNERABILITY) {
        status_bar_picture_draw(112, 0, status_bar_face_invulnerable);
        return;
    }

    int32_t frame;
    if (client_state.stats[STATISTIC_HEALTH] >= 100) {
        frame = 4;
    } else {
        assert_true(STATISTIC_HEALTH >= 0);
        assert_true(STATISTIC_HEALTH < array_count(client_state.stats));
        frame = client_state.stats[STATISTIC_HEALTH] / 20;
    }

    int32_t animation;
    if (client_state.time <= static_cast<double>(client_state.face_animation_time)) {
        animation = 1;
        status_bar_updates = 0; // make sure the anim gets drawn over
    } else {
        animation = 0;
    }
    assert_true(animation >= 0);
    assert_true(animation < array_count(status_bar_faces[frame]));
    assert_true(frame >= 0);
    assert_true(frame < array_count(status_bar_faces));
    status_bar_picture_draw(112, 0, status_bar_faces[frame][animation]);
}

static void status_bar_keys_draw(void) {
    assert_true(array_count(status_bar_items) >= 2);
    assert_true(status_bar_lines > 0);
    // keys (hipnotic only)
    //MED 01/04/97 moved keys here so they would not be overwritten
    if (hipnotic) {
        if (client_state.items & ITEM_KEY_1) {
            status_bar_picture_draw(209, 3, status_bar_items[0]);
        }
        if (client_state.items & ITEM_KEY_2) {
            status_bar_picture_draw(209, 12, status_bar_items[1]);
        }
    }
}

static void status_bar_armor_draw(void) {
    assert_true(array_count(status_bar_armor) == 3);
    assert_true(STATISTIC_ARMOR < array_count(client_state.stats));
    // armor
    if (client_state.items & ITEM_INVULNERABILITY) {
        status_bar_number_draw(24, 0, 666, 3, 1);
        status_bar_picture_draw(0, 0, draw_disc);
    } else {
        if (rogue) {
            assert_true(STATISTIC_ARMOR >= 0);
            assert_true(STATISTIC_ARMOR < array_count(client_state.stats));
            status_bar_number_draw(
                24,
                0,
                client_state.stats[STATISTIC_ARMOR],
                3,
                static_cast<int32_t>(client_state.stats[STATISTIC_ARMOR] <= 25)
            );
            if (client_state.items & ROGUE_ITEM_ARMOR_3) {
                status_bar_picture_draw(0, 0, status_bar_armor[2]);
            } else if (client_state.items & ROGUE_ITEM_ARMOR_2) {
                status_bar_picture_draw(0, 0, status_bar_armor[1]);
            } else if (client_state.items & ROGUE_ITEM_ARMOR_1) {
                status_bar_picture_draw(0, 0, status_bar_armor[0]);
            }
        } else {
            status_bar_number_draw(
                24,
                0,
                client_state.stats[STATISTIC_ARMOR],
                3,
                static_cast<int32_t>(client_state.stats[STATISTIC_ARMOR] <= 25)
            );
            if (client_state.items & ITEM_ARMOR_3) {
                status_bar_picture_draw(0, 0, status_bar_armor[2]);
            } else if (client_state.items & ITEM_ARMOR_2) {
                status_bar_picture_draw(0, 0, status_bar_armor[1]);
            } else if (client_state.items & ITEM_ARMOR_1) {
                status_bar_picture_draw(0, 0, status_bar_armor[0]);
            }
        }
    }
}

static void status_bar_ammo_icon_draw(void) {
    assert_true(array_count(status_bar_ammo) == 4);
    assert_true(array_count(rogue_status_bar_ammo) == 3);
    // ammo icon
    if (rogue) {
        if (client_state.items & ROGUE_ITEM_SHELLS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[0]);
        } else if (client_state.items & ROGUE_ITEM_NAILS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[1]);
        } else if (client_state.items & ROGUE_ITEM_ROCKETS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[2]);
        } else if (client_state.items & ROGUE_ITEM_CELLS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[3]);
        } else if (client_state.items & ROGUE_ITEM_LAVA_NAILS) {
            status_bar_picture_draw(224, 0, rogue_status_bar_ammo[0]);
        } else if (client_state.items & ROGUE_ITEM_PLASMA_AMMO) {
            status_bar_picture_draw(224, 0, rogue_status_bar_ammo[1]);
        } else if (client_state.items & ROGUE_ITEM_MULTI_ROCKETS) {
            status_bar_picture_draw(224, 0, rogue_status_bar_ammo[2]);
        }
    } else {
        if (client_state.items & ITEM_SHELLS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[0]);
        } else if (client_state.items & ITEM_NAILS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[1]);
        } else if (client_state.items & ITEM_ROCKETS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[2]);
        } else if (client_state.items & ITEM_CELLS) {
            status_bar_picture_draw(224, 0, status_bar_ammo[3]);
        }
    }
}

static void status_bar_panel_draw(void) {
    assert_true(status_bar_lines > 0);
    assert_true(STATISTIC_AMMO < array_count(client_state.stats));
    status_bar_picture_draw(0, 0, status_bar_background);

    status_bar_keys_draw();
    status_bar_armor_draw();

    // face
    status_bar_face_draw();

    // health
    assert_true(STATISTIC_HEALTH >= 0);
    assert_true(STATISTIC_HEALTH < array_count(client_state.stats));
    status_bar_number_draw(
        136,
        0,
        client_state.stats[STATISTIC_HEALTH],
        3,
        static_cast<int32_t>(client_state.stats[STATISTIC_HEALTH] <= 25)
    );

    status_bar_ammo_icon_draw();

    assert_true(STATISTIC_AMMO >= 0);
    assert_true(STATISTIC_AMMO < array_count(client_state.stats));
    status_bar_number_draw(
        248,
        0,
        client_state.stats[STATISTIC_AMMO],
        3,
        static_cast<int32_t>(client_state.stats[STATISTIC_AMMO] <= 10)
    );
}

/*
===============
status_bar_draw
===============
*/
void status_bar_draw(void) {
    assert_true(status_bar_lines >= 0);
    assert_true(video.pages_count > 0);
    if (float_is_exactly(screen_console_current, static_cast<float>(video.height))) {
        return; // console is full screen
    }

    if (status_bar_updates >= video.pages_count) {
        return;
    }

    screen_copy_everything = 1;

    status_bar_updates++;

    if (status_bar_lines && video.width > 320) {
        draw_tile_clear(
            0,
            static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines)),
            static_cast<int32_t>(video.width),
            status_bar_lines
        );
    }

    if (status_bar_lines > 24) {
        status_bar_inventory_draw();
        if (client_state.clients_max != 1) {
            status_bar_frags_draw();
        }
    }

    if (status_bar_show_scores || client_state.stats[STATISTIC_HEALTH] <= 0) {
        status_bar_picture_draw(0, 0, status_bar_score_bar);
        status_bar_scoreboard_draw();
        status_bar_updates = 0;
    } else if (status_bar_lines) {
        status_bar_panel_draw();
    }

    if (video.width > 320) {
        if (client_state.game_type == GAME_DEATHMATCH) {
            status_bar_mini_deathmatch_overlay();
        }
    }
}

//=============================================================================

/*
==================
status_bar_intermission_number

==================
*/
static void status_bar_intermission_number(
    int32_t x, int32_t y, int32_t number, int32_t digits, int32_t color
) {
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

    for (int32_t drawn = 0; loop_iteration_check(*pointer != 0, drawn, sizeof(string));
         drawn++, pointer++, x += 24) {
        if (*pointer == '-') {
            frame = STATISTIC_MINUS;
        } else {
            frame = *pointer - '0';
        }

        assert_true(color >= 0);
        assert_true(color < array_count(status_bar_numbers));
        assert_true(frame >= 0);
        assert_true(frame < array_count(status_bar_numbers[color]));
        draw_picture_transparent(x, y, status_bar_numbers[color][frame]);
    }
}

/*
==================
status_bar_deathmatch_overlay

==================
*/
void status_bar_deathmatch_overlay(void) {
    assert_true(client_state.clients_max <= SCOREBOARD_MAX);
    assert_true(video.width >= 320);
    quake_picture_t *picture;
    int32_t i;
    int32_t k;
    int32_t length;
    int32_t x;
    int32_t y;
    char number[12];
    scoreboard_t *score;

    screen_copy_everything = 1;
    screen_full_update = 0;

    picture = draw_picture_cache("gfx/ranking.lmp");
    menu_picture_draw((320 - picture->width) / 2, 8, picture);

    // scores
    status_bar_frags_sort();

    // draw the text
    length = scoreboard_lines;

    x = static_cast<int32_t>(80 + ((video.width - 320) >> 1));
    y = 40;
    for (i = 0; i < loop_bound_check(length, SCOREBOARD_MAX); i++) {
        k = frag_sort[i];
        score = &client_state.scores[k];
        if (!score->name[0]) {
            continue;
        }

        // draw background
        int32_t top = status_bar_color_for_map(score->colors & 0xf0);
        int32_t bottom = status_bar_color_for_map((score->colors & 15) << 4);

        draw_fill(x, y, 40, 4, top);
        draw_fill(x, y + 4, 40, 4, bottom);

        // draw number
        // the text is cut to the buffer size; the length is not needed
        (void)snprintf(number, sizeof(number), "%3i", score->frags);

        draw_character(x + 8, y, number[0]);
        draw_character(x + 16, y, number[1]);
        draw_character(x + 24, y, number[2]);

        if (k == client_state.view_entity - 1) {
            draw_character(x - 8, y, 12);
        }

        // draw name
        draw_string(x + 64, y, score->name);

        y += 10;
    }
}

// First scoreboard line to show so that our own line is in the middle.
[[nodiscard]] static int32_t status_bar_overlay_first_line(int32_t lines_count) {
    assert_true(lines_count >= 3);
    assert_true(scoreboard_lines <= SCOREBOARD_MAX);
    int32_t i;
    //find us
    for (i = 0; i < loop_bound_check(scoreboard_lines, SCOREBOARD_MAX); i++) {
        if (frag_sort[i] == client_state.view_entity - 1) {
            break;
        }
    }

    if (i == scoreboard_lines) { // we're not there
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

static void
status_bar_overlay_line_draw(const scoreboard_t *score, bool is_self, int32_t x, int32_t y) {
    assert_true(score != nullptr);
    assert_true(x >= 0 && y >= 0);
    // draw background
    int32_t top = status_bar_color_for_map(score->colors & 0xf0);
    int32_t bottom = status_bar_color_for_map((score->colors & 15) << 4);

    draw_fill(x, y + 1, 40, 3, top);
    draw_fill(x, y + 4, 40, 4, bottom);

    // draw number
    char number[12];
    // the text is cut to the buffer size; the length is not needed
    (void)snprintf(number, sizeof(number), "%3i", score->frags);

    draw_character(x + 8, y, number[0]);
    draw_character(x + 16, y, number[1]);
    draw_character(x + 24, y, number[2]);

    if (is_self) {
        draw_character(x, y, 16);
        draw_character(x + 32, y, 17);
    }

    // draw name
    draw_string(x + 48, y, score->name);
}

/*
==================
status_bar_deathmatch_overlay

==================
*/
void status_bar_mini_deathmatch_overlay(void) {
    if (video.width < 512 || !status_bar_lines) {
        return;
    }

    screen_copy_everything = 1;
    screen_full_update = 0;

    // scores
    status_bar_frags_sort();

    // draw the text
    int32_t y = static_cast<int32_t>(video.height - static_cast<uint32_t>(status_bar_lines));
    int32_t lines_count = status_bar_lines / 8;
    if (lines_count < 3) {
        return;
    }

    int32_t x = 324;
    for (int32_t i = status_bar_overlay_first_line(lines_count);
         i < loop_bound_check(scoreboard_lines, SCOREBOARD_MAX) &&
         static_cast<uint32_t>(y) < video.height - 8;
         i++) {
        assert_true(i >= 0);
        assert_true(i < array_count(frag_sort));
        int32_t k = frag_sort[i];
        scoreboard_t *score = &client_state.scores[k];
        if (!score->name[0]) {
            continue;
        }

        status_bar_overlay_line_draw(score, k == client_state.view_entity - 1, x, y);

        y += 8;
    }
}

/*
==================
status_bar_intermission_overlay

==================
*/
void status_bar_intermission_overlay(void) {
    quake_picture_t *picture;
    int32_t digits;
    int32_t number;

    screen_copy_everything = 1;
    screen_full_update = 0;

    if (client_state.game_type == GAME_DEATHMATCH) {
        status_bar_deathmatch_overlay();
        return;
    }

    picture = draw_picture_cache("gfx/complete.lmp");
    draw_picture(64, 24, picture);

    picture = draw_picture_cache("gfx/inter.lmp");
    draw_picture_transparent(0, 56, picture);

    // time
    digits = client_state.completed_time / 60;
    status_bar_intermission_number(160, 64, digits, 3, 0);
    number = client_state.completed_time - digits * 60;
    draw_picture_transparent(234, 64, status_bar_colon);
    assert_true((number / 10) >= 0);
    assert_true((number / 10) < array_count(status_bar_numbers[0]));
    draw_picture_transparent(246, 64, status_bar_numbers[0][number / 10]);
    draw_picture_transparent(266, 64, status_bar_numbers[0][number % 10]);

    assert_true(STATISTIC_SECRETS >= 0);
    assert_true(STATISTIC_SECRETS < array_count(client_state.stats));
    status_bar_intermission_number(160, 104, client_state.stats[STATISTIC_SECRETS], 3, 0);
    draw_picture_transparent(232, 104, status_bar_slash);
    assert_true(STATISTIC_TOTAL_SECRETS >= 0);
    assert_true(STATISTIC_TOTAL_SECRETS < array_count(client_state.stats));
    status_bar_intermission_number(240, 104, client_state.stats[STATISTIC_TOTAL_SECRETS], 3, 0);

    assert_true(STATISTIC_MONSTERS >= 0);
    assert_true(STATISTIC_MONSTERS < array_count(client_state.stats));
    status_bar_intermission_number(160, 144, client_state.stats[STATISTIC_MONSTERS], 3, 0);
    draw_picture_transparent(232, 144, status_bar_slash);
    assert_true(STATISTIC_TOTAL_MONSTERS >= 0);
    assert_true(STATISTIC_TOTAL_MONSTERS < array_count(client_state.stats));
    status_bar_intermission_number(240, 144, client_state.stats[STATISTIC_TOTAL_MONSTERS], 3, 0);
}

/*
==================
status_bar_finale_overlay

==================
*/
void status_bar_finale_overlay(void) {
    assert_true(video.width >= 320);
    assert_true(client_state.intermission == 2);
    quake_picture_t *picture;

    screen_copy_everything = 1;

    picture = draw_picture_cache("gfx/finale.lmp");
    draw_picture_transparent(
        static_cast<int32_t>((video.width - static_cast<uint32_t>(picture->width)) / 2), 16, picture
    );
}
