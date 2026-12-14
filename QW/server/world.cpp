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
// world.c -- world query functions

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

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
server_hull_point_contents(hull_t *hull, int32_t number, vector_3_t vector);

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
    assert_true(box_hull.clip_node_last == 0 || box_hull.clip_node_last == 5);

    box_hull.clip_nodes = box_clip_nodes;
    box_hull.planes = box_planes;
    box_hull.clip_node_first = 0;
    box_hull.clip_node_last = 5;

    for (int32_t i = 0; i < 6; i++) {
        box_clip_nodes[i].plane_number = i;

        int32_t side = i & 1;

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
server_hull_for_box

To keep everything totally uniform, bounding boxes are turned into small
BSP trees instead of being compared directly.
===================
*/
[[nodiscard]] static hull_t *
server_hull_for_box(const vector_3_t minimums, const vector_3_t maximums) {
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
================
server_hull_for_entity

Returns a hull that can be used for testing or clipping an object of mins/maxs
size.
Offset is filled in to contain the adjustment that must be added to the
testing object's origin to get a point to use with the returned hull.
================
*/
[[nodiscard]] static hull_t *server_hull_for_entity(
    edict_t *entity, vector_3_t minimums, vector_3_t maximums, vector_3_t offset
) {
    assert_true(entity != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr && offset != nullptr);
    model_t *model;
    vector_3_t size;
    vector_3_t hull_minimums;
    vector_3_t hull_maximums;
    hull_t *hull;

    // decide which clipping hull to use, based on the size
    if (float_is_exactly(entity->v.solid, SOLID_BSP)) { // explicit hulls in the BSP model
        if (!float_is_exactly(entity->v.movetype, MOVE_TYPE_PUSH)) {
            server_error("SOLID_BSP without MOVETYPE_PUSH");
        }

        assert_true(
            entity->v.modelindex >= 0.0F && entity->v.modelindex < static_cast<float>(MODELS_MAX)
        );
        model = server.models[static_cast<int32_t>(entity->v.modelindex)];

        if (!model || model->type != MODEL_TYPE_BRUSH) {
            server_error("MOVETYPE_PUSH with a non bsp model");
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
        vector_add(offset, entity->v.origin, offset);
    } else { // create a temp hull from bounding box sizes

        vector_subtract(entity->v.mins, maximums, hull_minimums);
        vector_subtract(entity->v.maxs, minimums, hull_maximums);
        hull = server_hull_for_box(hull_minimums, hull_maximums);

        vector_copy(entity->v.origin, offset);
    }

    if (hull == nullptr) { // an explicit test: the static analyzer then knows the path ends
        server_error("server_hull_for_entity: no hull");
    }
    assert_true(hull->clip_nodes != nullptr && hull->planes != nullptr);
    return hull;
}

/*
===============================================================================

ENTITY AREA CHECKING

===============================================================================
*/

area_node_t server_area_nodes[AREA_NODES];
static int32_t server_area_nodes_count;

// Pending nodes, in preorder: the root, then for each node the child 0
// subtree before the child 1 subtree.  The tree is complete to AREA_DEPTH
// so a stack holds at most one sibling per level plus the two children.
struct area_pending_t {
    area_node_t *parent;
    int32_t slot;
    int32_t depth;
    vector_3_t minimums, maximums;
};

// Splits the node along its longer axis and pushes both children. Returns the
// new top of the stack.
[[nodiscard]] static int32_t server_area_node_split(
    area_pending_t (&stack)[AREA_STACK],
    int32_t top,
    area_node_t *anode,
    const area_pending_t *current
) {
    assert_true(anode != nullptr && current != nullptr);
    assert_true(top >= 0 && top <= AREA_STACK);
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
    stack[top].parent = anode;
    stack[top].slot = 1;
    stack[top].depth = current->depth + 1;
    vector_copy(minimums_1, stack[top].minimums);
    vector_copy(maximums_1, stack[top].maximums);
    top++;
    stack[top].parent = anode;
    stack[top].slot = 0;
    stack[top].depth = current->depth + 1;
    vector_copy(minimums_2, stack[top].minimums);
    vector_copy(maximums_2, stack[top].maximums);
    top++;
    return top;
}

/*
===============
server_area_node_create

===============
*/
[[nodiscard]] static area_node_t *
server_area_node_create(int32_t depth, vector_3_t minimums, vector_3_t maximums) {
    assert_true(depth >= 0 && depth <= AREA_DEPTH);
    assert_true(minimums != nullptr && maximums != nullptr);
    assert_true(server_area_nodes_count >= 0 && server_area_nodes_count <= AREA_NODES);

    int32_t top = 0;
    area_node_t *root = NULL;

    area_pending_t stack[AREA_STACK];
    stack[top].parent = NULL;
    stack[top].slot = 0;
    stack[top].depth = depth;
    vector_copy(minimums, stack[top].minimums);
    vector_copy(maximums, stack[top].maximums);
    top++;

    for (int32_t step = 0; step < AREA_NODES; step++) {
        if (top == 0) {
            return root;
        }
        top--;
        area_pending_t current = stack[top];

        if (server_area_nodes_count >= AREA_NODES) {
            system_error("SV_CreateAreaNode: out of area nodes");
        }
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
            anode->children[0] = anode->children[1] = NULL;
            continue;
        }

        top = server_area_node_split(stack, top, anode, &current);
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
    assert_true(server.world_model->nodes != nullptr);
    server_box_hull_initialize();

    memory_set(server_area_nodes, 0, sizeof(server_area_nodes));
    server_area_nodes_count = 0;
    // the root node is index 0 of server_area_nodes.
    (void)server_area_node_create(0, server.world_model->minimums, server.world_model->maximums);
}

/*
===============
server_edict_unlink

===============
*/
void server_edict_unlink(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true((entity->area.previous == nullptr) == (entity->area.next == nullptr));
    if (!entity->area.previous) {
        return; // not linked in anywhere
    }
    link_remove(&entity->area);
    entity->area.previous = entity->area.next = NULL;
}

/*
====================
server_node_links_touch
====================
*/
static void server_node_links_touch(edict_t *entity, area_node_t *node) {
    assert_true(entity != nullptr && node != nullptr);
    assert_true(node->trigger_edicts.next != nullptr);
    assert_true(progs_global_struct != nullptr);

    list_link_t *link_entry;
    // touch linked edicts
    link_entry = node->trigger_edicts.next;
    edict_t *touch;
    int32_t other_old;
    int32_t self_old;
    list_link_t *next;
    for (int32_t iteration = 0;
         loop_iteration_check(link_entry != &node->trigger_edicts, iteration, EDICTS_MAX);
         iteration++, link_entry = next) {
        next = link_entry->next;
        touch = edict_from_area(link_entry);
        if (touch == entity) {
            continue;
        }
        if (!touch->v.touch || !float_is_exactly(touch->v.solid, SOLID_TRIGGER)) {
            continue;
        }
        if (entity->v.absmin[0] > touch->v.absmax[0] || entity->v.absmin[1] > touch->v.absmax[1] ||
            entity->v.absmin[2] > touch->v.absmax[2] || entity->v.absmax[0] < touch->v.absmin[0] ||
            entity->v.absmax[1] < touch->v.absmin[1] || entity->v.absmax[2] < touch->v.absmin[2]) {
            continue;
        }

        assert_true(edict_is_valid(touch));
        self_old = progs_global_struct->self;
        other_old = progs_global_struct->other;

        progs_global_struct->self = edict_to_progs(touch);
        progs_global_struct->other = edict_to_progs(entity);
        progs_global_struct->time = static_cast<float>(server.time);
        progs_program_execute(touch->v.touch);

        progs_global_struct->self = self_old;
        progs_global_struct->other = other_old;
    }
}

/*
====================
server_links_touch
====================
*/
static void server_links_touch(edict_t *entity, area_node_t *root) {
    assert_true(entity != nullptr && root != nullptr);
    assert_true(root->axis >= -1 && root->axis <= 1);

    // One entry per level of the root-to-leaf path being walked.  stage 0:
    // the node's own list is still to be touched; stage 1: child 0 is done and
    // the test for child 1 is still to be made.  Touch functions may move the
    // entity, so each test is made when it is reached, not before.  The stack
    // is local: a touch function can re-enter server_link_edict.
    struct walk_t {
        area_node_t *node;
        int32_t stage;
    };

    int32_t depth = 0;

    walk_t stack[AREA_STACK];
    stack[depth].node = root;
    stack[depth].stage = 0;
    depth++;

    for (int32_t step = 0; step < 2 * AREA_NODES; step++) {
        if (depth == 0) {
            return;
        }
        walk_t *walk = &stack[depth - 1];
        area_node_t *node = walk->node;

        if (walk->stage == 1) {
            depth--;
            assert_true(node->axis == 0 || node->axis == 1);
            if (entity->v.absmin[node->axis] < node->distance) {
                stack[depth].node = node->children[1];
                stack[depth].stage = 0;
                depth++;
            }
            continue;
        }

        server_node_links_touch(entity, node);

        if (node->axis == -1) {
            depth--;
            continue;
        }
        assert_true(node->axis == 0 || node->axis == 1);
        assert_true(depth > 0 && depth <= AREA_STACK);
        walk->stage = 1;
        if (entity->v.absmax[node->axis] > node->distance) {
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
static void server_touched_leafs_find(edict_t *entity, node_memory_t *root) {
    assert_true(entity != nullptr && root != nullptr);
    assert_true(server.world_model != nullptr && server.world_model->leafs != nullptr);
    assert_true(entity->leafs_count >= 0 && entity->leafs_count <= ENTITY_LEAFS_MAX);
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
            if (entity->leafs_count == ENTITY_LEAFS_MAX) {
                continue;
            }

            leaf_memory_t *leaf = reinterpret_cast<leaf_memory_t *>(node);
            int32_t leaf_number = leaf - server.world_model->leafs - 1;

            assert_true(entity->leafs_count >= 0 && entity->leafs_count < ENTITY_LEAFS_MAX);
            assert_true(leaf_number >= 0 && leaf_number < server.world_model->leafs_count);
            entity->leaf_numbers[entity->leafs_count] = static_cast<int16_t>(leaf_number);
            entity->leafs_count++;
            continue;
        }

        // NODE_MIXED

        plane_memory_t *split_plane = node->plane;
        int32_t sides = box_on_plane_side_fast(entity->v.absmin, entity->v.absmax, split_plane);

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
    edict_t *entity, vector_3_t start, vector_3_t minimums, vector_3_t maximums, vector_3_t end
) {
    assert_true(entity != nullptr);
    assert_true(start != nullptr && end != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    trace_t trace;
    vector_3_t offset;
    vector_3_t start_local;
    vector_3_t end_local;
    hull_t *hull;

    // fill in a default trace
    memory_set(&trace, 0, sizeof(trace_t));
    trace.fraction = 1;
    trace.all_solid = true;
    vector_copy(end, trace.end_position);

    // get the clipping hull
    hull = server_hull_for_entity(entity, minimums, maximums, offset);

    vector_subtract(start, offset, start_local);
    vector_subtract(end, offset, end_local);

    // trace a line through the apropriate clipping hull
    // the trace structure carries the answer.
    (void)server_recursive_hull_check(
        hull, hull->clip_node_first, 0, 1, start_local, end_local, &trace
    );

    // fix trace up by the offset
    if (!float_is_exactly(trace.fraction, 1)) {
        vector_add(trace.end_position, offset, trace.end_position);
    }

    // did we clip the move?
    if (trace.fraction < 1 || trace.start_solid) {
        trace.entity = entity;
    }

    assert_true(trace.fraction <= 1.0F);
    assert_true(trace.fraction >= 0.0F || trace.start_solid);
    return trace;
}

static void server_abs_box_set(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(!entity->free);
    // set the abs box
    vector_add(entity->v.origin, entity->v.mins, entity->v.absmin);
    vector_add(entity->v.origin, entity->v.maxs, entity->v.absmax);

    //
    // to make items easier to pick up and allow them to be grabbed off
    // of shelves, the abs sizes are expanded
    //
    if (static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_ITEM) {
        entity->v.absmin[0] -= 15;
        entity->v.absmin[1] -= 15;
        entity->v.absmax[0] += 15;
        entity->v.absmax[1] += 15;
    } else { // because movement is clipped an epsilon away from an actual edge,
        // we must fully check even when bounding boxes don't quite touch
        entity->v.absmin[0] -= 1;
        entity->v.absmin[1] -= 1;
        entity->v.absmin[2] -= 1;
        entity->v.absmax[0] += 1;
        entity->v.absmax[1] += 1;
        entity->v.absmax[2] += 1;
    }
}

[[nodiscard]] static area_node_t *server_area_node_find(const edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(server_area_nodes_count > 0);
    area_node_t *node = server_area_nodes;
    // find the first node that the ent's box crosses
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, AREA_NODES); iteration++) {
        if (node->axis == -1) {
            break;
        }
        if (entity->v.absmin[node->axis] > node->distance) {
            node = node->children[0];
        } else if (entity->v.absmax[node->axis] < node->distance) {
            node = node->children[1];
        } else {
            break; // crosses the node
        }
    }
    assert_true(node != nullptr);
    assert_true(node->axis >= -1 && node->axis <= 1);
    return node;
}

/*
===============
server_link_edict

===============
*/
void server_link_edict(edict_t *entity, bool touch_triggers) {
    assert_true(entity != nullptr);
    assert_true(edict_is_valid(entity));
    assert_true(server.world_model != nullptr);

    if (entity->area.previous) {
        server_edict_unlink(entity); // unlink from old position
    }

    if (entity == server.edicts) {
        return; // don't add the world
    }

    if (entity->free) {
        return;
    }

    server_abs_box_set(entity);

    // link to PVS leafs
    entity->leafs_count = 0;
    if (static_cast<bool>(entity->v.modelindex)) {
        server_touched_leafs_find(entity, server.world_model->nodes);
    }

    if (float_is_exactly(entity->v.solid, SOLID_NOT)) {
        return;
    }

    area_node_t *node = server_area_node_find(entity);
    // link it in

    if (float_is_exactly(entity->v.solid, SOLID_TRIGGER)) {
        link_before_insert(&entity->area, &node->trigger_edicts);
    } else {
        link_before_insert(&entity->area, &node->solid_edicts);
    }

    // if touch_triggers, touch all entities at this node and decend for more
    if (touch_triggers) {
        server_links_touch(entity, server_area_nodes);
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
static int32_t server_hull_point_contents(hull_t *hull, int32_t number, vector_3_t vector) {
    assert_true(hull != nullptr && vector != nullptr);
    assert_true(hull->clip_nodes != nullptr && hull->planes != nullptr);
    assert_true(number <= hull->clip_node_last);

    float delta;
    clip_node_disk_t *node;
    plane_memory_t *plane;
    for (int32_t iteration = 0; loop_iteration_check(number >= 0, iteration, MAP_CLIP_NODES_MAX);
         iteration++) {
        if (number < hull->clip_node_first || number > hull->clip_node_last) {
            server_error("SV_HullPointContents: bad node number");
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
server_point_contents

==================
*/
int32_t server_point_contents(vector_3_t vector) {
    assert_true(vector != nullptr);
    assert_true(server.world_model != nullptr);
    return server_hull_point_contents(&server.world_model->hulls[0], 0, vector);
}

//===========================================================================

/*
============
server_entity_position_test

A small wrapper around server_move that never clips against the
supplied entity.
============
*/
edict_t *server_entity_position_test(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(edict_is_valid(entity));
    trace_t trace;

    trace =
        server_move(entity->v.origin, entity->v.mins, entity->v.maxs, entity->v.origin, 0, entity);

    assert_true(trace.fraction >= 0.0F && trace.fraction <= 1.0F);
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
// at most 10 back offs in 0.1 steps, as the fraction starts within [0, 1]
constexpr int32_t BACK_OFF_STEPS_MAX = 11;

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
             server_hull_point_contents(hull, hull->clip_node_first, frame->mid) == CONTENTS_SOLID,
             back_off,
             BACK_OFF_STEPS_MAX
         );
         back_off++) {
        frame->fraction = static_cast<float>(static_cast<double>(frame->fraction) - (0.1));
        if (frame->fraction < 0) {
            trace->fraction = frame->middle_fraction;
            vector_copy(frame->mid, trace->end_position);
            console_printf("backup past 0\n");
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
static void server_hull_check_split(
    server_hull_check_frame_t *frame,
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

// Records the contents of a leaf the segment ended in.
static void server_hull_check_leaf(trace_t *trace, int32_t number) {
    assert_true(trace != nullptr);
    assert_true(number < 0);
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

// The distances of both points from the plane of the node.
static void server_hull_check_distances(
    const plane_memory_t *plane,
    vector_3_t point_1,
    vector_3_t point_2,
    float *time_first,
    float *time_second
) {
    assert_true(plane != nullptr && point_1 != nullptr && point_2 != nullptr);
    assert_true(time_first != nullptr && time_second != nullptr);
    if (plane->type < 3) {
        *time_first = point_1[plane->type] - plane->distance;
        *time_second = point_2[plane->type] - plane->distance;
    } else {
        *time_first = vector_dot(plane->normal, point_1) - plane->distance;
        *time_second = vector_dot(plane->normal, point_2) - plane->distance;
    }
}

// The segment that is being traced: the node it is in and its end points.
struct hull_check_segment_t {
    int32_t number;
    float point_1_fraction, point_2_fraction;
    vector_3_t point_1, point_2;
};

enum hull_check_leaf_t {
    HULL_CHECK_LEAF_RESUME, // go on with the far half
    HULL_CHECK_LEAF_EMPTY,  // the whole segment is in empty space
    HULL_CHECK_LEAF_IMPACT  // the far half is solid: the trace ended
};

// The near half is done: go past the node, or hit it.
[[nodiscard]] static hull_check_leaf_t server_hull_check_leaf_pop(
    hull_t *hull, hull_check_segment_t *segment, trace_t *trace, int32_t *depth
) {
    assert_true(hull != nullptr && segment != nullptr);
    assert_true(trace != nullptr && depth != nullptr);
    server_hull_check_leaf(trace, segment->number);
    if (*depth == 0) {
        return HULL_CHECK_LEAF_EMPTY;
    }
    server_hull_check_frame_t *frame = &server_hull_check_stack[--*depth];
    int32_t far_number = frame->node->children[frame->side ^ 1];
    if (server_hull_point_contents(hull, far_number, frame->mid) == CONTENTS_SOLID) {
        server_hull_check_impact(hull, frame, trace);
        return HULL_CHECK_LEAF_IMPACT;
    }
    segment->number = far_number;
    segment->point_1_fraction = frame->middle_fraction;
    segment->point_2_fraction = frame->point_2_fraction;
    vector_copy(frame->mid, segment->point_1);
    vector_copy(frame->point_2, segment->point_2);
    return HULL_CHECK_LEAF_RESUME;
}

// The segment crosses the node: push the far half and move up to the node.
static void server_hull_check_node_split(
    clip_node_disk_t *node,
    hull_check_segment_t *segment,
    float time_first,
    float time_second,
    int32_t *depth
) {
    assert_true(node != nullptr && segment != nullptr && depth != nullptr);
    assert_true(*depth >= 0);
    if (*depth >= SERVER_HULL_CHECK_DEPTH_MAX) {
        server_error("SV_RecursiveHullCheck: node stack overflow");
    }
    server_hull_check_frame_t *frame = &server_hull_check_stack[(*depth)++];
    server_hull_check_split(
        frame,
        time_first,
        time_second,
        segment->point_1_fraction,
        segment->point_2_fraction,
        segment->point_1,
        segment->point_2
    );
    frame->node = node;

    // move up to the node
    segment->number = node->children[frame->side];
    segment->point_2_fraction = frame->middle_fraction;
    vector_copy(frame->mid, segment->point_2);
}

// Traces the segment p1..p2 through the hull.  An explicit stack of pending
// clip nodes replaces recursion; the visit order is the same as the
// recursive formulation: near half first, then the far half or the impact.
// Returns false once the segment hit something solid.
bool server_recursive_hull_check(
    hull_t *hull,
    int32_t number,
    float point_1_fraction,
    float point_2_fraction,
    vector_3_t point_1_input,
    vector_3_t point_2_input,
    trace_t *trace
) {
    assert_true(hull != nullptr && trace != nullptr);
    assert_true(point_1_input != nullptr && point_2_input != nullptr);
    assert_true(number < 0 || (number >= hull->clip_node_first && number <= hull->clip_node_last));
    assert_true(point_1_fraction >= 0.0F && point_2_fraction <= 1.0F);
    hull_check_segment_t segment = {number, point_1_fraction, point_2_fraction, {}, {}};
    int32_t depth = 0;

    vector_copy(point_1_input, segment.point_1);
    vector_copy(point_2_input, segment.point_2);

    for (int32_t step = 0; step < SERVER_HULL_CHECK_STEPS_MAX; step++) {
        if (segment.number < 0) {
            hull_check_leaf_t leaf = server_hull_check_leaf_pop(hull, &segment, trace, &depth);
            if (leaf == HULL_CHECK_LEAF_EMPTY) {
                return true; // empty
            }
            if (leaf == HULL_CHECK_LEAF_IMPACT) {
                return false;
            }
            continue;
        }

        if (segment.number < hull->clip_node_first || segment.number > hull->clip_node_last) {
            server_error("SV_RecursiveHullCheck: bad node number");
        }

        //
        // find the point distances
        //
        clip_node_disk_t *node = hull->clip_nodes + segment.number;
        plane_memory_t *plane = hull->planes + node->plane_number;
        float time_first;
        float time_second;
        server_hull_check_distances(
            plane, segment.point_1, segment.point_2, &time_first, &time_second
        );

        if (time_first >= 0 && time_second >= 0) {
            segment.number = node->children[0];
            continue;
        }
        if (time_first < 0 && time_second < 0) {
            segment.number = node->children[1];
            continue;
        }

        server_hull_check_node_split(node, &segment, time_first, time_second, &depth);
    }
    server_error("SV_RecursiveHullCheck: step limit exceeded");
}

//===========================================================================

/*
====================
server_clip_to_node_links

Clips the move against the solids linked into one area node.  Returns false
once the move is completely blocked.
====================
*/
// Whether the clip can ignore the entity before any exact clipping.
[[nodiscard]] static bool server_clip_touch_skip(const move_clip_t *clip, const edict_t *touch) {
    assert_true(clip != nullptr && touch != nullptr);
    assert_true(clip->type >= MOVE_NORMAL && clip->type <= MOVE_MISSILE);
    if (float_is_exactly(touch->v.solid, SOLID_NOT)) {
        return true;
    }
    if (touch == clip->pass_edict) {
        return true;
    }
    if (float_is_exactly(touch->v.solid, SOLID_TRIGGER)) {
        server_error("Trigger in clipping list");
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
    return clip->pass_edict != nullptr && static_cast<bool>(clip->pass_edict->v.size[0]) &&
           !static_cast<bool>(touch->v.size[0]);
}

// Clips the move against the entity and keeps the nearer impact.
static void server_clip_touch_merge(move_clip_t *clip, edict_t *touch) {
    assert_true(clip != nullptr && edict_is_valid(touch));
    assert_true(clip->type >= MOVE_NORMAL && clip->type <= MOVE_MISSILE);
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

[[nodiscard]] static bool server_clip_to_node_links(area_node_t *node, move_clip_t *clip) {
    assert_true(node != nullptr && clip != nullptr);
    assert_true(node->solid_edicts.next != nullptr);
    assert_true(clip->type >= MOVE_NORMAL && clip->type <= MOVE_MISSILE);

    // touch linked edicts
    list_link_t *link_entry = node->solid_edicts.next;
    list_link_t *next;
    for (int32_t iteration = 0;
         loop_iteration_check(link_entry != &node->solid_edicts, iteration, EDICTS_MAX);
         iteration++, link_entry = next) {
        next = link_entry->next;
        edict_t *touch = edict_from_area(link_entry);
        if (server_clip_touch_skip(clip, touch)) {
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
    assert_true(root != nullptr && clip != nullptr);
    assert_true(root->axis >= -1 && root->axis <= 1);
    // Nodes still to visit, in preorder.  The box never changes during the
    // walk, so the child tests can be made when the children are pushed.  A
    // path of AREA_DEPTH + 1 nodes leaves at most one sibling per level.
    int32_t depth = 0;

    area_node_t *stack[AREA_STACK];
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
        assert_true(node->axis == 0 || node->axis == 1);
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
    assert_true(start != nullptr && end != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    assert_true(box_minimums != nullptr && box_maximums != nullptr);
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
    assert_true(box_minimums[0] <= box_maximums[0] || minimums[0] > maximums[0]);
}

/*
==================
server_move
==================
*/
trace_t server_move(
    vector_3_t start,
    vector_3_t minimums,
    vector_3_t maximums,
    vector_3_t end,
    int32_t type,
    edict_t *pass_edict
) {
    assert_true(start != nullptr && end != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    assert_true(type >= MOVE_NORMAL && type <= MOVE_MISSILE);
    assert_true(pass_edict == nullptr || (edict_is_valid(pass_edict)));
    move_clip_t clip;
    int32_t i;

    memory_set(&clip, 0, sizeof(move_clip_t));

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

    assert_true(clip.trace.fraction >= 0.0F && clip.trace.fraction <= 1.0F);
    return clip.trace;
}

//=============================================================================

/*
============
server_player_position_test

============
*/
edict_t *server_player_position_test(edict_t *entity, vector_3_t origin) {
    assert_true(entity != nullptr && origin != nullptr);
    assert_true(server.world_model != nullptr);
    assert_true(server.edicts_count >= 1 && server.edicts_count <= EDICTS_MAX);

    hull_t *hull;
    // check world first
    hull = &server.world_model->hulls[1];
    if (server_hull_point_contents(hull, hull->clip_node_first, origin) != CONTENTS_EMPTY) {
        return server.edicts;
    }

    vector_3_t box_minimums;
    // check all entities
    vector_add(origin, entity->v.mins, box_minimums);
    vector_3_t box_maximums;
    vector_add(origin, entity->v.maxs, box_maximums);

    edict_t *check = edict_next(server.edicts);
    int32_t index;
    vector_3_t offset;
    for (index = 1; index < loop_bound_check(server.edicts_count, EDICTS_MAX);
         index++, check = edict_next(check)) {
        if (check->free) {
            continue;
        }
        if (!float_is_exactly(check->v.solid, SOLID_BSP) &&
            !float_is_exactly(check->v.solid, SOLID_BOUNDING_BOX) &&
            !float_is_exactly(check->v.solid, SOLID_SLIDE_BOX)) {
            continue;
        }

        if (box_minimums[0] > check->v.absmax[0] || box_minimums[1] > check->v.absmax[1] ||
            box_minimums[2] > check->v.absmax[2] || box_maximums[0] < check->v.absmin[0] ||
            box_maximums[1] < check->v.absmin[1] || box_maximums[2] < check->v.absmin[2]) {
            continue;
        }

        if (check == entity) {
            continue;
        }

        // get the clipping hull
        hull = server_hull_for_entity(check, entity->v.mins, entity->v.maxs, offset);

        vector_subtract(origin, offset, offset);

        // test the point
        if (server_hull_point_contents(hull, hull->clip_node_first, offset) != CONTENTS_EMPTY) {
            return check;
        }
    }

    return NULL;
}
