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
// gl_render_light.cpp

#include "quake_definitions.h"

static int32_t render_dynamic_light_frame_count;

/*
==================
render_animate_light
==================
*/
void render_animate_light(void) {
    assert_true(client_state.time >= 0);
    assert_true(draw_light_style_value[0] >= 0);
    int32_t i;
    int32_t j;
    int32_t k;

    //
    // light animations
    // 'm' is normal light, 'a' is no light, 'z' is double bright
    i = static_cast<int32_t>(client_state.time * 10);
    for (j = 0; j < LIGHT_STYLES_MAX; j++) {
        if (!client_light_style[j].length) {
            draw_light_style_value[j] = 256;
            continue;
        }
        k = i % client_light_style[j].length;
        assert_true(k >= 0);
        assert_true(k < client_light_style[j].length);
        k = client_light_style[j].map[k] - 'a';
        k = k * 22;
        draw_light_style_value[j] = k;
    }
}

/*
=============================================================================

DYNAMIC LIGHTS BLEND RENDERING

=============================================================================
*/

static void light_blend_add(float red, float green, float blue, float value_2) {
    assert_true(value_2 >= 0);
    assert_true(red >= 0);
    float alpha;

    view_blend[3] = alpha = view_blend[3] + value_2 * (1 - view_blend[3]);

    value_2 = value_2 / alpha;

    view_blend[0] = view_blend[1] * (1 - value_2) + red * value_2;
    view_blend[1] = view_blend[1] * (1 - value_2) + green * value_2;
    view_blend[2] = view_blend[2] * (1 - value_2) + blue * value_2;
}

static void render_dynamic_light(dynamic_light_t *light) {
    assert_true(light != nullptr);
    assert_true(light >= client_dynamic_lights);
    assert_true(light < client_dynamic_lights + DYNAMIC_LIGHTS_MAX);

    int32_t i;
    int32_t j;
    float value_1;
    vector_3_t value_2;
    float radius;

    radius = static_cast<float>(static_cast<double>(light->radius) * 0.35);

    vector_subtract(light->origin, render_origin, value_2);
    if (vector_length(value_2) < radius) { // view is inside the dlight
        light_blend_add(1, 0.5, 0, static_cast<float>(static_cast<double>(light->radius) * 0.0003));
        return;
    }

    glBegin(GL_TRIANGLE_FAN);
    glColor3f(static_cast<GLfloat>(0.2), static_cast<GLfloat>(0.1), 0.0);
    for (i = 0; i < 3; i++) {
        value_2[i] = light->origin[i] - view_plane_normal[i] * radius;
    }
    glVertex3fv(value_2);
    glColor3f(0, 0, 0);
    for (i = 16; i >= 0; i--) {
        value_1 = static_cast<float>(i / 16.0 * M_PI * 2);
        for (j = 0; j < 3; j++) {
            value_2[j] = static_cast<vector_component_t>(
                static_cast<double>(light->origin[j]) +
                static_cast<double>(view_right[j]) * cos(static_cast<double>(value_1)) *
                    static_cast<double>(radius) +
                static_cast<double>(view_up[j]) * sin(static_cast<double>(value_1)) *
                    static_cast<double>(radius)
            );
        }
        glVertex3fv(value_2);
    }
    glEnd();
}

/*
=============
render_dynamic_lights
=============
*/
void render_dynamic_lights(void) {
    assert_true(render_frame_count >= 0);
    assert_true(client_state.time >= 0);
    int32_t i;
    dynamic_light_t *light;

    if (!static_cast<bool>(gl_flash_blend.value)) {
        return;
    }

    render_dynamic_light_frame_count = render_frame_count + 1; // because the count hasn't
                                                               //  advanced yet for this frame
    glDepthMask(0);
    glDisable(GL_TEXTURE_2D);
    glShadeModel(GL_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);

    light = client_dynamic_lights;
    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, light++) {
        if (static_cast<double>(light->die) < client_state.time ||
            !static_cast<bool>(light->radius)) {
            continue;
        }
        render_dynamic_light(light);
    }

    glColor3f(1, 1, 1);
    glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(1);
}

/*
=============================================================================

DYNAMIC LIGHTS

=============================================================================
*/

/*
=============
render_mark_lights
=============
*/
void render_mark_lights(dynamic_light_t *light, int32_t bit, node_memory_t *root) {
    assert_true(light != nullptr);

    // Pending far halves, in preorder.  Each level of the tree leaves at most
    // one behind, so the stack never exceeds the tree depth: at most
    // MAP_NODES_MAX.  Static: too big for the C stack and nothing re-enters
    // this function.
    static node_memory_t *stack[MAP_NODES_MAX + 1];
    int32_t depth = 0;
    node_memory_t *node = root;

    for (int32_t step = 0; step < 2 * MAP_NODES_MAX + 1; step++) {
        if (node->contents < 0) {
            if (depth == 0) {
                return;
            }
            node = stack[--depth];
            continue;
        }

        plane_memory_t *split_plane = node->plane;
        float distance = vector_dot(light->origin, split_plane->normal) - split_plane->distance;

        if (distance > light->radius) {
            node = node->children[0];
            continue;
        }
        if (distance < -light->radius) {
            node = node->children[1];
            continue;
        }

        // mark the polygons
        surface_memory_t *surface = client_state.world_model->surfaces + node->surface_first;
        assert_true(
            node->surface_first + node->surfaces_count <= client_state.world_model->surfaces_count
        );
        for (int32_t i = 0; i < node->surfaces_count; i++, surface++) {
            if (surface->dynamic_light_frame != render_dynamic_light_frame_count) {
                surface->dynamic_light_bits = 0;
                surface->dynamic_light_frame = render_dynamic_light_frame_count;
            }
            surface->dynamic_light_bits |= bit;
        }

        if (depth >= MAP_NODES_MAX + 1) {
            system_error("R_MarkLights: node stack overflow");
        }
        stack[depth++] = node->children[1];
        node = node->children[0];
    }
    system_error("R_MarkLights: step limit exceeded");
}

/*
=============
render_dynamic_lights_push
=============
*/
void render_dynamic_lights_push(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(render_frame_count >= 0);
    int32_t i;
    dynamic_light_t *light;

    if (static_cast<bool>(gl_flash_blend.value)) {
        return;
    }

    render_dynamic_light_frame_count = render_frame_count + 1; // because the count hasn't
                                                               //  advanced yet for this frame
    light = client_dynamic_lights;

    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, light++) {
        if (static_cast<double>(light->die) < client_state.time ||
            !static_cast<bool>(light->radius)) {
            continue;
        }
        render_mark_lights(light, 1 << i, client_state.world_model->nodes);
    }
}

/*
=============================================================================

LIGHT SAMPLING

=============================================================================
*/

static plane_memory_t *light_plane;
vector_3_t light_spot;

// A node whose front side is being traced; the impact test and the back side
// are still pending.
struct light_point_frame_t {
    node_memory_t *node;
    int32_t side;
    vector_3_t mid;
    vector_3_t end;
};

// A hull is a tree, so the open frames are the nodes on one root-to-leaf
// path: at most MAP_NODES_MAX.  Each node is visited at most once, leaves
// included, so a trace takes at most 2 * MAP_NODES_MAX + 1 steps.
enum {
    LIGHT_POINT_DEPTH_MAX = MAP_NODES_MAX,
    LIGHT_POINT_STEPS_MAX = 2 * MAP_NODES_MAX + 1
};

static light_point_frame_t light_point_stack[LIGHT_POINT_DEPTH_MAX];

// Sums the lightmap styles of a surface at the sample (delta_s, delta_time).
[[nodiscard]] static int32_t
light_surface_sample(surface_memory_t *surface, int32_t delta_s, int32_t delta_time) {
    assert_true(surface != nullptr);
    assert_true(surface->samples != nullptr);

    uint8_t *lightmap = surface->samples;
    int32_t result = 0;
    lightmap += delta_time * ((surface->extents[0] >> 4) + 1) + delta_s;

    for (int32_t maps = 0; maps < SURFACE_LIGHT_STYLES_MAX && surface->styles[maps] != 255;
         maps++) {
        uint32_t scale = static_cast<uint32_t>(draw_light_style_value[surface->styles[maps]]);
        result += static_cast<int32_t>(*lightmap * scale);
        lightmap += ((surface->extents[0] >> 4) + 1) * ((surface->extents[1] >> 4) + 1);
    }

    return result >> 8;
}

// Checks the surfaces of a node for the lightmap sample at mid.  Returns
// false if nothing there has a sample, otherwise the light in *result.
[[nodiscard]] static bool light_point_impact(node_memory_t *node, vector_3_t mid, int32_t *result) {
    assert_true(node != nullptr);
    assert_true(mid != nullptr);
    assert_true(result != nullptr);

    // check for impact on this node
    vector_copy(mid, light_spot);
    light_plane = node->plane;

    surface_memory_t *surface = client_state.world_model->surfaces + node->surface_first;
    for (int32_t i = 0; i < node->surfaces_count; i++, surface++) {
        if (surface->flags & SURFACE_DRAW_TILED) {
            continue; // no lightmaps
        }

        texture_info_memory_t *texture = surface->texture_info;

        int32_t index =
            static_cast<int32_t>(vector_dot(mid, texture->vectors[0]) + texture->vectors[0][3]);
        int32_t coordinate_t =
            static_cast<int32_t>(vector_dot(mid, texture->vectors[1]) + texture->vectors[1][3]);

        if (index < surface->texture_minimums[0] || coordinate_t < surface->texture_minimums[1]) {
            continue;
        }

        int32_t delta_s = index - surface->texture_minimums[0];
        int32_t delta_time = coordinate_t - surface->texture_minimums[1];

        if (delta_s > surface->extents[0] || delta_time > surface->extents[1]) {
            continue;
        }

        if (!surface->samples) {
            *result = 0;
            return true;
        }

        *result = light_surface_sample(surface, delta_s >> 4, delta_time >> 4);
        return true;
    }
    return false;
}

// Called with the value a finished trace returns: pops the pending nodes
// until one returns something other than a miss.  A miss on the front side
// moves on to the node's impact test and then its back side: *next is that
// back side, with the segment in start/end, and is returned.  Returns NULL once
// the whole trace has its answer in *result.
[[nodiscard]] static node_memory_t *
light_point_unwind(int32_t *depth, int32_t *result, vector_3_t start, vector_3_t end) {
    assert_true(depth != nullptr);
    assert_true(result != nullptr);
    assert_true(start != nullptr);
    assert_true(end != nullptr);

    for (int32_t i = 0; i <= LIGHT_POINT_DEPTH_MAX; i++) {
        if (*result >= 0 || *depth == 0) {
            return NULL;
        }
        (*depth)--;
        assert_true((*depth) >= 0);
        assert_true((*depth) < array_count(light_point_stack));
        light_point_frame_t *frame = &light_point_stack[*depth];
        if (light_point_impact(frame->node, frame->mid, result)) {
            continue; // hit something
        }
        // go down back side
        node_memory_t *next = frame->node->children[frame->side == 0];
        vector_copy(frame->mid, start);
        vector_copy(frame->end, end);
        return next;
    }
    system_error("LightPointUnwind: unwind limit exceeded");
}

// Traces the segment through the BSP with an explicit stack of pending
// nodes in place of recursion; same visit order as the recursive form.
[[nodiscard]] static int32_t
recursive_light_point(node_memory_t *root, vector_3_t start_in, vector_3_t end_in) {
    assert_true(start_in != nullptr);
    assert_true(end_in != nullptr);

    vector_3_t start;
    vector_3_t end;
    node_memory_t *node = root;
    int32_t depth = 0;

    vector_copy(start_in, start);
    vector_copy(end_in, end);

    for (int32_t step = 0; step < LIGHT_POINT_STEPS_MAX; step++) {
        if (node->contents < 0) {
            int32_t result = -1; // didn't hit anything
            node = light_point_unwind(&depth, &result, start, end);
            if (!node) {
                return result;
            }
            continue;
        }

        // calculate mid point

        // FIXME: optimize for axial
        plane_memory_t *plane = node->plane;
        float front = vector_dot(start, plane->normal) - plane->distance;
        float back = vector_dot(end, plane->normal) - plane->distance;
        int32_t side = static_cast<int32_t>(front < 0);

        if (static_cast<int>(back < 0) == side) {
            node = node->children[side];
            continue;
        }

        if (depth >= LIGHT_POINT_DEPTH_MAX) {
            system_error("RecursiveLightPoint: node stack overflow");
        }
        light_point_frame_t *frame = &light_point_stack[depth++];
        float fraction = front / (front - back);
        frame->mid[0] = start[0] + (end[0] - start[0]) * fraction;
        frame->mid[1] = start[1] + (end[1] - start[1]) * fraction;
        frame->mid[2] = start[2] + (end[2] - start[2]) * fraction;
        frame->node = node;
        frame->side = side;
        vector_copy(end, frame->end);

        // go down front side
        node = node->children[side];
        vector_copy(frame->mid, end);
    }
    system_error("RecursiveLightPoint: step limit exceeded");
}

[[nodiscard]] int32_t render_light_point(vector_3_t point) {
    assert_true(point != nullptr);
    assert_true(client_state.world_model != nullptr);

    vector_3_t end;
    int32_t result;

    if (!client_state.world_model->light_data) {
        return 255;
    }

    end[0] = point[0];
    end[1] = point[1];
    end[2] = point[2] - 2048;

    result = recursive_light_point(client_state.world_model->nodes, point, end);

    if (result == -1) {
        result = 0;
    }

    return result;
}
