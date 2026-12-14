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

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

// a think function may reschedule itself within the same frame; QuakeC does
// not run away (see PROGS_STATEMENTS_PER_CALL_MAX), so this is generous
constexpr int32_t THINKS_PER_FRAME_MAX = 65536;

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

console_variable_t server_velocity_max = {"sv_maxvelocity", "2000"};

console_variable_t server_gravity = {"sv_gravity", "800"};
console_variable_t server_stop_speed = {"sv_stopspeed", "100"};
console_variable_t server_speed_max = {"sv_maxspeed", "320"};
console_variable_t server_spectator_speed_max = {"sv_spectatormaxspeed", "500"};
console_variable_t server_accelerate = {"sv_accelerate", "10"};
console_variable_t server_air_accelerate = {"sv_airaccelerate", "0.7"};
console_variable_t server_water_accelerate = {"sv_wateraccelerate", "10"};
console_variable_t server_friction = {"sv_friction", "4"};
console_variable_t server_water_friction = {"sv_waterfriction", "4"};

/*
================
server_all_entities_check
================
*/
[[maybe_unused]] static void server_all_entities_check(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count >= 1 && server.edicts_count <= EDICTS_MAX);
    edict_t *check;

    // see if any solid entities are inside the final position
    check = edict_next(server.edicts);
    int32_t index;
    for (index = 1; index < loop_bound_check(server.edicts_count, EDICTS_MAX);
         index++, check = edict_next(check)) {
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
void server_velocity_check(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(progs_edict_size > 0);

    //
    // bound velocity
    //
    for (int32_t i = 0; i < 3; i++) {
        if (float_is_not_a_number(entity->v.velocity[i])) {
            console_printf("Got a NaN velocity on %s\n", progs_string_get(entity->v.classname));
            entity->v.velocity[i] = 0;
        }
        if (float_is_not_a_number(entity->v.origin[i])) {
            console_printf("Got a NaN origin on %s\n", progs_string_get(entity->v.classname));
            entity->v.origin[i] = 0;
        }
        if (entity->v.velocity[i] > server_velocity_max.value) {
            entity->v.velocity[i] = server_velocity_max.value;
        } else if (entity->v.velocity[i] < -server_velocity_max.value) {
            entity->v.velocity[i] = -server_velocity_max.value;
        }
    }
    assert_true(
        !float_is_not_a_number(entity->v.velocity[2]) && !float_is_not_a_number(entity->v.origin[2])
    );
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
bool server_think_run(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(progs_global_struct != nullptr);
    assert_true(double_is_finite(server.time) && host_frame_time >= 0.0);
    float think_time;

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, THINKS_PER_FRAME_MAX);
         iteration++) {
        think_time = entity->v.nextthink;
        if (think_time <= 0) {
            return true;
        }
        if (static_cast<double>(think_time) > server.time + host_frame_time) {
            return true;
        }

        if (static_cast<double>(think_time) < server.time) {
            think_time = static_cast<float>(server.time); // don't let things stay in the past.
        }
        // it is possible to start that way
        // by a trigger with a local time.
        entity->v.nextthink = 0;
        progs_global_struct->time = think_time;
        progs_global_struct->self = edict_to_progs(entity);
        progs_global_struct->other = edict_to_progs(server.edicts);
        progs_program_execute(entity->v.think);

        if (entity->free) {
            return false;
        }
    }
    system_error(
        "server_think_run: an entity thought more than %d times in one frame", THINKS_PER_FRAME_MAX
    );
}

/*
==================
server_impact

Two entities have touched, so run their touch functions
==================
*/
void server_impact(edict_t *edict_1, edict_t *edict_2) {
    assert_true(edict_is_valid(edict_1) && edict_is_valid(edict_2));
    assert_true(progs_global_struct != nullptr);

    int32_t self_old = progs_global_struct->self;
    int32_t other_old = progs_global_struct->other;

    progs_global_struct->time = static_cast<float>(server.time);
    if (edict_1->v.touch && !float_is_exactly(edict_1->v.solid, SOLID_NOT)) {
        progs_global_struct->self = edict_to_progs(edict_1);
        progs_global_struct->other = edict_to_progs(edict_2);
        progs_program_execute(edict_1->v.touch);
    }

    if (edict_2->v.touch && !float_is_exactly(edict_2->v.solid, SOLID_NOT)) {
        progs_global_struct->self = edict_to_progs(edict_2);
        progs_global_struct->other = edict_to_progs(edict_1);
        progs_program_execute(edict_2->v.touch);
    }

    progs_global_struct->self = self_old;
    progs_global_struct->other = other_old;
    assert_true(progs_global_struct->self == self_old && progs_global_struct->other == other_old);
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
    assert_true(input != nullptr && normal != nullptr);
    assert_true(output != nullptr);

    int32_t blocked = 0;
    if (normal[2] > 0) {
        blocked |= 1; // floor
    }
    if (!static_cast<bool>(normal[2])) {
        blocked |= 2; // step
    }

    float back_off = vector_dot(input, normal) * over_bounce;

    for (int32_t i = 0; i < 3; i++) {
        float change = normal[i] * back_off;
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
constexpr int32_t MOVE_BUMPS_MAX = 4;

[[nodiscard]] static int32_t
server_fly_move_blocked_flags(edict_t *entity, const trace_t *trace, trace_t *step_trace) {
    assert_true(edict_is_valid(entity));
    assert_true(trace != nullptr && trace->entity != nullptr);
    int32_t blocked = 0;
    if (static_cast<double>(trace->plane.normal[2]) > 0.7) {
        blocked |= 1; // floor
        if (float_is_exactly(trace->entity->v.solid, SOLID_BSP)) {
            entity->v.flags =
                static_cast<float>(static_cast<int32_t>(entity->v.flags) | ENTITY_FLAG_ON_GROUND);
            entity->v.groundentity = edict_to_progs(trace->entity);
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

constexpr int32_t FLY_MOVE_CONTINUE = -1;

// Clips the velocity against all the planes hit so far. Returns the clip flags
// to return from server_fly_move, or FLY_MOVE_CONTINUE to keep bumping.
[[nodiscard]] static int32_t server_fly_move_planes_clip(
    edict_t *entity,
    vector_3_t planes[MOVE_CLIP_PLANES_MAX],
    int32_t planes_count,
    vector_3_t original_velocity,
    vector_3_t primal_velocity,
    int32_t blocked
) {
    assert_true(edict_is_valid(entity));
    assert_true(planes_count > 0 && planes_count <= MOVE_CLIP_PLANES_MAX);
    vector_3_t velocity_new;
    int32_t i = 0;
    //
    // modify original_velocity so it parallels all of the clip planes
    //
    for (; i < loop_bound_check(planes_count, MOVE_CLIP_PLANES_MAX); i++) {
        // the blocked flags are not needed, only the clipped velocity.
        (void)clip_velocity(original_velocity, planes[i], velocity_new, 1);
        int32_t j = 0;
        for (; j < loop_bound_check(planes_count, MOVE_CLIP_PLANES_MAX); j++) {
            if (j != i) {
                if (vector_dot(velocity_new, planes[j]) < 0) {
                    break; // not ok
                }
            }
        }
        if (j == planes_count) {
            break;
        }
    }

    if (i != planes_count) { // go along this plane
        vector_copy(velocity_new, entity->v.velocity);
    } else { // go along the crease
        if (planes_count != 2) {
            //				console_printf ("clip velocity, numplanes == %i\n",numplanes);
            vector_copy(vector_3_origin, entity->v.velocity);
            return 7;
        }
        vector_3_t direction;
        vector_cross(planes[0], planes[1], direction);
        float delta = vector_dot(direction, entity->v.velocity);
        vector_scale(direction, delta, entity->v.velocity);
    }

    //
    // if original velocity is against the original velocity, stop dead
    // to avoid tiny occilations in sloping corners
    //
    if (vector_dot(entity->v.velocity, primal_velocity) <= 0) {
        vector_copy(vector_3_origin, entity->v.velocity);
        assert_true(blocked >= 0 && blocked <= 3);
        return blocked;
    }
    return FLY_MOVE_CONTINUE;
}

constexpr int32_t FLY_MOVE_BREAK = -2;

struct fly_move_state_t {
    vector_3_t planes[MOVE_CLIP_PLANES_MAX];
    vector_3_t primal_velocity;
    vector_3_t original_velocity;
    int32_t planes_count;
    int32_t blocked;
    float time_left;
};

// One bump of the move. Returns the clip flags to return from server_fly_move,
// FLY_MOVE_BREAK to leave the bump loop, or FLY_MOVE_CONTINUE to bump again.
[[nodiscard]] static int32_t
server_fly_move_bump(edict_t *entity, fly_move_state_t *state, trace_t *step_trace) {
    assert_true(edict_is_valid(entity));
    assert_true(state != nullptr);
    assert_true(state->planes_count >= 0 && state->planes_count <= MOVE_CLIP_PLANES_MAX);
    vector_3_t end;
    vector_multiply_add(entity->v.origin, state->time_left, entity->v.velocity, end);

    trace_t trace =
        server_move(entity->v.origin, entity->v.mins, entity->v.maxs, end, MOVE_NORMAL, entity);

    if (trace.all_solid) { // entity is trapped in another solid
        vector_copy(vector_3_origin, entity->v.velocity);
        return 3;
    }

    if (trace.fraction > 0) { // actually covered some distance
        vector_copy(trace.end_position, entity->v.origin);
        vector_copy(entity->v.velocity, state->original_velocity);
        state->planes_count = 0;
    }

    if (float_is_exactly(trace.fraction, 1)) {
        return FLY_MOVE_BREAK; // moved the entire distance
    }

    if (!trace.entity) {
        server_error("SV_FlyMove: !trace.ent");
    }

    state->blocked |= server_fly_move_blocked_flags(entity, &trace, step_trace);

    // run the impact function
    assert_true(edict_is_valid(trace.entity));
    server_impact(entity, trace.entity);
    if (entity->free) {
        return FLY_MOVE_BREAK; // removed by the impact function
    }

    state->time_left -= state->time_left * trace.fraction;

    // cliped to another plane
    if (state->planes_count >= MOVE_CLIP_PLANES_MAX) { // this shouldn't really happen
        vector_copy(vector_3_origin, entity->v.velocity);
        return 3;
    }

    vector_copy(trace.plane.normal, state->planes[state->planes_count]);
    state->planes_count++;

    return server_fly_move_planes_clip(
        entity,
        state->planes,
        state->planes_count,
        state->original_velocity,
        state->primal_velocity,
        state->blocked
    );
}

[[nodiscard]] static int32_t server_fly_move(edict_t *entity, float time, trace_t *step_trace) {
    assert_true(edict_is_valid(entity));
    assert_true(double_is_finite(static_cast<double>(time)) && time >= 0.0F);
    fly_move_state_t state;
    state.blocked = 0;
    vector_copy(entity->v.velocity, state.original_velocity);
    vector_copy(entity->v.velocity, state.primal_velocity);
    state.planes_count = 0;
    state.time_left = time;

    int32_t bumps_count = MOVE_BUMPS_MAX;
    for (int32_t bump_count = 0; bump_count < loop_bound_check(bumps_count, MOVE_BUMPS_MAX);
         bump_count++) {
        int32_t result = server_fly_move_bump(entity, &state, step_trace);
        if (result == FLY_MOVE_BREAK) {
            break;
        }
        if (result != FLY_MOVE_CONTINUE) {
            return result;
        }
    }

    assert_true(state.blocked >= 0 && state.blocked <= 3);
    return state.blocked;
}

/*
============
server_gravity_add

============
*/
void server_gravity_add(edict_t *entity, float scale) {
    assert_true(edict_is_valid(entity));
    entity->v.velocity[2] = static_cast<vector_component_t>(
        static_cast<double>(entity->v.velocity[2]) -
        (static_cast<double>(scale * move_variables.gravity) * host_frame_time)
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
[[nodiscard]] static trace_t server_entity_push(edict_t *entity, vector_3_t push) {
    assert_true(edict_is_valid(entity));
    assert_true(push != nullptr);
    vector_3_t end;

    vector_add(entity->v.origin, push, end);

    trace_t trace;
    if (float_is_exactly(entity->v.movetype, MOVE_TYPE_FLY_MISSILE)) {
        trace = server_move(
            entity->v.origin, entity->v.mins, entity->v.maxs, end, MOVE_MISSILE, entity
        );
    } else if (float_is_exactly(entity->v.solid, SOLID_TRIGGER) ||
               float_is_exactly(entity->v.solid, SOLID_NOT)) {
        // only clip against bmodels
        trace = server_move(
            entity->v.origin, entity->v.mins, entity->v.maxs, end, MOVE_NO_MONSTERS, entity
        );
    } else {
        trace =
            server_move(entity->v.origin, entity->v.mins, entity->v.maxs, end, MOVE_NORMAL, entity);
    }

    vector_copy(trace.end_position, entity->v.origin);
    server_link_edict(entity, true);

    if (trace.entity) {
        server_impact(entity, trace.entity);
    }

    assert_true(trace.fraction <= 1.0F);
    assert_true(trace.entity == nullptr || edict_is_valid(trace.entity));
    return trace;
}

/*
============
server_push

============
*/
[[nodiscard]] static bool server_push_candidate_check(
    edict_t *pusher, edict_t *check, const vector_3_t minimums, const vector_3_t maximums
) {
    assert_true(edict_is_valid(pusher));
    assert_true(check != nullptr && !check->free);
    if (float_is_exactly(check->v.movetype, MOVE_TYPE_PUSH) ||
        float_is_exactly(check->v.movetype, MOVE_TYPE_NONE) ||
        float_is_exactly(check->v.movetype, MOVE_TYPE_NOCLIP)) {
        return false;
    }

    pusher->v.solid = SOLID_NOT;
    edict_t *block = server_entity_position_test(check);
    pusher->v.solid = SOLID_BSP;
    if (block) {
        return false;
    }

    // if the entity is standing on the pusher, it will definately be moved
    if ((static_cast<int32_t>(check->v.flags) & ENTITY_FLAG_ON_GROUND) == 0 ||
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

struct push_moved_t {
    edict_t *entities[EDICTS_MAX];
    vector_3_t from[EDICTS_MAX];
    int32_t count;
};

// Called when check is still inside the pusher after the push: puts the pusher
// and everything already moved back, after running the pusher's blocked function.
static void server_push_blocked(
    edict_t *pusher, edict_t *check, const vector_3_t push_origin, const push_moved_t *moved
) {
    assert_true(edict_is_valid(pusher) && edict_is_valid(check));
    assert_true(moved != nullptr);
    assert_true(moved->count >= 0 && moved->count <= EDICTS_MAX);
    vector_copy(push_origin, pusher->v.origin);
    server_link_edict(pusher, false);

    // if the pusher has a "blocked" function, call it
    // otherwise, just stay in place until the obstacle is gone
    if (pusher->v.blocked) {
        progs_global_struct->self = edict_to_progs(pusher);
        progs_global_struct->other = edict_to_progs(check);
        progs_program_execute(pusher->v.blocked);
    }

    // move back any entities we already moved
    for (int32_t i = 0; i < loop_bound_check(moved->count, EDICTS_MAX); i++) {
        vector_copy(moved->from[i], moved->entities[i]->v.origin);
        server_link_edict(moved->entities[i], false);
    }
}

// Pushes one contacted entity. Returns true when it blocks the pusher, after
// the pusher was put back.
[[nodiscard]] static bool server_push_contacted(
    edict_t *pusher,
    edict_t *check,
    vector_3_t move,
    const vector_3_t push_origin,
    push_moved_t *moved
) {
    assert_true(edict_is_valid(pusher) && edict_is_valid(check));
    assert_true(moved != nullptr && moved->count >= 0 && moved->count < EDICTS_MAX);
    vector_copy(check->v.origin, moved->from[moved->count]);
    moved->entities[moved->count] = check;
    moved->count++;

    // try moving the contacted entity
    vector_add(check->v.origin, move, check->v.origin);
    edict_t *block = server_entity_position_test(check);
    if (!block) { // pushed ok
        server_link_edict(check, false);
        return false;
    }

    // if it is ok to leave in the old position, do it
    vector_subtract(check->v.origin, move, check->v.origin);
    block = server_entity_position_test(check);
    if (!block) {
        moved->count--;
        return false;
    }

    // if it is still inside the pusher, block
    if (float_is_exactly(check->v.mins[0], check->v.maxs[0])) {
        server_link_edict(check, false);
        return false;
    }
    if (float_is_exactly(check->v.solid, SOLID_NOT) ||
        float_is_exactly(check->v.solid, SOLID_TRIGGER)) { // corpse
        check->v.mins[0] = check->v.mins[1] = 0;
        vector_copy(check->v.mins, check->v.maxs);
        server_link_edict(check, false);
        return false;
    }

    server_push_blocked(pusher, check, push_origin, moved);
    return true;
}

[[nodiscard]] static bool server_push(edict_t *pusher, vector_3_t move) {
    assert_true(edict_is_valid(pusher));
    assert_true(move != nullptr);
    assert_true(server.edicts_count >= 1 && server.edicts_count <= EDICTS_MAX);
    push_moved_t moved;
    moved.count = 0;

    vector_3_t maximums;
    vector_3_t minimums;
    for (int32_t i = 0; i < 3; i++) {
        minimums[i] = pusher->v.absmin[i] + move[i];
        maximums[i] = pusher->v.absmax[i] + move[i];
    }

    vector_3_t push_origin;
    vector_copy(pusher->v.origin, push_origin);

    // move the pusher to it's final position

    vector_add(pusher->v.origin, move, pusher->v.origin);
    server_link_edict(pusher, false);

    // see if any solid entities are inside the final position
    edict_t *check = edict_next(server.edicts);
    for (int32_t index = 1; index < loop_bound_check(server.edicts_count, EDICTS_MAX);
         index++, check = edict_next(check)) {
        if (check->free) {
            continue;
        }
        if (!server_push_candidate_check(pusher, check, minimums, maximums)) {
            continue;
        }

        assert_true(edict_is_valid(check));
        if (server_push_contacted(pusher, check, move, push_origin, &moved)) {
            return false;
        }
    }

    return true;
}

/*
============
server_move_push

============
*/
static void server_move_push(edict_t *pusher, float move_time) {
    assert_true(edict_is_valid(pusher));
    assert_true(double_is_finite(static_cast<double>(move_time)) && move_time >= 0.0F);

    if (!static_cast<bool>(pusher->v.velocity[0]) && !static_cast<bool>(pusher->v.velocity[1]) &&
        !static_cast<bool>(pusher->v.velocity[2])) {
        pusher->v.ltime += move_time;
        return;
    }

    vector_3_t move;
    for (int32_t i = 0; i < 3; i++) {
        move[i] = pusher->v.velocity[i] * move_time;
    }

    if (server_push(pusher, move)) {
        pusher->v.ltime += move_time;
    }
}

/*
================
server_physics_pusher

================
*/
static void server_physics_pusher(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(double_is_finite(host_frame_time) && host_frame_time >= 0.0);
    assert_true(float_is_exactly(entity->v.movetype, MOVE_TYPE_PUSH));

    float local_time_old = entity->v.ltime;

    float think_time = entity->v.nextthink;
    float move_time;
    if (static_cast<double>(think_time) < static_cast<double>(entity->v.ltime) + host_frame_time) {
        move_time = think_time - entity->v.ltime;
        if (move_time < 0) {
            move_time = 0;
        }
    } else {
        move_time = static_cast<float>(host_frame_time);
    }

    if (static_cast<bool>(move_time)) {
        server_move_push(entity, move_time); // advances ent->v.ltime if not blocked
    }

    if (think_time > local_time_old && think_time <= entity->v.ltime) {
        vector_3_t origin_old;
        vector_copy(entity->v.origin, origin_old);
        entity->v.nextthink = 0;
        progs_global_struct->time = static_cast<float>(server.time);
        progs_global_struct->self = edict_to_progs(entity);
        progs_global_struct->other = edict_to_progs(server.edicts);
        progs_program_execute(entity->v.think);
        if (entity->free) {
            return;
        }
        vector_3_t move;
        vector_subtract(entity->v.origin, origin_old, move);

        float length = vector_length(move);
        if (static_cast<double>(length) > 1.0 / 64) {
            //	console_printf ("**** snap: %f\n", vector_length (l));
            vector_copy(origin_old, entity->v.origin);
            // a blocked push leaves the entity where it was; nothing more to do.
            (void)server_push(entity, move);
        }
    }
}

/*
=============
server_physics_none

Non moving objects can only think
=============
*/
static void server_physics_none(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(float_is_exactly(entity->v.movetype, MOVE_TYPE_NONE));
    // regular thinking
    // whether the entity was freed is not needed after its think.
    (void)server_think_run(entity);
}

/*
=============
server_physics_noclip

A moving object that doesn't obey physics
=============
*/
static void server_physics_noclip(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(float_is_exactly(entity->v.movetype, MOVE_TYPE_NOCLIP));
    assert_true(double_is_finite(host_frame_time));
    // regular thinking
    if (!server_think_run(entity)) {
        return;
    }

    vector_multiply_add(
        entity->v.angles, static_cast<float>(host_frame_time), entity->v.avelocity, entity->v.angles
    );
    vector_multiply_add(
        entity->v.origin, static_cast<float>(host_frame_time), entity->v.velocity, entity->v.origin
    );

    server_link_edict(entity, false);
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
static void server_water_transition_check(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(server.world_model != nullptr);

    int32_t cont = server_point_contents(entity->v.origin);
    assert_true(cont >= CONTENTS_SKY && cont <= CONTENTS_EMPTY);
    if (!static_cast<bool>(entity->v.watertype)) { // just spawned here
        entity->v.watertype = static_cast<float>(cont);
        entity->v.waterlevel = 1;
        return;
    }

    if (cont <= CONTENTS_WATER) {
        if (float_is_exactly(entity->v.watertype, CONTENTS_EMPTY)) { // just crossed into water
            server_sound_start(entity, 0, "misc/h2ohit1.wav", 255, 1);
        }
        entity->v.watertype = static_cast<float>(cont);
        entity->v.waterlevel = 1;
    } else {
        if (!float_is_exactly(entity->v.watertype, CONTENTS_EMPTY)) { // just crossed into water
            server_sound_start(entity, 0, "misc/h2ohit1.wav", 255, 1);
        }
        entity->v.watertype = CONTENTS_EMPTY;
        entity->v.waterlevel = static_cast<float>(cont);
    }
}

/*
=============
server_physics_toss

Toss, bounce, and fly movement.  When onground, do nothing.
=============
*/
static void server_toss_impact_handle(edict_t *entity, trace_t *trace) {
    assert_true(edict_is_valid(entity));
    assert_true(trace != nullptr);
    float back_off;
    if (float_is_exactly(entity->v.movetype, MOVE_TYPE_BOUNCE)) {
        back_off = 1.5;
    } else {
        back_off = 1;
    }

    // the blocked flags are not needed, only the clipped velocity.
    (void)clip_velocity(entity->v.velocity, trace->plane.normal, entity->v.velocity, back_off);

    // stop if on ground
    if (static_cast<double>(trace->plane.normal[2]) > 0.7) {
        if (entity->v.velocity[2] < 60 || !float_is_exactly(entity->v.movetype, MOVE_TYPE_BOUNCE)) {
            entity->v.flags =
                static_cast<float>(static_cast<int32_t>(entity->v.flags) | ENTITY_FLAG_ON_GROUND);
            assert_true(edict_is_valid(trace->entity));
            entity->v.groundentity = edict_to_progs(trace->entity);
            vector_copy(vector_3_origin, entity->v.velocity);
            vector_copy(vector_3_origin, entity->v.avelocity);
        }
    }
}

void server_physics_toss(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(double_is_finite(host_frame_time) && host_frame_time >= 0.0);
    assert_true(
        float_is_exactly(entity->v.movetype, MOVE_TYPE_TOSS) ||
        float_is_exactly(entity->v.movetype, MOVE_TYPE_BOUNCE) ||
        float_is_exactly(entity->v.movetype, MOVE_TYPE_FLY) ||
        float_is_exactly(entity->v.movetype, MOVE_TYPE_FLY_MISSILE)
    );

    // regular thinking
    if (!server_think_run(entity)) {
        return;
    }

    if (entity->v.velocity[2] > 0) {
        entity->v.flags =
            static_cast<float>(static_cast<int32_t>(entity->v.flags) & ~ENTITY_FLAG_ON_GROUND);
    }

    // if onground, return without moving
    if ((static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_ON_GROUND)) {
        return;
    }

    server_velocity_check(entity);

    // add gravity
    if (!float_is_exactly(entity->v.movetype, MOVE_TYPE_FLY) &&
        !float_is_exactly(entity->v.movetype, MOVE_TYPE_FLY_MISSILE)) {
        server_gravity_add(entity, 1.0);
    }

    // move angles
    vector_multiply_add(
        entity->v.angles, static_cast<float>(host_frame_time), entity->v.avelocity, entity->v.angles
    );

    // move origin
    vector_3_t move;
    vector_scale(entity->v.velocity, static_cast<vector_component_t>(host_frame_time), move);
    trace_t trace = server_entity_push(entity, move);
    if (float_is_exactly(trace.fraction, 1)) {
        return;
    }
    if (entity->free) {
        return;
    }

    server_toss_impact_handle(entity, &trace);

    // check for in water
    server_water_transition_check(entity);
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
FIXME: is this true?
=============
*/
static void server_physics_step(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(float_is_exactly(entity->v.movetype, MOVE_TYPE_STEP));
    assert_true(double_is_finite(host_frame_time));
    bool hit_sound;

    // frefall if not onground
    if (!(static_cast<int32_t>(entity->v.flags) &
          (ENTITY_FLAG_ON_GROUND | ENTITY_FLAG_FLY | ENTITY_FLAG_SWIM))) {
        hit_sound = static_cast<double>(entity->v.velocity[2]) <
                    static_cast<double>(move_variables.gravity) * -0.1;

        server_gravity_add(entity, 1.0);
        server_velocity_check(entity);
        // the blocked flags are not needed here.
        (void)server_fly_move(entity, static_cast<float>(host_frame_time), NULL);
        server_link_edict(entity, true);

        if (static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_ON_GROUND) // just hit ground
        {
            if (hit_sound) {
                server_sound_start(entity, 0, "demon/dland2.wav", 255, 1);
            }
        }
    }

    // regular thinking
    // whether the entity was freed is not needed after its think.
    (void)server_think_run(entity);

    server_water_transition_check(entity);
}

//============================================================================

void server_progs_start_frame(void) {
    assert_true(progs_global_struct != nullptr);
    assert_true(server.edicts != nullptr);
    // let the progs know that a new frame has started
    progs_global_struct->self = edict_to_progs(server.edicts);
    progs_global_struct->other = edict_to_progs(server.edicts);
    progs_global_struct->time = static_cast<float>(server.time);
    progs_program_execute(progs_global_struct->StartFrame);
}

/*
================
server_entity_run

================
*/
static void server_entity_run(edict_t *entity) {
    assert_true(edict_is_valid(entity));
    assert_true(double_is_finite(real_time));
    if (float_is_exactly(entity->v.lastruntime, static_cast<float>(real_time))) {
        return;
    }
    entity->v.lastruntime = static_cast<float>(real_time);

    switch (static_cast<int32_t>(entity->v.movetype)) {
        case MOVE_TYPE_PUSH:
            server_physics_pusher(entity);
            break;
        case MOVE_TYPE_NONE:
            server_physics_none(entity);
            break;
        case MOVE_TYPE_NOCLIP:
            server_physics_noclip(entity);
            break;
        case MOVE_TYPE_STEP:
            server_physics_step(entity);
            break;
        case MOVE_TYPE_TOSS:
        case MOVE_TYPE_BOUNCE:
        case MOVE_TYPE_FLY:
        case MOVE_TYPE_FLY_MISSILE:
            server_physics_toss(entity);
            break;
        default:
            server_error("SV_Physics: bad movetype %i", static_cast<int32_t>(entity->v.movetype));
    }
}

/*
================
server_new_missile_run

================
*/
void server_new_missile_run(void) {
    assert_true(progs_global_struct != nullptr);
    assert_true(server.edicts != nullptr);

    if (!progs_global_struct->newmis) {
        return;
    }
    edict_t *entity = progs_to_edict(progs_global_struct->newmis);
    assert_true(edict_is_valid(entity));
    host_frame_time = 0.05;
    progs_global_struct->newmis = 0;

    server_entity_run(entity);
}

/*
================
server_physics

================
*/
void server_physics(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count >= 1 && server.edicts_count <= EDICTS_MAX);
    assert_true(progs_global_struct != nullptr);
    static double time_old;

    // don't bother running a frame if system_tic_rate seconds haven't passed
    host_frame_time = real_time - time_old;
    if (host_frame_time < static_cast<double>(server_tic_min.value)) {
        return;
    }
    if (host_frame_time > static_cast<double>(server_tic_max.value)) {
        host_frame_time = static_cast<double>(server_tic_max.value);
    }
    time_old = real_time;

    progs_global_struct->frametime = static_cast<float>(host_frame_time);

    server_progs_start_frame();

    edict_t *entity;
    //
    // treat each object in turn
    // even the world gets a chance to think
    //
    entity = server.edicts;
    int32_t i;
    for (i = 0; i < loop_bound_check(server.edicts_count, EDICTS_MAX);
         i++, entity = edict_next(entity)) {
        if (entity->free) {
            continue;
        }

        if (static_cast<bool>(progs_global_struct->force_retouch)) {
            server_link_edict(entity, true); // force retouch even for stationary
        }

        if (i > 0 && i <= CLIENTS_MAX) {
            continue; // clients are run directly from packets
        }

        server_entity_run(entity);
        server_new_missile_run();
    }

    if (static_cast<bool>(progs_global_struct->force_retouch)) {
        progs_global_struct->force_retouch--;
    }
}

void server_move_variables_set(void) {
    assert_true(server_gravity.string != nullptr && server_stop_speed.string != nullptr);
    assert_true(server_friction.string != nullptr && server_water_friction.string != nullptr);
    move_variables.gravity = server_gravity.value;
    move_variables.stop_speed = server_stop_speed.value;
    move_variables.speed_max = server_speed_max.value;
    move_variables.spectator_speed_max = server_spectator_speed_max.value;
    move_variables.accelerate = server_accelerate.value;
    move_variables.air_accelerate = server_air_accelerate.value;
    move_variables.water_accelerate = server_water_accelerate.value;
    move_variables.friction = server_friction.value;
    move_variables.water_friction = server_water_friction.value;
    move_variables.entity_gravity = 1.0;
}
