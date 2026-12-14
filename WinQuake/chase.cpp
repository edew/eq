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
// chase.cpp -- chase camera code

#include "quake_definitions.h"

static console_variable_t chase_back = {"chase_back", "100"};
static console_variable_t chase_up = {"chase_up", "16"};
static console_variable_t chase_right = {"chase_right", "0"};
console_variable_t chase_active = {"chase_active", "0"};

static vector_3_t chase_destination;

void chase_initialize(void) {
    assert_true(chase_back.string != nullptr);
    assert_true(chase_active.string != nullptr);
    console_variable_register(&chase_back);
    console_variable_register(&chase_up);
    console_variable_register(&chase_right);
    console_variable_register(&chase_active);
}

void chase_reset(void) {
    assert_true(chase_active.string != nullptr);
    assert_true(chase_back.string != nullptr);
    // for respawning and teleporting
    //	start position 12 units behind head
}

static void trace_line(vector_3_t start, vector_3_t end, vector_3_t impact) {
    assert_true(start != nullptr);
    assert_true(end != nullptr);
    assert_true(client_state.world_model != nullptr);
    assert_true(impact != nullptr);

    trace_t trace;

    // the result is the destination pointer
    (void)memset(&trace, 0, sizeof(trace));
    // the caller reads the trace, not the verdict
    (void)server_recursive_hull_check(client_state.world_model->hulls, 0, 0, 1, start, end, &trace);

    vector_copy(trace.end_position, impact);
}

void chase_update(void) {
    assert_true(chase_up.string != nullptr);
    assert_true(chase_right.string != nullptr);
    int32_t i;
    float distance;
    vector_3_t forward;
    vector_3_t up;
    vector_3_t right;
    vector_3_t destination;
    vector_3_t stop;

    // if can't see player, reset
    angle_vectors(client_state.view_angles, forward, right, up);

    // calc exact destination
    for (i = 0; i < 3; i++) {
        chase_destination[i] = render_refresh_definition.view_origin[i] -
                               forward[i] * chase_back.value - right[i] * chase_right.value;
    }
    chase_destination[2] = render_refresh_definition.view_origin[2] + chase_up.value;

    // find the spot the player is looking at
    vector_multiply_add(render_refresh_definition.view_origin, 4096, forward, destination);
    trace_line(render_refresh_definition.view_origin, destination, stop);

    // calculate pitch to look at the same spot from camera
    vector_subtract(stop, render_refresh_definition.view_origin, stop);
    distance = vector_dot(stop, forward);
    if (distance < 1) {
        distance = 1;
    }
    render_refresh_definition.view_angles[ANGLE_PITCH] = static_cast<vector_component_t>(
        -atan(static_cast<double>(stop[2] / distance)) / M_PI * 180
    );

    // move towards destination
    vector_copy(chase_destination, render_refresh_definition.view_origin);
}
