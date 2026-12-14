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
// server_user.cpp -- server code for moving users

#include "quake_definitions.h"

edict_t *server_player;

console_variable_t server_edge_friction = {"edgefriction", "2"};

static vector_3_t server_forward, server_right, server_up;

static vector_3_t wish_direction;
static float server_wish_speed;

// world
static float *angles;
static float *origin;
static float *velocity;

static bool on_ground;

static user_command_t server_command;

console_variable_t server_ideal_pitch_scale = {"sv_idealpitchscale", "0.8"};

/*
===============
server_ideal_pitch_set
===============
*/
constexpr int32_t FORWARD_MAX = 6;

// Measures the floor height in front of the player. Returns false at a wall or a dropoff.
[[nodiscard]] static bool server_ideal_pitch_heights_sample(float *z) {
    assert_true(z != nullptr);
    assert_true(server_player != nullptr);
    assert_true(ANGLE_YAW >= 0);
    assert_true(ANGLE_YAW < array_count(server_player->v.angles));
    float angle_value = static_cast<float>(
        static_cast<double>(server_player->v.angles[ANGLE_YAW]) * M_PI * 2 / 360
    );
    float value_sine = static_cast<float>(sin(static_cast<double>(angle_value)));
    float value_cosine = static_cast<float>(cos(static_cast<double>(angle_value)));

    for (int32_t i = 0; i < FORWARD_MAX; i++) {
        vector_3_t top;
        vector_3_t bottom;
        top[0] = server_player->v.origin[0] + value_cosine * (static_cast<float>(i + 3)) * 12;
        top[1] = server_player->v.origin[1] + value_sine * (static_cast<float>(i + 3)) * 12;
        top[2] = server_player->v.origin[2] + server_player->v.view_ofs[2];

        bottom[0] = top[0];
        bottom[1] = top[1];
        bottom[2] = top[2] - 160;

        trace_t trace =
            server_move(top, vector_3_origin, vector_3_origin, bottom, 1, server_player);
        if (trace.all_solid) {
            return false; // looking at a wall, leave ideal the way is was
        }

        if (float_is_exactly(trace.fraction, 1)) {
            return false; // near a dropoff
        }

        z[i] = top[2] + trace.fraction * (bottom[2] - top[2]);
    }
    return true;
}

void server_ideal_pitch_set(void) {
    assert_true(server_player != nullptr);
    assert_true(host_frame_time >= 0);
    float z[FORWARD_MAX];

    if (!(static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_ON_GROUND)) {
        return;
    }

    if (!server_ideal_pitch_heights_sample(z)) {
        return;
    }

    int32_t direction = 0;
    int32_t steps = 0;
    for (int32_t j = 1; j < FORWARD_MAX; j++) {
        assert_true((j - 1) >= 0);
        assert_true((j - 1) < array_count(z));
        int32_t step = static_cast<int32_t>(z[j] - z[j - 1]);
        if (step > -ON_EPSILON && step < ON_EPSILON) {
            continue;
        }

        if (direction && (step - direction > ON_EPSILON || step - direction < -ON_EPSILON)) {
            return; // mixed changes
        }

        steps++;
        direction = step;
    }

    if (!direction) {
        server_player->v.idealpitch = 0;
        return;
    }

    if (steps < 2) {
        return;
    }
    server_player->v.idealpitch = static_cast<float>(-direction) * server_ideal_pitch_scale.value;
}

/*
==================
server_user_friction

==================
*/
static void server_user_friction(void) {
    assert_true(server_player != nullptr);
    assert_true(velocity != nullptr);
    float *velocity_2;
    float speed;
    float new_speed;
    float control;
    vector_3_t start;
    vector_3_t stop;
    float friction;
    trace_t trace;

    velocity_2 = velocity;

    speed = static_cast<float>(
        sqrt(static_cast<double>(velocity_2[0] * velocity_2[0] + velocity_2[1] * velocity_2[1]))
    );
    if (!static_cast<bool>(speed)) {
        return;
    }

    // if the leading edge is over a dropoff, increase friction
    start[0] = stop[0] = origin[0] + velocity_2[0] / speed * 16;
    start[1] = stop[1] = origin[1] + velocity_2[1] / speed * 16;
    start[2] = origin[2] + server_player->v.mins[2];
    stop[2] = start[2] - 34;

    trace = server_move(start, vector_3_origin, vector_3_origin, stop, 1, server_player);

    if (static_cast<double>(trace.fraction) == 1.0) {
        friction = server_friction.value * server_edge_friction.value;
    } else {
        friction = server_friction.value;
    }

    // apply friction
    control = speed < server_stop_speed.value ? server_stop_speed.value : speed;
    new_speed = static_cast<float>(
        static_cast<double>(speed) -
        host_frame_time * static_cast<double>(control) * static_cast<double>(friction)
    );

    if (new_speed < 0) {
        new_speed = 0;
    }
    new_speed /= speed;

    velocity_2[0] = velocity_2[0] * new_speed;
    velocity_2[1] = velocity_2[1] * new_speed;
    velocity_2[2] = velocity_2[2] * new_speed;
}

/*
==============
server_velocity_accelerate
==============
*/
console_variable_t server_speed_max = {"sv_maxspeed", "320", false, true};
console_variable_t server_accelerate = {"sv_accelerate", "10"};

static void server_velocity_accelerate(void) {
    assert_true(velocity != nullptr);
    assert_true(host_frame_time >= 0);
    int32_t i;
    float add_speed;
    float acceleration_speed;
    float current_speed;

    current_speed = vector_dot(velocity, wish_direction);
    add_speed = server_wish_speed - current_speed;
    if (add_speed <= 0) {
        return;
    }
    acceleration_speed = static_cast<float>(
        static_cast<double>(server_accelerate.value) * host_frame_time *
        static_cast<double>(server_wish_speed)
    );
    if (acceleration_speed > add_speed) {
        acceleration_speed = add_speed;
    }

    for (i = 0; i < 3; i++) {
        velocity[i] += acceleration_speed * wish_direction[i];
    }
}

static void server_air_accelerate(vector_3_t wish_velocity) {
    assert_true(server_player != nullptr);
    assert_true(wish_velocity != nullptr);

    int32_t i;
    float add_speed;
    float wish_speed;
    float acceleration_speed;
    float current_speed;

    wish_speed = vector_normalize(wish_velocity);
    if (wish_speed > 30) {
        wish_speed = 30;
    }
    current_speed = vector_dot(velocity, wish_velocity);
    add_speed = wish_speed - current_speed;
    if (add_speed <= 0) {
        return;
    }
    //	accelspeed = server_accelerate.value * host_frame_time;
    acceleration_speed = static_cast<float>(
        static_cast<double>(server_accelerate.value * server_wish_speed) * host_frame_time
    );
    if (acceleration_speed > add_speed) {
        acceleration_speed = add_speed;
    }

    for (i = 0; i < 3; i++) {
        velocity[i] += acceleration_speed * wish_velocity[i];
    }
}

static void punch_angle_drop(void) {
    assert_true(server_player != nullptr);
    assert_true(host_frame_time >= 0);
    float length;

    length = vector_normalize(server_player->v.punchangle);

    length = static_cast<float>(static_cast<double>(length) - (10 * host_frame_time));
    if (length < 0) {
        length = 0;
    }
    vector_scale(server_player->v.punchangle, length, server_player->v.punchangle);
}

/*
===================
server_water_move

===================
*/
// Computes what the player wants in water from the commands; returns the wanted speed.
[[nodiscard]] static float server_water_wish_velocity_get(float *wish_velocity) {
    assert_true(wish_velocity != nullptr);
    assert_true(server_player != nullptr);
    //
    // user intentions
    //
    angle_vectors(server_player->v.v_angle, server_forward, server_right, server_up);

    for (int32_t i = 0; i < 3; i++) {
        wish_velocity[i] = server_forward[i] * server_command.forward_move +
                           server_right[i] * server_command.side_move;
    }

    if (!static_cast<bool>(server_command.forward_move) &&
        !static_cast<bool>(server_command.side_move) &&
        !static_cast<bool>(server_command.up_move)) {
        wish_velocity[2] -= 60; // drift towards bottom
    } else {
        wish_velocity[2] += server_command.up_move;
    }

    float wish_speed = vector_length(wish_velocity);
    if (wish_speed > server_speed_max.value) {
        vector_scale(wish_velocity, server_speed_max.value / wish_speed, wish_velocity);
        wish_speed = server_speed_max.value;
    }
    wish_speed = static_cast<float>(static_cast<double>(wish_speed) * (0.7));
    return wish_speed;
}

static void server_water_move(void) {
    assert_true(server_player != nullptr);
    assert_true(velocity != nullptr);
    vector_3_t wish_velocity;

    float wish_speed = server_water_wish_velocity_get(wish_velocity);

    //
    // water friction
    //
    float speed = vector_length(velocity);
    float new_speed;
    if (static_cast<bool>(speed)) {
        new_speed = static_cast<float>(
            static_cast<double>(speed) - host_frame_time * static_cast<double>(speed) *
                                             static_cast<double>(server_friction.value)
        );
        if (new_speed < 0) {
            new_speed = 0;
        }
        vector_scale(velocity, new_speed / speed, velocity);
    } else {
        new_speed = 0;
    }

    //
    // water acceleration
    //
    if (!static_cast<bool>(wish_speed)) {
        return;
    }

    float add_speed = wish_speed - new_speed;
    if (add_speed <= 0) {
        return;
    }

    // only the direction is needed, not the length
    (void)vector_normalize(wish_velocity);
    float acceleration_speed = static_cast<float>(
        static_cast<double>(server_accelerate.value * wish_speed) * host_frame_time
    );
    if (acceleration_speed > add_speed) {
        acceleration_speed = add_speed;
    }

    for (int32_t i = 0; i < 3; i++) {
        velocity[i] += acceleration_speed * wish_velocity[i];
    }
}

static void server_water_jump(void) {
    assert_true(server_player != nullptr);
    assert_true(velocity != nullptr);
    if (server.time > static_cast<double>(server_player->v.teleport_time) ||
        !static_cast<bool>(server_player->v.waterlevel)) {
        server_player->v.flags = static_cast<float>(
            static_cast<int32_t>(server_player->v.flags) & ~ENTITY_FLAG_WATER_JUMP
        );
        server_player->v.teleport_time = 0;
    }
    server_player->v.velocity[0] = server_player->v.movedir[0];
    server_player->v.velocity[1] = server_player->v.movedir[1];
}

/*
===================
server_air_move

===================
*/
static void server_air_move(void) {
    assert_true(server_player != nullptr);
    assert_true(velocity != nullptr);
    int32_t i;
    vector_3_t wish_velocity;
    float forward_move;
    float side_move;

    angle_vectors(server_player->v.angles, server_forward, server_right, server_up);

    forward_move = server_command.forward_move;
    side_move = server_command.side_move;

    // hack to not let you back into teleporter
    if (server.time < static_cast<double>(server_player->v.teleport_time) && forward_move < 0) {
        forward_move = 0;
    }

    for (i = 0; i < 3; i++) {
        wish_velocity[i] = server_forward[i] * forward_move + server_right[i] * side_move;
    }

    if (static_cast<int32_t>(server_player->v.movetype) != MOVE_TYPE_WALK) {
        wish_velocity[2] = server_command.up_move;
    } else {
        wish_velocity[2] = 0;
    }

    vector_copy(wish_velocity, wish_direction);
    server_wish_speed = vector_normalize(wish_direction);
    if (server_wish_speed > server_speed_max.value) {
        vector_scale(wish_velocity, server_speed_max.value / server_wish_speed, wish_velocity);
        server_wish_speed = server_speed_max.value;
    }

    if (float_is_exactly(server_player->v.movetype, MOVE_TYPE_NOCLIP)) { // noclip
        vector_copy(wish_velocity, velocity);
    } else if (on_ground) {
        server_user_friction();
        server_velocity_accelerate();
    } else { // not on ground, so little effect on velocity
        server_air_accelerate(wish_velocity);
    }
}

/*
===================
server_client_think

the move fields specify an intended velocity in pix/sec
the angle fields specify an exact angular motion in degrees
===================
*/
void server_client_think(void) {
    assert_true(server_player != nullptr);
    assert_true(host_client != nullptr);
    vector_3_t v_angle;

    if (float_is_exactly(server_player->v.movetype, MOVE_TYPE_NONE)) {
        return;
    }

    on_ground = ((static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_ON_GROUND) != 0);

    origin = server_player->v.origin;
    velocity = server_player->v.velocity;

    punch_angle_drop();

    //
    // if dead, behave differently
    //
    if (server_player->v.health <= 0) {
        return;
    }

    //
    // angles
    // show 1/3 the pitch angle and all the roll angle
    server_command = host_client->command;
    angles = server_player->v.angles;

    vector_add(server_player->v.v_angle, server_player->v.punchangle, v_angle);
    angles[ANGLE_ROLL] =
        view_roll_from_velocity_calculate(server_player->v.angles, server_player->v.velocity) * 4;
    if (!static_cast<bool>(server_player->v.fixangle)) {
        angles[ANGLE_PITCH] = -v_angle[ANGLE_PITCH] / 3;
        angles[ANGLE_YAW] = v_angle[ANGLE_YAW];
    }

    if (static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_WATER_JUMP) {
        server_water_jump();
        return;
    }
    //
    // walk
    //
    if ((server_player->v.waterlevel >= 2) &&
        (!float_is_exactly(server_player->v.movetype, MOVE_TYPE_NOCLIP))) {
        server_water_move();
        return;
    }

    server_air_move();
}

/*
===================
server_client_move_read
===================
*/
static void server_client_move_read(user_command_t *move) {
    assert_true(host_client != nullptr);
    assert_true(move != nullptr);

    int32_t i;
    vector_3_t angle;
    int32_t bits;

    // read ping time
    host_client->ping_times[host_client->pings_count % PING_TIMES_COUNT] =
        static_cast<float>(server.time - static_cast<double>(message_float_read()));
    host_client->pings_count++;

    // read current angles
    for (i = 0; i < 3; i++) {
        angle[i] = message_angle_read();
    }

    vector_copy(angle, host_client->edict->v.v_angle);

    // read movement
    move->forward_move = static_cast<float>(message_short_read());
    move->side_move = static_cast<float>(message_short_read());
    move->up_move = static_cast<float>(message_short_read());

    // read buttons
    bits = message_byte_read();
    host_client->edict->v.button0 = static_cast<float>(bits & 1);
    host_client->edict->v.button2 = static_cast<float>((bits & 2) >> 1);

    i = message_byte_read();
    if (i) {
        host_client->edict->v.impulse = static_cast<float>(i);
    }
}

struct client_command_allowed_t {
    const char *name;
    int32_t length;
};

// The commands a client that is not privileged may send, matched on their first letters.
static const client_command_allowed_t CLIENT_COMMANDS_ALLOWED[] = {
    {"status", 6}, {"god", 3},   {"notarget", 8}, {"fly", 3},   {"name", 4},
    {"noclip", 6}, {"say", 3},   {"say_team", 8}, {"tell", 4},  {"color", 5},
    {"kill", 4},   {"pause", 5}, {"spawn", 5},    {"begin", 5}, {"prespawn", 8},
    {"kick", 4},   {"ping", 4},  {"give", 4},     {"ban", 3},
};

// Runs a command string the client sent, if the client may. Returns true when an error is pending.
[[nodiscard]] static bool server_client_string_command_run(char *string) {
    assert_true(string != nullptr);
    assert_true(host_client != nullptr);
    int32_t result;
    if (host_client->privileged) {
        result = 2;
    } else {
        result = 0;
    }
    constexpr int32_t ALLOWED_COUNT =
        sizeof(CLIENT_COMMANDS_ALLOWED) / sizeof(CLIENT_COMMANDS_ALLOWED[0]);
    for (int32_t i = 0; i < ALLOWED_COUNT; i++) {
        if (string_compare_case_insensitive_limited(
                string, CLIENT_COMMANDS_ALLOWED[i].name, CLIENT_COMMANDS_ALLOWED[i].length
            ) == 0) {
            result = 1;
            break;
        }
    }
    if (result == 2) {
        command_buffer_text_insert(string);
    } else if (result == 1) {
        command_string_execute(string, COMMAND_SOURCE_CLIENT);
        if (host_error_state.pending) {
            return true;
        }
    } else {
        console_debug_printf("%s tried to %s\n", host_client->name, string);
    }
    return false;
}

/*
===================
server_client_commands_read

Runs the commands in the message just received. Returns false if the client
should be killed. Returns true if an error is pending, callers check that first.
===================
*/
[[nodiscard]] static bool server_client_commands_read(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client >= server_static.clients);
    assert_true(host_client < server_static.clients + server_static.clients_max);

    for (int32_t command_count = 0;
         loop_iteration_check(true, command_count, NETWORK_MESSAGE_MAX + 1);
         command_count++) {
        if (!host_client->active) {
            return false; // a command caused an error
        }

        if (message_bad_read) {
            system_printf("SV_ReadClientMessage: badread\n");
            return false;
        }

        int32_t command = message_char_read();

        switch (command) {
            case -1:
                return true; // end of message

            default:
                system_printf("SV_ReadClientMessage: unknown command char\n");
                return false;

            case CLIENT_TO_SERVER_NO_OPERATION:
                //				system_printf ("CLIENT_TO_SERVER_NO_OPERATION\n");
                break;

            case CLIENT_TO_SERVER_STRING_COMMAND:
                if (server_client_string_command_run(message_string_read())) {
                    return true; // the result is ignored, the error is unwinding
                }
                break;

            case CLIENT_TO_SERVER_DISCONNECT:
                //				system_printf ("server_client_message_read: client disconnected\n");
                return false;

            case CLIENT_TO_SERVER_MOVE:
                server_client_move_read(&host_client->command);
                break;
        }
    }
    system_error("server_client_commands_read: client sent too many commands in one message");
}

/*
===================
server_client_message_read

Returns false if the client should be killed
===================
*/
[[nodiscard]] static bool server_client_message_read(void) {
    assert_true(host_client != nullptr);
    assert_true(host_client >= server_static.clients);
    assert_true(host_client < server_static.clients + server_static.clients_max);
    int32_t result;

    for (int32_t read_count = 0;
         loop_iteration_check(true, read_count, NETWORK_MESSAGES_PER_CALL_MAX);
         read_count++) {
        result = network_message_get(host_client->network_connection);
        if (result == -1) {
            system_printf("SV_ReadClientMessage: NET_GetMessage failed\n");
            return false;
        }
        if (!result) {
            return true;
        }

        message_reading_begin();
        if (!server_client_commands_read()) {
            return false;
        }
        if (host_error_state.pending) {
            return true;
        }
    }
    system_error("server_client_message_read: client flooded the server with messages");
}

/*
==================
server_clients_run
==================
*/
void server_clients_run(void) {
    assert_true(server_static.clients_max >= 0);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    bool client_ok;

    for (i = 0, host_client = server_static.clients; i < server_static.clients_max;
         i++, host_client++) {
        if (!host_client->active) {
            continue;
        }

        server_player = host_client->edict;

        client_ok = server_client_message_read();
        if (host_error_state.pending) {
            return;
        }
        if (!client_ok) {
            server_client_drop(false); // client misbehaved...
            if (host_error_state.pending) {
                return;
            }
            continue;
        }

        if (!host_client->spawned) {
            // clear client movement until a new packet is received
            // the result is the destination pointer
            (void)memset(&host_client->command, 0, sizeof(host_client->command));
            continue;
        }

        // always pause in single player if in console or menus
        if (!server.paused &&
            (server_static.clients_max > 1 || key_destination == KEY_DESTINATION_GAME)) {
            server_client_think();
        }
    }
}
