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

#include "quakeworld_server_definitions.h"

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
    assert_true(minimums != nullptr && maximums != nullptr);
    assert_true(minimums != maximums);

    vector_3_t start;
    start[2] = minimums[2] - 1;
    for (int32_t corner_x = 0; corner_x <= 1; corner_x++) {
        for (int32_t corner_y = 0; corner_y <= 1; corner_y++) {
            start[0] = corner_x ? maximums[0] : minimums[0];
            start[1] = corner_y ? maximums[1] : minimums[1];
            if (server_point_contents(start) != CONTENTS_SOLID) {
                return false;
            }
        }
    }
    return true;
}

bool server_bottom_check(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(yes_count >= 0 && no_count >= 0);

    vector_3_t minimums;
    vector_add(entity->v.origin, entity->v.mins, minimums);
    vector_3_t maximums;
    vector_add(entity->v.origin, entity->v.maxs, maximums);

    // if all of the points under the corners are solid world, don't bother
    // with the tougher checks
    if (server_corners_on_solid(minimums, maximums)) {
        yes_count++;
        return true; // we got out easy
    }

    no_count++;
    vector_3_t start; // check it for real...
    start[2] = minimums[2];

    vector_3_t stop;
    // the midpoint must be within 16 of the bottom
    start[0] = stop[0] =
        static_cast<vector_component_t>((static_cast<double>(minimums[0] + maximums[0])) * 0.5);
    start[1] = stop[1] =
        static_cast<vector_component_t>((static_cast<double>(minimums[1] + maximums[1])) * 0.5);
    stop[2] = start[2] - 2 * STEP_SIZE;
    trace_t trace =
        server_move(start, vector_3_origin, vector_3_origin, stop, MOVE_NO_MONSTERS, entity);

    if (static_cast<double>(trace.fraction) == 1.0) {
        return false;
    }
    float bottom = trace.end_position[2];
    const float mid = bottom;

    // the corners must be within 16 of the midpoint
    for (int32_t corner_x = 0; corner_x <= 1; corner_x++) {
        for (int32_t corner_y = 0; corner_y <= 1; corner_y++) {
            start[0] = stop[0] = corner_x ? maximums[0] : minimums[0];
            start[1] = stop[1] = corner_y ? maximums[1] : minimums[1];

            trace = server_move(
                start, vector_3_origin, vector_3_origin, stop, MOVE_NO_MONSTERS, entity
            );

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

[[nodiscard]] static bool server_move_step_flying(edict_t *entity, vector_3_t move, bool relink) {
    assert_true(entity != nullptr);
    assert_true(move != nullptr);
    // try one move with vertical motion, then one without
    for (int32_t i = 0; i < 2; i++) {
        vector_3_t origin_new;
        vector_add(entity->v.origin, move, origin_new);
        edict_t *enemy = progs_to_edict(entity->v.enemy);
        if (i == 0 && enemy != server.edicts) {
            float delta_z = entity->v.origin[2] - progs_to_edict(entity->v.enemy)->v.origin[2];
            if (delta_z > 40) {
                origin_new[2] -= 8;
            }
            if (delta_z < 30) {
                origin_new[2] += 8;
            }
        }
        trace_t trace = server_move(
            entity->v.origin, entity->v.mins, entity->v.maxs, origin_new, MOVE_NORMAL, entity
        );

        if (float_is_exactly(trace.fraction, 1)) {
            if ((static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_SWIM) &&
                server_point_contents(trace.end_position) == CONTENTS_EMPTY) {
                return false; // swim monster left water
            }

            vector_copy(trace.end_position, entity->v.origin);
            if (relink) {
                server_link_edict(entity, true);
            }
            return true;
        }

        if (enemy == server.edicts) {
            break;
        }
    }

    return false;
}

// Pushes down from a step height above the wished position. Returns false when
// the entity cannot stand there.
[[nodiscard]] static bool
server_step_trace_down(edict_t *entity, vector_3_t origin_new, trace_t *trace_out) {
    assert_true(entity != nullptr && origin_new != nullptr);
    assert_true(trace_out != nullptr);
    // push down from a step height above the wished position
    origin_new[2] += STEP_SIZE;
    vector_3_t end;
    vector_copy(origin_new, end);
    end[2] -= STEP_SIZE * 2;

    trace_t trace =
        server_move(origin_new, entity->v.mins, entity->v.maxs, end, MOVE_NORMAL, entity);

    if (trace.all_solid) {
        return false;
    }

    if (trace.start_solid) {
        origin_new[2] -= STEP_SIZE;
        trace = server_move(origin_new, entity->v.mins, entity->v.maxs, end, MOVE_NORMAL, entity);
        if (trace.all_solid || trace.start_solid) {
            return false;
        }
    }
    *trace_out = trace;
    return true;
}

// Checks point traces down for dangling corners and settles the entity.
[[nodiscard]] static bool
server_step_corners_check(edict_t *entity, vector_3_t origin_old, trace_t *trace, bool relink) {
    assert_true(entity != nullptr && origin_old != nullptr);
    assert_true(trace != nullptr && trace->entity != nullptr);
    // check point traces down for dangling corners
    vector_copy(trace->end_position, entity->v.origin);

    if (!server_bottom_check(entity)) {
        if (static_cast<int32_t>(entity->v.flags) &
            ENTITY_FLAG_PARTIAL_GROUND) { // entity had floor mostly pulled out from underneath it
            // and is trying to correct
            if (relink) {
                server_link_edict(entity, true);
            }
            return true;
        }
        vector_copy(origin_old, entity->v.origin);
        return false;
    }

    if (static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_PARTIAL_GROUND) {
        //		console_printf ("back on ground\n");
        entity->v.flags =
            static_cast<float>(static_cast<int32_t>(entity->v.flags) & ~ENTITY_FLAG_PARTIAL_GROUND);
    }
    entity->v.groundentity = edict_to_progs(trace->entity);

    // the move is ok
    if (relink) {
        server_link_edict(entity, true);
    }
    return true;
}

/*
=============
server_move_step

Called by monster program code.
The move will be adjusted for slopes and stairs, but if the move isn't
possible, no move is done, false is returned, and
progs_global_struct->trace_normal is set to the normal of the blocking wall
=============
*/
bool server_move_step(edict_t *entity, vector_3_t move, bool relink) {
    assert_true(entity != nullptr);
    assert_true(move != nullptr);
    assert_true(server.state != SERVER_STATE_DEAD);
    // try the move
    vector_3_t origin_old;
    vector_copy(entity->v.origin, origin_old);
    vector_3_t origin_new;
    vector_add(entity->v.origin, move, origin_new);

    // flying monsters don't step up
    if (static_cast<int32_t>(entity->v.flags) & (ENTITY_FLAG_SWIM | ENTITY_FLAG_FLY)) {
        return server_move_step_flying(entity, move, relink);
    }

    trace_t trace;
    if (!server_step_trace_down(entity, origin_new, &trace)) {
        return false;
    }
    if (float_is_exactly(trace.fraction, 1)) {
        // if monster had the ground pulled out, go ahead and fall
        if (static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_PARTIAL_GROUND) {
            vector_add(entity->v.origin, move, entity->v.origin);
            if (relink) {
                server_link_edict(entity, true);
            }
            entity->v.flags =
                static_cast<float>(static_cast<int32_t>(entity->v.flags) & ~ENTITY_FLAG_ON_GROUND);
            //	console_printf ("fall down\n");
            return true;
        }

        return false; // walked off an edge
    }

    return server_step_corners_check(entity, origin_old, &trace, relink);
}

//============================================================================

/*
======================
server_step_direction

Turns to the movement direction, and walks the current distance if
facing it.

======================
*/

[[nodiscard]] static bool server_step_direction(edict_t *entity, float yaw, float distance) {
    assert_true(entity != nullptr);

    entity->v.ideal_yaw = yaw;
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

    vector_3_t origin_old;
    vector_copy(entity->v.origin, origin_old);
    if (server_move_step(entity, move, false)) {
        float delta = entity->v.angles[ANGLE_YAW] - entity->v.ideal_yaw;
        if (delta > 45 && delta < 315) { // not turned far enough, so don't take the step
            vector_copy(origin_old, entity->v.origin);
        }
        server_link_edict(entity, true);
        return true;
    }
    server_link_edict(entity, true);

    return false;
}

/*
======================
server_check_bottom_fix

======================
*/
static void server_check_bottom_fix(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(server.state != SERVER_STATE_DEAD);
    //	console_printf ("server_check_bottom_fix\n");

    entity->v.flags =
        static_cast<float>(static_cast<int32_t>(entity->v.flags) | ENTITY_FLAG_PARTIAL_GROUND);
}

/*
================
server_chase_direction_new

================
*/
constexpr int32_t DIRECTION_NONE = -1;

[[nodiscard]] static bool server_chase_direction_search(
    edict_t *actor, float directory_old, float turnaround, float distance
) {
    assert_true(actor != nullptr);
    assert_true(!actor->free);
    /* there is no direct path to the player, so pick another direction */

    // (anglemod is never negative, so olddir is never DIRECTION_NONE)
    if (server_step_direction(actor, directory_old, distance)) {
        return true;
    }

    if (server_random_integer() & 1) /*randomly determine direction of search*/
    {
        for (int32_t step = 0; step <= 7; step++) {
            const float turn_direction = static_cast<float>(step * 45);
            if (!float_is_exactly(turn_direction, turnaround) &&
                server_step_direction(actor, turn_direction, distance)) {
                return true;
            }
        }
    } else {
        for (int32_t step = 7; step >= 0; step--) {
            const float turn_direction = static_cast<float>(step * 45);
            if (!float_is_exactly(turn_direction, turnaround) &&
                server_step_direction(actor, turn_direction, distance)) {
                return true;
            }
        }
    }

    if (server_step_direction(actor, turnaround, distance)) {
        return true;
    }
    return false;
}

// The whole-degree directions toward the enemy on each axis.
static void server_chase_axes_set(float delta_x, float delta_y, int32_t (&value)[3]) {
    assert_true(double_is_finite(static_cast<double>(delta_x)));
    assert_true(double_is_finite(static_cast<double>(delta_y)));
    if (delta_x > 10) {
        value[1] = 0;
    } else if (delta_x < -10) {
        value[1] = 180;
    } else {
        value[1] = DIRECTION_NONE;
    }
    if (delta_y < -10) {
        value[2] = 270;
    } else if (delta_y > 10) {
        value[2] = 90;
    } else {
        value[2] = DIRECTION_NONE;
    }
}

static void server_chase_direction_new(edict_t *actor, edict_t *enemy, float distance) {
    assert_true(actor != nullptr && enemy != nullptr);
    assert_true(!actor->free);
    int32_t value[3]; // whole-degree directions, or DIRECTION_NONE

    float directory_old =
        angle_modulo(static_cast<float>(static_cast<int32_t>(actor->v.ideal_yaw / 45) * 45));
    float turnaround = angle_modulo(directory_old - 180);

    float delta_x = enemy->v.origin[0] - actor->v.origin[0];
    float delta_y = enemy->v.origin[1] - actor->v.origin[1];
    server_chase_axes_set(delta_x, delta_y, value);

    // try direct route
    if (value[1] != DIRECTION_NONE && value[2] != DIRECTION_NONE) {
        float turn_direction;
        if (value[1] == 0) {
            turn_direction = value[2] == 90 ? 45 : 315;
        } else {
            turn_direction = value[2] == 90 ? 135 : 215;
        }

        if (!float_is_exactly(turn_direction, turnaround) &&
            server_step_direction(actor, turn_direction, distance)) {
            return;
        }
    }

    // try other directions
    if (((server_random_integer() & 3) & 1) ||
        abs(static_cast<int32_t>(delta_y)) > abs(static_cast<int32_t>(delta_x))) {
        const int32_t swap = value[1];
        value[1] = value[2];
        value[2] = swap;
    }

    if (value[1] != DIRECTION_NONE && !float_is_exactly(static_cast<float>(value[1]), turnaround) &&
        server_step_direction(actor, static_cast<float>(value[1]), distance)) {
        return;
    }

    if (value[2] != DIRECTION_NONE && !float_is_exactly(static_cast<float>(value[2]), turnaround) &&
        server_step_direction(actor, static_cast<float>(value[2]), distance)) {
        return;
    }

    if (server_chase_direction_search(actor, directory_old, turnaround, distance)) {
        return;
    }

    actor->v.ideal_yaw = directory_old; // can't move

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
[[nodiscard]] static bool
server_close_enough_check(edict_t *entity, edict_t *goal, float distance) {
    assert_true(entity != nullptr && goal != nullptr);

    for (int32_t i = 0; i < 3; i++) {
        if (goal->v.absmin[i] > entity->v.absmax[i] + distance) {
            return false;
        }
        if (goal->v.absmax[i] < entity->v.absmin[i] - distance) {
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
    assert_true(progs_global_struct != nullptr);
    edict_t *entity = progs_to_edict(progs_global_struct->self);
    edict_t *goal = progs_to_edict(entity->v.goalentity);
    float distance = progs_global_float_get(OFFSET_PARAMETER_0);
    assert_true(entity != nullptr && goal != nullptr);

    if (!(static_cast<int32_t>(entity->v.flags) &
          (ENTITY_FLAG_ON_GROUND | ENTITY_FLAG_FLY | ENTITY_FLAG_SWIM))) {
        progs_global_float_set(OFFSET_RETURN, 0);
        return;
    }

    // if the next step hits the enemy, return immediately
    if (progs_to_edict(entity->v.enemy) != server.edicts &&
        server_close_enough_check(entity, goal, distance)) {
        return;
    }

    // bump around...
    if ((server_random_integer() & 3) == 1 ||
        !server_step_direction(entity, entity->v.ideal_yaw, distance)) {
        server_chase_direction_new(entity, goal, distance);
    }
}
