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
// view.c -- player eye positioning

#include "quake_definitions.h"
#include "render_local.h"

/*

The view is allowed to move slightly from it's true position for bobbing,
but if it exceeds 8 pixels linear distance (spherical, not box), the list of
entities sent from the server may not include everything in the pvs, especially
when crossing a water boudnary.

*/

console_variable_t lcd_x = {"lcd_x", "0"}; // FIXME: make this work sometime...

static console_variable_t client_roll_speed = {"cl_rollspeed", "200"};
static console_variable_t client_roll_angle = {"cl_rollangle", "2.0"};

static console_variable_t client_bob = {"cl_bob", "0.02", false};
static console_variable_t client_bob_cycle = {"cl_bobcycle", "0.6", false};
static console_variable_t client_bob_up = {"cl_bobup", "0.5", false};

static console_variable_t view_kick_time = {"v_kicktime", "0.5", false};
static console_variable_t view_kick_roll = {"v_kickroll", "0.6", false};
static console_variable_t view_kick_pitch = {"v_kickpitch", "0.6", false};

static console_variable_t view_idle_yaw_cycle = {"v_iyaw_cycle", "2", false};
static console_variable_t view_idle_roll_cycle = {"v_iroll_cycle", "0.5", false};
static console_variable_t view_idle_pitch_cycle = {"v_ipitch_cycle", "1", false};
static console_variable_t view_idle_yaw_level = {"v_iyaw_level", "0.3", false};
static console_variable_t view_idle_roll_level = {"v_iroll_level", "0.1", false};
static console_variable_t view_idle_pitch_level = {"v_ipitch_level", "0.3", false};

static console_variable_t view_idle_scale = {"v_idlescale", "0", false};

console_variable_t crosshair = {"crosshair", "0", true};
console_variable_t crosshair_color = {"crosshaircolor", "79", true};

console_variable_t client_crosshair_x = {"cl_crossx", "0", true};
console_variable_t client_crosshair_y = {"cl_crossy", "0", true};

static console_variable_t gl_color_shift_percent = {"gl_cshiftpercent", "100", false};

static console_variable_t view_content_blend = {"v_contentblend", "1", false};

static float view_damage_time, view_damage_roll, view_damage_pitch;

extern int32_t input_forward, input_forward_2, input_back;

static frame_t *view_frame;
static player_state_t *view_message;

/*
===============
view_roll_from_velocity_calculate

===============
*/
float view_roll_from_velocity_calculate(vector_3_t angles, vector_3_t velocity) {
    assert_true(angles != nullptr && velocity != nullptr);
    assert_true(angles != velocity);
    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    float sign;
    float side;
    float value;

    angle_vectors(angles, forward, right, up);
    side = vector_dot(velocity, right);
    sign = side < 0 ? -1 : 1;
    side = static_cast<float>(fabs(static_cast<double>(side)));

    value = client_roll_angle.value;

    if (side < client_roll_speed.value) {
        side = side * value / client_roll_speed.value;
    } else {
        side = value;
    }

    return side * sign;
}

/*
===============
view_bob_calculate

===============
*/
[[nodiscard]] static float view_bob_calculate(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(host_frame_time >= 0.0);
    static double bob_time;
    static float bob;
    float cycle;

    if (client_state.spectator) {
        return 0;
    }

    if (on_ground == -1) {
        return bob; // just use old value
    }

    bob_time += host_frame_time;
    cycle = static_cast<float>(
        bob_time - static_cast<double>(
                       static_cast<float>(static_cast<int32_t>(
                           bob_time / static_cast<double>(client_bob_cycle.value)
                       )) *
                       client_bob_cycle.value
                   )
    );
    cycle /= client_bob_cycle.value;
    if (cycle < client_bob_up.value) {
        cycle = static_cast<float>(
            M_PI * static_cast<double>(cycle) / static_cast<double>(client_bob_up.value)
        );
    } else {
        cycle = static_cast<float>(
            M_PI + M_PI * (static_cast<double>(cycle - client_bob_up.value)) /
                       (1.0 - static_cast<double>(client_bob_up.value))
        );
    }

    // bob is proportional to simulated velocity in the xy plane
    // (don't count Z, or jumping messes it up)

    bob = static_cast<float>(
        sqrt(
            static_cast<double>(
                client_state.simulated_velocity[0] * client_state.simulated_velocity[0] +
                client_state.simulated_velocity[1] * client_state.simulated_velocity[1]
            )
        ) *
        static_cast<double>(client_bob.value)
    );
    bob = static_cast<float>(
        static_cast<double>(bob) * 0.3 +
        static_cast<double>(bob) * 0.7 * sin(static_cast<double>(cycle))
    );
    if (bob > 4) {
        bob = 4;
    } else if (bob < -7) {
        bob = -7;
    }
    return bob;
}

//=============================================================================

static console_variable_t view_center_move = {"v_centermove", "0.15", false};
static console_variable_t view_center_speed = {"v_centerspeed", "500"};

void view_pitch_drift_start(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(client_state.drift_move >= 0.0F);
    if (float_is_exactly(client_state.stop_last, client_state.time)) {
        return; // something else is keeping it from drifting
    }
    if (client_state.no_drift || !static_cast<bool>(client_state.pitch_velocity)) {
        client_state.pitch_velocity = view_center_speed.value;
        client_state.no_drift = false;
        client_state.drift_move = 0;
    }
}

void view_pitch_drift_stop(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(host_frame_time >= 0.0);
    client_state.stop_last = client_state.time;
    client_state.no_drift = true;
    client_state.pitch_velocity = 0;
}

/*
===============
view_drift_pitch

Moves the client pitch angle towards the ideal pitch sent by the server.

If the user is adjusting pitch manually, either with lookup/lookdown,
mlook and mouse, or klook and keyboard, pitch drifting is constantly stopped.

Drifting is enabled when the center view key is hit, mlook is released and
lookspring is non 0, or when 
===============
*/
static void view_drift_pitch(void) {
    assert_true(view_message != nullptr && view_frame != nullptr);
    assert_true(host_frame_time >= 0.0);
    float delta;
    float move;

    if (view_message->on_ground == -1 || client_static.demo_playback) {
        client_state.drift_move = 0;
        client_state.pitch_velocity = 0;
        return;
    }

    // don't count small mouse motion
    if (client_state.no_drift) {
        if (abs(client_state
                    .frames[(client_static.network_channel.outgoing_sequence - 1) & UPDATE_MASK]
                    .command.forward_move) < 200) {
            client_state.drift_move = 0;
        } else {
            client_state.drift_move = static_cast<float>(
                static_cast<double>(client_state.drift_move) + (host_frame_time)
            );
        }

        if (client_state.drift_move > view_center_move.value) {
            view_pitch_drift_start();
        }
        return;
    }

    delta = 0 - client_state.view_angles[ANGLE_PITCH];

    if (!static_cast<bool>(delta)) {
        client_state.pitch_velocity = 0;
        return;
    }

    move = static_cast<float>(host_frame_time * static_cast<double>(client_state.pitch_velocity));
    client_state.pitch_velocity = static_cast<float>(
        static_cast<double>(client_state.pitch_velocity) +
        (host_frame_time * static_cast<double>(view_center_speed.value))
    );

    //console_printf ("move: %f (%f)\n", move, host_frame_time);

    if (delta > 0) {
        if (move > delta) {
            client_state.pitch_velocity = 0;
            move = delta;
        }
        client_state.view_angles[ANGLE_PITCH] += move;
    } else if (delta < 0) {
        if (move > -delta) {
            client_state.pitch_velocity = 0;
            move = -delta;
        }
        client_state.view_angles[ANGLE_PITCH] -= move;
    }
}

/*
============================================================================== 
 
						PALETTE FLASHES 
 
============================================================================== 
*/

static color_shift_t color_shift_empty = {{130, 80, 50}, 0};
static color_shift_t color_shift_water = {{130, 80, 50}, 128};
static color_shift_t color_shift_slime = {{0, 25, 5}, 150};
static color_shift_t color_shift_lava = {{255, 80, 0}, 150};

console_variable_t view_gamma = {"gamma", "1", true};

static uint8_t gamma_table[256]; // palette is sent through this

static uint8_t ramps[3][256];
float view_blend[4]; // rgba 0.0 - 1.0

static void gamma_table_build(float value) {
    assert_true(value > -1000.0F && value < 1000.0F);
    int32_t i;
    int32_t information;

    if (static_cast<double>(value) == 1.0) {
        for (i = 0; i < 256; i++) {
            gamma_table[i] = static_cast<uint8_t>(i);
        }
        return;
    }

    for (i = 0; i < 256; i++) {
        information =
            // NOLINTNEXTLINE(bugprone-incorrect-roundings): round-half-up of a non-negative value, as the original computed it
            static_cast<int32_t>(255 * pow((i + 0.5) / 255.5, static_cast<double>(value)) + 0.5);
        if (information < 0) {
            information = 0;
        }
        if (information > 255) {
            information = 255;
        }
        gamma_table[i] = static_cast<uint8_t>(information);
    }
    // the last entry maps full intensity to itself for every gamma
    assert_true(gamma_table[255] == 255);
}

/*
=================
view_gamma_check
=================
*/
[[nodiscard]] static bool view_gamma_check(void) {
    assert_true(view_gamma.value > -1000.0F && view_gamma.value < 1000.0F);
    assert_true(video.pages_count >= 0);
    static float gamma_value_old;

    if (float_is_exactly(view_gamma.value, gamma_value_old)) {
        return false;
    }
    gamma_value_old = view_gamma.value;

    gamma_table_build(view_gamma.value);
    assert_true(gamma_table[255] == 255);
    video.recalculate_refresh_definition = true; // force a surface cache flush

    return true;
}

// Red for flesh damage, brownish when armor soaked some of it.
static void view_damage_color_set(int32_t armor, int32_t blood) {
    assert_true(armor >= 0 && armor <= 255);
    assert_true(blood >= 0 && blood <= 255);
    if (armor > blood) {
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[0] = 200;
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[1] = 100;
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[2] = 100;
    } else if (armor) {
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[0] = 220;
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[1] = 50;
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[2] = 50;
    } else {
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[0] = 255;
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[1] = 0;
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].destination_color[2] = 0;
    }
}

/*
===============
view_damage_parse
===============
*/
void view_damage_parse(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(host_frame_time >= 0.0);
    const int32_t armor = message_byte_read();
    const int32_t blood = message_byte_read();
    // message_byte_read gives -1 past the end of the message
    assert_true(armor >= 0 && armor <= 255 && blood >= 0 && blood <= 255);
    vector_3_t from;
    for (int32_t i = 0; i < 3; i++) {
        from[i] = message_coordinate_read();
    }

    float count = static_cast<float>(blood * 0.5 + armor * 0.5);
    if (count < 10) {
        count = 10;
    }

    client_state.face_animation_time =
        static_cast<float>(client_state.time + 0.2); // but status_bar face into pain frame

    client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent = static_cast<int32_t>(
        static_cast<float>(client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent) + (3 * count)
    );
    if (client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent < 0) {
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent = 0;
    }
    if (client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent > 150) {
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent = 150;
    }

    view_damage_color_set(armor, blood);

    //
    // calculate view angle kicks
    //
    vector_subtract(from, client_state.simulated_origin, from);
    vector_normalize_direction(from);

    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    angle_vectors(client_state.simulated_angles, forward, right, up);

    float side = vector_dot(from, right);
    view_damage_roll = count * side * view_kick_roll.value;

    side = vector_dot(from, forward);
    view_damage_pitch = count * side * view_kick_pitch.value;

    view_damage_time = view_kick_time.value;
}

/*
==================
view_color_shift_command
==================
*/
void view_color_shift_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(1) != nullptr);
    color_shift_empty.destination_color[0] = string_integer_parse(command_argument_get(1));
    color_shift_empty.destination_color[1] = string_integer_parse(command_argument_get(2));
    color_shift_empty.destination_color[2] = string_integer_parse(command_argument_get(3));
    color_shift_empty.percent = string_integer_parse(command_argument_get(4));
}

/*
==================
view_bonus_flash_command

When you run over an item, the server sends this command
==================
*/
void view_bonus_flash_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(client_state.time >= 0.0);
    client_state.color_shifts[COLOR_SHIFT_BONUS].destination_color[0] = 215;
    client_state.color_shifts[COLOR_SHIFT_BONUS].destination_color[1] = 186;
    client_state.color_shifts[COLOR_SHIFT_BONUS].destination_color[2] = 69;
    client_state.color_shifts[COLOR_SHIFT_BONUS].percent = 50;
}

/*
=============
view_contents_color_set

Underwater, lava, etc each has a color shift
=============
*/
void view_contents_color_set(int32_t contents) {
    assert_true(contents < 0);
    assert_true(contents > -100);
    if (!static_cast<bool>(view_content_blend.value)) {
        client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_empty;
        return;
    }

    switch (contents) {
        case CONTENTS_EMPTY:
            client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_empty;
            break;
        case CONTENTS_LAVA:
            client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_lava;
            break;
        case CONTENTS_SOLID:
        case CONTENTS_SLIME:
            client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_slime;
            break;
        default:
            client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_water;
    }
}

/*
=============
view_powerup_color_shift_calculate
=============
*/
static void view_powerup_color_shift_calculate(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent >= 0);
    if (client_state.stats[STAT_ITEMS] & ITEM_QUAD) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 255;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 30;
    } else if (client_state.stats[STAT_ITEMS] & ITEM_SUIT) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 255;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 20;
    } else if (client_state.stats[STAT_ITEMS] & ITEM_INVISIBILITY) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 100;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 100;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 100;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 100;
    } else if (client_state.stats[STAT_ITEMS] & ITEM_INVULNERABILITY) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 255;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 255;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 30;
    } else {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 0;
    }
}

/*
=============
view_blend_calculate
=============
*/
void view_blend_calculate(void) {
    assert_true(
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent >= 0 &&
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent <= 150
    );
    assert_true(
        client_state.color_shifts[COLOR_SHIFT_BONUS].percent >= 0 &&
        client_state.color_shifts[COLOR_SHIFT_BONUS].percent <= 50
    );
    float ratio = 0;
    float value = 0;
    float second = 0;
    float first = 0;

    for (int32_t j = 0; j < COLOR_SHIFTS_COUNT; j++) {
        if (!static_cast<bool>(gl_color_shift_percent.value)) {
            continue;
        }

        float alpha = static_cast<float>(
            ((static_cast<double>(
                 static_cast<float>(client_state.color_shifts[j].percent) *
                 gl_color_shift_percent.value
             )) /
             100.0) /
            255.0
        );

        //		a2 = (client_state.color_shifts[j].percent/2)/255.0;
        if (!static_cast<bool>(alpha)) {
            continue;
        }
        first = first + alpha * (1 - first);
        //console_printf ("j:%i a:%f\n", j, a);
        alpha = alpha / first;
        ratio = ratio * (1 - alpha) +
                static_cast<float>(client_state.color_shifts[j].destination_color[0]) * alpha;
        value = value * (1 - alpha) +
                static_cast<float>(client_state.color_shifts[j].destination_color[1]) * alpha;
        second = second * (1 - alpha) +
                 static_cast<float>(client_state.color_shifts[j].destination_color[2]) * alpha;
    }

    view_blend[0] = static_cast<float>(static_cast<double>(ratio) / 255.0);
    view_blend[1] = static_cast<float>(static_cast<double>(value) / 255.0);
    view_blend[2] = static_cast<float>(static_cast<double>(second) / 255.0);
    view_blend[3] = first;
    if (view_blend[3] > 1) {
        view_blend[3] = 1;
    }
    if (view_blend[3] < 0) {
        view_blend[3] = 0;
    }
}

// Remembers the color shifts that changed since the last frame. True when
// any did, so the palette needs a rebuild.
[[nodiscard]] static bool view_color_shifts_previous_update(void) {
    assert_true(host_base_palette != nullptr);
    assert_true(client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent >= 0);
    bool item_new = false;

    for (int32_t i = 0; i < COLOR_SHIFTS_COUNT; i++) {
        if (client_state.color_shifts[i].percent != client_state.color_shifts_previous[i].percent) {
            item_new = true;
            client_state.color_shifts_previous[i].percent = client_state.color_shifts[i].percent;
        }
        for (int32_t j = 0; j < 3; j++) {
            if (client_state.color_shifts[i].destination_color[j] !=
                client_state.color_shifts_previous[i].destination_color[j]) {
                item_new = true;
                client_state.color_shifts_previous[i].destination_color[j] =
                    client_state.color_shifts[i].destination_color[j];
            }
        }
    }
    return item_new;
}

// The damage and bonus flashes fade out over time.
static void view_color_shifts_decay(void) {
    assert_true(host_frame_time >= 0.0);
    assert_true(client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent >= 0);
    // drop the damage value
    client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent = static_cast<int32_t>(
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent - (host_frame_time * 150)
    );
    if (client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent <= 0) {
        client_state.color_shifts[COLOR_SHIFT_DAMAGE].percent = 0;
    }

    // drop the bonus value
    client_state.color_shifts[COLOR_SHIFT_BONUS].percent = static_cast<int32_t>(
        client_state.color_shifts[COLOR_SHIFT_BONUS].percent - (host_frame_time * 100)
    );
    if (client_state.color_shifts[COLOR_SHIFT_BONUS].percent <= 0) {
        client_state.color_shifts[COLOR_SHIFT_BONUS].percent = 0;
    }
}

// Fills the gamma corrected color ramps from the blend color.
static void view_ramps_calculate(void) {
    assert_true(host_frame_time >= 0.0);
    assert_true(host_base_palette != nullptr);
    float first = view_blend[3];
    const float ratio = 255 * view_blend[0] * first;
    const float value = 255 * view_blend[1] * first;
    const float second = 255 * view_blend[2] * first;

    first = 1 - first;
    for (int32_t i = 0; i < 256; i++) {
        int32_t red_integer = static_cast<int32_t>(static_cast<float>(i) * first + ratio);
        int32_t green_integer = static_cast<int32_t>(static_cast<float>(i) * first + value);
        int32_t blue_integer = static_cast<int32_t>(static_cast<float>(i) * first + second);
        if (red_integer > 255) {
            red_integer = 255;
        }
        if (green_integer > 255) {
            green_integer = 255;
        }
        if (blue_integer > 255) {
            blue_integer = 255;
        }

        assert_true(red_integer >= 0 && red_integer <= 255);
        assert_true(green_integer >= 0 && green_integer <= 255);
        assert_true(blue_integer >= 0 && blue_integer <= 255);
        ramps[0][i] = gamma_table[red_integer];
        ramps[1][i] = gamma_table[green_integer];
        ramps[2][i] = gamma_table[blue_integer];
    }
}

/*
=============
view_palette_update
=============
*/
void view_palette_update(void) {
    assert_true(host_base_palette != nullptr);
    assert_true(host_frame_time >= 0.0);
    view_powerup_color_shift_calculate();

    const bool item_new = view_color_shifts_previous_update();

    view_color_shifts_decay();

    const bool force = view_gamma_check();
    if (!item_new && !force) {
        return;
    }

    view_blend_calculate();

    //console_printf("b: %4.2f %4.2f %4.2f %4.6f\n", view_blend[0],	view_blend[1],	view_blend[2],	view_blend[3]);

    view_ramps_calculate();

    uint8_t *base_palette = host_base_palette;
    uint8_t palette[768];
    uint8_t *palette_new = palette;

    for (int32_t i = 0; i < 256; i++) {
        const int32_t red_integer = base_palette[0];
        const int32_t green_integer = base_palette[1];
        const int32_t blue_integer = base_palette[2];
        base_palette += 3;

        palette_new[0] = ramps[0][red_integer];
        palette_new[1] = ramps[1][green_integer];
        palette_new[2] = ramps[2][blue_integer];
        palette_new += 3;
    }

    video_shift_palette(palette);
}

/* 
============================================================================== 
 
						VIEW RENDERING 
 
============================================================================== 
*/

[[nodiscard]] static float angle_delta(float first) {
    assert_true(first >= -1.0e9F && first <= 1.0e9F);
    first = angle_modulo(first);
    if (first > 180) {
        first -= 360;
    }
    assert_true(first > -180.0F && first <= 180.0F);
    return first;
}

// The gun lags the view by at most 10 degrees.
[[nodiscard]] static float gun_angle_limit(float angle) {
    assert_true(angle >= -1.0e9F && angle <= 1.0e9F);
    assert_true(host_frame_time >= 0.0);
    if (angle > 10) {
        angle = 10;
    }
    if (angle < -10) {
        angle = -10;
    }
    return angle;
}

// Moves from the old angle toward the new one by at most move.
[[nodiscard]] static float gun_angle_slew(float angle, float old, float move) {
    assert_true(move >= 0.0F);
    assert_true(old >= -10.0F && old <= 10.0F);
    if (angle > old) {
        if (old + move < angle) {
            angle = old + move;
        }
    } else {
        if (old - move > angle) {
            angle = old - move;
        }
    }
    return angle;
}

/*
==================
gun_angle_calculate
==================
*/
static void gun_angle_calculate(void) {
    assert_true(view_message != nullptr);
    assert_true(host_frame_time >= 0.0);
    static float yaw_old = 0;
    static float pitch_old = 0;

    float yaw = render_refresh_definition.view_angles[ANGLE_YAW];
    float pitch = -render_refresh_definition.view_angles[ANGLE_PITCH];

    yaw = static_cast<float>(
        static_cast<double>(angle_delta(yaw - render_refresh_definition.view_angles[ANGLE_YAW])) *
        0.4
    );
    yaw = gun_angle_limit(yaw);
    pitch = static_cast<float>(
        static_cast<double>(
            angle_delta(-pitch - render_refresh_definition.view_angles[ANGLE_PITCH])
        ) *
        0.4
    );
    pitch = gun_angle_limit(pitch);
    const float move = static_cast<float>(host_frame_time * 20);
    yaw = gun_angle_slew(yaw, yaw_old, move);
    pitch = gun_angle_slew(pitch, pitch_old, move);

    yaw_old = yaw;
    pitch_old = pitch;

    client_state.view_model_entity.angles[ANGLE_YAW] =
        render_refresh_definition.view_angles[ANGLE_YAW] + yaw;
    client_state.view_model_entity.angles[ANGLE_PITCH] =
        -(render_refresh_definition.view_angles[ANGLE_PITCH] + pitch);
}

/*
==============
view_offsets_bound
==============
*/
[[maybe_unused]] static void view_offsets_bound(void) {
    assert_true(
        client_state.simulated_origin[0] > -1.0e9F && client_state.simulated_origin[0] < 1.0e9F
    );
    assert_true(
        client_state.simulated_origin[2] > -1.0e9F && client_state.simulated_origin[2] < 1.0e9F
    );
    // absolutely bound refresh reletive to entity clipping hull
    // so the view can never be inside a solid wall

    if (render_refresh_definition.view_origin[0] < client_state.simulated_origin[0] - 14) {
        render_refresh_definition.view_origin[0] = client_state.simulated_origin[0] - 14;
    } else if (render_refresh_definition.view_origin[0] > client_state.simulated_origin[0] + 14) {
        render_refresh_definition.view_origin[0] = client_state.simulated_origin[0] + 14;
    }
    if (render_refresh_definition.view_origin[1] < client_state.simulated_origin[1] - 14) {
        render_refresh_definition.view_origin[1] = client_state.simulated_origin[1] - 14;
    } else if (render_refresh_definition.view_origin[1] > client_state.simulated_origin[1] + 14) {
        render_refresh_definition.view_origin[1] = client_state.simulated_origin[1] + 14;
    }
    if (render_refresh_definition.view_origin[2] < client_state.simulated_origin[2] - 22) {
        render_refresh_definition.view_origin[2] = client_state.simulated_origin[2] - 22;
    } else if (render_refresh_definition.view_origin[2] > client_state.simulated_origin[2] + 30) {
        render_refresh_definition.view_origin[2] = client_state.simulated_origin[2] + 30;
    }
}

/*
==============
view_idle_add

Idle swaying
==============
*/
static void view_idle_add(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(view_idle_roll_cycle.string != nullptr);
    render_refresh_definition.view_angles[ANGLE_ROLL] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_angles[ANGLE_ROLL]) +
        static_cast<double>(view_idle_scale.value) *
            sin(client_state.time * static_cast<double>(view_idle_roll_cycle.value)) *
            static_cast<double>(view_idle_roll_level.value)
    );
    render_refresh_definition.view_angles[ANGLE_PITCH] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_angles[ANGLE_PITCH]) +
        static_cast<double>(view_idle_scale.value) *
            sin(client_state.time * static_cast<double>(view_idle_pitch_cycle.value)) *
            static_cast<double>(view_idle_pitch_level.value)
    );
    render_refresh_definition.view_angles[ANGLE_YAW] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_angles[ANGLE_YAW]) +
        static_cast<double>(view_idle_scale.value) *
            sin(client_state.time * static_cast<double>(view_idle_yaw_cycle.value)) *
            static_cast<double>(view_idle_yaw_level.value)
    );

    client_state.view_model_entity.angles[ANGLE_ROLL] = static_cast<vector_component_t>(

        static_cast<double>(client_state.view_model_entity.angles[ANGLE_ROLL]) -
        static_cast<double>(view_idle_scale.value) *
            sin(client_state.time * static_cast<double>(view_idle_roll_cycle.value)) *
            static_cast<double>(view_idle_roll_level.value)

    );
    client_state.view_model_entity.angles[ANGLE_PITCH] = static_cast<vector_component_t>(
        static_cast<double>(client_state.view_model_entity.angles[ANGLE_PITCH]) -
        static_cast<double>(view_idle_scale.value) *
            sin(client_state.time * static_cast<double>(view_idle_pitch_cycle.value)) *
            static_cast<double>(view_idle_pitch_level.value)
    );
    client_state.view_model_entity.angles[ANGLE_YAW] = static_cast<vector_component_t>(
        static_cast<double>(client_state.view_model_entity.angles[ANGLE_YAW]) -
        static_cast<double>(view_idle_scale.value) *
            sin(client_state.time * static_cast<double>(view_idle_yaw_cycle.value)) *
            static_cast<double>(view_idle_yaw_level.value)
    );
}

/*
==============
view_roll_calculate

Roll is induced by movement and damage
==============
*/
static void view_roll_calculate(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(host_frame_time >= 0.0);
    float side;

    side = view_roll_from_velocity_calculate(
        client_state.simulated_angles, client_state.simulated_velocity
    );
    render_refresh_definition.view_angles[ANGLE_ROLL] += side;

    if (view_damage_time > 0) {
        render_refresh_definition.view_angles[ANGLE_ROLL] +=
            view_damage_time / view_kick_time.value * view_damage_roll;
        render_refresh_definition.view_angles[ANGLE_PITCH] +=
            view_damage_time / view_kick_time.value * view_damage_pitch;
        view_damage_time =
            static_cast<float>(static_cast<double>(view_damage_time) - (host_frame_time));
    }
}

/*
==================
view_intermission_refresh_definition_calculate

==================
*/
static void view_intermission_refresh_definition_calculate(void) {
    assert_true(client_state.intermission != 0);
    assert_true(client_state.time >= 0.0);
    client_entity_t *view;
    float old;

    // view is the weapon model
    view = &client_state.view_model_entity;

    vector_copy(client_state.simulated_origin, render_refresh_definition.view_origin);
    vector_copy(client_state.simulated_angles, render_refresh_definition.view_angles);
    view->model = NULL;

    // allways idle in intermission
    old = view_idle_scale.value;
    console_variable_float_set(&view_idle_scale, 1);
    view_idle_add();
    console_variable_float_set(&view_idle_scale, old);
}

// Fudges the gun around to keep the same amount of it visible with different
// field of view, and picks its model.
static void view_weapon_fudge(client_entity_t *view) {
    assert_true(view != nullptr);
    assert_true(view_message != nullptr);
    // fudge position around to keep amount of weapon visible
    // roughly equal with different FOV
    if (screen_view_size.integer == 110 || screen_view_size.integer == 90) {
        view->origin[2] += 1;
    } else if (screen_view_size.integer == 100) {
        view->origin[2] += 2;
    } else if (screen_view_size.integer == 80) {
        view->origin[2] =
            static_cast<vector_component_t>(static_cast<double>(view->origin[2]) + (0.5));
    }

    if (view_message->flags & (PLAYER_FLAG_GIB | PLAYER_FLAG_DEAD)) {
        view->model = NULL;
    } else {
        // the weapon model number is a statistic from the network
        assert_true(
            client_state.stats[STATISTIC_WEAPON] >= 0 &&
            client_state.stats[STATISTIC_WEAPON] < MODELS_MAX
        );
        view->model = client_state.model_precache[client_state.stats[STATISTIC_WEAPON]];
    }
}

// Smooths out stair step ups: the view lags the height the player climbed.
static void view_stair_steps_smooth(client_entity_t *view) {
    assert_true(view != nullptr);
    assert_true(view_message != nullptr);
    static float stair_height_old = 0;

    // smooth out stair step ups
    if ((view_message->on_ground != -1) &&
        (client_state.simulated_origin[2] - stair_height_old > 0)) {
        const float step_time = static_cast<float>(host_frame_time);

        stair_height_old += step_time * 80;
        if (stair_height_old > client_state.simulated_origin[2]) {
            stair_height_old = client_state.simulated_origin[2];
        }
        if (client_state.simulated_origin[2] - stair_height_old > 12) {
            stair_height_old = client_state.simulated_origin[2] - 12;
        }
        render_refresh_definition.view_origin[2] +=
            stair_height_old - client_state.simulated_origin[2];
        view->origin[2] += stair_height_old - client_state.simulated_origin[2];
    } else {
        stair_height_old = client_state.simulated_origin[2];
    }
}

// Never lets the view sit exactly on a node line.
static void view_origin_node_avoid(void) {
    assert_true(view_message != nullptr);
    assert_true(host_frame_time >= 0.0);
    // never let it sit exactly on a node line, because a water plane can
    // dissapear when viewed with the eye exactly on it.
    // the server protocol only specifies to 1/8 pixel, so add 1/16 in each axis
    render_refresh_definition.view_origin[0] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_origin[0]) + (1.0 / 16)
    );
    render_refresh_definition.view_origin[1] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_origin[1]) + (1.0 / 16)
    );
    render_refresh_definition.view_origin[2] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_origin[2]) + (1.0 / 16)
    );
}

// Raises the eye above the origin, or lowers it for a corpse.
static void view_height_add(void) {
    assert_true(view_message != nullptr);
    assert_true(host_frame_time >= 0.0);
    if (view_message->flags & PLAYER_FLAG_GIB) {
        render_refresh_definition.view_origin[2] += 8; // gib view height
    } else if (view_message->flags & PLAYER_FLAG_DEAD) {
        render_refresh_definition.view_origin[2] -= 16; // corpse view height
    } else {
        render_refresh_definition.view_origin[2] += 22; // view height
    }

    if (view_message->flags & PLAYER_FLAG_DEAD) { // PLAYER_FLAG_GIB will also set PLAYER_FLAG_DEAD
        render_refresh_definition.view_angles[ANGLE_ROLL] = 80; // dead view angle
    }
}

/*
==================
view_refresh_definition_calculate

==================
*/
static void view_refresh_definition_calculate(void) {
    assert_true(view_message != nullptr && view_frame != nullptr);
    assert_true(host_frame_time >= 0.0);

    view_drift_pitch();

    // view is the weapon model (only visible from inside body)
    client_entity_t *view = &client_state.view_model_entity;

    const float bob = view_bob_calculate();

    // refresh position from simulated origin
    vector_copy(client_state.simulated_origin, render_refresh_definition.view_origin);

    render_refresh_definition.view_origin[2] += bob;

    view_origin_node_avoid();

    vector_copy(client_state.simulated_angles, render_refresh_definition.view_angles);
    view_roll_calculate();
    view_idle_add();

    view_height_add();

    // offsets
    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    angle_vectors(client_state.simulated_angles, forward, right, up);

    // set up gun position
    vector_copy(client_state.simulated_angles, view->angles);

    gun_angle_calculate();

    vector_copy(client_state.simulated_origin, view->origin);
    view->origin[2] += 22;

    for (int32_t i = 0; i < 3; i++) {
        view->origin[i] = static_cast<vector_component_t>(
            static_cast<double>(view->origin[i]) + (static_cast<double>(forward[i] * bob) * 0.4)
        );
        //		view->origin[i] += right[i]*bob*0.4;
        //		view->origin[i] += up[i]*bob*0.8;
    }
    view->origin[2] += bob;

    view_weapon_fudge(view);
    view->frame = view_message->weapon_frame;
    view->color_map = video.color_map;

    // set up the refresh position
    render_refresh_definition.view_angles[ANGLE_PITCH] += client_state.punch_angle;

    view_stair_steps_smooth(view);
}

/*
=============
punch_angle_drop
=============
*/
static void punch_angle_drop(void) {
    assert_true(host_frame_time >= 0.0);
    assert_true(client_state.punch_angle >= -1.0e9F && client_state.punch_angle <= 1.0e9F);
    client_state.punch_angle =
        static_cast<float>(static_cast<double>(client_state.punch_angle) - (10 * host_frame_time));
    if (client_state.punch_angle < 0) {
        client_state.punch_angle = 0;
    }
}

/*
==================
view_render

The player's clipping box goes from (-16 -16 -24) to (16 16 32) from
the entity origin, so any view position inside that will be valid
==================
*/

void view_render(void) {
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    assert_true(client_static.state >= CLIENT_CONNECTION_STATE_DISCONNECTED);
    //	if (client_state.simulated_angles[ANGLE_ROLL])
    //		system_error ("client_state.simulated_angles[ANGLE_ROLL]");	// DEBUG
    client_state.simulated_angles[ANGLE_ROLL] = 0; // FIXME @@@

    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
        return;
    }

    view_frame =
        &client_state.frames[client_static.network_channel.incoming_sequence & UPDATE_MASK];
    view_message = &view_frame->player_state[client_state.player_number];

    punch_angle_drop();
    if (client_state.intermission) { // intermission / finale rendering
        view_intermission_refresh_definition_calculate();
    } else {
        view_refresh_definition_calculate();
    }

    render_dynamic_lights_push();
    render_view();
}

//============================================================================

/*
=============
view_initialize
=============
*/
void view_initialize(void) {
    assert_true(gamma_table[255] == 0);
    assert_true(command_argument_count_get() >= 0);
    command_add("v_cshift", COMMAND_VIEW_COLOR_SHIFT_COMMAND);
    command_add("bf", COMMAND_VIEW_BONUS_FLASH_COMMAND);
    command_add("centerview", COMMAND_VIEW_PITCH_DRIFT_START);

    console_variable_register(&view_center_move);
    console_variable_register(&view_center_speed);

    console_variable_register(&view_idle_yaw_cycle);
    console_variable_register(&view_idle_roll_cycle);
    console_variable_register(&view_idle_pitch_cycle);
    console_variable_register(&view_idle_yaw_level);
    console_variable_register(&view_idle_roll_level);
    console_variable_register(&view_idle_pitch_level);

    console_variable_register(&view_content_blend);

    console_variable_register(&view_idle_scale);
    console_variable_register(&crosshair_color);
    console_variable_register(&crosshair);
    console_variable_register(&client_crosshair_x);
    console_variable_register(&client_crosshair_y);
    console_variable_register(&gl_color_shift_percent);

    console_variable_register(&client_roll_speed);
    console_variable_register(&client_roll_angle);
    console_variable_register(&client_bob);
    console_variable_register(&client_bob_cycle);
    console_variable_register(&client_bob_up);

    console_variable_register(&view_kick_time);
    console_variable_register(&view_kick_roll);
    console_variable_register(&view_kick_pitch);

    gamma_table_build(1.0); // no gamma yet
    assert_true(gamma_table[255] == 255);
    console_variable_register(&view_gamma);
}
