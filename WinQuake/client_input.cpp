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
// client_state.input.c  -- builds an intended movement command to send to the server

// Quake is a trademark of Id Software, Inc., (c) 1996 Id Software, Inc. All
// rights reserved.

#include "quake_definitions.h"

/*
===============================================================================

KEY BUTTONS

Continuous button event tracking is complicated by the fact that two different
input sources (say, mouse button 1 and the control key) can both press the
same button, but the button should only be released when both of the
pressing key have been released.

When a key event issues a button command (+forward, +attack, etc), it appends
its key number as a parameter to the command so it can be matched up with
the release.

state bit 0 is the current state of the key
state bit 1 is edge triggered on the up to down transition
state bit 2 is edge triggered on the down to up transition

===============================================================================
*/

key_button_t input_mouse_look, input_keyboard_look;
static key_button_t input_left, input_right, input_forward, input_back;
static key_button_t input_look_up, input_look_down, input_move_left, input_move_right;
key_button_t input_strafe, input_speed;
static key_button_t input_use, input_jump, input_attack;
static key_button_t input_up, input_down;

static int32_t input_impulse;

static void key_button_down(key_button_t *button) {
    assert_true(button != nullptr);
    assert_true(button->state >= 0);
    assert_true(button->state <= 7);

    int32_t k;
    char *character;

    character = command_argument_get(1);
    if (character[0]) {
        k = string_decimal_to_integer(character);
    } else {
        k = -1; // typed manually at the console for continuous down
    }

    if (k == button->down[0] || k == button->down[1]) {
        return; // repeating key
    }

    if (!button->down[0]) {
        button->down[0] = k;
    } else if (!button->down[1]) {
        button->down[1] = k;
    } else {
        console_printf("Three keys down for a button!\n");
        return;
    }

    if (button->state & 1) {
        return; // still down
    }
    button->state |= 1 + 2; // down + impulse down
}

static void key_button_up(key_button_t *button) {
    assert_true(button != nullptr);
    assert_true(button->state >= 0);
    assert_true(button->state <= 7);

    int32_t k;
    char *character;

    character = command_argument_get(1);
    if (character[0]) {
        k = string_decimal_to_integer(character);
    } else { // typed manually at the console, assume for unsticking, so clear all
        button->down[0] = button->down[1] = 0;
        button->state = 4; // impulse up
        return;
    }

    if (button->down[0] == k) {
        button->down[0] = 0;
    } else if (button->down[1] == k) {
        button->down[1] = 0;
    } else {
        return; // key up without coresponding down (menu pass through)
    }
    if (button->down[0] || button->down[1]) {
        return; // some other key is still holding it down
    }

    if (!(button->state & 1)) {
        return; // still up (this should not happen)
    }
    button->state &= ~1; // now up
    button->state |= 4;  // impulse up
}

void input_keyboard_look_down(void) {
    assert_true(input_keyboard_look.state >= 0);
    assert_true(input_keyboard_look.state <= 7);
    key_button_down(&input_keyboard_look);
}

void input_keyboard_look_up(void) {
    assert_true(input_keyboard_look.state >= 0);
    assert_true(input_keyboard_look.state <= 7);
    key_button_up(&input_keyboard_look);
}

void input_mouse_look_down(void) {
    assert_true(input_mouse_look.state >= 0);
    assert_true(input_mouse_look.state <= 7);
    key_button_down(&input_mouse_look);
}

void input_mouse_look_up(void) {
    assert_true(input_mouse_look.state >= 0);
    assert_true(input_mouse_look.state <= 7);
    key_button_up(&input_mouse_look);
    if (!(input_mouse_look.state & 1) && static_cast<bool>(look_spring.value)) {
        view_pitch_drift_start();
    }
}

void input_up_down(void) {
    assert_true(input_up.state >= 0);
    assert_true(input_up.state <= 7);
    key_button_down(&input_up);
}

void input_up_up(void) {
    assert_true(input_up.state >= 0);
    assert_true(input_up.state <= 7);
    key_button_up(&input_up);
}

void input_down_down(void) {
    assert_true(input_down.state >= 0);
    assert_true(input_down.state <= 7);
    key_button_down(&input_down);
}

void input_down_up(void) {
    assert_true(input_down.state >= 0);
    assert_true(input_down.state <= 7);
    key_button_up(&input_down);
}

void input_left_down(void) {
    assert_true(input_left.state >= 0);
    assert_true(input_left.state <= 7);
    key_button_down(&input_left);
}

void input_left_up(void) {
    assert_true(input_left.state >= 0);
    assert_true(input_left.state <= 7);
    key_button_up(&input_left);
}

void input_right_down(void) {
    assert_true(input_right.state >= 0);
    assert_true(input_right.state <= 7);
    key_button_down(&input_right);
}

void input_right_up(void) {
    assert_true(input_right.state >= 0);
    assert_true(input_right.state <= 7);
    key_button_up(&input_right);
}

void input_forward_down(void) {
    assert_true(input_forward.state >= 0);
    assert_true(input_forward.state <= 7);
    key_button_down(&input_forward);
}

void input_forward_up(void) {
    assert_true(input_forward.state >= 0);
    assert_true(input_forward.state <= 7);
    key_button_up(&input_forward);
}

void input_back_down(void) {
    assert_true(input_back.state >= 0);
    assert_true(input_back.state <= 7);
    key_button_down(&input_back);
}

void input_back_up(void) {
    assert_true(input_back.state >= 0);
    assert_true(input_back.state <= 7);
    key_button_up(&input_back);
}

void input_look_up_down(void) {
    assert_true(input_look_up.state >= 0);
    assert_true(input_look_up.state <= 7);
    key_button_down(&input_look_up);
}

void input_look_up_up(void) {
    assert_true(input_look_up.state >= 0);
    assert_true(input_look_up.state <= 7);
    key_button_up(&input_look_up);
}

void input_look_down_down(void) {
    assert_true(input_look_down.state >= 0);
    assert_true(input_look_down.state <= 7);
    key_button_down(&input_look_down);
}

void input_look_down_up(void) {
    assert_true(input_look_down.state >= 0);
    assert_true(input_look_down.state <= 7);
    key_button_up(&input_look_down);
}

void input_move_left_down(void) {
    assert_true(input_move_left.state >= 0);
    assert_true(input_move_left.state <= 7);
    key_button_down(&input_move_left);
}

void input_move_left_up(void) {
    assert_true(input_move_left.state >= 0);
    assert_true(input_move_left.state <= 7);
    key_button_up(&input_move_left);
}

void input_move_right_down(void) {
    assert_true(input_move_right.state >= 0);
    assert_true(input_move_right.state <= 7);
    key_button_down(&input_move_right);
}

void input_move_right_up(void) {
    assert_true(input_move_right.state >= 0);
    assert_true(input_move_right.state <= 7);
    key_button_up(&input_move_right);
}

void input_speed_down(void) {
    assert_true(input_speed.state >= 0);
    assert_true(input_speed.state <= 7);
    key_button_down(&input_speed);
}

void input_speed_up(void) {
    assert_true(input_speed.state >= 0);
    assert_true(input_speed.state <= 7);
    key_button_up(&input_speed);
}

void input_strafe_down(void) {
    assert_true(input_strafe.state >= 0);
    assert_true(input_strafe.state <= 7);
    key_button_down(&input_strafe);
}

void input_strafe_up(void) {
    assert_true(input_strafe.state >= 0);
    assert_true(input_strafe.state <= 7);
    key_button_up(&input_strafe);
}

void input_attack_down(void) {
    assert_true(input_attack.state >= 0);
    assert_true(input_attack.state <= 7);
    key_button_down(&input_attack);
}

void input_attack_up(void) {
    assert_true(input_attack.state >= 0);
    assert_true(input_attack.state <= 7);
    key_button_up(&input_attack);
}

void input_use_down(void) {
    assert_true(input_use.state >= 0);
    assert_true(input_use.state <= 7);
    key_button_down(&input_use);
}

void input_use_up(void) {
    assert_true(input_use.state >= 0);
    assert_true(input_use.state <= 7);
    key_button_up(&input_use);
}

void input_jump_down(void) {
    assert_true(input_jump.state >= 0);
    assert_true(input_jump.state <= 7);
    key_button_down(&input_jump);
}

void input_jump_up(void) {
    assert_true(input_jump.state >= 0);
    assert_true(input_jump.state <= 7);
    key_button_up(&input_jump);
}

void input_impulse_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(0) != nullptr);
    input_impulse = string_to_integer(command_argument_get(1));
}

/*
===============
client_key_state

Returns 0.25 if a key was pressed and released during the frame,
0.5 if it was pressed and held
0 if held then released, and
1.0 if held for the entire time
===============
*/
[[nodiscard]] float client_key_state(key_button_t *key) {
    assert_true(key != nullptr);
    assert_true(key->state >= 0);
    assert_true(key->state <= 7);

    float value;
    bool impulse_down;
    bool impulse_up;
    bool down;

    impulse_down = ((key->state & 2) != 0);
    impulse_up = ((key->state & 4) != 0);
    down = ((key->state & 1) != 0);
    value = 0;

    if (impulse_down && !impulse_up) {
        if (down) {
            value = 0.5; // pressed and held this frame
        } else {
            value = 0; //	system_error ();
        }
    }
    if (impulse_up && !impulse_down) {
        value = 0; // released this frame, whether or not the key is still down
    }
    if (!impulse_down && !impulse_up) {
        if (down) {
            value = 1.0; // held the entire frame
        } else {
            value = 0; // up the entire frame
        }
    }
    if (impulse_down && impulse_up) {
        if (down) {
            value = 0.75; // released and re-pressed this frame
        } else {
            value = 0.25; // pressed and released this frame
        }
    }

    key->state &= 1; // clear impulses

    return value;
}

//==========================================================================

console_variable_t client_up_speed = {"cl_upspeed", "200"};
console_variable_t client_forward_speed = {"cl_forwardspeed", "200", true};
console_variable_t client_back_speed = {"cl_backspeed", "200", true};
console_variable_t client_side_speed = {"cl_sidespeed", "350"};

console_variable_t client_move_speed_key = {"cl_movespeedkey", "2.0"};

console_variable_t client_yaw_speed = {"cl_yawspeed", "140"};
console_variable_t client_pitch_speed = {"cl_pitchspeed", "150"};

console_variable_t client_angle_speed_key = {"cl_anglespeedkey", "1.5"};

/*
================
client_angles_adjust

Moves the local angle positions
================
*/
static void client_angles_adjust(void) {
    assert_true(host_frame_time >= 0);
    assert_true(input_speed.state >= 0);
    assert_true(input_speed.state <= 7);
    float speed;
    float up;
    float down;

    if (input_speed.state & 1) {
        speed =
            static_cast<float>(host_frame_time * static_cast<double>(client_angle_speed_key.value));
    } else {
        speed = static_cast<float>(host_frame_time);
    }

    if (!(input_strafe.state & 1)) {
        client_state.view_angles[ANGLE_YAW] -=
            speed * client_yaw_speed.value * client_key_state(&input_right);
        client_state.view_angles[ANGLE_YAW] +=
            speed * client_yaw_speed.value * client_key_state(&input_left);
        client_state.view_angles[ANGLE_YAW] = angle_modulo(client_state.view_angles[ANGLE_YAW]);
    }
    if (input_keyboard_look.state & 1) {
        view_pitch_drift_stop();
        client_state.view_angles[ANGLE_PITCH] -=
            speed * client_pitch_speed.value * client_key_state(&input_forward);
        client_state.view_angles[ANGLE_PITCH] +=
            speed * client_pitch_speed.value * client_key_state(&input_back);
    }

    up = client_key_state(&input_look_up);
    down = client_key_state(&input_look_down);

    client_state.view_angles[ANGLE_PITCH] -= speed * client_pitch_speed.value * up;
    client_state.view_angles[ANGLE_PITCH] += speed * client_pitch_speed.value * down;

    if (static_cast<bool>(up) || static_cast<bool>(down)) {
        view_pitch_drift_stop();
    }

    if (client_state.view_angles[ANGLE_PITCH] > 80) {
        client_state.view_angles[ANGLE_PITCH] = 80;
    }
    if (client_state.view_angles[ANGLE_PITCH] < -70) {
        client_state.view_angles[ANGLE_PITCH] = -70;
    }

    if (client_state.view_angles[ANGLE_ROLL] > 50) {
        client_state.view_angles[ANGLE_ROLL] = 50;
    }
    if (client_state.view_angles[ANGLE_ROLL] < -50) {
        client_state.view_angles[ANGLE_ROLL] = -50;
    }
}

/*
================
client_move_base

Send the intended movement message to the server
================
*/
void client_move_base(user_command_t *command) {
    assert_true(client_static.signon >= 0);
    assert_true(client_static.signon <= SIGNONS);
    assert_true(command != nullptr);

    if (client_static.signon != SIGNONS) {
        return;
    }

    client_angles_adjust();

    memory_set(command, 0, sizeof(*command));

    if (input_strafe.state & 1) {
        command->side_move += client_side_speed.value * client_key_state(&input_right);
        command->side_move -= client_side_speed.value * client_key_state(&input_left);
    }

    command->side_move += client_side_speed.value * client_key_state(&input_move_right);
    command->side_move -= client_side_speed.value * client_key_state(&input_move_left);

    command->up_move += client_up_speed.value * client_key_state(&input_up);
    command->up_move -= client_up_speed.value * client_key_state(&input_down);

    if (!(input_keyboard_look.state & 1)) {
        command->forward_move += client_forward_speed.value * client_key_state(&input_forward);
        command->forward_move -= client_back_speed.value * client_key_state(&input_back);
    }

    //
    // adjust for speed key
    //
    if (input_speed.state & 1) {
        command->forward_move *= client_move_speed_key.value;
        command->side_move *= client_move_speed_key.value;
        command->up_move *= client_move_speed_key.value;
    }
}

// Collects the attack and jump bits for the move message and clears their
// "pressed since last message" flags.
[[nodiscard]] static int32_t client_button_bits_take(void) {
    assert_true(input_attack.state >= 0);
    assert_true(input_jump.state >= 0);

    int32_t bits = 0;

    if (input_attack.state & 3) {
        bits |= 1;
    }
    input_attack.state &= ~2;

    if (input_jump.state & 3) {
        bits |= 2;
    }
    input_jump.state &= ~2;
    return bits;
}

/*
==============
client_move_send
==============
*/
void client_move_send(user_command_t *command) {
    assert_true(client_static.signon >= 0);
    assert_true(client_static.signon <= SIGNONS);
    assert_true(command != nullptr);

    sized_buffer_t buffer;
    uint8_t data[128];

    buffer.size_max = 128;
    buffer.size_current = 0;
    buffer.data = data;

    client_state.command = *command;

    //
    // send the movement message
    //
    message_byte_write(&buffer, CLIENT_TO_SERVER_MOVE);

    message_float_write(
        &buffer, static_cast<float>(client_state.message_time[0])
    ); // so server can get ping times

    for (int32_t i = 0; i < 3; i++) {
        message_angle_write(&buffer, client_state.view_angles[i]);
    }

    message_short_write(&buffer, static_cast<int32_t>(command->forward_move));
    message_short_write(&buffer, static_cast<int32_t>(command->side_move));
    message_short_write(&buffer, static_cast<int32_t>(command->up_move));

    //
    // send button bits
    //
    message_byte_write(&buffer, client_button_bits_take());

    message_byte_write(&buffer, input_impulse);
    input_impulse = 0;

    //
    // deliver the message
    //
    if (client_static.demo_playback) {
        return;
    }

    //
    // allways dump the first two message, because it may contain leftover inputs
    // from the last level
    //
    if (++client_state.move_messages <= 2) {
        return;
    }

    if (network_unreliable_message_send(client_static.network_connection, &buffer) == -1) {
        console_printf("CL_SendMove: lost server connection\n");
        client_disconnect();
    }
}

/*
============
client_input_initialize
============
*/
void client_input_initialize(void) {
    assert_true(input_impulse == 0);
    assert_true(input_mouse_look.state == 0);
    command_add("+moveup", COMMAND_INPUT_UP_DOWN);
    command_add("-moveup", COMMAND_INPUT_UP_UP);
    command_add("+movedown", COMMAND_INPUT_DOWN_DOWN);
    command_add("-movedown", COMMAND_INPUT_DOWN_UP);
    command_add("+left", COMMAND_INPUT_LEFT_DOWN);
    command_add("-left", COMMAND_INPUT_LEFT_UP);
    command_add("+right", COMMAND_INPUT_RIGHT_DOWN);
    command_add("-right", COMMAND_INPUT_RIGHT_UP);
    command_add("+forward", COMMAND_INPUT_FORWARD_DOWN);
    command_add("-forward", COMMAND_INPUT_FORWARD_UP);
    command_add("+back", COMMAND_INPUT_BACK_DOWN);
    command_add("-back", COMMAND_INPUT_BACK_UP);
    command_add("+lookup", COMMAND_INPUT_LOOK_UP_DOWN);
    command_add("-lookup", COMMAND_INPUT_LOOK_UP_UP);
    command_add("+lookdown", COMMAND_INPUT_LOOK_DOWN_DOWN);
    command_add("-lookdown", COMMAND_INPUT_LOOK_DOWN_UP);
    command_add("+strafe", COMMAND_INPUT_STRAFE_DOWN);
    command_add("-strafe", COMMAND_INPUT_STRAFE_UP);
    command_add("+moveleft", COMMAND_INPUT_MOVE_LEFT_DOWN);
    command_add("-moveleft", COMMAND_INPUT_MOVE_LEFT_UP);
    command_add("+moveright", COMMAND_INPUT_MOVE_RIGHT_DOWN);
    command_add("-moveright", COMMAND_INPUT_MOVE_RIGHT_UP);
    command_add("+speed", COMMAND_INPUT_SPEED_DOWN);
    command_add("-speed", COMMAND_INPUT_SPEED_UP);
    command_add("+attack", COMMAND_INPUT_ATTACK_DOWN);
    command_add("-attack", COMMAND_INPUT_ATTACK_UP);
    command_add("+use", COMMAND_INPUT_USE_DOWN);
    command_add("-use", COMMAND_INPUT_USE_UP);
    command_add("+jump", COMMAND_INPUT_JUMP_DOWN);
    command_add("-jump", COMMAND_INPUT_JUMP_UP);
    command_add("impulse", COMMAND_INPUT_IMPULSE_COMMAND);
    command_add("+klook", COMMAND_INPUT_KEYBOARD_LOOK_DOWN);
    command_add("-klook", COMMAND_INPUT_KEYBOARD_LOOK_UP);
    command_add("+mlook", COMMAND_INPUT_MOUSE_LOOK_DOWN);
    command_add("-mlook", COMMAND_INPUT_MOUSE_LOOK_UP);
}
