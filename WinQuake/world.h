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
// world.h

#ifndef WORLD_H
#define WORLD_H

typedef struct {
    vector_3_t normal;
    float distance;
} plane_t;

typedef struct {
    bool all_solid;   // if true, plane is not valid
    bool start_solid; // if true, the initial point was in a solid area
    bool in_open, in_water;
    float fraction;          // time completed, 1.0 = didn't hit anything
    vector_3_t end_position; // final position
    plane_t plane;           // surface normal at impact
    edict_t *entity;         // entity the surface is on
} trace_t;

constexpr int32_t MOVE_NORMAL = 0;
constexpr int32_t MOVE_NO_MONSTERS = 1;
constexpr int32_t MOVE_MISSILE = 2;

void server_world_clear(void);
// called after the world model has been loaded, before linking any entities

void server_edict_unlink(edict_t *edict);
// call before removing an entity, and before trying to move one,
// so it doesn't clip against itself
// flags ent->v.modified

void server_link_edict(edict_t *edict, bool touch_triggers);
// Needs to be called any time an entity changes origin, mins, maxs, or solid
// flags ent->v.modified
// sets ent->v.absmin and ent->v.absmax
// if touchtriggers, calls prog functions for the intersected triggers

[[nodiscard]] int32_t server_point_contents(vector_3_t point);
[[nodiscard]] int32_t server_true_point_contents(vector_3_t point);
// returns the CONTENTS_* value from the world at the given point.
// does not check any entities at all
// the non-true version remaps the water current contents to content_water

[[nodiscard]] edict_t *server_entity_position_test(edict_t *edict);

[[nodiscard]] trace_t server_move(
    vector_3_t start,
    vector_3_t minimums,
    vector_3_t maximums,
    vector_3_t end,
    int32_t type,
    edict_t *pass_edict
);
// mins and maxs are reletive

// if the entire move stays in a solid volume, trace.allsolid will be set

// if the starting point is in a solid, it will be allowed to move out
// to an open area

// nomonsters is used for line of sight or edge testing, where mosnters
// shouldn't be considered solid objects

// passedict is explicitly excluded from clipping checks (normally NULL)

[[nodiscard]] bool server_recursive_hull_check(
    hull_t *hull,
    int32_t number,
    float fraction_1,
    float fraction_2,
    vector_3_t p_1_in,
    vector_3_t p_2_in,
    trace_t *trace
);

#endif
