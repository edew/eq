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

#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"

move_variables_t move_variables;

player_move_t player_move_state;

int32_t on_ground;
int32_t water_level;
int32_t water_type;

static float frame_time;

static vector_3_t player_move_forward, player_move_right, player_move_up;

vector_3_t player_minimums = {-16, -16, -24};
vector_3_t player_maximums = {16, 16, 32};

// the defaults of move_variables_t: gravity 800, stop speed 100, speed max 320,
// spectator speed max 500, accelerate 10, air accelerate 0.7, water accelerate 10,
// friction 6, water friction 1

void player_move_initialize(void) {
    player_move_box_hull_initialize();
}

constexpr int32_t STEP_SIZE = 18;

constexpr int32_t BUTTON_JUMP = 2;

/*
==================
player_move_clip_velocity

Slide off of the impacting object
returns the blocked flags (1 = floor, 2 = step / wall)
==================
*/
constexpr double STOP_EPSILON = 0.1;

[[nodiscard]] static int32_t player_move_clip_velocity(
    vector_3_t input, vector_3_t normal, vector_3_t output, float over_bounce
) {
    assert_true(input != nullptr && normal != nullptr);
    assert_true(output != nullptr);
    float back_off;
    float change;
    int32_t i;
    int32_t blocked;

    blocked = 0;
    if (normal[2] > 0) {
        blocked |= 1; // floor
    }
    if (!static_cast<bool>(normal[2])) {
        blocked |= 2; // step
    }

    back_off = vector_dot(input, normal) * over_bounce;

    for (i = 0; i < 3; i++) {
        change = normal[i] * back_off;
        output[i] = input[i] - change;
        if (static_cast<double>(output[i]) > -STOP_EPSILON &&
            static_cast<double>(output[i]) < STOP_EPSILON) {
            output[i] = 0;
        }
    }

    assert_true(blocked >= 0 && blocked <= 3);
    return blocked;
}

/*
============
player_move_fly_move

The basic solid body movement clip that slides along multiple planes
============
*/
constexpr int32_t MOVE_CLIP_PLANES_MAX = 5;
constexpr int32_t MOVE_BUMPS_MAX = 4;

// Clips original_velocity so that it parallels all of the clip planes, or
// along the crease of two of them.  Returns false when the player is stopped
// dead and the move must end.
[[nodiscard]] static bool player_move_planes_clip(
    vector_3_t original_velocity, vector_3_t planes[MOVE_CLIP_PLANES_MAX], int32_t planes_count
) {
    assert_true(original_velocity != nullptr && planes != nullptr);
    assert_true(planes_count > 0 && planes_count <= MOVE_CLIP_PLANES_MAX);
    int32_t i;
    int32_t j;
    vector_3_t direction;
    for (i = 0; i < loop_bound_check(planes_count, MOVE_CLIP_PLANES_MAX); i++) {
        // the blocked flags are not needed, only the clipped velocity.
        (void)player_move_clip_velocity(
            original_velocity, planes[i], player_move_state.velocity, 1
        );
        for (j = 0; j < loop_bound_check(planes_count, MOVE_CLIP_PLANES_MAX); j++) {
            if (j != i) {
                if (vector_dot(player_move_state.velocity, planes[j]) < 0) {
                    break; // not ok
                }
            }
        }
        if (j == planes_count) {
            break;
        }
    }

    if (i != planes_count) { // go along this plane
        return true;
    }
    // go along the crease
    if (planes_count != 2) {
        //				console_printf ("clip velocity, numplanes == %i\n",numplanes);
        vector_copy(vector_3_origin, player_move_state.velocity);
        return false;
    }
    vector_cross(planes[0], planes[1], direction);
    const float delta = vector_dot(direction, player_move_state.velocity);
    vector_scale(direction, delta, player_move_state.velocity);
    return true;
}

// Where a fly move stands between bumps.
struct fly_move_t {
    vector_3_t planes[MOVE_CLIP_PLANES_MAX];
    vector_3_t primal_velocity;
    vector_3_t original_velocity;
    int32_t planes_count;
    float time_left;
    int32_t blocked;
};

enum fly_bump_result_t {
    FLY_BUMP_CONTINUE,
    FLY_BUMP_STOP,
    FLY_BUMP_TRAPPED
};

// Saves the entity the player touched for contact processing.
static void player_move_touch_record(int32_t entity) {
    assert_true(player_move_state.touch_count < PHYSICS_ENTITIES_MAX);
    assert_true(entity >= 0 && entity < player_move_state.physics_entity_count);
    player_move_state.touch_index[player_move_state.touch_count] = entity;
    player_move_state.touch_count++;
}

// Moves the player along its velocity until it hits something, then slides it
// along what it hit.
[[nodiscard]] static fly_bump_result_t player_move_fly_bump(fly_move_t *fly) {
    assert_true(fly != nullptr);
    assert_true(fly->planes_count >= 0 && fly->planes_count <= MOVE_CLIP_PLANES_MAX);
    vector_3_t end;
    for (int32_t i = 0; i < 3; i++) {
        end[i] = player_move_state.origin[i] + fly->time_left * player_move_state.velocity[i];
    }

    const player_move_trace_t trace = player_move_player(player_move_state.origin, end);

    if (trace.start_solid || trace.all_solid) { // entity is trapped in another solid
        vector_copy(vector_3_origin, player_move_state.velocity);
        return FLY_BUMP_TRAPPED;
    }

    if (trace.fraction > 0) { // actually covered some distance
        vector_copy(trace.end_position, player_move_state.origin);
        fly->planes_count = 0;
    }

    if (float_is_exactly(trace.fraction, 1)) {
        return FLY_BUMP_STOP; // moved the entire distance
    }

    player_move_touch_record(trace.entity);

    if (static_cast<double>(trace.plane.normal[2]) > 0.7) {
        fly->blocked |= 1; // floor
    }
    if (!static_cast<bool>(trace.plane.normal[2])) {
        fly->blocked |= 2; // step
    }

    fly->time_left -= fly->time_left * trace.fraction;

    // cliped to another plane
    if (fly->planes_count >= MOVE_CLIP_PLANES_MAX) { // this shouldn't really happen
        vector_copy(vector_3_origin, player_move_state.velocity);
        return FLY_BUMP_STOP;
    }

    vector_copy(trace.plane.normal, fly->planes[fly->planes_count]);
    fly->planes_count++;

    // modify original_velocity so it parallels all of the clip planes
    if (!player_move_planes_clip(fly->original_velocity, fly->planes, fly->planes_count)) {
        return FLY_BUMP_STOP;
    }

    // if original velocity is against the original velocity, stop dead
    // to avoid tiny occilations in sloping corners
    if (vector_dot(player_move_state.velocity, fly->primal_velocity) <= 0) {
        vector_copy(vector_3_origin, player_move_state.velocity);
        return FLY_BUMP_STOP;
    }
    return FLY_BUMP_CONTINUE;
}

[[nodiscard]] static int32_t player_move_fly_move(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(
        player_move_state.touch_count >= 0 && player_move_state.touch_count <= PHYSICS_ENTITIES_MAX
    );
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    const int32_t bumps_count = MOVE_BUMPS_MAX;

    fly_move_t fly;
    fly.blocked = 0;
    vector_copy(player_move_state.velocity, fly.original_velocity);
    vector_copy(player_move_state.velocity, fly.primal_velocity);
    fly.planes_count = 0;
    fly.time_left = frame_time;

    for (int32_t bump_count = 0; bump_count < loop_bound_check(bumps_count, MOVE_BUMPS_MAX);
         bump_count++) {
        const fly_bump_result_t result = player_move_fly_bump(&fly);
        if (result == FLY_BUMP_TRAPPED) {
            return 3;
        }
        if (result == FLY_BUMP_STOP) {
            break;
        }
    }

    if (static_cast<bool>(player_move_state.water_jump_time)) {
        vector_copy(fly.primal_velocity, player_move_state.velocity);
    }
    assert_true(fly.blocked >= 0 && fly.blocked <= 3);
    return fly.blocked;
}

// Tries the move again one stair height up and pressed back down, and keeps
// whichever of that and the slide move at down went farther.
static void
player_move_stair_step(const vector_3_t original, vector_3_t down, vector_3_t down_velocity) {
    assert_true(original != nullptr && down != nullptr);
    assert_true(down_velocity != nullptr);
    vector_3_t destination;

    // move up a stair height
    vector_copy(player_move_state.origin, destination);
    destination[2] += STEP_SIZE;
    player_move_trace_t trace = player_move_player(player_move_state.origin, destination);
    if (!trace.start_solid && !trace.all_solid) {
        vector_copy(trace.end_position, player_move_state.origin);
    }

    // slide move
    // the blocked flags are not needed here.
    (void)player_move_fly_move();

    // press down the stepheight
    vector_copy(player_move_state.origin, destination);
    destination[2] -= STEP_SIZE;
    trace = player_move_player(player_move_state.origin, destination);
    bool use_down = static_cast<double>(trace.plane.normal[2]) < 0.7;
    if (!use_down) {
        if (!trace.start_solid && !trace.all_solid) {
            vector_copy(trace.end_position, player_move_state.origin);
        }
        vector_3_t up;
        vector_copy(player_move_state.origin, up);

        // decide which one went farther
        const float down_distance = (down[0] - original[0]) * (down[0] - original[0]) +
                                    (down[1] - original[1]) * (down[1] - original[1]);
        const float up_distance = (up[0] - original[0]) * (up[0] - original[0]) +
                                  (up[1] - original[1]) * (up[1] - original[1]);
        use_down = down_distance > up_distance;
    }

    if (use_down) {
        vector_copy(down, player_move_state.origin);
        vector_copy(down_velocity, player_move_state.velocity);
    } else { // copy z value from slide move
        player_move_state.velocity[2] = down_velocity[2];
    }
}

/*
=============
player_move_ground_move

Player is on ground, with no upwards velocity
=============
*/
static void player_move_ground_move(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(
        player_move_state.touch_count >= 0 && player_move_state.touch_count <= PHYSICS_ENTITIES_MAX
    );

    player_move_state.velocity[2] = 0;
    if (!static_cast<bool>(player_move_state.velocity[0]) &&
        !static_cast<bool>(player_move_state.velocity[1]) &&
        !static_cast<bool>(player_move_state.velocity[2])) {
        return;
    }

    // first try just moving to the destination
    vector_3_t destination;
    destination[0] = player_move_state.origin[0] + player_move_state.velocity[0] * frame_time;
    destination[1] = player_move_state.origin[1] + player_move_state.velocity[1] * frame_time;
    destination[2] = player_move_state.origin[2];

    // first try moving directly to the next spot
    vector_3_t start;
    vector_copy(destination, start);
    player_move_trace_t trace = player_move_player(player_move_state.origin, destination);
    if (float_is_exactly(trace.fraction, 1)) {
        vector_copy(trace.end_position, player_move_state.origin);
        return;
    }

    // try sliding forward both on ground and up 16 pixels
    // take the move that goes farthest
    vector_3_t original;
    vector_copy(player_move_state.origin, original);
    vector_3_t original_velocity;
    vector_copy(player_move_state.velocity, original_velocity);

    // slide move
    // the blocked flags are not needed here.
    (void)player_move_fly_move();

    vector_3_t down;
    vector_copy(player_move_state.origin, down);
    vector_3_t down_velocity;
    vector_copy(player_move_state.velocity, down_velocity);

    vector_copy(original, player_move_state.origin);
    vector_copy(original_velocity, player_move_state.velocity);

    player_move_stair_step(original, down, down_velocity);

    // if at a dead stop, retry the move with nudges to get around lips
}

// Whether the ground drops away just ahead of the player's leading edge.
[[nodiscard]] static bool player_move_dropoff_ahead(float speed) {
    assert_true(speed >= 1.0F);
    assert_true(on_ground >= -1);
    if (on_ground == -1) {
        return false;
    }
    const float *velocity = player_move_state.velocity;
    vector_3_t stop;
    vector_3_t start;
    start[0] = stop[0] = player_move_state.origin[0] + velocity[0] / speed * 16;
    start[1] = stop[1] = player_move_state.origin[1] + velocity[1] / speed * 16;
    start[2] = player_move_state.origin[2] + player_minimums[2];
    stop[2] = start[2] - 34;

    const player_move_trace_t trace = player_move_player(start, stop);

    return float_is_exactly(trace.fraction, 1);
}

/*
==================
player_move_friction

Handles both ground friction and water friction
==================
*/
static void player_move_friction(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(water_level >= 0 && water_level <= 3);
    assert_true(on_ground >= -1);
    if (static_cast<bool>(player_move_state.water_jump_time)) {
        return;
    }

    float *velocity = player_move_state.velocity;

    const float speed = static_cast<float>(sqrt(
        static_cast<double>(
            velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]
        )
    ));
    if (speed < 1) {
        velocity[0] = 0;
        velocity[1] = 0;
        return;
    }

    float friction = move_variables.friction;

    // if the leading edge is over a dropoff, increase friction
    if (player_move_dropoff_ahead(speed)) {
        friction *= 2;
    }

    float drop = 0;

    if (water_level >= 2) { // apply water friction
        drop +=
            speed * move_variables.water_friction * static_cast<float>(water_level) * frame_time;
    } else if (on_ground != -1) // apply ground friction
    {
        const float control = speed < move_variables.stop_speed ? move_variables.stop_speed : speed;
        drop += control * friction * frame_time;
    }

    // scale the velocity
    float speed_new = speed - drop;
    if (speed_new < 0) {
        speed_new = 0;
    }
    speed_new /= speed;

    velocity[0] = velocity[0] * speed_new;
    velocity[1] = velocity[1] * speed_new;
    velocity[2] = velocity[2] * speed_new;
}

/*
==============
player_move_accelerate
==============
*/
static void
player_move_accelerate(vector_3_t wish_directory, float wish_speed, float acceleration) {
    assert_true(frame_time >= 0.0F);
    assert_true(wish_directory != nullptr);

    if (player_move_state.dead) {
        return;
    }
    if (static_cast<bool>(player_move_state.water_jump_time)) {
        return;
    }

    float speed_current = vector_dot(player_move_state.velocity, wish_directory);
    float add_speed = wish_speed - speed_current;
    if (add_speed <= 0) {
        return;
    }
    float acceleration_speed = acceleration * frame_time * wish_speed;
    if (acceleration_speed > add_speed) {
        acceleration_speed = add_speed;
    }

    for (int32_t i = 0; i < 3; i++) {
        player_move_state.velocity[i] += acceleration_speed * wish_directory[i];
    }
}

static void
player_move_air_accelerate(vector_3_t wish_directory, float wish_speed, float acceleration) {
    assert_true(frame_time >= 0.0F);
    assert_true(wish_directory != nullptr);
    float add_speed;
    float acceleration_speed;
    float speed_current;
    float wish_speed_limited = wish_speed;

    if (player_move_state.dead) {
        return;
    }
    if (static_cast<bool>(player_move_state.water_jump_time)) {
        return;
    }

    if (wish_speed_limited > 30) {
        wish_speed_limited = 30;
    }
    speed_current = vector_dot(player_move_state.velocity, wish_directory);
    add_speed = wish_speed_limited - speed_current;
    if (add_speed <= 0) {
        return;
    }
    acceleration_speed = acceleration * wish_speed * frame_time;
    if (acceleration_speed > add_speed) {
        acceleration_speed = add_speed;
    }

    for (int32_t i = 0; i < 3; i++) {
        player_move_state.velocity[i] += acceleration_speed * wish_directory[i];
    }
}

// Computes the swimming wish direction and speed from the user command.
static void player_move_water_wish_get(vector_3_t wish_directory, float *wish_speed) {
    assert_true(wish_directory != nullptr && wish_speed != nullptr);
    vector_3_t wish_velocity;
    //
    // user intentions
    //
    for (int32_t i = 0; i < 3; i++) {
        wish_velocity[i] =
            player_move_forward[i] * static_cast<float>(player_move_state.command.forward_move) +
            player_move_right[i] * static_cast<float>(player_move_state.command.side_move);
    }

    if (!player_move_state.command.forward_move && !player_move_state.command.side_move &&
        !player_move_state.command.up_move) {
        wish_velocity[2] -= 60; // drift towards bottom
    } else {
        wish_velocity[2] += static_cast<float>(player_move_state.command.up_move);
    }

    vector_copy(wish_velocity, wish_directory);
    *wish_speed = vector_normalize(wish_directory);

    if (*wish_speed > move_variables.speed_max) {
        vector_scale(wish_velocity, move_variables.speed_max / *wish_speed, wish_velocity);
        *wish_speed = move_variables.speed_max;
    }
    // The clamp holds for any server setting, negative or NaN included.
    assert_true(!(*wish_speed > move_variables.speed_max));
    *wish_speed = static_cast<float>(static_cast<double>(*wish_speed) * (0.7));
}

/*
===================
player_move_water_move

===================
*/
static void player_move_water_move(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(water_level >= 2 && water_level <= 3);
    assert_true(
        player_move_state.touch_count >= 0 && player_move_state.touch_count <= PHYSICS_ENTITIES_MAX
    );
    vector_3_t wish_directory;
    float wish_speed;

    player_move_water_wish_get(wish_directory, &wish_speed);

    //
    // water acceleration
    //
    //	if (player_move.waterjumptime)
    //		console_printf ("wm->%f, %f, %f\n", player_move.velocity[0], player_move.velocity[1], player_move.velocity[2]);
    player_move_accelerate(wish_directory, wish_speed, move_variables.water_accelerate);

    // assume it is a stair or a slope, so press down from stepheight above
    vector_3_t destination;
    vector_multiply_add(
        player_move_state.origin, frame_time, player_move_state.velocity, destination
    );
    vector_3_t start;
    vector_copy(destination, start);
    start[2] += STEP_SIZE + 1;
    const player_move_trace_t trace = player_move_player(start, destination);
    if (!trace.start_solid && !trace.all_solid) // FIXME: check steep slope?
    {                                           // walked up the step
        vector_copy(trace.end_position, player_move_state.origin);
        return;
    }

    // the blocked flags are not needed here.
    (void)player_move_fly_move();
    //	if (player_move.waterjumptime)
    //		console_printf ("<-wm%f, %f, %f\n", player_move.velocity[0], player_move.velocity[1], player_move.velocity[2]);
}

// Computes the walking wish direction and speed, clamped to the server's
// maximum speed.
static void player_move_air_wish_get(vector_3_t wish_directory, float *wish_speed) {
    assert_true(wish_directory != nullptr && wish_speed != nullptr);
    const float forward_move = player_move_state.command.forward_move;
    const float side_move = player_move_state.command.side_move;

    player_move_forward[2] = 0;
    player_move_right[2] = 0;
    vector_normalize_direction(player_move_forward);
    vector_normalize_direction(player_move_right);

    vector_3_t wish_velocity;
    for (int32_t i = 0; i < 2; i++) {
        wish_velocity[i] = player_move_forward[i] * forward_move + player_move_right[i] * side_move;
    }
    wish_velocity[2] = 0;

    vector_copy(wish_velocity, wish_directory);
    *wish_speed = vector_normalize(wish_directory);

    //
    // clamp to server defined max speed
    //
    if (*wish_speed > move_variables.speed_max) {
        vector_scale(wish_velocity, move_variables.speed_max / *wish_speed, wish_velocity);
        *wish_speed = move_variables.speed_max;
    }
    // The clamp holds for any server setting, negative or NaN included.
    assert_true(!(*wish_speed > move_variables.speed_max));
}

/*
===================
player_move_air_move

===================
*/
static void player_move_air_move(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(water_level >= 0 && water_level < 2);
    assert_true(on_ground >= -1);
    vector_3_t wish_directory;
    float wish_speed;

    player_move_air_wish_get(wish_directory, &wish_speed);

    //	if (player_move.waterjumptime)
    //		console_printf ("am->%f, %f, %f\n", player_move.velocity[0], player_move.velocity[1], player_move.velocity[2]);

    if (on_ground != -1) {
        player_move_state.velocity[2] = 0;
        player_move_accelerate(wish_directory, wish_speed, move_variables.accelerate);
        player_move_state.velocity[2] -=
            move_variables.entity_gravity * move_variables.gravity * frame_time;
        player_move_ground_move();
    } else { // not on ground, so little effect on velocity
        player_move_air_accelerate(wish_directory, wish_speed, move_variables.accelerate);

        // add gravity
        player_move_state.velocity[2] -=
            move_variables.entity_gravity * move_variables.gravity * frame_time;

        // the blocked flags are not needed here.
        (void)player_move_fly_move();
    }

    //console_printf("airmove:vec: %4.2f %4.2f %4.2f\n",
    //			player_move.velocity[0],
    //			player_move.velocity[1],
    //			player_move.velocity[2]);
    //

    //	if (player_move.waterjumptime)
    //		console_printf ("<-am%f, %f, %f\n", player_move.velocity[0], player_move.velocity[1], player_move.velocity[2]);
}

// Finds how deep in water the player is by probing the point contents at the
// feet, the middle and the eyes.  point carries the x and y of the player.
static void player_move_water_level_get(vector_3_t point) {
    assert_true(point != nullptr);
    assert_true(on_ground >= -1);
    //
    // get waterlevel
    //
    water_level = 0;
    water_type = CONTENTS_EMPTY;

    point[2] = player_move_state.origin[2] + player_minimums[2] + 1;
    int32_t cont = player_move_point_contents(point);

    if (cont <= CONTENTS_WATER) {
        water_type = cont;
        water_level = 1;
        point[2] = static_cast<vector_component_t>(
            static_cast<double>(player_move_state.origin[2]) +
            (static_cast<double>(player_minimums[2] + player_maximums[2])) * 0.5
        );
        cont = player_move_point_contents(point);
        if (cont <= CONTENTS_WATER) {
            water_level = 2;
            point[2] = player_move_state.origin[2] + 22;
            cont = player_move_point_contents(point);
            if (cont <= CONTENTS_WATER) {
                water_level = 3;
            }
        }
    }
}

/*
=============
player_move_position_categorize
=============
*/
static void player_move_position_categorize(void) {
    assert_true(
        player_move_state.touch_count >= 0 && player_move_state.touch_count <= PHYSICS_ENTITIES_MAX
    );
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    vector_3_t point;

    // if the player hull point one unit down is solid, the player
    // is on ground

    // see if standing on something solid
    point[0] = player_move_state.origin[0];
    point[1] = player_move_state.origin[1];
    point[2] = player_move_state.origin[2] - 1;
    if (player_move_state.velocity[2] > 180) {
        on_ground = -1;
    } else {
        const player_move_trace_t trace = player_move_player(player_move_state.origin, point);
        if (static_cast<double>(trace.plane.normal[2]) < 0.7) {
            on_ground = -1; // too steep
        } else {
            on_ground = trace.entity;
        }
        if (on_ground != -1) {
            player_move_state.water_jump_time = 0;
            if (!trace.start_solid && !trace.all_solid) {
                vector_copy(trace.end_position, player_move_state.origin);
            }
        }

        // standing on an entity other than the world
        if (trace.entity > 0) {
            assert_true(player_move_state.touch_count < PHYSICS_ENTITIES_MAX);
            assert_true(trace.entity < player_move_state.physics_entity_count);
            player_move_state.touch_index[player_move_state.touch_count] = trace.entity;
            player_move_state.touch_count++;
        }
    }

    player_move_water_level_get(point);
    assert_true(water_level >= 0 && water_level <= 3);
    assert_true(on_ground >= -1);
}

/*
=============
button_jump
=============
*/
static void button_jump(void) {
    assert_true(water_level >= 0 && water_level <= 3);
    assert_true(on_ground >= -1);
    assert_true(frame_time >= 0.0F);
    if (player_move_state.dead) {
        player_move_state.buttons_old |= BUTTON_JUMP; // don't jump again until released
        return;
    }

    if (static_cast<bool>(player_move_state.water_jump_time)) {
        player_move_state.water_jump_time -= frame_time;
        if (player_move_state.water_jump_time < 0) {
            player_move_state.water_jump_time = 0;
        }
        return;
    }

    if (water_level >= 2) { // swimming, not jumping
        on_ground = -1;

        if (water_type == CONTENTS_WATER) {
            player_move_state.velocity[2] = 100;
        } else if (water_type == CONTENTS_SLIME) {
            player_move_state.velocity[2] = 80;
        } else {
            player_move_state.velocity[2] = 50;
        }
        return;
    }

    if (on_ground == -1) {
        return; // in air, so no effect
    }

    if (player_move_state.buttons_old & BUTTON_JUMP) {
        return; // don't pogo stick
    }

    on_ground = -1;
    player_move_state.velocity[2] += 270;

    player_move_state.buttons_old |= BUTTON_JUMP; // don't jump again until released
}

/*
=============
water_jump_check
=============
*/
static void water_jump_check(void) {
    assert_true(water_level == 2);

    if (static_cast<bool>(player_move_state.water_jump_time)) {
        return;
    }

    // ZOID, don't hop out if we just jumped in
    if (player_move_state.velocity[2] < -180) {
        return; // only hop out if we are moving up
    }

    // see if near an edge
    vector_3_t flat_forward;
    flat_forward[0] = player_move_forward[0];
    flat_forward[1] = player_move_forward[1];
    flat_forward[2] = 0;
    vector_normalize_direction(flat_forward);

    vector_3_t spot;
    vector_multiply_add(player_move_state.origin, 24, flat_forward, spot);
    spot[2] += 8;
    int32_t cont = player_move_point_contents(spot);
    if (cont != CONTENTS_SOLID) {
        return;
    }
    spot[2] += 24;
    cont = player_move_point_contents(spot);
    if (cont != CONTENTS_EMPTY) {
        return;
    }
    // jump out of water
    vector_scale(flat_forward, 50, player_move_state.velocity);
    player_move_state.velocity[2] = 310;
    player_move_state.water_jump_time = 2;        // safety net
    player_move_state.buttons_old |= BUTTON_JUMP; // don't jump again until released
}

/*
=================
position_nudge

If player_move.origin is in a solid position,
try nudging slightly on all axis to
allow for the cut precision of the net coordinates
=================
*/
static void position_nudge(void) {
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    static int32_t sign[3] = {0, -1, 1};

    vector_3_t base;
    vector_copy(player_move_state.origin, base);

    for (int32_t i = 0; i < 3; i++) {
        player_move_state.origin[i] = static_cast<vector_component_t>(
            (static_cast<int32_t>(player_move_state.origin[i] * 8)) * 0.125
        );
    }
    //	player_move.origin[2] += 0.124;

    //	if (player_move.dead)
    //		return;		// might be a squished point, so don'y bother
    //	if (player_move_player_position_test (player_move.origin) )
    //		return;

    for (int32_t layer = 0; layer <= 2; layer++) {
        for (int32_t column = 0; column <= 2; column++) {
            for (int32_t row = 0; row <= 2; row++) {
                player_move_state.origin[0] = static_cast<vector_component_t>(
                    static_cast<double>(base[0]) + (sign[column] * 1.0 / 8)
                );
                player_move_state.origin[1] = static_cast<vector_component_t>(
                    static_cast<double>(base[1]) + (sign[row] * 1.0 / 8)
                );
                player_move_state.origin[2] = static_cast<vector_component_t>(
                    static_cast<double>(base[2]) + (sign[layer] * 1.0 / 8)
                );
                if (player_move_player_position_test(player_move_state.origin)) {
                    return;
                }
            }
        }
    }
    vector_copy(base, player_move_state.origin);
    //	console_debug_printf ("position_nudge: stuck\n");
}

/*
===============
spectator_move
===============
*/
// Slows a flying spectator down; spectators have extra friction.
static void spectator_friction(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(player_move_state.spectator != 0);
    const float speed = vector_length(player_move_state.velocity);
    if (speed < 1) {
        vector_copy(vector_3_origin, player_move_state.velocity);
        return;
    }
    float drop = 0;

    const float friction =
        static_cast<float>(static_cast<double>(move_variables.friction) * 1.5); // extra friction
    const float control = speed < move_variables.stop_speed ? move_variables.stop_speed : speed;
    drop += control * friction * frame_time;

    // scale the velocity
    float speed_new = speed - drop;
    if (speed_new < 0) {
        speed_new = 0;
    }
    speed_new /= speed;

    vector_scale(player_move_state.velocity, speed_new, player_move_state.velocity);
}

// Computes the spectator's wish direction and speed from the user command.
static void spectator_wish_get(vector_3_t wish_directory, float *wish_speed) {
    assert_true(wish_directory != nullptr && wish_speed != nullptr);
    const float forward_move = player_move_state.command.forward_move;
    const float side_move = player_move_state.command.side_move;

    vector_normalize_direction(player_move_forward);
    vector_normalize_direction(player_move_right);

    vector_3_t wish_velocity;
    for (int32_t i = 0; i < 3; i++) {
        wish_velocity[i] = player_move_forward[i] * forward_move + player_move_right[i] * side_move;
    }
    wish_velocity[2] += static_cast<float>(player_move_state.command.up_move);

    vector_copy(wish_velocity, wish_directory);
    *wish_speed = vector_normalize(wish_directory);

    //
    // clamp to server defined max speed
    //
    if (*wish_speed > move_variables.spectator_speed_max) {
        vector_scale(
            wish_velocity, move_variables.spectator_speed_max / *wish_speed, wish_velocity
        );
        *wish_speed = move_variables.spectator_speed_max;
    }
    // The clamp holds for any server setting, negative or NaN included.
    assert_true(!(*wish_speed > move_variables.spectator_speed_max));
}

static void spectator_move(void) {
    assert_true(frame_time >= 0.0F);
    assert_true(player_move_state.spectator != 0);

    // friction
    spectator_friction();

    // accelerate
    vector_3_t wish_directory;
    float wish_speed;
    spectator_wish_get(wish_directory, &wish_speed);

    const float speed_current = vector_dot(player_move_state.velocity, wish_directory);
    const float add_speed = wish_speed - speed_current;
    if (add_speed <= 0) {
        return;
    }
    float acceleration_speed = move_variables.accelerate * frame_time * wish_speed;
    if (acceleration_speed > add_speed) {
        acceleration_speed = add_speed;
    }

    for (int32_t i = 0; i < 3; i++) {
        player_move_state.velocity[i] += acceleration_speed * wish_directory[i];
    }

    // move
    vector_multiply_add(
        player_move_state.origin, frame_time, player_move_state.velocity, player_move_state.origin
    );
}

/*
=============
player_move

Returns with origin, angles, and velocity modified in place.

Numtouch and touchindex[] will be set if any of the physents
were contacted during the move.
=============
*/
void player_move(void) {
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    frame_time = static_cast<float>(player_move_state.command.milliseconds * 0.001);
    player_move_state.touch_count = 0;

    angle_vectors(player_move_state.angles, player_move_forward, player_move_right, player_move_up);

    if (player_move_state.spectator) {
        spectator_move();
        return;
    }

    position_nudge();

    // take angles directly from command
    vector_copy(player_move_state.command.angles, player_move_state.angles);

    // set onground, watertype, and waterlevel
    player_move_position_categorize();

    if (water_level == 2) {
        water_jump_check();
    }

    if (player_move_state.velocity[2] < 0) {
        player_move_state.water_jump_time = 0;
    }

    if (player_move_state.command.buttons & BUTTON_JUMP) {
        button_jump();
    } else {
        player_move_state.buttons_old &= ~BUTTON_JUMP;
    }

    player_move_friction();

    if (water_level >= 2) {
        player_move_water_move();
    } else {
        player_move_air_move();
    }

    // set onground, watertype, and waterlevel for final spot
    player_move_position_categorize();
    assert_true(
        player_move_state.touch_count >= 0 && player_move_state.touch_count <= PHYSICS_ENTITIES_MAX
    );
    assert_true(water_level >= 0 && water_level <= 3);
}
