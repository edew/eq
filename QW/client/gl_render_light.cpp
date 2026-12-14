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
// r_light.c

#include "quake_definitions.h"
#include "loop_bound.h"

static int32_t render_dynamic_light_frame_count;

/*
==================
render_animate_light
==================
*/
void render_animate_light(void) {
    assert_true(client_state.time >= 0.0);
    assert_true(client_light_style[0].length >= 0);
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
        assert_true(
            client_light_style[j].length > 0 && client_light_style[j].length <= STYLE_STRING_MAX
        );
        k = i % client_light_style[j].length;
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

static void light_blend_add(float ratio, float value, float second, float value_2) {
    assert_true(value_2 >= 0.0F);
    assert_true(view_blend[3] >= 0.0F);
    float first;

    view_blend[3] = first = view_blend[3] + value_2 * (1 - view_blend[3]);
    assert_true(first > 0.0F);

    value_2 = value_2 / first;

    view_blend[0] = view_blend[1] * (1 - value_2) + ratio * value_2;
    view_blend[1] = view_blend[1] * (1 - value_2) + value * value_2;
    view_blend[2] = view_blend[2] * (1 - value_2) + second * value_2;
    //console_printf("light_blend_add(): %4.2f %4.2f %4.2f %4.6f\n", view_blend[0], view_blend[1], view_blend[2], view_blend[3]);
}

constexpr int32_t BUBBLE_POINTS = 17;
static float bubble_sin_table[BUBBLE_POINTS], bubble_cos_table[BUBBLE_POINTS];

void render_bubble_initialize() {
    float first;
    int32_t i;
    float *bubble_sin;
    float *bubble_cos;

    bubble_sin = bubble_sin_table;
    bubble_cos = bubble_cos_table;

    for (i = 16; i >= 0; i--) {
        first = static_cast<float>(i / 16.0 * M_PI * 2);
        assert_true(
            bubble_sin - bubble_sin_table >= 0 && bubble_sin - bubble_sin_table < BUBBLE_POINTS
        );
        assert_true(
            bubble_cos - bubble_cos_table >= 0 && bubble_cos - bubble_cos_table < BUBBLE_POINTS
        );
        *bubble_sin++ = static_cast<float>(sin(static_cast<double>(first)));
        *bubble_cos++ = static_cast<float>(cos(static_cast<double>(first)));
    }
}

static void render_dynamic_light(dynamic_light_t *light) {
    assert_true(light != nullptr);
    assert_true(
        light >= client_dynamic_lights && light < client_dynamic_lights + DYNAMIC_LIGHTS_MAX
    );
    int32_t i;
    int32_t j;
    //	float	a;
    vector_3_t vector;
    float radius;
    float *bubble_sin;
    float *bubble_cos;

    bubble_sin = bubble_sin_table;
    bubble_cos = bubble_cos_table;
    radius = static_cast<float>(static_cast<double>(light->radius) * 0.35);

    vector_subtract(light->origin, render_origin, vector);
    if (vector_length(vector) < radius) { // view is inside the dlight
        light_blend_add(1, 0.5, 0, static_cast<float>(static_cast<double>(light->radius) * 0.0003));
        return;
    }

    glBegin(GL_TRIANGLE_FAN);
    //	glColor3f (0.2,0.1,0.0);
    //	glColor3f (0.2,0.1,0.05); // changed dimlight effect
    glColor4f(light->color[0], light->color[1], light->color[2], light->color[3]);
    for (i = 0; i < 3; i++) {
        vector[i] = light->origin[i] - view_plane_normal[i] * radius;
    }
    glVertex3fv(vector);
    glColor3f(0, 0, 0);
    for (i = 16; i >= 0; i--) {
        //		a = i/16.0 * M_PI*2;
        for (j = 0; j < 3; j++) {
            vector[j] = light->origin[j] +
                        (view_right[j] * (*bubble_cos) + +view_up[j] * (*bubble_sin)) * radius;
        }
        bubble_sin++;
        bubble_cos++;
        glVertex3fv(vector);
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
    assert_true(client_state.time >= 0.0);
    int32_t i;
    dynamic_light_t *dynamic_light;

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

    dynamic_light = client_dynamic_lights;
    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, dynamic_light++) {
        if (static_cast<double>(dynamic_light->die) < client_state.time ||
            !static_cast<bool>(dynamic_light->radius)) {
            continue;
        }
        render_dynamic_light(dynamic_light);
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
    assert_true(light != nullptr && root != nullptr);
    assert_true(bit != 0 && client_state.world_model != nullptr);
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
        assert_true(node->plane != nullptr);
        assert_true(
            node->surface_first + node->surfaces_count <= client_state.world_model->surfaces_count
        );
        surface_memory_t *surface = client_state.world_model->surfaces + node->surface_first;
        for (int32_t i = 0; i < loop_bound_check(node->surfaces_count, MAP_FACES_MAX);
             i++, surface++) {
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
    assert_true(render_frame_count >= 0);
    assert_true(client_state.world_model != nullptr);
    int32_t i;
    dynamic_light_t *dynamic_light;

    if (static_cast<bool>(gl_flash_blend.value)) {
        return;
    }

    render_dynamic_light_frame_count = render_frame_count + 1; // because the count hasn't
                                                               //  advanced yet for this frame
    dynamic_light = client_dynamic_lights;

    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, dynamic_light++) {
        if (static_cast<double>(dynamic_light->die) < client_state.time ||
            !static_cast<bool>(dynamic_light->radius)) {
            continue;
        }
        render_mark_lights(dynamic_light, 1 << i, client_state.world_model->nodes);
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

// Sums the lightmap styles of a surface at the (delta_s, delta_t) sample.
[[nodiscard]] static int32_t
light_surface_sample_get(const surface_memory_t *surface, int32_t delta_s, int32_t delta_t) {
    assert_true(surface != nullptr && surface->samples != nullptr);
    assert_true(delta_s >= 0 && delta_t >= 0);
    const uint8_t *lightmap =
        surface->samples + delta_t * ((surface->extents[0] >> 4) + 1) + delta_s;
    int32_t light_value = 0;
    for (int32_t maps = 0; maps < SURFACE_LIGHT_STYLES_MAX && surface->styles[maps] != 255;
         maps++) {
        uint32_t scale = static_cast<uint32_t>(draw_light_style_value[surface->styles[maps]]);
        light_value += static_cast<int32_t>(*lightmap * scale);
        lightmap += ((surface->extents[0] >> 4) + 1) * ((surface->extents[1] >> 4) + 1);
    }

    return light_value >> 8;
}

// Checks the surfaces of a node for the lightmap sample at mid.  Returns
// false if nothing there has a sample, otherwise the light in *result.
[[nodiscard]] static bool light_point_impact(node_memory_t *node, vector_3_t mid, int32_t *result) {
    assert_true(node != nullptr && mid != nullptr && result != nullptr);
    assert_true(
        node->surface_first + node->surfaces_count <= client_state.world_model->surfaces_count
    );
    // check for impact on this node
    vector_copy(mid, light_spot);
    light_plane = node->plane;

    surface_memory_t *surface = client_state.world_model->surfaces + node->surface_first;
    for (int32_t i = 0; i < loop_bound_check(node->surfaces_count, MAP_FACES_MAX); i++, surface++) {
        if (surface->flags & SURFACE_DRAW_TILED) {
            continue; // no lightmaps
        }

        texture_info_memory_t *texture = surface->texture_info;

        int32_t size =
            static_cast<int32_t>(vector_dot(mid, texture->vectors[0]) + texture->vectors[0][3]);
        int32_t type =
            static_cast<int32_t>(vector_dot(mid, texture->vectors[1]) + texture->vectors[1][3]);

        if (size < surface->texture_minimums[0] || type < surface->texture_minimums[1]) {
            continue;
        }

        int32_t delta_s = size - surface->texture_minimums[0];
        int32_t delta_t = type - surface->texture_minimums[1];

        if (delta_s > surface->extents[0] || delta_t > surface->extents[1]) {
            continue;
        }

        if (!surface->samples) {
            *result = 0;
            return true;
        }

        delta_s >>= 4;
        delta_t >>= 4;

        const int32_t light_value = light_surface_sample_get(surface, delta_s, delta_t);

        assert_true(light_value >= 0);
        *result = light_value;
        return true;
    }
    return false;
}

// Called with the value a finished trace returns: pops the pending nodes
// until one returns something other than a miss.  A miss on the front side
// moves on to the node's impact test and then its back side: *next is that
// back side, which is returned, with the segment in start/end.  Returns NULL
// once the whole trace has its answer in *result.
[[nodiscard]] static node_memory_t *
light_point_unwind(int32_t *depth, int32_t *result, vector_3_t start, vector_3_t end) {
    assert_true(depth != nullptr && result != nullptr);
    assert_true(start != nullptr && end != nullptr);
    assert_true(*depth >= 0 && *depth <= LIGHT_POINT_DEPTH_MAX);
    for (int32_t i = 0; i <= LIGHT_POINT_DEPTH_MAX; i++) {
        if (*result >= 0 || *depth == 0) {
            return NULL;
        }
        (*depth)--;
        light_point_frame_t *flags = &light_point_stack[*depth];
        if (light_point_impact(flags->node, flags->mid, result)) {
            continue; // hit something
        }
        // go down back side
        node_memory_t *next = flags->node->children[flags->side == 0 ? 1 : 0];
        vector_copy(flags->mid, start);
        vector_copy(flags->end, end);
        return next;
    }
    system_error("LightPointUnwind: unwind limit exceeded");
}

// Traces the segment through the BSP with an explicit stack of pending
// nodes in place of recursion; same visit order as the recursive form.
[[nodiscard]] static int32_t
recursive_light_point(node_memory_t *root, vector_3_t start_input, vector_3_t end_input) {
    assert_true(root != nullptr);
    assert_true(start_input != nullptr && end_input != nullptr);
    vector_3_t start;
    vector_3_t end;
    node_memory_t *node = root;
    int32_t depth = 0;

    vector_copy(start_input, start);
    vector_copy(end_input, end);

    for (int32_t step = 0; step < LIGHT_POINT_STEPS_MAX; step++) {
        if (node->contents < 0) {
            int32_t result = -1; // didn't hit anything
            node_memory_t *next = light_point_unwind(&depth, &result, start, end);
            if (!next) {
                assert_true(result >= -1);
                assert_true(depth >= 0 && depth <= LIGHT_POINT_DEPTH_MAX);
                return result;
            }
            node = next;
            continue;
        }

        // calculate mid point

        // FIXME: optimize for axial
        plane_memory_t *plane = node->plane;
        float front = vector_dot(start, plane->normal) - plane->distance;
        float back = vector_dot(end, plane->normal) - plane->distance;
        int32_t side = front < 0 ? 1 : 0;

        if ((back < 0) == (side != 0)) {
            node = node->children[side];
            continue;
        }

        if (depth >= LIGHT_POINT_DEPTH_MAX) {
            system_error("RecursiveLightPoint: node stack overflow");
        }
        light_point_frame_t *flags = &light_point_stack[depth++];
        float fraction = front / (front - back);
        flags->mid[0] = start[0] + (end[0] - start[0]) * fraction;
        flags->mid[1] = start[1] + (end[1] - start[1]) * fraction;
        flags->mid[2] = start[2] + (end[2] - start[2]) * fraction;
        flags->node = node;
        flags->side = side;
        vector_copy(end, flags->end);

        // go down front side
        node = node->children[side];
        vector_copy(flags->mid, end);
    }
    system_error("RecursiveLightPoint: step limit exceeded");
}

int32_t render_light_point(vector_3_t vector) {
    assert_true(vector != nullptr);
    assert_true(client_state.world_model != nullptr);
    vector_3_t end;
    int32_t result;

    if (!client_state.world_model->light_data) {
        return 255;
    }

    end[0] = vector[0];
    end[1] = vector[1];
    end[2] = vector[2] - 2048;

    result = recursive_light_point(client_state.world_model->nodes, vector, end);

    if (result == -1) {
        result = 0;
    }

    assert_true(result >= 0);
    return result;
}
