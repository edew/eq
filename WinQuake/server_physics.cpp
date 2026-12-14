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
// server_physics.cpp

#include "quake_definitions.h"

/*


pushmove objects do not obey gravity, and do not interact with each other or trigger fields, but block normal movement and push normal objects when they move.

onground is set for toss objects when they come to a complete rest.  it is set for steping or walking objects 

doors, plats, etc are SOLID_BSP, and MOVE_TYPE_PUSH
bonus items are SOLID_TRIGGER touch, and MOVE_TYPE_TOSS
corpses are SOLID_NOT and MOVE_TYPE_TOSS
crates are SOLID_BOUNDING_BOX and MOVE_TYPE_TOSS
walking monsters are SOLID_SLIDE_BOX and MOVE_TYPE_STEP
flying/floating monsters are SOLID_SLIDE_BOX and MOVE_TYPE_FLY

solid_edge items only clip against bsp models.

*/

console_variable_t server_friction = {"sv_friction", "4", false, true};
console_variable_t server_stop_speed = {"sv_stopspeed", "100"};
console_variable_t server_gravity = {"sv_gravity", "800", false, true};
console_variable_t server_velocity_max = {"sv_maxvelocity", "2000"};
console_variable_t server_no_step = {"sv_nostep", "0"};

static void server_physics_toss(edict_t *edict);

/*
================
server_all_entities_check
================
*/
[[maybe_unused]] static void server_all_entities_check(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count <= EDICTS_MAX);
    int32_t entity_index;
    edict_t *check;

    // see if any solid entities are inside the final position
    check = edict_next(server.edicts);
    for (entity_index = 1; entity_index < server.edicts_count;
         entity_index++, check = edict_next(check)) {
        if (check->free) {
            continue;
        }
        if (float_is_exactly(check->v.movetype, MOVE_TYPE_PUSH) ||
            float_is_exactly(check->v.movetype, MOVE_TYPE_NONE) ||
            float_is_exactly(check->v.movetype, MOVE_TYPE_NOCLIP)) {
            continue;
        }

        if (server_entity_position_test(check)) {
            console_printf("entity in invalid position\n");
        }
    }
}

/*
================
server_velocity_check
================
*/
static void server_velocity_check(edict_t *edict) {
    assert_true(!edict->free);
    assert_true(edict != nullptr);

    int32_t i;

    //
    // bound velocity
    //
    for (i = 0; i < 3; i++) {
        if (float_is_not_a_number(edict->v.velocity[i])) {
            console_printf("Got a NaN velocity on %s\n", progs_string_get(edict->v.classname));
            edict->v.velocity[i] = 0;
        }
        if (float_is_not_a_number(edict->v.origin[i])) {
            console_printf("Got a NaN origin on %s\n", progs_string_get(edict->v.classname));
            edict->v.origin[i] = 0;
        }
        if (edict->v.velocity[i] > server_velocity_max.value) {
            edict->v.velocity[i] = server_velocity_max.value;
        } else if (edict->v.velocity[i] < -server_velocity_max.value) {
            edict->v.velocity[i] = -server_velocity_max.value;
        }
    }
}

/*
=============
server_think_run

Runs thinking code if time.  There is some play in the exact time the think
function will be called, because it is called before any movement is done
in a frame.  Not used for pushmove objects, because they must be exact.
Returns false if the entity removed itself.
=============
*/
[[nodiscard]] static bool server_think_run(edict_t *edict) {
    assert_true(progs_global_variables != nullptr);
    assert_true(edict != nullptr);

    float think_time;

    think_time = edict->v.nextthink;
    if (think_time <= 0 || static_cast<double>(think_time) > server.time + host_frame_time) {
        return true;
    }

    if (static_cast<double>(think_time) < server.time) {
        think_time = static_cast<float>(server.time); // don't let things stay in the past.
    }
    // it is possible to start that way
    // by a trigger with a local time.
    edict->v.nextthink = 0;
    progs_global_variables->time = think_time;
    progs_global_variables->self = edict_to_progs(edict);
    progs_global_variables->other = edict_to_progs(server.edicts);
    progs_program_execute(edict->v.think);
    if (host_error_state.pending) {
        return false;
    }
    return !edict->free;
}

/*
==================
server_impact

Two entities have touched, so run their touch functions
==================
*/
static void server_impact(edict_t *edict_1, edict_t *edict_2) {
    assert_true(edict_1 != nullptr);
    assert_true(edict_2 != nullptr);

    int32_t old_self;
    int32_t old_other;

    old_self = progs_global_variables->self;
    old_other = progs_global_variables->other;

    progs_global_variables->time = static_cast<float>(server.time);
    if (edict_1->v.touch && !float_is_exactly(edict_1->v.solid, SOLID_NOT)) {
        progs_global_variables->self = edict_to_progs(edict_1);
        progs_global_variables->other = edict_to_progs(edict_2);
        progs_program_execute(edict_1->v.touch);
        if (host_error_state.pending) {
            return;
        }
    }

    if (edict_2->v.touch && !float_is_exactly(edict_2->v.solid, SOLID_NOT)) {
        progs_global_variables->self = edict_to_progs(edict_2);
        progs_global_variables->other = edict_to_progs(edict_1);
        progs_program_execute(edict_2->v.touch);
        if (host_error_state.pending) {
            return;
        }
    }

    progs_global_variables->self = old_self;
    progs_global_variables->other = old_other;
}

/*
==================
clip_velocity

Slide off of the impacting object
returns the blocked flags (1 = floor, 2 = step / wall)
==================
*/
constexpr double STOP_EPSILON = 0.1;

[[nodiscard]] static int32_t
clip_velocity(vector_3_t input, vector_3_t normal, vector_3_t output, float over_bounce) {
    assert_true(input != nullptr);
    assert_true(normal != nullptr);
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

    return blocked;
}

constexpr int32_t BUMPS_MAX = 4; // clip planes a slide move tries before it gives up

/*
============
server_fly_move

The basic solid body movement clip that slides along multiple planes
Returns the clipflags if the velocity was modified (hit something solid)
1 = floor
2 = wall / step
4 = dead stop
If steptrace is not NULL, the trace of any vertical wall hit will be stored
============
*/
constexpr int32_t MOVE_CLIP_PLANES_MAX = 5;

// What server_fly_move does after the velocity has been clipped to the planes hit so far.
constexpr int32_t FLY_CLIP_CONTINUE = 0;
constexpr int32_t FLY_CLIP_CREASE_STOP = 1;
constexpr int32_t FLY_CLIP_DEAD_STOP = 2;

// Returns the blocked flags (1 = floor, 2 = step) of an impact, and attaches the entity to a floor.
[[nodiscard]] static int32_t
server_fly_move_blocked_flags(edict_t *edict, const trace_t *trace, trace_t *step_trace) {
    assert_true(edict != nullptr);
    assert_true(trace != nullptr && trace->entity != nullptr);
    int32_t blocked = 0;
    if (static_cast<double>(trace->plane.normal[2]) > 0.7) {
        blocked |= 1; // floor
        if (float_is_exactly(trace->entity->v.solid, SOLID_BSP)) {
            edict->v.flags =
                static_cast<float>(static_cast<int32_t>(edict->v.flags) | ENTITY_FLAG_ON_GROUND);
            edict->v.groundentity = edict_to_progs(trace->entity);
        }
    }
    if (!static_cast<bool>(trace->plane.normal[2])) {
        blocked |= 2; // step
        if (step_trace) {
            *step_trace = *trace; // save for player extrafriction
        }
    }
    return blocked;
}

[[nodiscard]] static int32_t server_fly_move_planes_clip(
    edict_t *edict,
    float *original_velocity,
    const float *primal_velocity,
    vector_3_t *planes,
    int32_t planes_count
) {
    assert_true(edict != nullptr);
    assert_true(planes_count > 0 && planes_count <= MOVE_CLIP_PLANES_MAX);
    //
    // modify original_velocity so it parallels all of the clip planes
    //
    vector_3_t new_velocity;
    int32_t i;
    for (i = 0; i < planes_count; i++) {
        // only the clipped velocity is needed, not the blocked flags
        (void)clip_velocity(original_velocity, planes[i], new_velocity, 1);
        int32_t j;
        for (j = 0; j < planes_count; j++) {
            if (j != i) {
                if (vector_dot(new_velocity, planes[j]) < 0) {
                    break; // not ok
                }
            }
        }
        if (j == planes_count) {
            break;
        }
    }

    if (i != planes_count) { // go along this plane
        vector_copy(new_velocity, edict->v.velocity);
    } else { // go along the crease
        if (planes_count != 2) {
            vector_copy(vector_3_origin, edict->v.velocity);
            return FLY_CLIP_CREASE_STOP;
        }
        vector_3_t direction;
        vector_cross(planes[0], planes[1], direction);
        float distance = vector_dot(direction, edict->v.velocity);
        vector_scale(direction, distance, edict->v.velocity);
    }

    //
    // if original velocity is against the original velocity, stop dead
    // to avoid tiny occilations in sloping corners
    //
    if (vector_dot(edict->v.velocity, primal_velocity) <= 0) {
        vector_copy(vector_3_origin, edict->v.velocity);
        return FLY_CLIP_DEAD_STOP;
    }
    return FLY_CLIP_CONTINUE;
}

struct fly_move_state_t {
    vector_3_t original_velocity;
    vector_3_t primal_velocity;
    vector_3_t planes[MOVE_CLIP_PLANES_MAX];
    int32_t planes_count;
    int32_t blocked;
    float time_left;
};

constexpr int32_t FLY_BUMP_CONTINUE = -1;
constexpr int32_t FLY_BUMP_FINISHED = -2;

// Adds the plane that was hit to the clip planes and slides along them.
[[nodiscard]] static int32_t
server_fly_move_plane_add(edict_t *edict, fly_move_state_t *state, const trace_t *trace) {
    assert_true(edict != nullptr && state != nullptr);
    assert_true(trace != nullptr);
    // cliped to another plane
    if (state->planes_count >= MOVE_CLIP_PLANES_MAX) { // this shouldn't really happen
        vector_copy(vector_3_origin, edict->v.velocity);
        return 3;
    }

    assert_true(state->planes_count >= 0);
    assert_true(state->planes_count < array_count(state->planes));
    vector_copy(trace->plane.normal, state->planes[state->planes_count]);
    state->planes_count++;

    int32_t clip_result = server_fly_move_planes_clip(
        edict, state->original_velocity, state->primal_velocity, state->planes, state->planes_count
    );
    if (clip_result == FLY_CLIP_CREASE_STOP) {
        return 7;
    }
    if (clip_result == FLY_CLIP_DEAD_STOP) {
        return state->blocked;
    }
    return FLY_BUMP_CONTINUE;
}

// One bump of server_fly_move. Returns FLY_BUMP_CONTINUE for the next bump,
// FLY_BUMP_FINISHED to leave the loop, or the value server_fly_move must return.
[[nodiscard]] static int32_t
server_fly_move_bump(edict_t *edict, fly_move_state_t *state, trace_t *step_trace) {
    assert_true(edict != nullptr);
    assert_true(state != nullptr);
    if (!static_cast<bool>(edict->v.velocity[0]) && !static_cast<bool>(edict->v.velocity[1]) &&
        !static_cast<bool>(edict->v.velocity[2])) {
        return FLY_BUMP_FINISHED;
    }

    vector_3_t end;
    for (int32_t i = 0; i < 3; i++) {
        end[i] = edict->v.origin[i] + state->time_left * edict->v.velocity[i];
    }

    trace_t trace = server_move(edict->v.origin, edict->v.mins, edict->v.maxs, end, 0, edict);

    if (trace.all_solid) { // entity is trapped in another solid
        vector_copy(vector_3_origin, edict->v.velocity);
        return 3;
    }

    if (trace.fraction > 0) { // actually covered some distance
        vector_copy(trace.end_position, edict->v.origin);
        vector_copy(edict->v.velocity, state->original_velocity);
        state->planes_count = 0;
    }

    if (float_is_exactly(trace.fraction, 1)) {
        return FLY_BUMP_FINISHED; // moved the entire distance
    }

    if (!trace.entity) {
        system_error("SV_FlyMove: !trace.ent");
    }

    state->blocked |= server_fly_move_blocked_flags(edict, &trace, step_trace);

    //
    // run the impact function
    //
    server_impact(edict, trace.entity);
    if (host_error_state.pending) {
        return state->blocked;
    }
    if (edict->free) {
        return FLY_BUMP_FINISHED; // removed by the impact function
    }

    state->time_left -= state->time_left * trace.fraction;

    return server_fly_move_plane_add(edict, state, &trace);
}

[[nodiscard]] static int32_t server_fly_move(edict_t *edict, float time, trace_t *step_trace) {
    assert_true(edict != nullptr);
    assert_true(time >= 0);

    fly_move_state_t state;
    state.blocked = 0;
    vector_copy(edict->v.velocity, state.original_velocity);
    vector_copy(edict->v.velocity, state.primal_velocity);
    state.planes_count = 0;
    state.time_left = time;

    for (int32_t bump_count = 0; bump_count < BUMPS_MAX; bump_count++) {
        int32_t result = server_fly_move_bump(edict, &state, step_trace);
        if (result == FLY_BUMP_FINISHED) {
            break;
        }
        if (result != FLY_BUMP_CONTINUE) {
            return result;
        }
    }

    return state.blocked;
}

/*
============
server_gravity_add

============
*/
static void server_gravity_add(edict_t *edict) {
    assert_true(progs_edict_size > 0);
    assert_true(edict != nullptr);

    float entity_gravity;

    progs_value_t *value;

    value = edict_field_value_get(edict, "gravity");
    if (value && static_cast<bool>(value->float_value)) {
        entity_gravity = value->float_value;
    } else {
        entity_gravity = 1.0;
    }
    edict->v.velocity[2] = static_cast<vector_component_t>(
        static_cast<double>(edict->v.velocity[2]) -
        (static_cast<double>(entity_gravity * server_gravity.value) * host_frame_time)
    );
}

/*
===============================================================================

PUSHMOVE

===============================================================================
*/

/*
============
server_entity_push

Does not change the entities velocity at all
============
*/
[[nodiscard]] static trace_t server_entity_push(edict_t *edict, vector_3_t push) {
    assert_true(edict != nullptr);
    assert_true(push != nullptr);

    trace_t trace;
    vector_3_t end;

    vector_add(edict->v.origin, push, end);

    if (float_is_exactly(edict->v.movetype, MOVE_TYPE_FLY_MISSILE)) {
        trace =
            server_move(edict->v.origin, edict->v.mins, edict->v.maxs, end, MOVE_MISSILE, edict);
    } else if (float_is_exactly(edict->v.solid, SOLID_TRIGGER) ||
               float_is_exactly(edict->v.solid, SOLID_NOT)) {
        // only clip against bmodels
        trace = server_move(
            edict->v.origin, edict->v.mins, edict->v.maxs, end, MOVE_NO_MONSTERS, edict
        );
    } else {
        trace = server_move(edict->v.origin, edict->v.mins, edict->v.maxs, end, MOVE_NORMAL, edict);
    }

    vector_copy(trace.end_position, edict->v.origin);
    server_link_edict(edict, true);
    if (host_error_state.pending) {
        return trace;
    }

    if (trace.entity) {
        server_impact(edict, trace.entity);
    }

    return trace;
}

/*
============
server_move_push

============
*/
struct pushed_entity_t {
    edict_t *edict;
    vector_3_t origin_from;
};

// Whether an entity is in the way of the pusher's final position, or standing on the pusher.
[[nodiscard]] static bool server_push_entity_affected(
    const edict_t *pusher, edict_t *check, const float *minimums, const float *maximums
) {
    assert_true(pusher != nullptr && check != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    // if the entity is standing on the pusher, it will definately be moved
    if (!(static_cast<int32_t>(check->v.flags) & ENTITY_FLAG_ON_GROUND) ||
        progs_to_edict(check->v.groundentity) != pusher) {
        if (check->v.absmin[0] >= maximums[0] || check->v.absmin[1] >= maximums[1] ||
            check->v.absmin[2] >= maximums[2] || check->v.absmax[0] <= minimums[0] ||
            check->v.absmax[1] <= minimums[1] || check->v.absmax[2] <= minimums[2]) {
            return false;
        }

        // see if the ent's bbox is inside the pusher's final position
        if (!server_entity_position_test(check)) {
            return false;
        }
    }
    return true;
}

// Puts the pusher back where it was, runs its blocked function and moves back the entities
// already pushed.
static void server_push_blocked(
    edict_t *pusher,
    edict_t *check,
    const float *push_original,
    float move_time,
    const pushed_entity_t *pushed,
    int32_t pushed_count
) {
    assert_true(pusher != nullptr && check != nullptr);
    assert_true(pushed_count >= 0 && pushed_count <= EDICTS_MAX);
    vector_copy(push_original, pusher->v.origin);
    server_link_edict(pusher, false);
    pusher->v.ltime -= move_time;

    // if the pusher has a "blocked" function, call it
    // otherwise, just stay in place until the obstacle is gone
    if (pusher->v.blocked) {
        progs_global_variables->self = edict_to_progs(pusher);
        progs_global_variables->other = edict_to_progs(check);
        progs_program_execute(pusher->v.blocked);
        if (host_error_state.pending) {
            return;
        }
    }

    // move back any entities we already moved
    for (int32_t i = 0; i < pushed_count; i++) {
        vector_copy(pushed[i].origin_from, pushed[i].edict->v.origin);
        server_link_edict(pushed[i].edict, false);
    }
}

// Handles an entity that is still inside the pusher after being pushed.
// Returns true when the whole move was abandoned.
[[nodiscard]] static bool server_push_block_resolve(
    edict_t *pusher,
    edict_t *check,
    const float *entity_original,
    const float *push_original,
    float move_time,
    const pushed_entity_t *pushed,
    int32_t pushed_count
) {
    assert_true(pusher != nullptr && check != nullptr);
    assert_true(entity_original != nullptr && push_original != nullptr);
    if (float_is_exactly(check->v.mins[0], check->v.maxs[0])) {
        return false;
    }
    if (float_is_exactly(check->v.solid, SOLID_NOT) ||
        float_is_exactly(check->v.solid, SOLID_TRIGGER)) { // corpse
        check->v.mins[0] = check->v.mins[1] = 0;
        vector_copy(check->v.mins, check->v.maxs);
        return false;
    }

    vector_copy(entity_original, check->v.origin);
    server_link_edict(check, true);
    if (host_error_state.pending) {
        return true;
    }

    server_push_blocked(pusher, check, push_original, move_time, pushed, pushed_count);
    return true;
}

// Pushes one entity along with the pusher; returns true when the whole move was abandoned.
[[nodiscard]] static bool server_push_entity(
    edict_t *pusher,
    edict_t *check,
    float *move,
    const float *push_original,
    float move_time,
    pushed_entity_t *pushed,
    int32_t *moved_count
) {
    assert_true(pusher != nullptr && check != nullptr);
    assert_true(moved_count != nullptr);
    // remove the onground flag for non-players
    if (!float_is_exactly(check->v.movetype, MOVE_TYPE_WALK)) {
        check->v.flags =
            static_cast<float>(static_cast<int32_t>(check->v.flags) & ~ENTITY_FLAG_ON_GROUND);
    }

    vector_3_t entity_original;
    vector_copy(check->v.origin, entity_original);
    assert_true(*moved_count >= 0);
    assert_true(*moved_count < EDICTS_MAX);
    vector_copy(check->v.origin, pushed[*moved_count].origin_from);
    pushed[*moved_count].edict = check;
    (*moved_count)++;

    // try moving the contacted entity
    pusher->v.solid = SOLID_NOT;
    // only the movement is needed, not the trace of the push
    (void)server_entity_push(check, move);
    if (host_error_state.pending) {
        return true;
    }
    pusher->v.solid = SOLID_BSP;

    // if it is still inside the pusher, block
    if (server_entity_position_test(check)) { // fail the move
        if (server_push_block_resolve(
                pusher, check, entity_original, push_original, move_time, pushed, *moved_count
            )) {
            return true;
        }
    }
    return false;
}

static void server_move_push(edict_t *pusher, float move_time) {
    assert_true(pusher != nullptr);

    vector_3_t minimums;
    vector_3_t maximums;
    vector_3_t move;
    vector_3_t push_original;
    int32_t moved_count;
    pushed_entity_t pushed[EDICTS_MAX];

    if (!static_cast<bool>(pusher->v.velocity[0]) && !static_cast<bool>(pusher->v.velocity[1]) &&
        !static_cast<bool>(pusher->v.velocity[2])) {
        pusher->v.ltime += move_time;
        return;
    }

    for (int32_t i = 0; i < 3; i++) {
        move[i] = pusher->v.velocity[i] * move_time;
        minimums[i] = pusher->v.absmin[i] + move[i];
        maximums[i] = pusher->v.absmax[i] + move[i];
    }

    vector_copy(pusher->v.origin, push_original);

    // move the pusher to it's final position

    vector_add(pusher->v.origin, move, pusher->v.origin);
    pusher->v.ltime += move_time;
    server_link_edict(pusher, false);

    // see if any solid entities are inside the final position
    moved_count = 0;
    assert_true(server.edicts_count <= EDICTS_MAX);
    edict_t *check = edict_next(server.edicts);
    for (int32_t entity_index = 1; entity_index < server.edicts_count;
         entity_index++, check = edict_next(check)) {
        if (check->free) {
            continue;
        }
        if (float_is_exactly(check->v.movetype, MOVE_TYPE_PUSH) ||
            float_is_exactly(check->v.movetype, MOVE_TYPE_NONE) ||
            float_is_exactly(check->v.movetype, MOVE_TYPE_NOCLIP)) {
            continue;
        }

        if (!server_push_entity_affected(pusher, check, minimums, maximums)) {
            continue;
        }

        if (server_push_entity(
                pusher, check, move, push_original, move_time, pushed, &moved_count
            )) {
            return;
        }
    }
}

/*
================
server_physics_pusher

================
*/
static void server_physics_pusher(edict_t *edict) {
    assert_true(!edict->free);
    assert_true(edict != nullptr);

    float think_time;
    float old_light_time;
    float move_time;

    old_light_time = edict->v.ltime;

    think_time = edict->v.nextthink;
    if (static_cast<double>(think_time) < static_cast<double>(edict->v.ltime) + host_frame_time) {
        move_time = think_time - edict->v.ltime;
        if (move_time < 0) {
            move_time = 0;
        }
    } else {
        move_time = static_cast<float>(host_frame_time);
    }

    if (static_cast<bool>(move_time)) {
        server_move_push(edict, move_time); // advances ent->v.ltime if not blocked
        if (host_error_state.pending) {
            return;
        }
    }

    if (think_time > old_light_time && think_time <= edict->v.ltime) {
        edict->v.nextthink = 0;
        progs_global_variables->time = static_cast<float>(server.time);
        progs_global_variables->self = edict_to_progs(edict);
        progs_global_variables->other = edict_to_progs(server.edicts);
        progs_program_execute(edict->v.think);
        if (host_error_state.pending) {
            return;
        }
        if (edict->free) {
            return;
        }
    }
}

/*
===============================================================================

CLIENT MOVEMENT

===============================================================================
*/

/*
=============
server_stuck_check

This is a big hack to try and fix the rare case of getting stuck in the world
clipping hull.
=============
*/
static void server_stuck_check(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(server.world_model != nullptr);
    int32_t i;
    int32_t j;
    int32_t z;
    vector_3_t origin_2;

    if (!server_entity_position_test(edict)) {
        vector_copy(edict->v.origin, edict->v.oldorigin);
        return;
    }

    vector_copy(edict->v.origin, origin_2);
    vector_copy(edict->v.oldorigin, edict->v.origin);
    if (!server_entity_position_test(edict)) {
        console_debug_printf("Unstuck.\n");
        server_link_edict(edict, true);
        return;
    }

    for (z = 0; z < 18; z++) {
        for (i = -1; i <= 1; i++) {
            for (j = -1; j <= 1; j++) {
                edict->v.origin[0] = origin_2[0] + static_cast<vector_component_t>(i);
                edict->v.origin[1] = origin_2[1] + static_cast<vector_component_t>(j);
                edict->v.origin[2] = origin_2[2] + static_cast<vector_component_t>(z);
                if (!server_entity_position_test(edict)) {
                    console_debug_printf("Unstuck.\n");
                    server_link_edict(edict, true);
                    return;
                }
            }
        }
    }

    vector_copy(origin_2, edict->v.origin);
    console_debug_printf("player is stuck.\n");
}

/*
=============
server_water_check
=============
*/
[[nodiscard]] static bool server_water_check(edict_t *edict) {
    assert_true(server.world_model != nullptr);
    assert_true(edict != nullptr);

    vector_3_t point;
    int32_t point_contents;

    point[0] = edict->v.origin[0];
    point[1] = edict->v.origin[1];
    point[2] = edict->v.origin[2] + edict->v.mins[2] + 1;

    edict->v.waterlevel = 0;
    edict->v.watertype = CONTENTS_EMPTY;
    point_contents = server_point_contents(point);
    if (point_contents <= CONTENTS_WATER) {
        edict->v.watertype = static_cast<float>(point_contents);
        edict->v.waterlevel = 1;
        point[2] = static_cast<vector_component_t>(
            static_cast<double>(edict->v.origin[2]) +
            (static_cast<double>(edict->v.mins[2] + edict->v.maxs[2])) * 0.5
        );
        point_contents = server_point_contents(point);
        if (point_contents <= CONTENTS_WATER) {
            edict->v.waterlevel = 2;
            point[2] = edict->v.origin[2] + edict->v.view_ofs[2];
            point_contents = server_point_contents(point);
            if (point_contents <= CONTENTS_WATER) {
                edict->v.waterlevel = 3;
            }
        }
    }

    return edict->v.waterlevel > 1;
}

/*
============
server_wall_friction

============
*/
static void server_wall_friction(edict_t *edict, trace_t *trace) {
    assert_true(edict != nullptr);
    assert_true(trace != nullptr);

    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    float distance;
    float i;
    vector_3_t into;
    vector_3_t side;

    angle_vectors(edict->v.v_angle, forward, right, up);
    distance = vector_dot(trace->plane.normal, forward);

    distance = static_cast<float>(static_cast<double>(distance) + (0.5));
    if (distance >= 0) {
        return;
    }

    // cut the tangential velocity
    i = vector_dot(trace->plane.normal, edict->v.velocity);
    vector_scale(trace->plane.normal, i, into);
    vector_subtract(edict->v.velocity, into, side);

    edict->v.velocity[0] = side[0] * (1 + distance);
    edict->v.velocity[1] = side[1] * (1 + distance);
}

/*
=====================
server_try_unstick

Player has come to a dead stop, possibly due to the problem with limited
float precision at some angle joins in the BSP hull.

Try fixing by pushing one pixel in each direction.

This is a hack, but in the interest of good gameplay...
======================
*/
// The axial and diagonal pushes server_try_unstick tries in turn.
constexpr int32_t UNSTICK_DIRECTIONS[8][2] = {
    {2, 0}, {0, 2}, {-2, 0}, {0, -2}, {2, 2}, {-2, 2}, {2, -2}, {-2, -2}
};

[[nodiscard]] static int32_t server_try_unstick(edict_t *edict, const vector_3_t old_velocity) {
    assert_true(edict != nullptr);
    assert_true(old_velocity != nullptr);

    vector_3_t old_origin;
    vector_3_t direction;

    vector_copy(edict->v.origin, old_origin);
    vector_copy(vector_3_origin, direction);

    for (int32_t i = 0; i < 8; i++) {
        // try pushing a little in an axial direction
        direction[0] = static_cast<float>(UNSTICK_DIRECTIONS[i][0]);
        direction[1] = static_cast<float>(UNSTICK_DIRECTIONS[i][1]);

        // only the movement is needed, not the trace of the push
        (void)server_entity_push(edict, direction);
        if (host_error_state.pending) {
            return 0;
        }

        // retry the original move
        edict->v.velocity[0] = old_velocity[0];
        edict->v.velocity[1] = old_velocity[1];
        edict->v.velocity[2] = 0;
        trace_t step_trace;
        int32_t clip = server_fly_move(edict, static_cast<float>(0.1), &step_trace);
        if (host_error_state.pending) {
            return 0;
        }

        if (fabs(static_cast<double>(old_origin[1] - edict->v.origin[1])) > 4 ||
            fabs(static_cast<double>(old_origin[0] - edict->v.origin[0])) > 4) {
            //console_debug_printf ("unstuck!\n");
            return clip;
        }

        // go back to the original pos and try again
        vector_copy(old_origin, edict->v.origin);
    }

    vector_copy(vector_3_origin, edict->v.velocity);
    return 7; // still not moving
}

/*
=====================
server_walk_move

Only used by players
======================
*/
constexpr int32_t STEP_SIZE = 18;

// Whether a blocked walk move should try to step up: it ran into a step on the ground or in water.
[[nodiscard]] static bool
server_walk_step_wanted(edict_t *edict, int32_t clip, bool old_on_ground) {
    assert_true(edict != nullptr);
    assert_true(server_player != nullptr);
    if (!(clip & 2)) {
        return false; // move didn't block on a step
    }

    if (!old_on_ground && float_is_exactly(edict->v.waterlevel, 0)) {
        return false; // don't stair up while jumping
    }

    if (!float_is_exactly(edict->v.movetype, MOVE_TYPE_WALK)) {
        return false; // gibbed by a trigger
    }

    if (static_cast<bool>(server_no_step.value)) {
        return false;
    }

    if (static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_WATER_JUMP) {
        return false;
    }
    return true;
}

static void server_walk_step_down(
    edict_t *edict, float *down_move, const float *no_step_origin, const float *no_step_velocity
) {
    assert_true(edict != nullptr && down_move != nullptr);
    assert_true(no_step_origin != nullptr && no_step_velocity != nullptr);
    // move down
    trace_t down_trace = server_entity_push(edict, down_move); // FIXME: don't link?
    if (host_error_state.pending) {
        return;
    }

    if (static_cast<double>(down_trace.plane.normal[2]) > 0.7) {
        if (float_is_exactly(edict->v.solid, SOLID_BSP)) {
            edict->v.flags =
                static_cast<float>(static_cast<int32_t>(edict->v.flags) | ENTITY_FLAG_ON_GROUND);
            edict->v.groundentity = edict_to_progs(down_trace.entity);
        }
    } else {
        // if the push down didn't end up on good ground, use the move without
        // the step up.  This happens near wall / slope combinations, and can
        // cause the player to hop up higher on a slope too steep to climb
        vector_copy(no_step_origin, edict->v.origin);
        vector_copy(no_step_velocity, edict->v.velocity);
    }
}

// Moves up, forward and down again to climb a step; falls back to the move without the step
// when the push down does not end on good ground.
static void server_walk_step_up(
    edict_t *edict,
    const float *old_origin,
    float *old_velocity,
    const float *no_step_origin,
    const float *no_step_velocity
) {
    assert_true(edict != nullptr);
    assert_true(old_origin != nullptr && old_velocity != nullptr);
    assert_true(no_step_origin != nullptr && no_step_velocity != nullptr);
    //
    // try moving up and forward to go up a step
    //
    vector_copy(old_origin, edict->v.origin); // back to start pos

    vector_3_t up_move = {0, 0, 0};
    vector_3_t down_move = {0, 0, 0};
    up_move[2] = STEP_SIZE;
    down_move[2] = static_cast<vector_component_t>(
        -STEP_SIZE + static_cast<double>(old_velocity[2]) * host_frame_time
    );

    // move up
    // only the movement is needed, not the trace of the push
    (void)server_entity_push(edict, up_move); // FIXME: don't link?
    if (host_error_state.pending) {
        return;
    }

    // move forward
    edict->v.velocity[0] = old_velocity[0];
    edict->v.velocity[1] = old_velocity[1];
    edict->v.velocity[2] = 0;
    trace_t step_trace;
    int32_t clip = server_fly_move(edict, static_cast<float>(host_frame_time), &step_trace);
    if (host_error_state.pending) {
        return;
    }

    // check for stuckness, possibly due to the limited precision of floats
    // in the clipping hulls
    if (clip) {
        if (fabs(static_cast<double>(old_origin[1] - edict->v.origin[1])) < 0.03125 &&
            fabs(static_cast<double>(old_origin[0] - edict->v.origin[0])) <
                0.03125) { // stepping up didn't make any progress
            clip = server_try_unstick(edict, old_velocity);
            if (host_error_state.pending) {
                return;
            }
        }
    }

    // extra friction based on view angle
    if (clip & 2) {
        server_wall_friction(edict, &step_trace);
    }

    server_walk_step_down(edict, down_move, no_step_origin, no_step_velocity);
}

static void server_walk_move(edict_t *edict) {
    assert_true(!edict->free);
    assert_true(edict != nullptr);

    //
    // do a regular slide move unless it looks like you ran into a step
    //
    int32_t old_on_ground = static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_ON_GROUND;
    edict->v.flags =
        static_cast<float>(static_cast<int32_t>(edict->v.flags) & ~ENTITY_FLAG_ON_GROUND);

    vector_3_t old_origin;
    vector_3_t old_velocity;
    vector_copy(edict->v.origin, old_origin);
    vector_copy(edict->v.velocity, old_velocity);

    trace_t step_trace;
    int32_t clip = server_fly_move(edict, static_cast<float>(host_frame_time), &step_trace);
    if (host_error_state.pending) {
        return;
    }

    if (!server_walk_step_wanted(edict, clip, old_on_ground != 0)) {
        return;
    }

    vector_3_t no_step_origin;
    vector_3_t no_step_velocity;
    vector_copy(edict->v.origin, no_step_origin);
    vector_copy(edict->v.velocity, no_step_velocity);

    server_walk_step_up(edict, old_origin, old_velocity, no_step_origin, no_step_velocity);
}

[[nodiscard]] static bool server_physics_client_walk(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(!edict->free);
    if (!server_think_run(edict)) {
        return false;
    }
    if (!server_water_check(edict) &&
        !(static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_WATER_JUMP)) {
        server_gravity_add(edict);
    }
    server_stuck_check(edict);
    if (host_error_state.pending) {
        return false;
    }
    server_walk_move(edict);
    return !host_error_state.pending;
}

// Runs the movement of a client by its move type; returns false when the client must not post-think.
[[nodiscard]] static bool server_physics_client_move(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(!edict->free);
    //
    // decide which move function to call
    //
    switch (static_cast<int32_t>(edict->v.movetype)) {
        case MOVE_TYPE_NONE:
            if (!server_think_run(edict)) {
                return false;
            }
            break;

        case MOVE_TYPE_WALK:
            if (!server_physics_client_walk(edict)) {
                return false;
            }
            break;

        case MOVE_TYPE_TOSS:
        case MOVE_TYPE_BOUNCE:
            server_physics_toss(edict);
            if (host_error_state.pending) {
                return false;
            }
            break;

        case MOVE_TYPE_FLY:
            if (!server_think_run(edict)) {
                return false;
            }
            // the blocked flags are not used by this movement type
            (void)server_fly_move(edict, static_cast<float>(host_frame_time), NULL);
            if (host_error_state.pending) {
                return false;
            }
            break;

        case MOVE_TYPE_NOCLIP:
            if (!server_think_run(edict)) {
                return false;
            }
            vector_multiply_add(
                edict->v.origin,
                static_cast<float>(host_frame_time),
                edict->v.velocity,
                edict->v.origin
            );
            break;

        default:
            system_error(
                "SV_Physics_client: bad movetype %i", static_cast<int32_t>(edict->v.movetype)
            );
    }
    return true;
}

/*
================
server_physics_client

Player character actions
================
*/
static void server_physics_client(edict_t *edict, int32_t number) {
    assert_true(number >= 1);
    assert_true(number <= server_static.clients_max);
    assert_true(edict != nullptr);

    if (!server_static.clients[number - 1].active) {
        return; // unconnected slot
    }

    //
    // call standard client pre-think
    //
    progs_global_variables->time = static_cast<float>(server.time);
    progs_global_variables->self = edict_to_progs(edict);
    progs_program_execute(progs_global_variables->PlayerPreThink);
    if (host_error_state.pending) {
        return;
    }

    //
    // do a move
    //
    server_velocity_check(edict);

    if (!server_physics_client_move(edict)) {
        return;
    }

    //
    // call standard player post-think
    //
    server_link_edict(edict, true);
    if (host_error_state.pending) {
        return;
    }

    progs_global_variables->time = static_cast<float>(server.time);
    progs_global_variables->self = edict_to_progs(edict);
    progs_program_execute(progs_global_variables->PlayerPostThink);
}

//============================================================================

/*
=============
server_physics_none

Non moving objects can only think
=============
*/
static void server_physics_none(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_global_variables != nullptr);
    // regular thinking
    // the entity may have freed itself; nothing else runs for it in this call
    (void)server_think_run(edict);
}

/*
=============
server_physics_noclip

A moving object that doesn't obey physics
=============
*/
static void server_physics_noclip(edict_t *edict) {
    assert_true(progs_global_variables != nullptr);
    assert_true(edict != nullptr);

    // regular thinking
    if (!server_think_run(edict)) {
        return;
    }

    vector_multiply_add(
        edict->v.angles, static_cast<float>(host_frame_time), edict->v.avelocity, edict->v.angles
    );
    vector_multiply_add(
        edict->v.origin, static_cast<float>(host_frame_time), edict->v.velocity, edict->v.origin
    );

    server_link_edict(edict, false);
}

/*
==============================================================================

TOSS / BOUNCE

==============================================================================
*/

/*
=============
server_water_transition_check

=============
*/
static void server_water_transition_check(edict_t *edict) {
    assert_true(server.world_model != nullptr);
    assert_true(edict != nullptr);

    int32_t point_contents;
    point_contents = server_point_contents(edict->v.origin);
    if (!static_cast<bool>(edict->v.watertype)) { // just spawned here
        edict->v.watertype = static_cast<float>(point_contents);
        edict->v.waterlevel = 1;
        return;
    }

    if (point_contents <= CONTENTS_WATER) {
        if (float_is_exactly(edict->v.watertype, CONTENTS_EMPTY)) { // just crossed into water
            server_sound_start(edict, 0, "misc/h2ohit1.wav", 255, 1);
        }
        edict->v.watertype = static_cast<float>(point_contents);
        edict->v.waterlevel = 1;
    } else {
        if (!float_is_exactly(edict->v.watertype, CONTENTS_EMPTY)) { // just crossed into water
            server_sound_start(edict, 0, "misc/h2ohit1.wav", 255, 1);
        }
        edict->v.watertype = CONTENTS_EMPTY;
        edict->v.waterlevel = static_cast<float>(point_contents);
    }
}

// Slides a tossed entity along the surface it hit, and stops it on the ground.
static void server_toss_impact(edict_t *edict, trace_t *trace) {
    assert_true(edict != nullptr);
    assert_true(trace != nullptr);
    float back_off;
    if (float_is_exactly(edict->v.movetype, MOVE_TYPE_BOUNCE)) {
        back_off = 1.5;
    } else {
        back_off = 1;
    }

    // only the clipped velocity is needed, not the blocked flags
    (void)clip_velocity(edict->v.velocity, trace->plane.normal, edict->v.velocity, back_off);

    // stop if on ground
    if (static_cast<double>(trace->plane.normal[2]) > 0.7) {
        if (edict->v.velocity[2] < 60 || !float_is_exactly(edict->v.movetype, MOVE_TYPE_BOUNCE)) {
            edict->v.flags =
                static_cast<float>(static_cast<int32_t>(edict->v.flags) | ENTITY_FLAG_ON_GROUND);
            edict->v.groundentity = edict_to_progs(trace->entity);
            vector_copy(vector_3_origin, edict->v.velocity);
            vector_copy(vector_3_origin, edict->v.avelocity);
        }
    }
}

/*
=============
server_physics_toss

Toss, bounce, and fly movement.  When onground, do nothing.
=============
*/
void server_physics_toss(edict_t *edict) {
    assert_true(!edict->free);
    assert_true(edict != nullptr);

    // regular thinking
    if (!server_think_run(edict)) {
        return;
    }

    // if onground, return without moving
    if ((static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_ON_GROUND)) {
        return;
    }

    server_velocity_check(edict);

    // add gravity
    if (!float_is_exactly(edict->v.movetype, MOVE_TYPE_FLY) &&
        !float_is_exactly(edict->v.movetype, MOVE_TYPE_FLY_MISSILE)) {
        server_gravity_add(edict);
    }

    // move angles
    vector_multiply_add(
        edict->v.angles, static_cast<float>(host_frame_time), edict->v.avelocity, edict->v.angles
    );

    // move origin
    vector_3_t move;
    vector_scale(edict->v.velocity, static_cast<vector_component_t>(host_frame_time), move);
    trace_t trace = server_entity_push(edict, move);
    if (host_error_state.pending) {
        return;
    }
    if (float_is_exactly(trace.fraction, 1)) {
        return;
    }
    if (edict->free) {
        return;
    }

    server_toss_impact(edict, &trace);

    // check for in water
    server_water_transition_check(edict);
}

/*
===============================================================================

STEPPING MOVEMENT

===============================================================================
*/

/*
=============
server_physics_step

Monsters freefall when they don't have a ground entity, otherwise
all movement is done with discrete steps.

This is also used for objects that have become still on the ground, but
will fall if the floor is pulled out from under them.
=============
*/
static void server_physics_step(edict_t *edict) {
    assert_true(!edict->free);
    assert_true(edict != nullptr);

    bool hit_sound;

    // freefall if not onground
    if (!(static_cast<int32_t>(edict->v.flags) &
          (ENTITY_FLAG_ON_GROUND | ENTITY_FLAG_FLY | ENTITY_FLAG_SWIM))) {
        hit_sound = static_cast<double>(edict->v.velocity[2]) <
                    static_cast<double>(server_gravity.value) * -0.1;

        server_gravity_add(edict);
        server_velocity_check(edict);
        // the blocked flags are not used by this movement type
        (void)server_fly_move(edict, static_cast<float>(host_frame_time), NULL);
        if (host_error_state.pending) {
            return;
        }
        server_link_edict(edict, true);
        if (host_error_state.pending) {
            return;
        }

        if (static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_ON_GROUND) // just hit ground
        {
            if (hit_sound) {
                server_sound_start(edict, 0, "demon/dland2.wav", 255, 1);
            }
        }
    }

    // regular thinking
    // the entity may have freed itself; nothing else runs for it in this call
    (void)server_think_run(edict);
    if (host_error_state.pending) {
        return;
    }

    server_water_transition_check(edict);
}

//============================================================================

static void server_physics_entity(edict_t *edict, int32_t number) {
    assert_true(edict != nullptr);
    assert_true(number >= 0 && number < EDICTS_MAX);
    if (number > 0 && number <= server_static.clients_max) {
        server_physics_client(edict, number);
    } else if (float_is_exactly(edict->v.movetype, MOVE_TYPE_PUSH)) {
        server_physics_pusher(edict);
    } else if (float_is_exactly(edict->v.movetype, MOVE_TYPE_NONE)) {
        server_physics_none(edict);
    } else if (float_is_exactly(edict->v.movetype, MOVE_TYPE_NOCLIP)) {
        server_physics_noclip(edict);
    } else if (float_is_exactly(edict->v.movetype, MOVE_TYPE_STEP)) {
        server_physics_step(edict);
    } else if (float_is_exactly(edict->v.movetype, MOVE_TYPE_TOSS) ||
               float_is_exactly(edict->v.movetype, MOVE_TYPE_BOUNCE) ||
               float_is_exactly(edict->v.movetype, MOVE_TYPE_FLY) ||
               float_is_exactly(edict->v.movetype, MOVE_TYPE_FLY_MISSILE)) {
        server_physics_toss(edict);
    } else {
        system_error("SV_Physics: bad movetype %i", static_cast<int32_t>(edict->v.movetype));
    }
}

/*
================
server_physics

================
*/
void server_physics(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count <= EDICTS_MAX);
    // let the progs know that a new frame has started
    progs_global_variables->self = edict_to_progs(server.edicts);
    progs_global_variables->other = edict_to_progs(server.edicts);
    progs_global_variables->time = static_cast<float>(server.time);
    progs_program_execute(progs_global_variables->StartFrame);
    if (host_error_state.pending) {
        return;
    }

    //server_all_entities_check ();

    //
    // treat each object in turn
    //
    edict_t *edict = server.edicts;
    assert_true(server.edicts_count <= EDICTS_MAX);
    for (int32_t i = 0; i < server.edicts_count; i++, edict = edict_next(edict)) {
        if (edict->free) {
            continue;
        }

        if (static_cast<bool>(progs_global_variables->force_retouch)) {
            server_link_edict(edict, true); // force retouch even for stationary
            if (host_error_state.pending) {
                return;
            }
        }

        server_physics_entity(edict, i);
        if (host_error_state.pending) {
            return;
        }
    }

    if (static_cast<bool>(progs_global_variables->force_retouch)) {
        progs_global_variables->force_retouch--;
    }

    server.time += host_frame_time;
}
