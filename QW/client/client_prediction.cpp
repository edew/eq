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

static console_variable_t client_no_prediction = {"cl_nopred", "0"};
static console_variable_t client_push_latency = {"pushlatency", "-999"};

extern frame_t *view_frame;

// user_command_t.msec is a byte: 255 -> 127 -> 63 -> 31 is three halvings
enum {
    CLIENT_PREDICT_PIECES_MAX = 8
};

/*
==============
client_leaf_predict
==============
*/
static void client_leaf_predict(
    player_state_t *from, player_state_t *to, user_command_t *user_command, bool spectator
) {
    assert_true(from != nullptr && to != nullptr);
    assert_true(user_command != nullptr);
    assert_true(
        player_move_state.physics_entity_count >= 1 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    vector_copy(from->origin, player_move_state.origin);
    //	vector_copy (from->viewangles, player_move.angles);
    vector_copy(user_command->angles, player_move_state.angles);
    vector_copy(from->velocity, player_move_state.velocity);

    player_move_state.buttons_old = from->buttons_old;
    player_move_state.water_jump_time = from->water_jump_time;
    player_move_state.dead = client_state.stats[STATISTIC_HEALTH] <= 0;
    player_move_state.spectator = static_cast<int32_t>(spectator);

    player_move_state.command = *user_command;

    player_move();
    //for (i=0 ; i<3 ; i++)
    //player_move.origin[i] = ((int)(player_move.origin[i]*8))*0.125;
    to->water_jump_time = player_move_state.water_jump_time;
    to->buttons_old = player_move_state.command.buttons;
    vector_copy(player_move_state.origin, to->origin);
    vector_copy(player_move_state.angles, to->view_angles);
    vector_copy(player_move_state.velocity, to->velocity);
    to->on_ground = on_ground;

    to->weapon_frame = from->weapon_frame;
}

/*
==============
client_user_command_predict

Splits very long moves: msec is a byte, so halving until it is at most 50
takes at most 3 steps and yields at most 8 identical pieces, chained from
`from` through a temporary state to `to`.
==============
*/
void client_user_command_predict(
    player_state_t *from, player_state_t *to, user_command_t *user_command, bool spectator
) {
    assert_true(from != nullptr && to != nullptr);
    assert_true(user_command != nullptr);
    user_command_t split = *user_command;
    int32_t pieces = 1;

    for (int32_t iteration = 0;
         loop_iteration_check(split.milliseconds > 50, iteration, CLIENT_PREDICT_PIECES_MAX);
         iteration++) {
        split.milliseconds /= 2;
        pieces *= 2;
        if (pieces > CLIENT_PREDICT_PIECES_MAX) {
            system_error("CL_PredictUsercmd: too many pieces");
        }
    }
    assert_true(pieces >= 1 && pieces <= CLIENT_PREDICT_PIECES_MAX);
    assert_true(split.milliseconds <= 50 || pieces == CLIENT_PREDICT_PIECES_MAX);
    if (pieces == 1) {
        client_leaf_predict(from, to, user_command, spectator);
        return;
    }
    player_state_t temporary;
    player_state_t *source = from;
    for (int32_t piece = 0; piece < pieces; piece++) {
        player_state_t *destination = (piece == pieces - 1) ? to : &temporary;
        client_leaf_predict(source, destination, &split, spectator);
        source = &temporary;
    }
}

/*
==============
client_move_predict
==============
*/
// Updates the client time and decides whether there is anything to predict.
[[nodiscard]] static bool client_move_predict_ready(void) {
    assert_true(client_static.network_channel.incoming_sequence >= 0);
    assert_true(client_static.network_channel.outgoing_sequence >= 0);
    if (client_push_latency.value > 0) {
        console_variable_set("pushlatency", "0");
    }

    if (client_state.paused) {
        return false;
    }

    client_state.time = real_time - static_cast<double>(client_static.latency) -
                        static_cast<double>(client_push_latency.value) * 0.001;
    if (client_state.time > real_time) {
        client_state.time = real_time;
    }

    if (client_state.intermission) {
        return false;
    }

    if (!client_state.valid_sequence) {
        return false;
    }

    // the physics entity 0 is the world model: before the map has loaded there
    // is nothing to predict through
    if (client_state.world_model == nullptr ||
        player_move_state.physics_entities[0].model == nullptr) {
        return false;
    }

    return client_static.network_channel.outgoing_sequence -
               client_static.network_channel.incoming_sequence <
           UPDATE_BACKUP - 1;
}

// Sets the simulated origin and velocity to the exact state of one frame.
static void client_move_predict_frame_copy(const frame_t *frame) {
    assert_true(frame != nullptr);
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    vector_copy(
        frame->player_state[client_state.player_number].velocity, client_state.simulated_velocity
    );
    vector_copy(
        frame->player_state[client_state.player_number].origin, client_state.simulated_origin
    );
}

// Interpolates the simulated state between the last two predicted frames.
static void client_move_predict_interpolate(const frame_t *from, const frame_t *to) {
    assert_true(from != nullptr);
    assert_true(to != nullptr);
    float factor;
    if (float_is_exactly(to->sent_time, from->sent_time)) {
        factor = 0;
    } else {
        factor = static_cast<float>(
            (client_state.time - from->sent_time) / (to->sent_time - from->sent_time)
        );

        if (factor < 0) {
            factor = 0;
        }
        if (factor > 1) {
            factor = 1;
        }
    }

    for (int32_t i = 0; i < 3; i++) {
        if (fabs(
                static_cast<double>(
                    from->player_state[client_state.player_number].origin[i] -
                    to->player_state[client_state.player_number].origin[i]
                )
            ) > 128) { // teleported, so don't lerp
            client_move_predict_frame_copy(to);
            return;
        }
    }

    assert_true(factor >= 0.0F && factor <= 1.0F);
    for (int32_t i = 0; i < 3; i++) {
        client_state.simulated_origin[i] =
            from->player_state[client_state.player_number].origin[i] +
            factor * (to->player_state[client_state.player_number].origin[i] -
                      from->player_state[client_state.player_number].origin[i]);
        client_state.simulated_velocity[i] =
            from->player_state[client_state.player_number].velocity[i] +
            factor * (to->player_state[client_state.player_number].velocity[i] -
                      from->player_state[client_state.player_number].velocity[i]);
    }
}

// The two frames the predicted position is interpolated between.
struct frame_pair_t {
    frame_t *from;
    frame_t *to;
};

// Predicts forward from the last frame received until client_state.time <=
// to->sent_time.  Leaves the last two frames in the pair.  Returns false
// when there is nothing to interpolate with.
[[nodiscard]] static bool client_frames_predict(frame_pair_t *pair) {
    assert_true(pair != nullptr && pair->from != nullptr);
    assert_true(pair->to == nullptr);
    // predict forward until client_state.time <= to->senttime
    const int32_t physics_entity_old = player_move_state.physics_entity_count;
    client_solid_players_set(client_state.player_number);

    //	to = &client_state.frames[client_static.network_channel.incoming_sequence & UPDATE_MASK];

    int32_t i;
    for (i = 1; i < UPDATE_BACKUP - 1 && client_static.network_channel.incoming_sequence + i <
                                             client_static.network_channel.outgoing_sequence;
         i++) {
        pair->to =
            &client_state
                 .frames[(client_static.network_channel.incoming_sequence + i) & UPDATE_MASK];
        client_user_command_predict(
            &pair->from->player_state[client_state.player_number],
            &pair->to->player_state[client_state.player_number],
            &pair->to->command,
            client_state.spectator
        );
        if (pair->to->sent_time >= client_state.time) {
            break;
        }
        pair->from = pair->to;
    }

    player_move_state.physics_entity_count = physics_entity_old;

    return i != UPDATE_BACKUP - 1 && pair->to != nullptr;
}

void client_move_predict(void) {
    assert_true(client_state.player_number >= 0 && client_state.player_number < CLIENTS_MAX);
    assert_true(client_static.network_channel.incoming_sequence >= 0);
    assert_true(client_static.network_channel.outgoing_sequence >= 0);
    if (!client_move_predict_ready()) {
        return;
    }

    vector_copy(client_state.view_angles, client_state.simulated_angles);

    // this is the last frame received from the server
    frame_t *from =
        &client_state.frames[client_static.network_channel.incoming_sequence & UPDATE_MASK];

    // we can now render a frame
    if (client_static.state ==
        CLIENT_CONNECTION_STATE_ON_SERVER) { // first update is the final signon stage
        char text[1024];

        client_static.state = CLIENT_CONNECTION_STATE_ACTIVE;
        string_format(text, "QuakeWorld: %s", client_static.server_name);
    }

    if (static_cast<bool>(client_no_prediction.value)) {
        client_move_predict_frame_copy(from);
        return;
    }

    frame_pair_t pair = {from, nullptr};
    if (!client_frames_predict(&pair)) {
        return; // net hasn't deliver packets in a long time...
    }

    // now interpolate some fraction of the final frame
    client_move_predict_interpolate(pair.from, pair.to);
}

/*
==============
client_prediction_initialize
==============
*/
void client_prediction_initialize(void) {
    assert_true(!host_initialized);
    assert_true(client_push_latency.string != nullptr);
    console_variable_register(&client_push_latency);
    console_variable_register(&client_no_prediction);
}
