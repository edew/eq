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

static hull_t box_hull;
static clip_node_disk_t box_clip_nodes[6];
static plane_memory_t box_planes[6];

/*
===================
player_move_box_hull_initialize

Set up the planes and clipnodes so that the six floats of a bounding box
can just be stored out and get a proper hull_t structure.
===================
*/
void player_move_box_hull_initialize(void) {
    assert_true(box_hull.clip_node_last == 0 || box_hull.clip_node_last == 5);
    int32_t i;
    int32_t side;

    box_hull.clip_nodes = box_clip_nodes;
    box_hull.planes = box_planes;
    box_hull.clip_node_first = 0;
    box_hull.clip_node_last = 5;

    for (i = 0; i < 6; i++) {
        box_clip_nodes[i].plane_number = i;

        side = i & 1;

        box_clip_nodes[i].children[side] = CONTENTS_EMPTY;
        if (i != 5) {
            box_clip_nodes[i].children[side ^ 1] = static_cast<int16_t>(i + 1);
        } else {
            box_clip_nodes[i].children[side ^ 1] = CONTENTS_SOLID;
        }

        box_planes[i].type = static_cast<uint8_t>(i >> 1);
        box_planes[i].normal[i >> 1] = 1;
    }
}

/*
===================
player_move_hull_for_box

To keep everything totally uniform, bounding boxes are turned into small
BSP trees instead of being compared directly.
===================
*/
[[nodiscard]] static hull_t *
player_move_hull_for_box(const vector_3_t minimums, const vector_3_t maximums) {
    assert_true(minimums != nullptr && maximums != nullptr);
    box_planes[0].distance = maximums[0];
    box_planes[1].distance = minimums[0];
    box_planes[2].distance = maximums[1];
    box_planes[3].distance = minimums[1];
    box_planes[4].distance = maximums[2];
    box_planes[5].distance = minimums[2];

    return &box_hull;
}

/*
==================
player_move_hull_point_contents

==================
*/
int32_t player_move_hull_point_contents(hull_t *hull, int32_t number, vector_3_t vector) {
    assert_true(hull != nullptr && vector != nullptr);
    assert_true(hull->clip_nodes != nullptr && hull->planes != nullptr);
    assert_true(number <= hull->clip_node_last);
    float delta;
    clip_node_disk_t *node;
    plane_memory_t *plane;

    for (int32_t iteration = 0; loop_iteration_check(number >= 0, iteration, MAP_CLIP_NODES_MAX);
         iteration++) {
        if (number < hull->clip_node_first || number > hull->clip_node_last) {
            system_error("PM_HullPointContents: bad node number");
        }

        node = hull->clip_nodes + number;
        plane = hull->planes + node->plane_number;

        if (plane->type < 3) {
            delta = vector[plane->type] - plane->distance;
        } else {
            delta = vector_dot(plane->normal, vector) - plane->distance;
        }
        if (delta < 0) {
            number = node->children[1];
        } else {
            number = node->children[0];
        }
    }

    assert_true(number >= CONTENTS_SKY);
    return number;
}

/*
==================
player_move_point_contents

==================
*/
int32_t player_move_point_contents(vector_3_t vector) {
    assert_true(vector != nullptr);
    assert_true(player_move_state.physics_entities[0].model != nullptr);
    float delta;
    clip_node_disk_t *node;
    plane_memory_t *plane;
    hull_t *hull;
    int32_t number;

    hull = player_move_model_hull(player_move_state.physics_entities[0].model, 0);

    number = hull->clip_node_first;

    for (int32_t iteration = 0; loop_iteration_check(number >= 0, iteration, MAP_CLIP_NODES_MAX);
         iteration++) {
        if (number < hull->clip_node_first || number > hull->clip_node_last) {
            system_error("PM_HullPointContents: bad node number");
        }

        node = hull->clip_nodes + number;
        plane = hull->planes + node->plane_number;

        if (plane->type < 3) {
            delta = vector[plane->type] - plane->distance;
        } else {
            delta = vector_dot(plane->normal, vector) - plane->distance;
        }
        if (delta < 0) {
            number = node->children[1];
        } else {
            number = node->children[0];
        }
    }

    assert_true(number >= CONTENTS_SKY);
    return number;
}

/*
===============================================================================

LINE TESTING IN HULLS

===============================================================================
*/

// 1/32 epsilon to keep floating point happy
constexpr double DISTANCE_EPSILON = (0.03125);
// at most 10 back offs in 0.1 steps, as the fraction starts within [0, 1]
constexpr int32_t BACK_OFF_STEPS_MAX = 11;

/*
==================
player_move_recursive_hull_check

==================
*/
// A pending clip node: the near half of the segment is being traced and the
// far half (or the impact) is resolved when it comes back.
struct player_move_hull_check_frame_t {
    clip_node_disk_t *node;
    float point_1_fraction, point_2_fraction, middle_fraction, fraction;
    vector_3_t point_1, point_2, mid;
    int32_t side;
};

// A hull is a tree, so the open frames are the clip nodes on one root-to-leaf
// path: at most MAP_CLIP_NODES_MAX.  Each node is visited at most once per
// trace, leaves included, so a trace takes at most 2 * MAP_CLIP_NODES_MAX + 1
// steps.
enum {
    PLAYER_MOVE_HULL_CHECK_DEPTH_MAX = MAP_CLIP_NODES_MAX,
    PLAYER_MOVE_HULL_CHECK_STEPS_MAX = 2 * MAP_CLIP_NODES_MAX + 1
};

static player_move_hull_check_frame_t
    player_move_hull_check_stack[PLAYER_MOVE_HULL_CHECK_DEPTH_MAX];

// The far side of the node is solid: this is the impact point.  Always ends
// the trace.
static void player_move_hull_check_impact(
    hull_t *hull, player_move_hull_check_frame_t *frame, player_move_trace_t *trace
) {
    assert_true(hull != nullptr && frame != nullptr && trace != nullptr);
    assert_true(frame->node != nullptr);
    assert_true(frame->side == 0 || frame->side == 1);
    plane_memory_t *plane = hull->planes + frame->node->plane_number;

    if (trace->all_solid) {
        return; // never got out of the solid area
    }

    if (!frame->side) {
        vector_copy(plane->normal, trace->plane.normal);
        trace->plane.distance = plane->distance;
    } else {
        vector_subtract(vector_3_origin, plane->normal, trace->plane.normal);
        trace->plane.distance = -plane->distance;
    }

    // shouldn't really happen, but does occasionally: back off in 0.1 steps,
    // at most 10 of them as frac starts within [0, 1]
    for (int32_t back_off = 0; loop_iteration_check(
             player_move_hull_point_contents(hull, hull->clip_node_first, frame->mid) ==
                 CONTENTS_SOLID,
             back_off,
             BACK_OFF_STEPS_MAX
         );
         back_off++) {
        frame->fraction = static_cast<float>(static_cast<double>(frame->fraction) - (0.1));
        if (frame->fraction < 0) {
            trace->fraction = frame->middle_fraction;
            vector_copy(frame->mid, trace->end_position);
            console_debug_printf("backup past 0\n");
            return;
        }
        frame->middle_fraction =
            frame->point_1_fraction +
            (frame->point_2_fraction - frame->point_1_fraction) * frame->fraction;
        for (int32_t i = 0; i < 3; i++) {
            frame->mid[i] =
                frame->point_1[i] + frame->fraction * (frame->point_2[i] - frame->point_1[i]);
        }
    }

    trace->fraction = frame->middle_fraction;
    vector_copy(frame->mid, trace->end_position);
}

// Fills in the split of the segment p1f..p2f by the plane at distances t1, t2
static void player_move_hull_check_split(
    player_move_hull_check_frame_t *frame,
    float time_first,
    float time_second,
    float point_1_fraction,
    float point_2_fraction,
    const vector_3_t point_1,
    const vector_3_t point_2
) {
    assert_true(frame != nullptr && point_1 != nullptr && point_2 != nullptr);
    assert_true((time_first < 0) != (time_second < 0));
    float fraction;

    // put the crosspoint DISTANCE_EPSILON pixels on the near side
    if (time_first < 0) {
        fraction = static_cast<float>(
            (static_cast<double>(time_first) + DISTANCE_EPSILON) /
            (static_cast<double>(time_first - time_second))
        );
    } else {
        fraction = static_cast<float>(
            (static_cast<double>(time_first) - DISTANCE_EPSILON) /
            (static_cast<double>(time_first - time_second))
        );
    }
    if (fraction < 0) {
        fraction = 0;
    }
    if (fraction > 1) {
        fraction = 1;
    }

    frame->fraction = fraction;
    frame->point_1_fraction = point_1_fraction;
    frame->point_2_fraction = point_2_fraction;
    frame->middle_fraction = point_1_fraction + (point_2_fraction - point_1_fraction) * fraction;
    for (int32_t i = 0; i < 3; i++) {
        frame->point_1[i] = point_1[i];
        frame->point_2[i] = point_2[i];
        frame->mid[i] = point_1[i] + fraction * (point_2[i] - point_1[i]);
    }
    frame->side = (time_first < 0) ? 1 : 0;
}

// Records what a leaf of the clip tree contains in the trace.
static void player_move_hull_check_contents_record(int32_t contents, player_move_trace_t *trace) {
    assert_true(trace != nullptr);
    assert_true(contents < 0);
    // check for empty
    if (contents != CONTENTS_SOLID) {
        trace->all_solid = false;
        if (contents == CONTENTS_EMPTY) {
            trace->in_open = true;
        } else {
            trace->in_water = true;
        }
    } else {
        trace->start_solid = true;
    }
}

// Where the hull walk currently is: the clip node and the segment part still to test.
struct player_move_hull_walk_t {
    int32_t number;
    float point_1_fraction;
    float point_2_fraction;
    vector_3_t point_1;
    vector_3_t point_2;
};

// The near half of a split is done: either the far half starts solid and the segment hits the
// node (returns true), or the walk continues in the far half.
[[nodiscard]] static bool player_move_hull_check_far_half_enter(
    hull_t *hull,
    player_move_hull_check_frame_t *frame,
    player_move_trace_t *trace,
    player_move_hull_walk_t *walk
) {
    assert_true(hull != nullptr && frame != nullptr && trace != nullptr);
    assert_true(walk != nullptr);
    int32_t far_number = frame->node->children[frame->side ^ 1];
    if (player_move_hull_point_contents(hull, far_number, frame->mid) == CONTENTS_SOLID) {
        player_move_hull_check_impact(hull, frame, trace);
        return true;
    }
    walk->number = far_number;
    walk->point_1_fraction = frame->middle_fraction;
    walk->point_2_fraction = frame->point_2_fraction;
    vector_copy(frame->mid, walk->point_1);
    vector_copy(frame->point_2, walk->point_2);
    return false;
}

// The segment crosses the node's plane: push the far half and move up to the node.
static void player_move_hull_check_split_push(
    player_move_hull_walk_t *walk,
    clip_node_disk_t *node,
    float time_first,
    float time_second,
    int32_t *depth
) {
    assert_true(walk != nullptr && node != nullptr);
    assert_true(depth != nullptr && *depth >= 0);
    if (*depth >= PLAYER_MOVE_HULL_CHECK_DEPTH_MAX) {
        system_error("PM_RecursiveHullCheck: node stack overflow");
    }
    player_move_hull_check_frame_t *frame = &player_move_hull_check_stack[(*depth)++];
    player_move_hull_check_split(
        frame,
        time_first,
        time_second,
        walk->point_1_fraction,
        walk->point_2_fraction,
        walk->point_1,
        walk->point_2
    );
    frame->node = node;

    // move up to the node
    walk->number = node->children[frame->side];
    walk->point_2_fraction = frame->middle_fraction;
    vector_copy(frame->mid, walk->point_2);
}

// Signed distances of both segment end points from the plane.
static void player_move_plane_distances(
    const plane_memory_t *plane,
    const vector_3_t point_1,
    const vector_3_t point_2,
    float *time_first,
    float *time_second
) {
    assert_true(plane != nullptr);
    assert_true(time_first != nullptr && time_second != nullptr);
    if (plane->type < 3) {
        *time_first = point_1[plane->type] - plane->distance;
        *time_second = point_2[plane->type] - plane->distance;
    } else {
        *time_first = vector_dot(plane->normal, point_1) - plane->distance;
        *time_second = vector_dot(plane->normal, point_2) - plane->distance;
    }
}

// Traces the segment p1..p2 through the hull.  An explicit stack of pending
// clip nodes replaces recursion; the visit order is the same as the
// recursive formulation: near half first, then the far half or the impact.
// Returns false once the segment hit something solid.
[[nodiscard]] static bool player_move_recursive_hull_check(
    hull_t *hull,
    int32_t number,
    float point_1_fraction,
    float point_2_fraction,
    vector_3_t point_1_input,
    vector_3_t point_2_input,
    player_move_trace_t *trace
) {
    assert_true(hull != nullptr && trace != nullptr);
    assert_true(point_1_input != nullptr && point_2_input != nullptr);
    assert_true(number < 0 || (number >= hull->clip_node_first && number <= hull->clip_node_last));
    assert_true(point_1_fraction >= 0.0F && point_2_fraction <= 1.0F);
    player_move_hull_walk_t walk;
    walk.number = number;
    walk.point_1_fraction = point_1_fraction;
    walk.point_2_fraction = point_2_fraction;
    int32_t depth = 0;

    vector_copy(point_1_input, walk.point_1);
    vector_copy(point_2_input, walk.point_2);

    for (int32_t step = 0; step < PLAYER_MOVE_HULL_CHECK_STEPS_MAX; step++) {
        if (walk.number < 0) {
            player_move_hull_check_contents_record(walk.number, trace);
            if (depth == 0) {
                return true; // empty
            }
            // the near half is done: go past the node, or hit it
            player_move_hull_check_frame_t *frame = &player_move_hull_check_stack[--depth];
            if (player_move_hull_check_far_half_enter(hull, frame, trace, &walk)) {
                return false;
            }
            continue;
        }

        if (walk.number < hull->clip_node_first || walk.number > hull->clip_node_last) {
            system_error("PM_RecursiveHullCheck: bad node number");
        }

        // find the point distances
        clip_node_disk_t *node = hull->clip_nodes + walk.number;
        float time_first;
        float time_second;
        player_move_plane_distances(
            hull->planes + node->plane_number, walk.point_1, walk.point_2, &time_first, &time_second
        );

        if (time_first >= 0 && time_second >= 0) {
            walk.number = node->children[0];
        } else if (time_first < 0 && time_second < 0) {
            walk.number = node->children[1];
        } else {
            player_move_hull_check_split_push(&walk, node, time_first, time_second, &depth);
        }
    }
    system_error("PM_RecursiveHullCheck: step limit exceeded");
}

// The clipping hull of one physics entity: its model, or a box around its bounds.
[[nodiscard]] static hull_t *player_move_entity_hull(physics_entity_t *physics_entity) {
    assert_true(physics_entity != nullptr);
    assert_true(player_move_state.physics_entity_count > 0);
    if (physics_entity->model) {
        return player_move_model_hull(physics_entity->model, 1);
    }
    vector_3_t minimums;
    vector_3_t maximums;
    vector_subtract(physics_entity->minimums, player_maximums, minimums);
    vector_subtract(physics_entity->maximums, player_minimums, maximums);
    return player_move_hull_for_box(minimums, maximums);
}

/*
================
player_move_player_position_test

Returns false if the given player position is not valid (in solid)
================
*/
bool player_move_player_position_test(vector_3_t position) {
    assert_true(position != nullptr);
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    for (int32_t i = 0;
         i < loop_bound_check(player_move_state.physics_entity_count, PHYSICS_ENTITIES_MAX);
         i++) {
        physics_entity_t *physics_entity = &player_move_state.physics_entities[i];
        // get the clipping hull
        hull_t *hull = player_move_entity_hull(physics_entity);

        vector_3_t test;
        vector_subtract(position, physics_entity->origin, test);

        if (player_move_hull_point_contents(hull, hull->clip_node_first, test) == CONTENTS_SOLID) {
            return false;
        }
    }

    return true;
}

// Traces the segment through one physics entity's hull. The returned trace is in the entity's
// local space; offset receives the entity origin to add back.
[[nodiscard]] static player_move_trace_t player_move_entity_trace(
    physics_entity_t *physics_entity, vector_3_t start, vector_3_t end, vector_3_t offset
) {
    assert_true(physics_entity != nullptr);
    assert_true(start != nullptr && end != nullptr && offset != nullptr);
    // get the clipping hull
    hull_t *hull = player_move_entity_hull(physics_entity);

    // server_hull_for_entity (entity, minimums, maximums, offset);
    vector_copy(physics_entity->origin, offset);

    vector_3_t start_local;
    vector_3_t end_local;
    vector_subtract(start, offset, start_local);
    vector_subtract(end, offset, end_local);

    // fill in a default trace
    player_move_trace_t trace;
    memory_set(&trace, 0, sizeof(player_move_trace_t));
    trace.fraction = 1;
    trace.all_solid = true;
    vector_copy(end, trace.end_position);

    // trace a line through the apropriate clipping hull
    // the trace structure carries the answer.
    (void)player_move_recursive_hull_check(
        hull, hull->clip_node_first, 0, 1, start_local, end_local, &trace
    );

    if (trace.all_solid) {
        trace.start_solid = true;
    }
    if (trace.start_solid) {
        trace.fraction = 0;
    }
    return trace;
}

/*
================
player_move_player
================
*/
player_move_trace_t player_move_player(vector_3_t start, vector_3_t end) {
    assert_true(start != nullptr && end != nullptr);
    assert_true(
        player_move_state.physics_entity_count >= 0 &&
        player_move_state.physics_entity_count <= PHYSICS_ENTITIES_MAX
    );
    player_move_trace_t total;

    // fill in a default trace
    memory_set(&total, 0, sizeof(player_move_trace_t));
    total.fraction = 1;
    total.entity = -1;
    vector_copy(end, total.end_position);

    for (int32_t i = 0;
         i < loop_bound_check(player_move_state.physics_entity_count, PHYSICS_ENTITIES_MAX);
         i++) {
        vector_3_t offset;
        player_move_trace_t trace =
            player_move_entity_trace(&player_move_state.physics_entities[i], start, end, offset);

        // did we clip the move?
        if (trace.fraction < total.fraction) {
            // fix trace up by the offset
            vector_add(trace.end_position, offset, trace.end_position);
            total = trace;
            total.entity = i;
        }
    }

    assert_true(total.fraction <= 1.0F);
    assert_true(total.entity >= -1 && total.entity < player_move_state.physics_entity_count);
    return total;
}
