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

#ifndef PLAYER_MOVE_H
#define PLAYER_MOVE_H

typedef struct {
    vector_3_t normal;
    float distance;
} player_move_plane_t;

typedef struct {
    bool all_solid;   // if true, plane is not valid
    bool start_solid; // if true, the initial point was in a solid area
    bool in_open, in_water;
    float fraction;            // time completed, 1.0 = didn't hit anything
    vector_3_t end_position;   // final position
    player_move_plane_t plane; // surface normal at impact
    int32_t entity;            // entity the surface is on
} player_move_trace_t;

constexpr int32_t PHYSICS_ENTITIES_MAX = 32;

// The shared code only passes models around; model.h (qwsv) and gl_model.h
// (glqwcl) define the layout, which differs between the programs.
typedef struct model_t model_t;

typedef struct {
    vector_3_t origin;
    model_t *model;                // only for bsp models
    vector_3_t minimums, maximums; // only for non-bsp models
    int32_t info;                  // for client or server to identify
} physics_entity_t;

typedef struct {
    int32_t sequence; // just for debugging prints

    // player state
    vector_3_t origin;
    vector_3_t angles;
    vector_3_t velocity;
    int32_t buttons_old;
    float water_jump_time;
    bool dead;
    int32_t spectator;

    // world state
    int32_t physics_entity_count;
    physics_entity_t physics_entities[PHYSICS_ENTITIES_MAX]; // 0 should be the world

    // input
    user_command_t command;

    // results
    int32_t touch_count;
    int32_t touch_index[PHYSICS_ENTITIES_MAX];
} player_move_t;

typedef struct {
    float gravity;
    float stop_speed;
    float speed_max;
    float spectator_speed_max;
    float accelerate;
    float air_accelerate;
    float water_accelerate;
    float friction;
    float water_friction;
    float entity_gravity;
} move_variables_t;

extern move_variables_t move_variables;
extern player_move_t player_move_state;
extern int32_t on_ground;
extern int32_t water_level;
extern int32_t water_type;

void player_move(void);
void player_move_initialize(void);

// The hull of a brush model, by index. player_move_test_client.cpp (glqwcl) and
// player_move_test_server.cpp (qwsv) define it, each for its own model_t.
[[nodiscard]] hull_t *player_move_model_hull(model_t *model, int32_t hull_index);

[[nodiscard]] int32_t
player_move_hull_point_contents(hull_t *hull, int32_t number, vector_3_t vector);

[[nodiscard]] int32_t player_move_point_contents(vector_3_t vector);
[[nodiscard]] bool player_move_player_position_test(vector_3_t position);
[[nodiscard]] player_move_trace_t player_move_player(vector_3_t start, vector_3_t end);

extern vector_3_t player_minimums;
extern vector_3_t player_maximums;
void player_move_box_hull_initialize(void);

#endif // PLAYER_MOVE_H
