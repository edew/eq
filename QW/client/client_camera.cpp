/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the included (GNU.txt) GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/* ZOID
 *
 * Player camera tracking in Spectator mode
 *
 * This takes over player controls for spectator automatic camera.
 * Player moves as a spectator, but the camera tracks and enemy player
 */

#include "quake_definitions.h"

constexpr int32_t BUTTON_JUMP = 2;
constexpr int32_t BUTTON_ATTACK = 1;

static vector_3_t desired_position; // where the camera wants to be
static bool locked = false;
static int32_t buttons_old;

// track high fragger
static console_variable_t client_high_track = {"cl_hightrack", "0"};

static console_variable_t client_chase_camera = {"cl_chasecam", "0"};

//console_variable_t cl_camera_maxpitch = {"cl_camera_maxpitch", "10" };
//console_variable_t cl_camera_maxyaw = {"cl_camera_maxyaw", "30" };

static bool camera_force_view;
[[maybe_unused]] static vector_3_t camera_view_angles;
static double camera_view_time_last;

int32_t spec_track = 0; // player# of who we are tracking
int32_t automatic_camera = CAMERA_NONE;

static void vector_to_angles(vector_3_t vector, vector_3_t angles) {
    assert_true(vector != nullptr);
    assert_true(angles != nullptr);
    float forward;
    float yaw;
    float pitch;

    if (float_is_exactly(vector[1], 0) && float_is_exactly(vector[0], 0)) {
        yaw = 0;
        if (vector[2] > 0) {
            pitch = 90;
        } else {
            pitch = 270;
        }
    } else {
        yaw = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(vector[1]), static_cast<double>(vector[0])) * 180 / M_PI
        ));
        if (yaw < 0) {
            yaw += 360;
        }

        forward = static_cast<float>(
            sqrt(static_cast<double>(vector[0] * vector[0] + vector[1] * vector[1]))
        );
        pitch = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(vector[2]), static_cast<double>(forward)) * 180 / M_PI
        ));
        if (pitch < 0) {
            pitch += 360;
        }
    }

    assert_true(pitch >= 0.0F && pitch <= 360.0F);
    assert_true(yaw >= 0.0F && yaw <= 360.0F);
    angles[0] = pitch;
    angles[1] = yaw;
    angles[2] = 0;
}

[[nodiscard]] static float vector_length_double(const vector_3_t vector) {
    assert_true(vector != nullptr);
    const float length = static_cast<float>(sqrt(
        static_cast<double>(vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2])
    ));
    assert_true(length >= 0.0F);
    return length;
}

// returns true if weapon model should be drawn in camera mode
bool camera_view_model_draw(void) {
    assert_true(automatic_camera >= CAMERA_NONE && automatic_camera <= CAMERA_TRACK);
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    if (!client_state.spectator) {
        return true;
    }

    if (automatic_camera != CAMERA_NONE && locked && static_cast<bool>(client_chase_camera.value)) {
        return true;
    }
    return false;
}

// returns true if we should draw this player, we don't if we are chase camming
bool camera_player_draw(int32_t player_number) {
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    return !client_state.spectator || automatic_camera == CAMERA_NONE || !locked ||
           !static_cast<bool>(client_chase_camera.value) || spec_track != player_number;
}

static void camera_unlock(void) {
    assert_true(automatic_camera >= CAMERA_NONE && automatic_camera <= CAMERA_TRACK);
    assert_true(client_static.network_channel.message.size_current >= 0);
    if (automatic_camera) {
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        message_string_write(&client_static.network_channel.message, "ptrack");
        automatic_camera = CAMERA_NONE;
        locked = false;
        status_bar_changed();
    }
}

static void camera_lock(int32_t player_number) {
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    assert_true(client_state.spectator);
    char text[40];

    string_format(text, "ptrack %i", player_number);
    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    message_string_write(&client_static.network_channel.message, text);
    spec_track = player_number;
    camera_force_view = true;
    locked = false;
    status_bar_changed();
}

[[nodiscard]] static player_move_trace_t camera_do_trace(vector_3_t vector_1, vector_3_t vector_2) {
    assert_true(vector_1 != nullptr);
    assert_true(vector_2 != nullptr);
    if (player_move_state.physics_entities[0].model == nullptr) {
        // no map to trace through yet (before the first entity packet): report
        // the line as blocked at its start, so nothing is considered visible
        player_move_trace_t blocked = {};
        blocked.all_solid = true;
        vector_copy(vector_1, blocked.end_position);
        return blocked;
    }
    vector_copy(vector_1, player_move_state.origin);
    return player_move_player(player_move_state.origin, vector_2);
}

// Returns distance or 9999 if invalid for some reason
[[nodiscard]] static float camera_flyby_try(
    player_state_t *self, player_state_t *player, vector_3_t vector, bool check_visibility
) {
    assert_true(self != nullptr && player != nullptr);
    assert_true(vector != nullptr);
    vector_3_t end_position;
    player_move_trace_t trace;
    float length;

    vector_to_angles(vector, end_position);
    //	v[0] = -v[0];
    vector_copy(end_position, player_move_state.angles);
    vector_normalize_direction(vector);
    vector_multiply_add(player->origin, 800, vector, end_position);
    // v is endpos
    // fake a player move
    trace = camera_do_trace(player->origin, end_position);
    if (/*trace.inopen ||*/ trace.in_water) {
        return 9999;
    }
    vector_copy(trace.end_position, vector);
    vector_subtract(trace.end_position, player->origin, end_position);
    length = static_cast<float>(sqrt(
        static_cast<double>(
            end_position[0] * end_position[0] + end_position[1] * end_position[1] +
            end_position[2] * end_position[2]
        )
    ));
    if (length < 32 || length > 800) {
        return 9999;
    }
    if (check_visibility) {
        vector_subtract(trace.end_position, self->origin, end_position);
        length = static_cast<float>(sqrt(
            static_cast<double>(
                end_position[0] * end_position[0] + end_position[1] * end_position[1] +
                end_position[2] * end_position[2]
            )
        ));

        trace = camera_do_trace(self->origin, vector);
        if (!float_is_exactly(trace.fraction, 1) || trace.in_water) {
            return 9999;
        }
    }
    return length;
}

// Is player visible?
[[nodiscard]] static bool camera_is_visible(player_state_t *player, vector_3_t vector) {
    assert_true(player != nullptr);
    assert_true(vector != nullptr);
    player_move_trace_t trace;
    vector_3_t offset;
    float delta;

    trace = camera_do_trace(player->origin, vector);
    if (!float_is_exactly(trace.fraction, 1) || /*trace.inopen ||*/ trace.in_water) {
        return false;
    }
    // check distance, don't let the player get too far away or too close
    vector_subtract(player->origin, vector, offset);
    delta = vector_length_double(offset);
    return delta >= 16;
}

// Keeps the candidate direction when it gets the camera closer than the best so far.
static void camera_flyby_candidate_consider(
    player_state_t *self,
    player_state_t *player,
    bool check_visibility,
    vector_3_t candidate,
    float *best_factor,
    vector_3_t best_vector
) {
    assert_true(self != nullptr && player != nullptr);
    assert_true(best_factor != nullptr && best_vector != nullptr);
    const float factor = camera_flyby_try(self, player, candidate, check_visibility);
    if (factor < *best_factor) {
        *best_factor = factor;
        vector_copy(candidate, best_vector);
    }
}

// Tries the diagonal directions built from forward, right and up.
static void camera_flyby_diagonals_consider(
    player_state_t *self,
    player_state_t *player,
    bool check_visibility,
    const vector_3_t forward,
    const vector_3_t right,
    const vector_3_t up,
    float *best_factor,
    vector_3_t best_vector
) {
    assert_true(self != nullptr && player != nullptr);
    assert_true(best_factor != nullptr && best_vector != nullptr);
    vector_3_t vector_2;
    vector_add(forward, up, vector_2);
    vector_add(vector_2, right, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_add(forward, up, vector_2);
    vector_subtract(vector_2, right, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_add(forward, right, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_subtract(forward, right, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_add(forward, up, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_subtract(forward, up, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_add(up, right, vector_2);
    vector_subtract(vector_2, forward, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_subtract(up, right, vector_2);
    vector_subtract(vector_2, forward, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
}

// Tries the straight and inverted forward and right directions.
static void camera_flyby_axes_consider(
    player_state_t *self,
    player_state_t *player,
    bool check_visibility,
    const vector_3_t forward,
    const vector_3_t right,
    float *best_factor,
    vector_3_t best_vector
) {
    assert_true(self != nullptr && player != nullptr);
    assert_true(best_factor != nullptr && best_vector != nullptr);
    vector_3_t vector_2;
    // invert
    vector_subtract(vector_3_origin, forward, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_copy(forward, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    // invert
    vector_subtract(vector_3_origin, right, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
    vector_copy(right, vector_2);
    camera_flyby_candidate_consider(
        self, player, check_visibility, vector_2, best_factor, best_vector
    );
}

[[nodiscard]] static bool
camera_flyby_initialize(player_state_t *self, player_state_t *player, bool check_visibility) {
    assert_true(self != nullptr && player != nullptr);
    vector_3_t vector;
    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;

    vector_copy(player->view_angles, vector);
    vector[0] = 0;
    angle_vectors(vector, forward, right, up);

    float max = 1000;
    camera_flyby_diagonals_consider(
        self, player, check_visibility, forward, right, up, &max, vector
    );
    camera_flyby_axes_consider(self, player, check_visibility, forward, right, &max, vector);

    // ack, can't find him
    if (max >= 1000) {
        return false;
    }
    locked = true;
    vector_copy(vector, desired_position);
    return true;
}

static void camera_high_target_check(void) {
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    assert_true(client_state.spectator);
    int32_t i;
    int32_t j;
    int32_t max;
    player_info_t *player_info;

    j = -1;
    for (i = 0, max = -9999; i < CLIENTS_MAX; i++) {
        player_info = &client_state.players[i];
        if (player_info->name[0] && !player_info->spectator && player_info->frags > max) {
            max = player_info->frags;
            j = i;
        }
    }
    if (j >= 0) {
        if (!locked || client_state.players[j].frags > client_state.players[spec_track].frags) {
            camera_lock(j);
        }
    } else {
        camera_unlock();
    }
}

static void camera_tiny_move_send(void) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(client_state.spectator);
    message_byte_write(&client_static.network_channel.message, CLIENT_COMMAND_TINY_MOVE);
    message_coordinate_write(&client_static.network_channel.message, desired_position[0]);
    message_coordinate_write(&client_static.network_channel.message, desired_position[1]);
    message_coordinate_write(&client_static.network_channel.message, desired_position[2]);
}

// Chase camera: sit exactly on the tracked player.
static void
camera_chase_follow(user_command_t *command, player_state_t *player, player_state_t *self) {
    assert_true(command != nullptr);
    assert_true(player != nullptr && self != nullptr);
    command->forward_move = command->side_move = command->up_move = 0;

    vector_copy(player->view_angles, client_state.view_angles);
    vector_copy(player->origin, desired_position);
    // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison,cert-exp42-c,cert-flp37-c): exact bit equality of two float vectors; == on floats is banned by -Wfloat-equal
    if (memcmp(&desired_position, &self->origin, sizeof(desired_position)) != 0) {
        camera_tiny_move_send();
        // move there locally immediately
        vector_copy(desired_position, self->origin);
    }
    self->weapon_frame = player->weapon_frame;
}

// Ok, move to our desired position and set our angles to view the player.
static void
camera_position_follow(user_command_t *command, player_state_t *player, player_state_t *self) {
    assert_true(command != nullptr);
    assert_true(player != nullptr && self != nullptr);
    vector_3_t vector;
    vector_subtract(desired_position, self->origin, vector);
    const float length = vector_length_double(vector);
    command->forward_move = command->side_move = command->up_move = 0;
    if (length > 16) { // close enough?
        camera_tiny_move_send();
    }

    // move there locally immediately
    vector_copy(desired_position, self->origin);

    vector_subtract(player->origin, desired_position, vector);
    vector_to_angles(vector, client_state.view_angles);
    client_state.view_angles[0] = -client_state.view_angles[0];
}

// ZOID
//
// Take over the user controls and track a player.
// We find a nice position to watch the player and move there
void camera_track(user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    assert_true(automatic_camera >= CAMERA_NONE && automatic_camera <= CAMERA_TRACK);
    if (!client_state.spectator) {
        return;
    }

    if (static_cast<bool>(client_high_track.value) && !locked) {
        camera_high_target_check();
    }

    if (!automatic_camera || client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
        return;
    }

    if (locked &&
        (!client_state.players[spec_track].name[0] || client_state.players[spec_track].spectator)) {
        locked = false;
        if (static_cast<bool>(client_high_track.value)) {
            camera_high_target_check();
        } else {
            camera_unlock();
        }
        return;
    }

    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    frame_t *frame =
        &client_state.frames[client_static.network_channel.incoming_sequence & UPDATE_MASK];
    player_state_t *player = frame->player_state + spec_track;
    player_state_t *self = frame->player_state + client_state.player_number;

    if (!locked || !camera_is_visible(player, desired_position)) {
        if (!locked || real_time - camera_view_time_last > 0.1) {
            if (!camera_flyby_initialize(self, player, true)) {
                // last resort: the camera stays where it is if this fails too.
                (void)camera_flyby_initialize(self, player, false);
            }
            camera_view_time_last = real_time;
        }
    } else {
        camera_view_time_last = real_time;
    }

    // couldn't track for some reason
    if (!locked || !automatic_camera) {
        return;
    }

    if (static_cast<bool>(client_chase_camera.value)) {
        camera_chase_follow(command, player, self);
    } else {
        camera_position_follow(command, player, self);
    }
}

// Handles the attack button toggling of the camera mode.
// Returns true when the caller has nothing more to do.
[[nodiscard]] static bool camera_attack_button_handle(user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(automatic_camera >= CAMERA_NONE && automatic_camera <= CAMERA_TRACK);
    if (command->buttons & BUTTON_ATTACK) {
        if (buttons_old & BUTTON_ATTACK) {
            return true;
        }
        buttons_old |= BUTTON_ATTACK;
        automatic_camera++;

        if (automatic_camera > CAMERA_TRACK) {
            camera_unlock();
            vector_copy(client_state.view_angles, command->angles);
            return true;
        }
        return false;
    }
    buttons_old &= ~BUTTON_ATTACK;
    return automatic_camera == CAMERA_NONE;
}

// Returns true when the jump button state says not to select a new target yet.
[[nodiscard]] static bool camera_jump_button_blocks(const user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(locked);
    if ((command->buttons & BUTTON_JUMP) && (buttons_old & BUTTON_JUMP)) {
        return true; // don't pogo stick
    }

    if (!(command->buttons & BUTTON_JUMP)) {
        buttons_old &= ~BUTTON_JUMP;
        return true;
    }
    buttons_old |= BUTTON_JUMP; // don't jump again until released
    return false;
}

// Locks the camera onto the next trackable player, starting at the current target or the one
// after it. Stays on the same player when nobody else qualifies.
static void camera_next_target_lock(void) {
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    assert_true(client_state.spectator);
    int32_t end;
    if (locked && automatic_camera) {
        end = (spec_track + 1) % CLIENTS_MAX;
    } else {
        end = spec_track;
    }
    int32_t i = end;
    for (int32_t step = 0; step < CLIENTS_MAX; step++) { // once around the player slots
        const player_info_t *player_info = &client_state.players[i];
        if (player_info->name[0] && !player_info->spectator) {
            camera_lock(i);
            return;
        }
        i = (i + 1) % CLIENTS_MAX;
    }
    // stay on same guy?
    i = spec_track;
    const player_info_t *player_info = &client_state.players[i];
    if (player_info->name[0] && !player_info->spectator) {
        camera_lock(i);
        return;
    }
    console_printf("No target found ...\n");
    automatic_camera = CAMERA_NONE;
    locked = false;
}

void camera_move_finish(user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    assert_true(automatic_camera >= CAMERA_NONE && automatic_camera <= CAMERA_TRACK);

    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
        return;
    }

    if (!client_state.spectator) { // only in spectator mode
        return;
    }

    if (camera_attack_button_handle(command)) {
        return;
    }

    if (automatic_camera && static_cast<bool>(client_high_track.value)) {
        camera_high_target_check();
        return;
    }

    if (locked && camera_jump_button_blocks(command)) {
        return;
    }

    camera_next_target_lock();
}

void camera_reset(void) {
    assert_true(automatic_camera >= CAMERA_NONE && automatic_camera <= CAMERA_TRACK);
    assert_true(spec_track >= 0 && spec_track < CLIENTS_MAX);
    automatic_camera = CAMERA_NONE;
    spec_track = 0;
}

void client_camera_initialize(void) {
    assert_true(!host_initialized);
    assert_true(automatic_camera == CAMERA_NONE);
    console_variable_register(&client_high_track);
    console_variable_register(&client_chase_camera);
    //	console_variable_register (&cl_camera_maxpitch);
    //	console_variable_register (&cl_camera_maxyaw);
}
