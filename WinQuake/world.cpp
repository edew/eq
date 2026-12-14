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
// world.cpp -- world query functions

#include "quake_definitions.h"

/*

entities never clip against themselves, or their owner

line of sight checks trace->crosscontent, but bullets don't

*/

typedef struct {
    vector_3_t box_minimums, box_maximums; // enclose the test object along entire move
    float *minimums, *maximums;            // size of the moving object
    vector_3_t minimums_2, maximums_2;     // size when clipping against mosnters
    float *start, *end;
    trace_t trace;
    int32_t type;
    edict_t *pass_edict;
} move_clip_t;

[[nodiscard]] static int32_t
server_hull_point_contents(hull_t *hull, int32_t number, vector_3_t point);

/*
===============================================================================

HULL BOXES

===============================================================================
*/

static hull_t box_hull;
static clip_node_disk_t box_clip_nodes[6];
static plane_memory_t box_planes[6];

/*
===================
server_box_hull_initialize

Set up the planes and clipnodes so that the six floats of a bounding box
can just be stored out and get a proper hull_t structure.
===================
*/
static void server_box_hull_initialize(void) {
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
    // the six planes chain through the clip nodes, one per face
    assert_true(box_clip_nodes[4].children[1] == 5);
    assert_true(box_planes[3].type == 1);
}

/*
===================
server_hull_for_box

To keep everything totally uniform, bounding boxes are turned into small
BSP trees instead of being compared directly.
===================
*/
[[nodiscard]] static hull_t *
server_hull_for_box(const vector_3_t minimums, const vector_3_t maximums) {
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);

    box_planes[0].distance = maximums[0];
    box_planes[1].distance = minimums[0];
    box_planes[2].distance = maximums[1];
    box_planes[3].distance = minimums[1];
    box_planes[4].distance = maximums[2];
    box_planes[5].distance = minimums[2];

    return &box_hull;
}

/*
================
server_hull_for_entity

Returns a hull that can be used for testing or clipping an object of mins/maxs
size.
Offset is filled in to contain the adjustment that must be added to the
testing object's origin to get a point to use with the returned hull.
================
*/
[[nodiscard]] static hull_t *server_hull_for_entity(
    edict_t *edict, vector_3_t minimums, vector_3_t maximums, vector_3_t offset
) {
    assert_true(edict != nullptr);
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);
    assert_true(offset != nullptr);

    model_t *model;
    vector_3_t size;
    vector_3_t hull_minimums;
    vector_3_t hull_maximums;
    hull_t *hull;

    // decide which clipping hull to use, based on the size
    if (float_is_exactly(edict->v.solid, SOLID_BSP)) { // explicit hulls in the BSP model
        if (!float_is_exactly(edict->v.movetype, MOVE_TYPE_PUSH)) {
            system_error("SOLID_BSP without MOVETYPE_PUSH");
        }

        assert_true((static_cast<int32_t>(edict->v.modelindex)) >= 0);
        assert_true((static_cast<int32_t>(edict->v.modelindex)) < array_count(server.models));
        model = server.models[static_cast<int32_t>(edict->v.modelindex)];

        if (!model || model->type != MODEL_TYPE_BRUSH) {
            system_error("MOVETYPE_PUSH with a non bsp model");
        }

        vector_subtract(maximums, minimums, size);
        if (size[0] < 3) {
            hull = &model->hulls[0];
        } else if (size[0] <= 32) {
            hull = &model->hulls[1];
        } else {
            hull = &model->hulls[2];
        }

        // calculate an offset value to center the origin
        vector_subtract(hull->clip_minimums, minimums, offset);
        vector_add(offset, edict->v.origin, offset);
    } else { // create a temp hull from bounding box sizes

        vector_subtract(edict->v.mins, maximums, hull_minimums);
        vector_subtract(edict->v.maxs, minimums, hull_maximums);
        hull = server_hull_for_box(hull_minimums, hull_maximums);

        vector_copy(edict->v.origin, offset);
    }

    return hull;
}

/*
===============================================================================

ENTITY AREA CHECKING

===============================================================================
*/

typedef struct area_node_t {
    int32_t axis; // -1 = leaf node
    float distance;
    struct area_node_t *children[2];
    list_link_t trigger_edicts;
    list_link_t solid_edicts;
} area_node_t;

constexpr int32_t AREA_DEPTH = 4;
constexpr int32_t AREA_NODES = 32;
// a root-to-leaf path plus the sibling left behind at each level
constexpr int32_t AREA_STACK = (AREA_DEPTH + 2);

static area_node_t server_area_nodes[AREA_NODES];
static int32_t server_area_nodes_count;

// A pending area node: the root, then for each node the child 0 subtree
// before the child 1 subtree.
struct area_pending_t {
    area_node_t *parent;
    int32_t slot;
    int32_t depth;
    vector_3_t minimums, maximums;
};

// Pushes a pending node on the stack; returns the new top.
[[nodiscard]] static int32_t area_pending_push(
    area_pending_t *stack,
    int32_t top,
    area_node_t *parent,
    int32_t slot,
    int32_t depth,
    vector_3_t minimums,
    vector_3_t maximums
) {
    assert_true(stack != nullptr);
    assert_true(top >= 0 && top < AREA_STACK);

    stack[top].parent = parent;
    stack[top].slot = slot;
    stack[top].depth = depth;
    vector_copy(minimums, stack[top].minimums);
    vector_copy(maximums, stack[top].maximums);
    return top + 1;
}

// Splits anode along its longer axis and pushes its two children; returns
// the new top.
[[nodiscard]] static int32_t area_node_children_push(
    area_pending_t *stack, int32_t top, area_node_t *anode, const area_pending_t *current
) {
    assert_true(stack != nullptr);
    assert_true(anode != nullptr);

    vector_3_t size;
    vector_3_t minimums_1;
    vector_3_t maximums_1;
    vector_3_t minimums_2;
    vector_3_t maximums_2;

    vector_subtract(current->maximums, current->minimums, size);
    if (size[0] > size[1]) {
        anode->axis = 0;
    } else {
        anode->axis = 1;
    }

    anode->distance = static_cast<float>(
        0.5 * (static_cast<double>(current->maximums[anode->axis] + current->minimums[anode->axis]))
    );
    vector_copy(current->minimums, minimums_1);
    vector_copy(current->minimums, minimums_2);
    vector_copy(current->maximums, maximums_1);
    vector_copy(current->maximums, maximums_2);

    maximums_1[anode->axis] = minimums_2[anode->axis] = anode->distance;

    // child 1 is popped after child 0
    if (top + 2 > AREA_STACK) {
        system_error("SV_CreateAreaNode: area stack overflow");
    }
    top = area_pending_push(stack, top, anode, 1, current->depth + 1, minimums_1, maximums_1);
    return area_pending_push(stack, top, anode, 0, current->depth + 1, minimums_2, maximums_2);
}

/*
===============
server_area_node_create

===============
*/
[[nodiscard]] static area_node_t *
server_area_node_create(int32_t depth, vector_3_t minimums, vector_3_t maximums) {
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);

    // The tree is complete to AREA_DEPTH so a stack holds at most one
    // sibling per level plus the two children.
    area_pending_t stack[AREA_STACK];
    area_node_t *root = nullptr;

    int32_t top = area_pending_push(stack, 0, nullptr, 0, depth, minimums, maximums);

    for (int32_t step = 0; step < AREA_NODES; step++) {
        if (top == 0) {
            return root;
        }
        top--;
        area_pending_t current = stack[top];

        if (server_area_nodes_count >= AREA_NODES) {
            system_error("SV_CreateAreaNode: out of area nodes");
        }
        assert_true(server_area_nodes_count >= 0);
        assert_true(server_area_nodes_count < array_count(server_area_nodes));
        area_node_t *anode = &server_area_nodes[server_area_nodes_count];
        server_area_nodes_count++;
        if (current.parent) {
            current.parent->children[current.slot] = anode;
        } else {
            root = anode;
        }

        link_clear(&anode->trigger_edicts);
        link_clear(&anode->solid_edicts);

        if (current.depth == AREA_DEPTH) {
            anode->axis = -1;
            anode->children[0] = anode->children[1] = nullptr;
            continue;
        }

        top = area_node_children_push(stack, top, anode, &current);
    }
    system_error("SV_CreateAreaNode: too many steps");
}

/*
===============
server_world_clear

===============
*/
void server_world_clear(void) {
    assert_true(server.world_model != nullptr);
    assert_true(server_area_nodes_count >= 0);
    server_box_hull_initialize();

    // the result is the destination pointer
    (void)memset(server_area_nodes, 0, sizeof(server_area_nodes));
    server_area_nodes_count = 0;
    // the root of the area tree is server_area_nodes[0]
    (void)server_area_node_create(0, server.world_model->minimums, server.world_model->maximums);
    assert_true(server_area_nodes_count > 0);
    assert_true(server_area_nodes_count <= array_count(server_area_nodes));
}

/*
===============
server_edict_unlink

===============
*/
void server_edict_unlink(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(edict->area.previous == nullptr || edict->area.next != nullptr);
    if (!edict->area.previous) {
        return; // not linked in anywhere
    }
    link_remove(&edict->area);
    edict->area.previous = edict->area.next = NULL;
}

/*
====================
server_node_links_touch
====================
*/
static void server_node_links_touch(edict_t *edict, area_node_t *node) {
    assert_true(edict != nullptr);
    assert_true(node != nullptr);

    list_link_t *link;
    list_link_t *next;
    edict_t *touch;
    int32_t old_self;
    int32_t old_other;

    // touch linked edicts
    link = node->trigger_edicts.next;
    for (int32_t walked = 0;
         loop_iteration_check(link != &node->trigger_edicts, walked, EDICTS_MAX);
         walked++, link = next) {
        next = link->next;
        touch = edict_from_area(link);
        if (touch == edict) {
            continue;
        }
        if (!touch->v.touch || !float_is_exactly(touch->v.solid, SOLID_TRIGGER)) {
            continue;
        }
        if (edict->v.absmin[0] > touch->v.absmax[0] || edict->v.absmin[1] > touch->v.absmax[1] ||
            edict->v.absmin[2] > touch->v.absmax[2] || edict->v.absmax[0] < touch->v.absmin[0] ||
            edict->v.absmax[1] < touch->v.absmin[1] || edict->v.absmax[2] < touch->v.absmin[2]) {
            continue;
        }
        old_self = progs_global_variables->self;
        old_other = progs_global_variables->other;

        progs_global_variables->self = edict_to_progs(touch);
        progs_global_variables->other = edict_to_progs(edict);
        progs_global_variables->time = static_cast<float>(server.time);
        progs_program_execute(touch->v.touch);
        if (host_error_state.pending) {
            return;
        }

        progs_global_variables->self = old_self;
        progs_global_variables->other = old_other;
    }
}

/*
====================
server_links_touch
====================
*/
static void server_links_touch(edict_t *edict, area_node_t *root) {
    assert_true(edict != nullptr);

    // One entry per level of the root-to-leaf path being walked.  stage 0:
    // the node's own list is still to be touched; stage 1: child 0 is done and
    // the test for child 1 is still to be made.  Touch functions may move the
    // entity, so each test is made when it is reached, not before.  The stack
    // is local: a touch function can re-enter server_link_edict.
    struct walk_t {
        area_node_t *node;
        int32_t stage;
    };

    walk_t stack[AREA_STACK];
    int32_t depth = 0;

    stack[depth].node = root;
    stack[depth].stage = 0;
    depth++;

    for (int32_t step = 0; step < 2 * AREA_NODES; step++) {
        if (depth == 0) {
            return;
        }
        assert_true((depth - 1) >= 0);
        assert_true((depth - 1) < array_count(stack));
        walk_t *walk = &stack[depth - 1];
        area_node_t *node = walk->node;

        if (walk->stage == 1) {
            depth--;
            if (edict->v.absmin[node->axis] < node->distance) {
                stack[depth].node = node->children[1];
                stack[depth].stage = 0;
                depth++;
            }
            continue;
        }

        server_node_links_touch(edict, node);
        if (host_error_state.pending) {
            return; // the whole walk ends, as the recursive one did
        }

        if (node->axis == -1) {
            depth--;
            continue;
        }
        walk->stage = 1;
        if (edict->v.absmax[node->axis] > node->distance) {
            if (depth >= AREA_STACK) {
                system_error("SV_TouchLinks: area stack overflow");
            }
            stack[depth].node = node->children[0];
            stack[depth].stage = 0;
            depth++;
        }
    }
    system_error("SV_TouchLinks: too many steps");
}

/*
===============
server_touched_leafs_find

===============
*/
static void server_touched_leafs_find(edict_t *edict, node_memory_t *root) {
    assert_true(root != nullptr);
    assert_true(edict->leafs_count >= 0);
    assert_true(edict != nullptr);

    // Nodes still to visit, in preorder.  Each pop pushes at most two
    // children and each level of the tree leaves at most one sibling behind,
    // so the stack never exceeds the tree depth plus one: at most
    // MAP_NODES_MAX, since a node is on the path only once.  Static: it is
    // too big for the C stack and nothing re-enters this function.
    static node_memory_t *stack[MAP_NODES_MAX + 1];
    int32_t depth = 0;

    stack[depth++] = root;
    for (int32_t step = 0; step < 2 * MAP_NODES_MAX + 1; step++) {
        if (depth == 0) {
            return;
        }
        node_memory_t *node = stack[--depth];

        if (node->contents == CONTENTS_SOLID) {
            continue;
        }

        // add an efrag if the node is a leaf

        if (node->contents < 0) {
            if (edict->leafs_count == ENTITY_LEAFS_MAX) {
                continue;
            }

            leaf_memory_t *leaf = reinterpret_cast<leaf_memory_t *>(node);
            int32_t leaf_number = leaf - server.world_model->leafs - 1;

            edict->leaf_numbers[edict->leafs_count] = static_cast<int16_t>(leaf_number);
            edict->leafs_count++;
            continue;
        }

        // NODE_MIXED

        plane_memory_t *split_plane = node->plane;
        int32_t sides = box_plane_side_get(edict->v.absmin, edict->v.absmax, split_plane);

        // recurse down the contacted sides
        if (depth + 2 > MAP_NODES_MAX + 1) {
            system_error("SV_FindTouchedLeafs: node stack overflow");
        }
        if (sides & 2) {
            stack[depth++] = node->children[1];
        }
        if (sides & 1) {
            stack[depth++] = node->children[0];
        }
    }
    system_error("SV_FindTouchedLeafs: step limit exceeded");
}

/*
==================
server_clip_move_to_entity

Handles selection or creation of a clipping hull, and offseting (and
eventually rotation) of the end points
==================
*/
[[nodiscard]] static trace_t server_clip_move_to_entity(
    edict_t *edict, vector_3_t start, vector_3_t minimums, vector_3_t maximums, vector_3_t end
) {
    assert_true(start != nullptr);
    assert_true(end != nullptr);

    trace_t trace;
    vector_3_t offset;
    vector_3_t start_l;
    vector_3_t end_l;
    hull_t *hull;

    // fill in a default trace
    // the result is the destination pointer
    (void)memset(&trace, 0, sizeof(trace_t));
    trace.fraction = 1;
    trace.all_solid = true;
    vector_copy(end, trace.end_position);

    // get the clipping hull
    hull = server_hull_for_entity(edict, minimums, maximums, offset);

    vector_subtract(start, offset, start_l);
    vector_subtract(end, offset, end_l);

    // trace a line through the apropriate clipping hull
    // the caller reads the trace, not the verdict
    (void)server_recursive_hull_check(hull, hull->clip_node_first, 0, 1, start_l, end_l, &trace);

    // fix trace up by the offset
    if (!float_is_exactly(trace.fraction, 1)) {
        vector_add(trace.end_position, offset, trace.end_position);
    }

    // did we clip the move?
    if (trace.fraction < 1 || trace.start_solid) {
        trace.entity = edict;
    }

    return trace;
}

// Sets the absolute box from origin and size, expanded as described below.
static void server_edict_absolute_box_set(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(server.world_model != nullptr);

    {
        vector_add(edict->v.origin, edict->v.mins, edict->v.absmin);
        vector_add(edict->v.origin, edict->v.maxs, edict->v.absmax);
    }

    //
    // to make items easier to pick up and allow them to be grabbed off
    // of shelves, the abs sizes are expanded
    //
    if (static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_ITEM) {
        edict->v.absmin[0] -= 15;
        edict->v.absmin[1] -= 15;
        edict->v.absmax[0] += 15;
        edict->v.absmax[1] += 15;
    } else { // because movement is clipped an epsilon away from an actual edge,
        // we must fully check even when bounding boxes don't quite touch
        edict->v.absmin[0] -= 1;
        edict->v.absmin[1] -= 1;
        edict->v.absmin[2] -= 1;
        edict->v.absmax[0] += 1;
        edict->v.absmax[1] += 1;
        edict->v.absmax[2] += 1;
    }
}

// Returns the first area node that the entity's box crosses.
[[nodiscard]] static area_node_t *server_area_node_find(const edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(server_area_nodes_count > 0);

    // find the first node that the ent's box crosses
    area_node_t *node = server_area_nodes;
    // the area tree is AREA_DEPTH deep
    for (int32_t depth = 0; depth <= AREA_DEPTH; depth++) {
        if (node->axis == -1) {
            break;
        }
        if (edict->v.absmin[node->axis] > node->distance) {
            node = node->children[0];
        } else if (edict->v.absmax[node->axis] < node->distance) {
            node = node->children[1];
        } else {
            break; // crosses the node
        }
    }
    return node;
}

/*
===============
server_link_edict

===============
*/
void server_link_edict(edict_t *edict, bool touch_triggers) {
    assert_true(edict != nullptr);
    assert_true(server.world_model != nullptr);

    if (edict->area.previous) {
        server_edict_unlink(edict); // unlink from old position
    }

    if (edict == server.edicts) {
        return; // don't add the world
    }

    if (edict->free) {
        return;
    }

    server_edict_absolute_box_set(edict);

    // link to PVS leafs
    edict->leafs_count = 0;
    if (static_cast<bool>(edict->v.modelindex)) {
        server_touched_leafs_find(edict, server.world_model->nodes);
    }

    if (float_is_exactly(edict->v.solid, SOLID_NOT)) {
        return;
    }

    area_node_t *node = server_area_node_find(edict);

    // link it in

    if (float_is_exactly(edict->v.solid, SOLID_TRIGGER)) {
        link_before_insert(&edict->area, &node->trigger_edicts);
    } else {
        link_before_insert(&edict->area, &node->solid_edicts);
    }

    // if touch_triggers, touch all entities at this node and decend for more
    if (touch_triggers) {
        server_links_touch(edict, server_area_nodes);
    }
}

/*
===============================================================================

POINT TESTING IN HULLS

===============================================================================
*/

/*
==================
server_hull_point_contents

==================
*/
[[nodiscard]] int32_t server_hull_point_contents(hull_t *hull, int32_t number, vector_3_t point) {
    assert_true(hull != nullptr);
    assert_true(point != nullptr);

    float distance;
    clip_node_disk_t *node;
    plane_memory_t *plane;

    // a path through the hull visits each of its nodes at most once
    const int32_t nodes_max = (hull->clip_node_last - hull->clip_node_first) + 1;
    for (int32_t depth = 0; loop_iteration_check(number >= 0, depth, MAP_CLIP_NODES_MAX + 1);
         depth++) {
        assert_true(depth < nodes_max);
        if (number < hull->clip_node_first || number > hull->clip_node_last) {
            system_error("SV_HullPointContents: bad node number");
        }

        node = hull->clip_nodes + number;
        plane = hull->planes + node->plane_number;

        if (plane->type < 3) {
            distance = point[plane->type] - plane->distance;
        } else {
            distance = vector_dot(plane->normal, point) - plane->distance;
        }
        if (distance < 0) {
            number = node->children[1];
        } else {
            number = node->children[0];
        }
    }

    return number;
}

/*
==================
server_point_contents

==================
*/
[[nodiscard]] int32_t server_point_contents(vector_3_t point) {
    assert_true(point != nullptr);
    assert_true(server.world_model != nullptr);
    int32_t point_contents;

    point_contents = server_hull_point_contents(&server.world_model->hulls[0], 0, point);
    if (point_contents <= CONTENTS_CURRENT_0 && point_contents >= CONTENTS_CURRENT_DOWN) {
        point_contents = CONTENTS_WATER;
    }
    return point_contents;
}

[[nodiscard]] int32_t server_true_point_contents(vector_3_t point) {
    assert_true(point != nullptr);
    assert_true(server.world_model != nullptr);
    return server_hull_point_contents(&server.world_model->hulls[0], 0, point);
}

//===========================================================================

/*
============
server_entity_position_test

This could be a lot more efficient...
============
*/
[[nodiscard]] edict_t *server_entity_position_test(edict_t *edict) {
    assert_true(server.edicts != nullptr);
    assert_true(edict != nullptr);

    trace_t trace;

    trace = server_move(edict->v.origin, edict->v.mins, edict->v.maxs, edict->v.origin, 0, edict);

    if (trace.start_solid) {
        return server.edicts;
    }

    return NULL;
}

/*
===============================================================================

LINE TESTING IN HULLS

===============================================================================
*/

// 1/32 epsilon to keep floating point happy
constexpr double DISTANCE_EPSILON = (0.03125);

/*
==================
server_recursive_hull_check

==================
*/
// A pending clip node: the near half of the segment is being traced and the
// far half (or the impact) is resolved when it comes back.
struct server_hull_check_frame_t {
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
    SERVER_HULL_CHECK_DEPTH_MAX = MAP_CLIP_NODES_MAX,
    SERVER_HULL_CHECK_STEPS_MAX = 2 * MAP_CLIP_NODES_MAX + 1
};

static server_hull_check_frame_t server_hull_check_stack[SERVER_HULL_CHECK_DEPTH_MAX];

// The far side of the node is solid: this is the impact point.  Always ends
// the trace.
static void
server_hull_check_impact(hull_t *hull, server_hull_check_frame_t *frame, trace_t *trace) {
    assert_true(hull != nullptr);
    assert_true(frame != nullptr);
    assert_true(trace != nullptr);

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
    int32_t back_off = 0;
    for (; back_off <= 10 &&
           server_hull_point_contents(hull, hull->clip_node_first, frame->mid) == CONTENTS_SOLID;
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

    if (back_off > 10 &&
        server_hull_point_contents(hull, hull->clip_node_first, frame->mid) == CONTENTS_SOLID) {
        system_error("SV_HullCheckImpact: backoff did not terminate");
    }

    trace->fraction = frame->middle_fraction;
    vector_copy(frame->mid, trace->end_position);
}

// Fills in the split of the segment p1f..p2f by the plane at distances t1, t2
static void server_hull_check_split(
    server_hull_check_frame_t *frame,
    float time_1,
    float time_2,
    float fraction_1,
    float fraction_2,
    const vector_3_t point_1,
    const vector_3_t point_2
) {
    assert_true(frame != nullptr);
    assert_true(point_1 != nullptr);
    assert_true(point_2 != nullptr);

    float fraction;

    // put the crosspoint DISTANCE_EPSILON pixels on the near side
    if (time_1 < 0) {
        fraction = static_cast<float>(
            (static_cast<double>(time_1) + DISTANCE_EPSILON) /
            (static_cast<double>(time_1 - time_2))
        );
    } else {
        fraction = static_cast<float>(
            (static_cast<double>(time_1) - DISTANCE_EPSILON) /
            (static_cast<double>(time_1 - time_2))
        );
    }
    if (fraction < 0) {
        fraction = 0;
    }
    if (fraction > 1) {
        fraction = 1;
    }

    frame->fraction = fraction;
    frame->point_1_fraction = fraction_1;
    frame->point_2_fraction = fraction_2;
    frame->middle_fraction = fraction_1 + (fraction_2 - fraction_1) * fraction;
    for (int32_t i = 0; i < 3; i++) {
        frame->point_1[i] = point_1[i];
        frame->point_2[i] = point_2[i];
        frame->mid[i] = point_1[i] + fraction * (point_2[i] - point_1[i]);
    }
    frame->side = static_cast<int32_t>(time_1 < 0);
}

// Records what kind of leaf a trace ended up in.
static void server_hull_check_leaf_note(int32_t number, trace_t *trace) {
    assert_true(number < 0);
    assert_true(trace != nullptr);

    // check for empty
    if (number != CONTENTS_SOLID) {
        trace->all_solid = false;
        if (number == CONTENTS_EMPTY) {
            trace->in_open = true;
        } else {
            trace->in_water = true;
        }
    } else {
        trace->start_solid = true;
    }
}

// Distance of the point from the plane.
[[nodiscard]] static float server_plane_distance(const plane_memory_t *plane, vector_3_t point) {
    assert_true(plane != nullptr);
    assert_true(point != nullptr);

    assert_true(plane->type < 6);
    if (plane->type < 3) {
        return point[plane->type] - plane->distance;
    }
    return vector_dot(plane->normal, point) - plane->distance;
}

// The segment being walked: the current node (or leaf) and the sub-segment.
struct server_hull_check_state_t {
    int32_t number;
    float fraction_1, fraction_2;
    vector_3_t point_1, point_2;
};

// The near half of the frame is done: moves on to the far half, returning
// false if the far side is solid and so the segment ends at the impact.
[[nodiscard]] static bool server_hull_check_far_enter(
    hull_t *hull, server_hull_check_frame_t *frame, trace_t *trace, server_hull_check_state_t *state
) {
    assert_true(hull != nullptr);
    assert_true(frame != nullptr && frame->node != nullptr);
    assert_true(trace != nullptr);
    assert_true(state != nullptr);

    int32_t far_number = frame->node->children[frame->side ^ 1];
    if (server_hull_point_contents(hull, far_number, frame->mid) == CONTENTS_SOLID) {
        server_hull_check_impact(hull, frame, trace);
        return false;
    }
    state->number = far_number;
    state->fraction_1 = frame->middle_fraction;
    state->fraction_2 = frame->point_2_fraction;
    vector_copy(frame->mid, state->point_1);
    vector_copy(frame->point_2, state->point_2);
    return true;
}

// The segment crosses the node: pushes its far half and moves up to the node.
static void server_hull_check_near_enter(
    server_hull_check_state_t *state,
    clip_node_disk_t *node,
    float time_1,
    float time_2,
    int32_t depth
) {
    assert_true(state != nullptr);
    assert_true(node != nullptr);

    if (depth >= SERVER_HULL_CHECK_DEPTH_MAX) {
        system_error("SV_RecursiveHullCheck: node stack overflow");
    }
    server_hull_check_frame_t *frame = &server_hull_check_stack[depth];
    server_hull_check_split(
        frame, time_1, time_2, state->fraction_1, state->fraction_2, state->point_1, state->point_2
    );
    frame->node = node;

    // move up to the node
    state->number = node->children[frame->side];
    state->fraction_2 = frame->middle_fraction;
    vector_copy(frame->mid, state->point_2);
}

// Traces the segment p1..p2 through the hull.  An explicit stack of pending
// clip nodes replaces recursion; the visit order is the same as the
// recursive formulation: near half first, then the far half or the impact.
// Returns false once the segment hit something solid.
[[nodiscard]] bool server_recursive_hull_check(
    hull_t *hull,
    int32_t number,
    float fraction_1,
    float fraction_2,
    vector_3_t p_1_in,
    vector_3_t p_2_in,
    trace_t *trace
) {
    assert_true(hull != nullptr);
    assert_true(p_1_in != nullptr);
    assert_true(p_2_in != nullptr);
    assert_true(trace != nullptr);

    server_hull_check_state_t state;
    state.number = number;
    state.fraction_1 = fraction_1;
    state.fraction_2 = fraction_2;
    int32_t depth = 0;
    vector_copy(p_1_in, state.point_1);
    vector_copy(p_2_in, state.point_2);

    for (int32_t step = 0; step < SERVER_HULL_CHECK_STEPS_MAX; step++) {
        if (state.number < 0) {
            server_hull_check_leaf_note(state.number, trace);
            if (depth == 0) {
                return true; // empty
            }
            // the near half is done: go past the node, or hit it
            if (!server_hull_check_far_enter(
                    hull, &server_hull_check_stack[--depth], trace, &state
                )) {
                return false;
            }
            continue;
        }

        if (state.number < hull->clip_node_first || state.number > hull->clip_node_last) {
            system_error("SV_RecursiveHullCheck: bad node number");
        }

        clip_node_disk_t *node = hull->clip_nodes + state.number;
        const plane_memory_t *plane = hull->planes + node->plane_number;
        float time_1 = server_plane_distance(plane, state.point_1);
        float time_2 = server_plane_distance(plane, state.point_2);

        if (time_1 >= 0 && time_2 >= 0) {
            state.number = node->children[0];
            continue;
        }
        if (time_1 < 0 && time_2 < 0) {
            state.number = node->children[1];
            continue;
        }

        server_hull_check_near_enter(&state, node, time_1, time_2, depth);
        depth++;
    }
    system_error("SV_RecursiveHullCheck: step limit exceeded");
}

//===========================================================================

// True if the touched entity cannot interact with the move at all.
[[nodiscard]] static bool server_clip_touch_skipped(const move_clip_t *clip, const edict_t *touch) {
    assert_true(clip != nullptr);
    assert_true(touch != nullptr);

    if (float_is_exactly(touch->v.solid, SOLID_NOT)) {
        return true;
    }
    if (touch == clip->pass_edict) {
        return true;
    }
    if (float_is_exactly(touch->v.solid, SOLID_TRIGGER)) {
        system_error("Trigger in clipping list");
    }

    if (clip->type == MOVE_NO_MONSTERS && !float_is_exactly(touch->v.solid, SOLID_BSP)) {
        return true;
    }

    if (clip->box_minimums[0] > touch->v.absmax[0] || clip->box_minimums[1] > touch->v.absmax[1] ||
        clip->box_minimums[2] > touch->v.absmax[2] || clip->box_maximums[0] < touch->v.absmin[0] ||
        clip->box_maximums[1] < touch->v.absmin[1] || clip->box_maximums[2] < touch->v.absmin[2]) {
        return true;
    }

    // points never interact
    return (clip->pass_edict != nullptr) && static_cast<bool>(clip->pass_edict->v.size[0]) &&
           !static_cast<bool>(touch->v.size[0]);
}

// Clips the move against the touched entity and keeps the nearer trace.
static void server_clip_touch_merge(move_clip_t *clip, edict_t *touch) {
    assert_true(clip != nullptr);
    assert_true(touch != nullptr);

    trace_t trace;
    if (static_cast<int32_t>(touch->v.flags) & ENTITY_FLAG_MONSTER) {
        trace = server_clip_move_to_entity(
            touch, clip->start, clip->minimums_2, clip->maximums_2, clip->end
        );
    } else {
        trace = server_clip_move_to_entity(
            touch, clip->start, clip->minimums, clip->maximums, clip->end
        );
    }
    if (trace.all_solid || trace.start_solid || trace.fraction < clip->trace.fraction) {
        trace.entity = touch;
        if (clip->trace.start_solid) {
            clip->trace = trace;
            clip->trace.start_solid = true;
        } else {
            clip->trace = trace;
        }
    } else if (trace.start_solid) {
        clip->trace.start_solid = true;
    }
}

/*
====================
server_clip_to_node_links

Clips the move against the solids linked into one area node.  Returns false
once the move is completely blocked.
====================
*/
[[nodiscard]] static bool server_clip_to_node_links(area_node_t *node, move_clip_t *clip) {
    assert_true(node != nullptr);
    assert_true(node >= server_area_nodes);
    assert_true(node < server_area_nodes + server_area_nodes_count);

    list_link_t *next;

    // touch linked edicts
    list_link_t *link = node->solid_edicts.next;
    for (int32_t walked = 0; loop_iteration_check(link != &node->solid_edicts, walked, EDICTS_MAX);
         walked++, link = next) {
        next = link->next;
        edict_t *touch = edict_from_area(link);
        if (server_clip_touch_skipped(clip, touch)) {
            continue;
        }

        // might intersect, so do an exact clip
        if (clip->trace.all_solid) {
            return false;
        }
        if (clip->pass_edict) {
            if (progs_to_edict(touch->v.owner) == clip->pass_edict) {
                continue; // don't clip against own missiles
            }
            if (progs_to_edict(clip->pass_edict->v.owner) == touch) {
                continue; // don't clip against owner
            }
        }

        server_clip_touch_merge(clip, touch);
    }
    return true;
}

/*
====================
server_clip_to_links

Mins and maxs enclose the entire area swept by the move
====================
*/
static void server_clip_to_links(area_node_t *root, move_clip_t *clip) {
    assert_true(clip != nullptr);
    assert_true(root != nullptr);

    // Nodes still to visit, in preorder.  The box never changes during the
    // walk, so the child tests can be made when the children are pushed.  A
    // path of AREA_DEPTH + 1 nodes leaves at most one sibling per level.
    area_node_t *stack[AREA_STACK];
    int32_t depth = 0;

    stack[depth++] = root;
    for (int32_t step = 0; step < AREA_NODES; step++) {
        if (depth == 0) {
            return;
        }
        area_node_t *node = stack[--depth];

        if (!server_clip_to_node_links(node, clip)) {
            continue; // the move is already blocked: skip the children
        }

        // recurse down both sides
        if (node->axis == -1) {
            continue;
        }
        if (depth + 2 > AREA_STACK) {
            system_error("SV_ClipToLinks: area stack overflow");
        }
        if (clip->box_minimums[node->axis] < node->distance) {
            stack[depth++] = node->children[1];
        }
        if (clip->box_maximums[node->axis] > node->distance) {
            stack[depth++] = node->children[0];
        }
    }
    system_error("SV_ClipToLinks: too many steps");
}

/*
==================
server_move_bounds_calculate
==================
*/
static void server_move_bounds_calculate(
    const vector_3_t start,
    const vector_3_t minimums,
    const vector_3_t maximums,
    const vector_3_t end,
    vector_3_t box_minimums,
    vector_3_t box_maximums
) {
    assert_true(start != nullptr);
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);
    assert_true(end != nullptr);
    assert_true(box_minimums != nullptr);
    assert_true(box_maximums != nullptr);

    int32_t i;

    for (i = 0; i < 3; i++) {
        if (end[i] > start[i]) {
            box_minimums[i] = start[i] + minimums[i] - 1;
            box_maximums[i] = end[i] + maximums[i] + 1;
        } else {
            box_minimums[i] = end[i] + minimums[i] - 1;
            box_maximums[i] = start[i] + maximums[i] + 1;
        }
    }
}

/*
==================
server_move
==================
*/
[[nodiscard]] trace_t server_move(
    vector_3_t start,
    vector_3_t minimums,
    vector_3_t maximums,
    vector_3_t end,
    int32_t type,
    edict_t *pass_edict
) {
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);

    move_clip_t clip;
    int32_t i;

    // the result is the destination pointer
    (void)memset(&clip, 0, sizeof(move_clip_t));

    // clip to world
    clip.trace = server_clip_move_to_entity(server.edicts, start, minimums, maximums, end);

    clip.start = start;
    clip.end = end;
    clip.minimums = minimums;
    clip.maximums = maximums;
    clip.type = type;
    clip.pass_edict = pass_edict;

    if (type == MOVE_MISSILE) {
        for (i = 0; i < 3; i++) {
            clip.minimums_2[i] = -15;
            clip.maximums_2[i] = 15;
        }
    } else {
        vector_copy(minimums, clip.minimums_2);
        vector_copy(maximums, clip.maximums_2);
    }

    // create the bounding box of the entire move
    server_move_bounds_calculate(
        start, clip.minimums_2, clip.maximums_2, end, clip.box_minimums, clip.box_maximums
    );

    // clip to entities
    server_clip_to_links(server_area_nodes, &clip);

    return clip.trace;
}
