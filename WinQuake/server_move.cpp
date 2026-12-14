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
// server_move.cpp -- monster movement

#include "quake_definitions.h"

constexpr int32_t STEP_SIZE = 18;

/*
=============
server_bottom_check

Returns false if any part of the bottom of the entity is off an edge that
is not a staircase.

=============
*/
static int32_t yes_count, no_count;

// True when the world is solid under all four corners of mins/maxs.
[[nodiscard]] static bool
server_corners_on_solid(const vector_3_t minimums, const vector_3_t maximums) {
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);

    vector_3_t start;
    int32_t x;
    int32_t y;

    start[2] = minimums[2] - 1;
    for (x = 0; x <= 1; x++) {
        for (y = 0; y <= 1; y++) {
            start[0] = x ? maximums[0] : minimums[0];
            start[1] = y ? maximums[1] : minimums[1];
            if (server_point_contents(start) != CONTENTS_SOLID) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] bool server_bottom_check(edict_t *edict) {
    assert_true(server.world_model != nullptr);
    assert_true(edict != nullptr);

    vector_3_t minimums;
    vector_3_t maximums;
    vector_3_t start;
    vector_3_t stop;
    trace_t trace;

    vector_add(edict->v.origin, edict->v.mins, minimums);
    vector_add(edict->v.origin, edict->v.maxs, maximums);

    // if all of the points under the corners are solid world, don't bother
    // with the tougher checks
    // the corners must be within 16 of the midpoint
    if (server_corners_on_solid(minimums, maximums)) {
        yes_count++;
        return true; // we got out easy
    }

    no_count++;
    // check it for real...
    start[2] = minimums[2];

    // the midpoint must be within 16 of the bottom
    start[0] = stop[0] =
        static_cast<vector_component_t>((static_cast<double>(minimums[0] + maximums[0])) * 0.5);
    start[1] = stop[1] =
        static_cast<vector_component_t>((static_cast<double>(minimums[1] + maximums[1])) * 0.5);
    stop[2] = start[2] - 2 * STEP_SIZE;
    trace = server_move(start, vector_3_origin, vector_3_origin, stop, 1, edict);

    if (static_cast<double>(trace.fraction) == 1.0) {
        return false;
    }
    float bottom = trace.end_position[2];
    float mid = bottom;

    // the corners must be within 16 of the midpoint
    for (int32_t corner_x = 0; corner_x <= 1; corner_x++) {
        for (int32_t corner_y = 0; corner_y <= 1; corner_y++) {
            start[0] = stop[0] = corner_x ? maximums[0] : minimums[0];
            start[1] = stop[1] = corner_y ? maximums[1] : minimums[1];

            trace = server_move(start, vector_3_origin, vector_3_origin, stop, 1, edict);

            if (static_cast<double>(trace.fraction) != 1.0 && trace.end_position[2] > bottom) {
                bottom = trace.end_position[2];
            }
            if (static_cast<double>(trace.fraction) == 1.0 ||
                mid - trace.end_position[2] > STEP_SIZE) {
                return false;
            }
        }
    }

    yes_count++;
    return true;
}

// A flying or swimming monster tries one move with vertical motion, then one
// without.  Returns true if it moved.
[[nodiscard]] static bool server_move_step_flying(edict_t *edict, vector_3_t move, bool relink) {
    assert_true(edict != nullptr);
    assert_true(move != nullptr);

    vector_3_t new_origin;
    // try one move with vertical motion, then one without
    for (int32_t i = 0; i < 2; i++) {
        vector_add(edict->v.origin, move, new_origin);
        edict_t *enemy = progs_to_edict(edict->v.enemy);
        if (i == 0 && enemy != server.edicts) {
            float delta_z = edict->v.origin[2] - progs_to_edict(edict->v.enemy)->v.origin[2];
            if (delta_z > 40) {
                new_origin[2] -= 8;
            }
            if (delta_z < 30) {
                new_origin[2] += 8;
            }
        }
        trace_t trace =
            server_move(edict->v.origin, edict->v.mins, edict->v.maxs, new_origin, 0, edict);

        if (float_is_exactly(trace.fraction, 1)) {
            if ((static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_SWIM) &&
                server_point_contents(trace.end_position) == CONTENTS_EMPTY) {
                return false; // swim monster left water
            }

            vector_copy(trace.end_position, edict->v.origin);
            if (relink) {
                server_link_edict(edict, true);
            }
            return true;
        }

        if (enemy == server.edicts) {
            break;
        }
    }

    return false;
}

// Pushes down from a step height above the wished position into *trace.
// Returns false if the monster would be stuck in solid.
[[nodiscard]] static bool
server_step_down_trace(edict_t *edict, vector_3_t new_origin, trace_t *trace) {
    assert_true(edict != nullptr);
    assert_true(new_origin != nullptr);
    assert_true(trace != nullptr);

    vector_3_t end;

    // push down from a step height above the wished position
    new_origin[2] += STEP_SIZE;
    vector_copy(new_origin, end);
    end[2] -= STEP_SIZE * 2;

    *trace = server_move(new_origin, edict->v.mins, edict->v.maxs, end, 0, edict);

    if (trace->all_solid) {
        return false;
    }

    if (trace->start_solid) {
        new_origin[2] -= STEP_SIZE;
        *trace = server_move(new_origin, edict->v.mins, edict->v.maxs, end, 0, edict);
        if (trace->all_solid || trace->start_solid) {
            return false;
        }
    }
    return true;
}

// The monster had the ground pulled out: it goes ahead and falls.  Returns
// false if an error is pending.
[[nodiscard]] static bool server_move_step_fall(edict_t *edict, vector_3_t move, bool relink) {
    assert_true(edict != nullptr);
    assert_true(move != nullptr);

    vector_add(edict->v.origin, move, edict->v.origin);
    if (relink) {
        server_link_edict(edict, true);
        if (host_error_state.pending) {
            return false;
        }
    }
    edict->v.flags =
        static_cast<float>(static_cast<int32_t>(edict->v.flags) & ~ENTITY_FLAG_ON_GROUND);
    return true;
}

/*
=============
server_move_step

Called by monster program code.
The move will be adjusted for slopes and stairs, but if the move isn't
possible, no move is done, false is returned, and
progs_global_variables->trace_normal is set to the normal of the blocking wall
=============
*/
[[nodiscard]] bool server_move_step(edict_t *edict, vector_3_t move, bool relink) {
    assert_true(edict != nullptr);
    assert_true(move != nullptr);

    // try the move
    vector_3_t old_origin;
    vector_3_t new_origin;
    vector_copy(edict->v.origin, old_origin);
    vector_add(edict->v.origin, move, new_origin);

    // flying monsters don't step up
    if (static_cast<int32_t>(edict->v.flags) & (ENTITY_FLAG_SWIM | ENTITY_FLAG_FLY)) {
        return server_move_step_flying(edict, move, relink);
    }

    trace_t trace;
    if (!server_step_down_trace(edict, new_origin, &trace)) {
        return false;
    }
    if (float_is_exactly(trace.fraction, 1)) {
        // if monster had the ground pulled out, go ahead and fall
        if (static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_PARTIAL_GROUND) {
            return server_move_step_fall(edict, move, relink);
        }

        return false; // walked off an edge
    }

    // check point traces down for dangling corners
    vector_copy(trace.end_position, edict->v.origin);

    if (!server_bottom_check(edict)) {
        if (static_cast<int32_t>(edict->v.flags) &
            ENTITY_FLAG_PARTIAL_GROUND) { // entity had floor mostly pulled out from underneath it
            // and is trying to correct
            if (relink) {
                server_link_edict(edict, true);
            }
            return true;
        }
        vector_copy(old_origin, edict->v.origin);
        return false;
    }

    if (static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_PARTIAL_GROUND) {
        //		console_printf ("back on ground\n");
        edict->v.flags =
            static_cast<float>(static_cast<int32_t>(edict->v.flags) & ~ENTITY_FLAG_PARTIAL_GROUND);
    }
    edict->v.groundentity = edict_to_progs(trace.entity);

    // the move is ok
    if (relink) {
        server_link_edict(edict, true);
    }
    return true;
}

//============================================================================

/*
======================
server_step_direction

Turns to the movement direction, and walks the current distance if
facing it.

Returns true if the entity moved, and also if an error is pending, so that the
callers stop trying other directions.

======================
*/

[[nodiscard]] static bool server_step_direction(edict_t *edict, float yaw, float distance) {
    assert_true(edict != nullptr);

    edict->v.ideal_yaw = yaw;
    builtin_yaw_change();

    yaw = static_cast<float>(static_cast<double>(yaw) * M_PI * 2 / 360);
    vector_3_t move;
    move[0] = static_cast<vector_component_t>(
        cos(static_cast<double>(yaw)) * static_cast<double>(distance)
    );
    move[1] = static_cast<vector_component_t>(
        sin(static_cast<double>(yaw)) * static_cast<double>(distance)
    );
    move[2] = 0;

    vector_3_t old_origin;
    vector_copy(edict->v.origin, old_origin);
    if (server_move_step(edict, move, false)) {
        assert_true(ANGLE_YAW >= 0);
        assert_true(ANGLE_YAW < array_count(edict->v.angles));
        float delta = edict->v.angles[ANGLE_YAW] - edict->v.ideal_yaw;
        if (delta > 45 && delta < 315) { // not turned far enough, so don't take the step
            vector_copy(old_origin, edict->v.origin);
        }
        server_link_edict(edict, true);
        return true;
    }
    server_link_edict(edict, true);
    return host_error_state.pending;
}

/*
======================
server_check_bottom_fix

======================
*/
static void server_check_bottom_fix(edict_t *edict) {
    assert_true(server.edicts != nullptr);
    assert_true(edict != nullptr);

    //	console_printf ("server_check_bottom_fix\n");

    edict->v.flags =
        static_cast<float>(static_cast<int32_t>(edict->v.flags) | ENTITY_FLAG_PARTIAL_GROUND);
}

/*
================
server_chase_direction_new

================
*/
constexpr int32_t DIRECTION_NONE = -1;

// Direction for one axis of the offset: positive_direction if the offset is
// over 10, negative_direction if it is under -10, otherwise DIRECTION_NONE.
[[nodiscard]] static int32_t
server_direction_toward(float offset, int32_t positive_direction, int32_t negative_direction) {
    assert_true(positive_direction != negative_direction);
    assert_true(positive_direction >= 0 && negative_direction >= 0);

    if (offset > 10) {
        return positive_direction;
    }
    if (offset < -10) {
        return negative_direction;
    }
    return DIRECTION_NONE;
}

// Tries every 45 degree direction but the turnaround, upwards or downwards.
// Returns true if the actor moved.
[[nodiscard]] static bool
server_directions_sweep(edict_t *actor, float distance, float turnaround, bool ascending) {
    assert_true(actor != nullptr);
    assert_true(turnaround >= 0 && turnaround < 360);

    if (ascending) { /*randomly determine direction of search*/
        for (int32_t step = 0; step <= 7; step++) {
            float turn_direction = static_cast<float>(step * 45);
            if (!float_is_exactly(turn_direction, turnaround) &&
                server_step_direction(actor, turn_direction, distance)) {
                return true;
            }
        }
    } else {
        for (int32_t step = 7; step >= 0; step--) {
            float turn_direction = static_cast<float>(step * 45);
            if (!float_is_exactly(turn_direction, turnaround) &&
                server_step_direction(actor, turn_direction, distance)) {
                return true;
            }
        }
    }
    return false;
}

// Tries the diagonal toward the enemy.  Returns true if the actor moved.
[[nodiscard]] static bool server_direct_route_step(
    edict_t *actor, int32_t direction_x, int32_t direction_y, float turnaround, float distance
) {
    assert_true(actor != nullptr);
    assert_true(turnaround >= 0 && turnaround < 360);

    if (direction_x == DIRECTION_NONE || direction_y == DIRECTION_NONE) {
        return false;
    }
    float turn_direction;
    if (direction_x == 0) {
        turn_direction = direction_y == 90 ? 45 : 315;
    } else {
        turn_direction = direction_y == 90 ? 135 : 215;
    }

    return !float_is_exactly(turn_direction, turnaround) &&
           server_step_direction(actor, turn_direction, distance);
}

static void server_chase_direction_new(edict_t *actor, edict_t *enemy, float distance) {
    assert_true(actor != nullptr);
    assert_true(enemy != nullptr);

    int32_t delta[3]; // whole-degree directions, or DIRECTION_NONE

    float old_direction =
        angle_modulo(static_cast<float>(static_cast<int32_t>(actor->v.ideal_yaw / 45) * 45));
    float turnaround = angle_modulo(old_direction - 180);

    float delta_x = enemy->v.origin[0] - actor->v.origin[0];
    float delta_y = enemy->v.origin[1] - actor->v.origin[1];
    delta[1] = server_direction_toward(delta_x, 0, 180);
    delta[2] = server_direction_toward(-delta_y, 270, 90);

    if (server_direct_route_step(actor, delta[1], delta[2], turnaround, distance)) {
        return;
    }

    // try other directions
    if (((random_integer() & 3) & 1) ||
        abs(static_cast<int32_t>(delta_y)) > abs(static_cast<int32_t>(delta_x))) {
        const int32_t swap = delta[1];
        delta[1] = delta[2];
        delta[2] = swap;
    }

    if (delta[1] != DIRECTION_NONE && !float_is_exactly(static_cast<float>(delta[1]), turnaround) &&
        server_step_direction(actor, static_cast<float>(delta[1]), distance)) {
        return;
    }

    if (delta[2] != DIRECTION_NONE && !float_is_exactly(static_cast<float>(delta[2]), turnaround) &&
        server_step_direction(actor, static_cast<float>(delta[2]), distance)) {
        return;
    }

    // there is no direct path to the player, so pick another direction
    // (anglemod is never negative, so olddir is never DIRECTION_NONE)
    if (server_step_direction(actor, old_direction, distance)) {
        return;
    }

    if (server_directions_sweep(actor, distance, turnaround, (random_integer() & 1) != 0)) {
        return;
    }

    if (server_step_direction(actor, turnaround, distance)) {
        return;
    }

    actor->v.ideal_yaw = old_direction; // can't move

    // if a bridge was pulled out from underneath a monster, it may not have
    // a valid standing position at all

    if (!server_bottom_check(actor)) {
        server_check_bottom_fix(actor);
    }
}

/*
======================
server_close_enough_check

======================
*/
[[nodiscard]] static bool server_close_enough_check(edict_t *edict, edict_t *goal, float distance) {
    assert_true(edict != nullptr);
    assert_true(goal != nullptr);

    int32_t i;

    for (i = 0; i < 3; i++) {
        if (goal->v.absmin[i] > edict->v.absmax[i] + distance) {
            return false;
        }
        if (goal->v.absmax[i] < edict->v.absmin[i] - distance) {
            return false;
        }
    }
    return true;
}

/*
======================
server_goal_move_to

======================
*/
void server_goal_move_to(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 1);
    edict_t *edict;
    edict_t *goal;
    float distance;

    edict = progs_to_edict(progs_global_variables->self);
    goal = progs_to_edict(edict->v.goalentity);
    distance = progs_global_float(OFFSET_PARAMETER_0);

    if (!(static_cast<int32_t>(edict->v.flags) &
          (ENTITY_FLAG_ON_GROUND | ENTITY_FLAG_FLY | ENTITY_FLAG_SWIM))) {
        progs_global_float(OFFSET_RETURN) = 0;
        return;
    }

    // if the next step hits the enemy, return immediately
    if (progs_to_edict(edict->v.enemy) != server.edicts &&
        server_close_enough_check(edict, goal, distance)) {
        return;
    }

    // bump around...
    if ((random_integer() & 3) == 1 ||
        !server_step_direction(edict, edict->v.ideal_yaw, distance)) {
        server_chase_direction_new(edict, goal, distance);
    }
}
