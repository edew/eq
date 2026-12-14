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
// r_efrag.c

#include "quake_definitions.h"
#include "loop_bound.h"

static node_memory_t *render_entity_fragment_top_node;

//===========================================================================

/*
===============================================================================

					ENTITY FRAGMENT FUNCTIONS

===============================================================================
*/

// the last fragment added to the entity being split; NULL until the first
static entity_fragment_t *render_entity_fragment_tail;

static vector_3_t render_entity_minimums, render_entity_maximums;

static client_entity_t *render_add_entity;

/*
================
render_entity_fragments_remove

Call when removing an object from the world or moving it to another position
================
*/
void render_entity_fragments_remove(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity->entity_fragment == nullptr || entity->entity_fragment->leaf != nullptr);
    entity_fragment_t *entity_fragment;
    entity_fragment_t *old;
    entity_fragment_t *walk;

    entity_fragment = entity->entity_fragment;

    for (int32_t iteration = 0;
         loop_iteration_check(entity_fragment, iteration, ENTITY_FRAGMENTS_MAX);
         iteration++) {
        leaf_memory_t *leaf = entity_fragment->leaf;
        entity_fragment_t *previous = NULL;
        walk = leaf->entity_fragments;
        for (int32_t walked = 0; loop_iteration_check(1, walked, ENTITY_FRAGMENTS_MAX); walked++) {
            if (!walk) {
                break;
            }
            if (walk == entity_fragment) { // remove this fragment
                if (previous) {
                    previous->leaf_next = entity_fragment->leaf_next;
                } else {
                    leaf->entity_fragments = entity_fragment->leaf_next;
                }
                break;
            }
            previous = walk;
            walk = walk->leaf_next;
        }

        old = entity_fragment;
        entity_fragment = entity_fragment->entity_next;

        // put it on the free list
        old->entity_next = client_state.free_entity_fragments;
        client_state.free_entity_fragments = old;
    }

    assert_true(
        client_state.free_entity_fragments != nullptr || entity->entity_fragment == nullptr
    );
    entity->entity_fragment = NULL;
}

// Add an efrag for the entity being split, linking it to a leaf node.
static void render_entity_leaf_fragment_add(node_memory_t *node) {
    assert_true(node != nullptr && node->contents < 0);
    assert_true(render_add_entity != nullptr);
    if (!render_entity_fragment_top_node) {
        render_entity_fragment_top_node = node;
    }

    leaf_memory_t *leaf = reinterpret_cast<leaf_memory_t *>(node);

    // grab an efrag off the free list
    entity_fragment_t *entity_fragment = client_state.free_entity_fragments;
    if (!entity_fragment) {
        console_printf("Too many efrags!\n");
        return; // no free fragments...
    }
    client_state.free_entity_fragments = client_state.free_entity_fragments->entity_next;

    entity_fragment->entity = render_add_entity;

    // add the entity link
    if (render_entity_fragment_tail) {
        render_entity_fragment_tail->entity_next = entity_fragment;
    } else {
        render_add_entity->entity_fragment = entity_fragment;
    }
    render_entity_fragment_tail = entity_fragment;
    entity_fragment->entity_next = NULL;

    // set the leaf links
    entity_fragment->leaf = leaf;
    entity_fragment->leaf_next = leaf->entity_fragments;
    leaf->entity_fragments = entity_fragment;
}

/*
===================
render_entity_on_node_split
===================
*/
static void render_entity_on_node_split(node_memory_t *root) {
    assert_true(root != nullptr);
    assert_true(render_add_entity != nullptr);
    // Nodes still to visit, in preorder.  Each level of the tree leaves at
    // most one sibling behind, so the stack never exceeds the tree depth plus
    // one: at most MAP_NODES_MAX + 1.  Static: too big for the C stack and
    // nothing re-enters this function.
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
            render_entity_leaf_fragment_add(node);
            continue;
        }

        // NODE_MIXED

        assert_true(node->plane != nullptr);
        assert_true(node->children[0] != nullptr && node->children[1] != nullptr);
        plane_memory_t *split_plane = node->plane;
        int32_t sides =
            box_on_plane_side_fast(render_entity_minimums, render_entity_maximums, split_plane);

        if (sides == 3) {
            // split on this plane
            // if this is the first splitter of this bmodel, remember it
            if (!render_entity_fragment_top_node) {
                render_entity_fragment_top_node = node;
            }
        }

        // recurse down the contacted sides
        if (depth + 2 > MAP_NODES_MAX + 1) {
            system_error("R_SplitEntityOnNode: node stack overflow");
        }
        if (sides & 2) {
            stack[depth++] = node->children[1];
        }
        if (sides & 1) {
            stack[depth++] = node->children[0];
        }
    }
    system_error("R_SplitEntityOnNode: step limit exceeded");
}

/*
===========
render_entity_fragments_add
===========
*/
void render_entity_fragments_add(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(client_state.world_model != nullptr);
    model_t *entity_model;
    int32_t i;

    if (!entity->model) {
        return;
    }

    render_add_entity = entity;

    render_entity_fragment_tail = NULL;
    render_entity_fragment_top_node = NULL;

    entity_model = entity->model;

    for (i = 0; i < 3; i++) {
        render_entity_minimums[i] = entity->origin[i] + entity_model->minimums[i];
        render_entity_maximums[i] = entity->origin[i] + entity_model->maximums[i];
    }

    assert_true(client_state.world_model->nodes != nullptr);
    render_entity_on_node_split(client_state.world_model->nodes);

    entity->top_node = render_entity_fragment_top_node;
}

/*
================
render_entity_fragments_store

// FIXME: a lot of this goes away with edge-based
================
*/
void render_entity_fragments_store(entity_fragment_t *entity_fragment_first) {
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    assert_true(render_frame_count >= 0);
    client_entity_t *pent;
    model_t *client_model;
    entity_fragment_t *entity_fragment;

    entity_fragment = entity_fragment_first;
    for (int32_t iteration = 0;
         loop_iteration_check(entity_fragment != NULL, iteration, ENTITY_FRAGMENTS_MAX);
         iteration++, entity_fragment = entity_fragment->leaf_next) {
        pent = entity_fragment->entity;
        assert_true(pent != nullptr);
        client_model = pent->model;
        assert_true(client_model != nullptr);

        switch (client_model->type) {
            case MODEL_TYPE_ALIAS:
            case MODEL_TYPE_BRUSH:
            case MODEL_TYPE_SPRITE:
                pent = entity_fragment->entity;

                if ((pent->visible_frame != render_frame_count) &&
                    (client_visible_edicts_count < VISIBLE_EDICTS_MAX)) {
                    client_visible_edicts[client_visible_edicts_count++] = *pent;

                    // mark that we've recorded this entity for this frame
                    pent->visible_frame = render_frame_count;
                }

                break;

            default:
                system_error("R_StoreEfrags: Bad entity type %d\n", client_model->type);
        }
    }
}
