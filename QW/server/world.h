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
#ifndef WORLD_H
#define WORLD_H

// world.h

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

extern area_node_t server_area_nodes[AREA_NODES];

// True when entity points at one of the server's edicts: they are
// progs_edict_size bytes apart (the progs define the size), from server.edicts,
// at most EDICTS_MAX of them. Used by assertions on entities that came from
// the progs, which can hand over any offset.
[[nodiscard]] inline bool edict_is_valid(const edict_t *entity) {
    if (entity == nullptr || server.edicts == nullptr || progs_edict_size <= 0) {
        return false;
    }
    const ptrdiff_t offset = reinterpret_cast<const uint8_t *>(entity) -
                             reinterpret_cast<const uint8_t *>(server.edicts);
    return offset >= 0 && offset < static_cast<ptrdiff_t>(EDICTS_MAX) * progs_edict_size &&
           offset % progs_edict_size == 0;
}

void server_world_clear(void);
// called after the world model has been loaded, before linking any entities

void server_edict_unlink(edict_t *entity);
// call before removing an entity, and before trying to move one,
// so it doesn't clip against itself
// flags ent->v.modified

void server_link_edict(edict_t *entity, bool touch_triggers);
// Needs to be called any time an entity changes origin, mins, maxs, or solid
// flags ent->v.modified
// sets ent->v.absmin and ent->v.absmax
// if touchtriggers, calls prog functions for the intersected triggers

[[nodiscard]] int32_t server_point_contents(vector_3_t vector);
// returns the CONTENTS_* value from the world at the given point.
// does not check any entities at all

[[nodiscard]] edict_t *server_entity_position_test(edict_t *entity);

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

[[nodiscard]] edict_t *server_player_position_test(edict_t *entity, vector_3_t origin);

[[nodiscard]] bool server_recursive_hull_check(
    hull_t *hull,
    int32_t number,
    float point_1_fraction,
    float point_2_fraction,
    vector_3_t point_1,
    vector_3_t point_2,
    trace_t *trace
);

#endif // WORLD_H
