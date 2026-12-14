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
// view.cpp -- player eye positioning

#include "quake_definitions.h"
#include "render_local.h"

/*

The view is allowed to move slightly from it's true position for bobbing,
but if it exceeds 8 pixels linear distance (spherical, not box), the list of
entities sent from the server may not include everything in the pvs, especially
when crossing a water boudnary.

*/

console_variable_t lcd_x = {"lcd_x", "0"};
static console_variable_t lcd_yaw = {"lcd_yaw", "0"};

static console_variable_t screen_offset_x = {"scr_ofsx", "0", false};
static console_variable_t screen_offset_y = {"scr_ofsy", "0", false};
static console_variable_t screen_offset_z = {"scr_ofsz", "0", false};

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
static console_variable_t client_crosshair_x = {"cl_crossx", "0", false};
static console_variable_t client_crosshair_y = {"cl_crossy", "0", false};

static console_variable_t gl_color_shift_percent = {"gl_cshiftpercent", "100", false};

static float view_damage_time, view_damage_roll, view_damage_pitch;

extern int32_t input_forward, input_forward_2, input_back;

/*
===============
view_roll_from_velocity_calculate

Used by view and server_user
===============
*/
static vector_3_t roll_forward, roll_right, roll_up;

[[nodiscard]] float view_roll_from_velocity_calculate(vector_3_t angles, vector_3_t velocity) {
    assert_true(angles != nullptr);
    assert_true(velocity != nullptr);

    float sign;
    float side;
    float value;

    angle_vectors(angles, roll_forward, roll_right, roll_up);
    side = vector_dot(velocity, roll_right);
    sign = side < 0 ? -1 : 1;
    side = static_cast<float>(fabs(static_cast<double>(side)));

    value = client_roll_angle.value;
    //	if (client_state.inwater)
    //		value *= 6;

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
    assert_true(host_frame_time >= 0);
    assert_true(client_state.time >= 0);
    float bob;
    float cycle;

    cycle = static_cast<float>(
        client_state.time - static_cast<double>(
                                static_cast<float>(static_cast<int32_t>(
                                    client_state.time / static_cast<double>(client_bob_cycle.value)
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

    // bob is proportional to velocity in the xy plane
    // (don't count Z, or jumping messes it up)

    bob = static_cast<float>(
        sqrt(
            static_cast<double>(
                client_state.velocity[0] * client_state.velocity[0] +
                client_state.velocity[1] * client_state.velocity[1]
            )
        ) *
        static_cast<double>(client_bob.value)
    );
    //console_printf ("speed: %5.1f\n", vector_length(client_state.velocity));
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
    assert_true(client_state.time >= 0);
    assert_true(view_center_speed.string != nullptr);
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
    assert_true(client_state.time >= 0);
    assert_true(host_frame_time >= 0);
    client_state.stop_last = client_state.time;
    client_state.no_drift = true;
    client_state.pitch_velocity = 0;
}

/*
===============
view_drift_pitch

Moves the client pitch angle towards client_state.idealpitch sent by the server.

If the user is adjusting pitch manually, either with lookup/lookdown,
mlook and mouse, or klook and keyboard, pitch drifting is constantly stopped.

Drifting is enabled when the center view key is hit, mlook is released and
lookspring is non 0, or when 
===============
*/
static void view_drift_pitch(void) {
    float delta;
    float move;

    if (noclip_angle_hack || !client_state.on_ground || client_static.demo_playback) {
        client_state.drift_move = 0;
        client_state.pitch_velocity = 0;
        return;
    }

    // don't count small mouse motion
    if (client_state.no_drift) {
        if (fabs(static_cast<double>(client_state.command.forward_move)) <
            static_cast<double>(client_forward_speed.value)) {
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

    assert_true(ANGLE_PITCH >= 0);
    assert_true(ANGLE_PITCH < array_count(client_state.view_angles));
    delta = client_state.idealpitch - client_state.view_angles[ANGLE_PITCH];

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

uint8_t gamma_table[256]; // palette is sent through this

uint8_t ramps[3][256];
float view_blend[4]; // rgba 0.0 - 1.0

static void gamma_table_build(float gamma) {
    assert_true(isfinite(gamma));
    int32_t i;
    int32_t information;

    if (static_cast<double>(gamma) == 1.0) {
        for (i = 0; i < 256; i++) {
            gamma_table[i] = static_cast<uint8_t>(i);
        }
        return;
    }

    for (i = 0; i < 256; i++) {
        information =
            // Adding 0.5 and truncating is the original rounding; lround rounds negative halves differently.
            // NOLINTNEXTLINE(bugprone-incorrect-roundings)
            static_cast<int32_t>(255 * pow((i + 0.5) / 255.5, static_cast<double>(gamma)) + 0.5);
        if (information < 0) {
            information = 0;
        }
        if (information > 255) {
            information = 255;
        }
        gamma_table[i] = static_cast<uint8_t>(information);
    }
    // the brightest input is mapped to the brightest output whatever the gamma
    assert_true(gamma_table[255] == 255);
}

/*
=================
view_gamma_check
=================
*/
[[nodiscard]] static bool view_gamma_check(void) {
    assert_true(video.recalculate_refresh_definition >= 0);
    assert_true(view_gamma.string != nullptr);
    static float old_gamma_value;

    if (float_is_exactly(view_gamma.value, old_gamma_value)) {
        return false;
    }
    old_gamma_value = view_gamma.value;

    gamma_table_build(view_gamma.value);
    video.recalculate_refresh_definition = 1; // force a surface cache flush

    return true;
}

/*
===============
view_damage_parse
===============
*/
// Tints the damage flash: bluish-red for armor hits, red for blood.
static void view_damage_color_set(int32_t armor, int32_t blood) {
    assert_true(armor >= 0 && armor <= 255);
    assert_true(blood >= 0 && blood <= 255);
    color_shift_t *shift = &client_state.color_shifts[COLOR_SHIFT_DAMAGE];
    if (armor > blood) {
        shift->destination_color[0] = 200;
        shift->destination_color[1] = 100;
        shift->destination_color[2] = 100;
    } else if (armor) {
        shift->destination_color[0] = 220;
        shift->destination_color[1] = 50;
        shift->destination_color[2] = 50;
    } else {
        shift->destination_color[0] = 255;
        shift->destination_color[1] = 0;
        shift->destination_color[2] = 0;
    }
}

void view_damage_parse(void) {
    int32_t armor = message_byte_read();
    int32_t blood = message_byte_read();
    vector_3_t from;
    for (int32_t i = 0; i < 3; i++) {
        from[i] = message_coordinate_read();
    }

    float count = static_cast<float>(blood * 0.5 + armor * 0.5);
    if (count < 10) {
        count = 10;
    }

    client_state.face_animation_time =
        static_cast<float>(client_state.time + 0.2); // but sbar face into pain frame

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
    assert_true(client_state.view_entity >= 0);
    assert_true(client_state.view_entity < array_count(client_entities));
    client_entity_t *entity = &client_entities[client_state.view_entity];

    vector_subtract(from, entity->origin, from);
    // only the direction is needed, not the length
    (void)vector_normalize(from);

    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    angle_vectors(entity->angles, forward, right, up);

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
    assert_true(command_argument_get(0) != nullptr);
    color_shift_empty.destination_color[0] = string_decimal_to_integer(command_argument_get(1));
    color_shift_empty.destination_color[1] = string_decimal_to_integer(command_argument_get(2));
    color_shift_empty.destination_color[2] = string_decimal_to_integer(command_argument_get(3));
    color_shift_empty.percent = string_decimal_to_integer(command_argument_get(4));
}

/*
==================
view_bonus_flash_command

When you run over an item, the server sends this command
==================
*/
void view_bonus_flash_command(void) {
    assert_true(client_state.color_shifts[COLOR_SHIFT_BONUS].percent >= 0);
    assert_true(client_state.color_shifts[COLOR_SHIFT_BONUS].percent <= 100);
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
    assert_true(client_state.time >= 0);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_CONNECTED);
    switch (contents) {
        case CONTENTS_EMPTY:
        case CONTENTS_SOLID:
            client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_empty;
            break;
        case CONTENTS_LAVA:
            client_state.color_shifts[COLOR_SHIFT_CONTENTS] = color_shift_lava;
            break;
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
    assert_true(client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent >= 0);
    assert_true(client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent <= 100);
    if (client_state.items & ITEM_QUAD) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 255;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 30;
    } else if (client_state.items & ITEM_SUIT) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 255;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 0;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 20;
    } else if (client_state.items & ITEM_INVISIBILITY) {
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[0] = 100;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[1] = 100;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].destination_color[2] = 100;
        client_state.color_shifts[COLOR_SHIFT_POWER_UP].percent = 100;
    } else if (client_state.items & ITEM_INVULNERABILITY) {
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
    assert_true(gl_color_shift_percent.string != nullptr);
    assert_true(video.width >= 320);
    float red;
    float green;
    float blue;
    float alpha;
    float value_2;
    int32_t j;

    red = 0;
    green = 0;
    blue = 0;
    alpha = 0;

    for (j = 0; j < COLOR_SHIFTS_COUNT; j++) {
        if (!static_cast<bool>(gl_color_shift_percent.value)) {
            continue;
        }

        value_2 = static_cast<float>(
            ((static_cast<double>(
                 static_cast<float>(client_state.color_shifts[j].percent) *
                 gl_color_shift_percent.value
             )) /
             100.0) /
            255.0
        );

        //		a2 = client_state.cshifts[j].percent/255.0;
        if (!static_cast<bool>(value_2)) {
            continue;
        }
        alpha = alpha + value_2 * (1 - alpha);
        //console_printf ("j:%i a:%f\n", j, a);
        value_2 = value_2 / alpha;
        red = red * (1 - value_2) +
              static_cast<float>(client_state.color_shifts[j].destination_color[0]) * value_2;
        green = green * (1 - value_2) +
                static_cast<float>(client_state.color_shifts[j].destination_color[1]) * value_2;
        blue = blue * (1 - value_2) +
               static_cast<float>(client_state.color_shifts[j].destination_color[2]) * value_2;
    }

    view_blend[0] = static_cast<float>(static_cast<double>(red) / 255.0);
    view_blend[1] = static_cast<float>(static_cast<double>(green) / 255.0);
    view_blend[2] = static_cast<float>(static_cast<double>(blue) / 255.0);
    view_blend[3] = alpha;
    if (view_blend[3] > 1) {
        view_blend[3] = 1;
    }
    if (view_blend[3] < 0) {
        view_blend[3] = 0;
    }
}

/*
=============
view_palette_update
=============
*/
// Remembers the color shifts of this frame; returns whether any of them changed.
[[nodiscard]] static bool view_color_shifts_track(void) {
    assert_true(COLOR_SHIFTS_COUNT > 0);
    assert_true(COLOR_SHIFT_DAMAGE < COLOR_SHIFTS_COUNT);
    bool new_item = false;

    for (int32_t i = 0; i < COLOR_SHIFTS_COUNT; i++) {
        if (client_state.color_shifts[i].percent != client_state.color_shifts_previous[i].percent) {
            new_item = true;
            client_state.color_shifts_previous[i].percent = client_state.color_shifts[i].percent;
        }
        for (int32_t j = 0; j < 3; j++) {
            if (client_state.color_shifts[i].destination_color[j] !=
                client_state.color_shifts_previous[i].destination_color[j]) {
                new_item = true;
                client_state.color_shifts_previous[i].destination_color[j] =
                    client_state.color_shifts[i].destination_color[j];
            }
        }
    }
    return new_item;
}

// Builds the gamma ramps that blend the palette with the view blend color.
static void view_ramps_build(void) {
    assert_true(view_blend[3] >= 0);
    assert_true(view_blend[3] <= 1);
    float alpha = view_blend[3];
    float red = 255 * view_blend[0] * alpha;
    float green = 255 * view_blend[1] * alpha;
    float blue = 255 * view_blend[2] * alpha;

    alpha = 1 - alpha;
    for (int32_t i = 0; i < 256; i++) {
        int32_t red_integer = static_cast<int32_t>(static_cast<float>(i) * alpha + red);
        int32_t green_integer = static_cast<int32_t>(static_cast<float>(i) * alpha + green);
        int32_t blue_integer = static_cast<int32_t>(static_cast<float>(i) * alpha + blue);
        if (red_integer > 255) {
            red_integer = 255;
        }
        if (green_integer > 255) {
            green_integer = 255;
        }
        if (blue_integer > 255) {
            blue_integer = 255;
        }

        assert_true(red_integer >= 0);
        assert_true(red_integer < array_count(gamma_table));
        ramps[0][i] = gamma_table[red_integer];
        assert_true(green_integer >= 0);
        assert_true(green_integer < array_count(gamma_table));
        ramps[1][i] = gamma_table[green_integer];
        assert_true(blue_integer >= 0);
        assert_true(blue_integer < array_count(gamma_table));
        ramps[2][i] = gamma_table[blue_integer];
    }
}

void view_palette_update(void) {
    uint8_t palette[768];

    view_powerup_color_shift_calculate();

    bool new_item = view_color_shifts_track();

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

    bool force = view_gamma_check();
    if (!new_item && !force) {
        return;
    }

    view_blend_calculate();

    view_ramps_build();

    const uint8_t *base_palette = host_base_palette;
    uint8_t *new_palette = palette;

    for (int32_t i = 0; i < 256; i++) {
        int32_t red_integer = base_palette[0];
        int32_t green_integer = base_palette[1];
        int32_t blue_integer = base_palette[2];
        base_palette += 3;

        assert_true(red_integer >= 0);
        assert_true(red_integer < array_count(ramps[0]));
        new_palette[0] = ramps[0][red_integer];
        assert_true(green_integer >= 0);
        assert_true(green_integer < array_count(ramps[1]));
        new_palette[1] = ramps[1][green_integer];
        assert_true(blue_integer >= 0);
        assert_true(blue_integer < array_count(ramps[2]));
        new_palette[2] = ramps[2][blue_integer];
        new_palette += 3;
    }

    video_shift_palette(palette);
}

/* 
============================================================================== 
 
						VIEW RENDERING 
 
============================================================================== 
*/

[[nodiscard]] static float angle_delta(float angle) {
    assert_true(isfinite(angle));
    angle = angle_modulo(angle);
    assert_true(angle >= 0);
    assert_true(angle < 360);
    if (angle > 180) {
        angle -= 360;
    }
    return angle;
}

/*
==================
gun_angle_calculate
==================
*/
// Limits how far the gun swings away from the view direction.
[[nodiscard]] static float gun_angle_clamp(float angle) {
    assert_true(isfinite(angle));
    assert_true(angle > -3600 && angle < 3600);
    if (angle > 10) {
        angle = 10;
    }
    if (angle < -10) {
        angle = -10;
    }
    return angle;
}

// Limits how fast the gun angle may move from the previous frame's angle.
[[nodiscard]] static float gun_angle_slew(float angle, float old_angle, float move) {
    assert_true(isfinite(angle));
    assert_true(move >= 0);
    if (angle > old_angle) {
        if (old_angle + move < angle) {
            angle = old_angle + move;
        }
    } else {
        if (old_angle - move > angle) {
            angle = old_angle - move;
        }
    }
    return angle;
}

// Makes the view model sway while the player stands idle.
static void gun_idle_sway_apply(void) {
    assert_true(client_state.view_entity >= 0);
    assert_true(ANGLE_ROLL < 3);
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

static void gun_angle_calculate(void) {
    static float old_yaw = 0;
    static float old_pitch = 0;

    assert_true(ANGLE_YAW >= 0);
    assert_true(ANGLE_YAW < array_count(render_refresh_definition.view_angles));
    float yaw = render_refresh_definition.view_angles[ANGLE_YAW];
    assert_true(ANGLE_PITCH >= 0);
    assert_true(ANGLE_PITCH < array_count(render_refresh_definition.view_angles));
    float pitch = -render_refresh_definition.view_angles[ANGLE_PITCH];

    yaw = static_cast<float>(
        static_cast<double>(angle_delta(yaw - render_refresh_definition.view_angles[ANGLE_YAW])) *
        0.4
    );
    yaw = gun_angle_clamp(yaw);
    pitch = static_cast<float>(
        static_cast<double>(
            angle_delta(-pitch - render_refresh_definition.view_angles[ANGLE_PITCH])
        ) *
        0.4
    );
    pitch = gun_angle_clamp(pitch);
    float move = static_cast<float>(host_frame_time * 20);
    yaw = gun_angle_slew(yaw, old_yaw, move);
    pitch = gun_angle_slew(pitch, old_pitch, move);

    old_yaw = yaw;
    old_pitch = pitch;

    client_state.view_model_entity.angles[ANGLE_YAW] =
        render_refresh_definition.view_angles[ANGLE_YAW] + yaw;
    client_state.view_model_entity.angles[ANGLE_PITCH] =
        -(render_refresh_definition.view_angles[ANGLE_PITCH] + pitch);

    gun_idle_sway_apply();
}

/*
==============
view_offsets_bound
==============
*/
static void view_offsets_bound(void) {
    client_entity_t *entity;

    assert_true(client_state.view_entity >= 0);
    assert_true(client_state.view_entity < array_count(client_entities));
    entity = &client_entities[client_state.view_entity];

    // absolutely bound refresh reletive to entity clipping hull
    // so the view can never be inside a solid wall

    if (render_refresh_definition.view_origin[0] < entity->origin[0] - 14) {
        render_refresh_definition.view_origin[0] = entity->origin[0] - 14;
    } else if (render_refresh_definition.view_origin[0] > entity->origin[0] + 14) {
        render_refresh_definition.view_origin[0] = entity->origin[0] + 14;
    }
    if (render_refresh_definition.view_origin[1] < entity->origin[1] - 14) {
        render_refresh_definition.view_origin[1] = entity->origin[1] - 14;
    } else if (render_refresh_definition.view_origin[1] > entity->origin[1] + 14) {
        render_refresh_definition.view_origin[1] = entity->origin[1] + 14;
    }
    if (render_refresh_definition.view_origin[2] < entity->origin[2] - 22) {
        render_refresh_definition.view_origin[2] = entity->origin[2] - 22;
    } else if (render_refresh_definition.view_origin[2] > entity->origin[2] + 30) {
        render_refresh_definition.view_origin[2] = entity->origin[2] + 30;
    }
}

/*
==============
view_idle_add

Idle swaying
==============
*/
static void view_idle_add(void) {
    assert_true(client_state.time >= 0);
    assert_true(host_frame_time >= 0);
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
}

/*
==============
view_roll_calculate

Roll is induced by movement and damage
==============
*/
static void view_roll_calculate(void) {
    float side;

    assert_true(client_state.view_entity >= 0);
    assert_true(client_state.view_entity < array_count(client_entities));
    side = view_roll_from_velocity_calculate(
        client_entities[client_state.view_entity].angles, client_state.velocity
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

    if (client_state.stats[STATISTIC_HEALTH] <= 0) {
        render_refresh_definition.view_angles[ANGLE_ROLL] = 80; // dead view angle
        return;
    }
}

/*
==================
view_intermission_refresh_definition_calculate

==================
*/
static void view_intermission_refresh_definition_calculate(void) {
    client_entity_t *entity;
    client_entity_t *view;
    float old;

    // ent is the player model (visible when out of body)
    assert_true(client_state.view_entity >= 0);
    assert_true(client_state.view_entity < array_count(client_entities));
    entity = &client_entities[client_state.view_entity];
    // view is the weapon model (only visible from inside body)
    view = &client_state.view_model_entity;

    vector_copy(entity->origin, render_refresh_definition.view_origin);
    vector_copy(entity->angles, render_refresh_definition.view_angles);
    view->model = NULL;

    // allways idle in intermission
    old = view_idle_scale.value;
    console_variable_float_set(&view_idle_scale, 1);
    view_idle_add();
    console_variable_float_set(&view_idle_scale, old);
}

// Places the weapon model in front of the view, bobbing with the player.
static void view_model_place(
    client_entity_t *view, const client_entity_t *entity, const float *forward, float bob
) {
    assert_true(view != nullptr && entity != nullptr);
    assert_true(forward != nullptr);
    // set up gun position
    vector_copy(client_state.view_angles, view->angles);

    gun_angle_calculate();

    vector_copy(entity->origin, view->origin);
    view->origin[2] += client_state.view_height;

    for (int32_t i = 0; i < 3; i++) {
        view->origin[i] = static_cast<vector_component_t>(
            static_cast<double>(view->origin[i]) + (static_cast<double>(forward[i] * bob) * 0.4)
        );
        //		view->origin[i] += right[i]*bob*0.4;
        //		view->origin[i] += up[i]*bob*0.8;
    }
    view->origin[2] += bob;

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

    assert_true(STATISTIC_WEAPON >= 0);
    assert_true(STATISTIC_WEAPON < array_count(client_state.stats));
    assert_true(client_state.stats[STATISTIC_WEAPON] >= 0);
    assert_true(client_state.stats[STATISTIC_WEAPON] < array_count(client_state.model_precache));
    view->model = client_state.model_precache[client_state.stats[STATISTIC_WEAPON]];
    assert_true(STATISTIC_WEAPON_FRAME >= 0);
    assert_true(STATISTIC_WEAPON_FRAME < array_count(client_state.stats));
    view->frame = client_state.stats[STATISTIC_WEAPON_FRAME];
    view->color_map = video.color_map;
}

// Smooths out stair step ups, so the view does not jump.
static void view_stairs_smooth(const client_entity_t *entity, client_entity_t *view) {
    assert_true(entity != nullptr && view != nullptr);
    static float old_z = 0;
    if (client_state.on_ground && entity->origin[2] - old_z > 0) {
        float step_time;

        step_time = static_cast<float>(client_state.time - client_state.old_time);
        if (step_time < 0) {
            //FIXME		system_error ("steptime < 0");
            step_time = 0;
        }

        old_z += step_time * 80;
        if (old_z > entity->origin[2]) {
            old_z = entity->origin[2];
        }
        if (entity->origin[2] - old_z > 12) {
            old_z = entity->origin[2] - 12;
        }
        render_refresh_definition.view_origin[2] += old_z - entity->origin[2];
        view->origin[2] += old_z - entity->origin[2];
    } else {
        old_z = entity->origin[2];
    }
}

static void view_origin_set(const client_entity_t *entity, float bob) {
    assert_true(entity != nullptr);
    assert_true(isfinite(bob));
    // refresh position
    vector_copy(entity->origin, render_refresh_definition.view_origin);
    render_refresh_definition.view_origin[2] += client_state.view_height + bob;

    // never let it sit exactly on a node line, because a water plane can
    // dissapear when viewed with the eye exactly on it.
    // the server protocol only specifies to 1/16 pixel, so add 1/32 in each axis
    render_refresh_definition.view_origin[0] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_origin[0]) + (1.0 / 32)
    );
    render_refresh_definition.view_origin[1] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_origin[1]) + (1.0 / 32)
    );
    render_refresh_definition.view_origin[2] = static_cast<vector_component_t>(
        static_cast<double>(render_refresh_definition.view_origin[2]) + (1.0 / 32)
    );
}

/*
==================
view_refresh_definition_calculate

==================
*/
static void view_refresh_definition_calculate(void) {
    view_drift_pitch();

    // ent is the player model (visible when out of body)
    assert_true(client_state.view_entity >= 0);
    assert_true(client_state.view_entity < array_count(client_entities));
    client_entity_t *entity = &client_entities[client_state.view_entity];
    // view is the weapon model (only visible from inside body)
    client_entity_t *view = &client_state.view_model_entity;

    // transform the view offset by the model's matrix to get the offset from
    // model origin for the view
    entity->angles[ANGLE_YAW] = client_state.view_angles[ANGLE_YAW];      // the model should face
                                                                          // the view dir
    entity->angles[ANGLE_PITCH] = -client_state.view_angles[ANGLE_PITCH]; // the model should face
                                                                          // the view dir

    float bob = view_bob_calculate();

    view_origin_set(entity, bob);

    vector_copy(client_state.view_angles, render_refresh_definition.view_angles);
    view_roll_calculate();
    view_idle_add();

    // offsets
    vector_3_t angles;
    angles[ANGLE_PITCH] = -entity->angles[ANGLE_PITCH]; // because entity pitches are
                                                        //  actually backward
    angles[ANGLE_YAW] = entity->angles[ANGLE_YAW];
    angles[ANGLE_ROLL] = entity->angles[ANGLE_ROLL];

    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    angle_vectors(angles, forward, right, up);

    for (int32_t i = 0; i < 3; i++) {
        render_refresh_definition.view_origin[i] += screen_offset_x.value * forward[i] +
                                                    screen_offset_y.value * right[i] +
                                                    screen_offset_z.value * up[i];
    }

    view_offsets_bound();

    view_model_place(view, entity, forward, bob);

    // set up the refresh position
    vector_add(
        render_refresh_definition.view_angles,
        client_state.punch_angle,
        render_refresh_definition.view_angles
    );

    view_stairs_smooth(entity, view);

    if (static_cast<bool>(chase_active.value)) {
        chase_update();
    }
}

/*
==================
view_render

The player's clipping box goes from (-16 -16 -24) to (16 16 32) from
the entity origin, so any view position inside that will be valid
==================
*/
extern view_rectangle_t screen_view_rectangle;

void view_render(void) {
    assert_true(client_state.clients_max >= 0);
    assert_true(client_state.clients_max <= SCOREBOARD_MAX);
    if (console_forced_up) {
        return;
    }

    // don't allow cheats in multiplayer
    if (client_state.clients_max > 1) {
        console_variable_set("scr_ofsx", "0");
        console_variable_set("scr_ofsy", "0");
        console_variable_set("scr_ofsz", "0");
    }

    if (client_state.intermission) { // intermission / finale rendering
        view_intermission_refresh_definition_calculate();
    } else {
        if (!client_state
                 .paused /* && (server.maxclients > 1 || key_destination == KEY_DESTINATION_GAME) */) {
            view_refresh_definition_calculate();
        }
    }

    render_dynamic_lights_push();

    if (static_cast<bool>(lcd_x.value)) {
        //
        // render two interleaved views
        //
        int32_t i;

        video.row_bytes <<= 1;
        video.aspect = static_cast<float>(static_cast<double>(video.aspect) * (0.5));

        render_refresh_definition.view_angles[ANGLE_YAW] -= lcd_yaw.value;
        for (i = 0; i < 3; i++) {
            render_refresh_definition.view_origin[i] -= view_right[i] * lcd_x.value;
        }
        render_view();

        video.buffer += video.row_bytes >> 1;

        render_dynamic_lights_push();

        render_refresh_definition.view_angles[ANGLE_YAW] += lcd_yaw.value * 2;
        for (i = 0; i < 3; i++) {
            render_refresh_definition.view_origin[i] += 2 * view_right[i] * lcd_x.value;
        }
        render_view();

        video.buffer -= video.row_bytes >> 1;

        render_refresh_definition.view_rectangle.height <<= 1;

        video.row_bytes >>= 1;
        video.aspect *= 2;
    } else {
        render_view();
    }
}

//============================================================================

/*
=============
view_initialize
=============
*/
void view_initialize(void) {
    assert_true(client_state.time >= 0);
    assert_true(view_center_speed.string != nullptr);
    command_add("v_cshift", COMMAND_VIEW_COLOR_SHIFT_COMMAND);
    command_add("bf", COMMAND_VIEW_BONUS_FLASH_COMMAND);
    command_add("centerview", COMMAND_VIEW_PITCH_DRIFT_START);

    console_variable_register(&lcd_x);
    console_variable_register(&lcd_yaw);

    console_variable_register(&view_center_move);
    console_variable_register(&view_center_speed);

    console_variable_register(&view_idle_yaw_cycle);
    console_variable_register(&view_idle_roll_cycle);
    console_variable_register(&view_idle_pitch_cycle);
    console_variable_register(&view_idle_yaw_level);
    console_variable_register(&view_idle_roll_level);
    console_variable_register(&view_idle_pitch_level);

    console_variable_register(&view_idle_scale);
    console_variable_register(&crosshair);
    console_variable_register(&client_crosshair_x);
    console_variable_register(&client_crosshair_y);
    console_variable_register(&gl_color_shift_percent);

    console_variable_register(&screen_offset_x);
    console_variable_register(&screen_offset_y);
    console_variable_register(&screen_offset_z);
    console_variable_register(&client_roll_speed);
    console_variable_register(&client_roll_angle);
    console_variable_register(&client_bob);
    console_variable_register(&client_bob_cycle);
    console_variable_register(&client_bob_up);

    console_variable_register(&view_kick_time);
    console_variable_register(&view_kick_roll);
    console_variable_register(&view_kick_pitch);

    gamma_table_build(1.0); // no gamma yet
    console_variable_register(&view_gamma);
}
