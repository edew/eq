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
// model_shared.h -- the model types that both the QuakeWorld client and server
// (and the source files they share) use. model.h (qwsv) and gl_model.h (glqwcl)
// hold the rest.

#ifndef MODEL_SHARED_H
#define MODEL_SHARED_H

// A pointer kept in an array. The arrays of surface and texture pointers that
// a model loads are arrays of these, so that no pointer-to-pointer is needed.
typedef struct {
    struct surface_memory_t *surface;
} surface_slot_t;

typedef struct {
    struct texture_t *texture;
} texture_slot_t;

// how animation frames of a model advance in step
typedef enum {
    SYNC_TYPE_SYNCHRONIZED = 0,
    SYNC_TYPE_RANDOM
} sync_type_t;

constexpr int32_t SIDE_FRONT = 0;
constexpr int32_t SIDE_BACK = 1;
constexpr int32_t SIDE_ON = 2;

// plane_t structure
// !!! if this is changed, it must be changed in asm_i386.h too !!!
typedef struct plane_memory_t {
    vector_3_t normal;
    float distance;
    uint8_t type;      // for texture axis selection and fast side tests
    uint8_t sign_bits; // signx + signy<<1 + signz<<1
    uint8_t pad[2];
} plane_memory_t;

// box_on_plane_side with the common case, an axial plane, decided inline.
[[nodiscard]] inline int32_t
box_on_plane_side_fast(vector_3_t minimums, vector_3_t maximums, plane_memory_t *plane) {
    assert_true(plane != nullptr);
    assert_true(minimums != nullptr && maximums != nullptr);
    if (plane->type >= 3) {
        const int32_t sides = box_on_plane_side(minimums, maximums, plane);
        assert_true(sides >= 1 && sides <= 3); // in front, behind or both
        return sides;
    }
    if (plane->distance <= minimums[plane->type]) {
        return 1;
    }
    return plane->distance >= maximums[plane->type] ? 2 : 3;
}

// !!! if this is changed, it must be changed in asm_i386.h too !!!
typedef struct {
    clip_node_disk_t *clip_nodes;
    plane_memory_t *planes;
    int32_t clip_node_first;
    int32_t clip_node_last;
    vector_3_t clip_minimums;
    vector_3_t clip_maximums;
} hull_t;

#endif // MODEL_SHARED_H
