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
// progs_access.h -- typed access to edicts and progs globals by byte or float
// offset, and the conversions between edict pointers and progs.dat offsets.
// It needs both progs.h and server.h, so it comes after them.

#ifndef PROGS_ACCESS_H
#define PROGS_ACCESS_H

[[nodiscard]] inline edict_t *edict_next(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_edict_size > 0);
    return reinterpret_cast<edict_t *>(reinterpret_cast<uint8_t *>(edict) + progs_edict_size);
}

// the byte offset of an edict from the first one, as progs.dat stores it
[[nodiscard]] inline int32_t edict_to_progs(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(server.edicts != nullptr);
    const int32_t offset = static_cast<int32_t>(
        reinterpret_cast<uint8_t *>(edict) - reinterpret_cast<uint8_t *>(server.edicts)
    );
    assert_true(offset >= 0 && offset < EDICTS_MAX * progs_edict_size);
    return offset;
}

[[nodiscard]] inline edict_t *progs_to_edict(int32_t offset) {
    // an edict offset out of the progs is untrusted: it must lie inside the edict array
    assert_true(server.edicts != nullptr);
    assert_true(offset >= 0 && offset < EDICTS_MAX * progs_edict_size);
    return reinterpret_cast<edict_t *>(reinterpret_cast<uint8_t *>(server.edicts) + offset);
}

//============================================================================

// The progs global at a float offset, read as a float, an integer, an edict, an
// edict number, a string or a vector.
[[nodiscard]] inline float progs_global_float_get(int32_t offset) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    return progs_globals[offset];
}

inline void progs_global_float_set(int32_t offset, float value) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    progs_globals[offset] = value;
}

[[nodiscard]] inline int32_t progs_global_integer_get(int32_t offset) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    return *reinterpret_cast<int32_t *>(&progs_globals[offset]);
}

inline void progs_global_integer_set(int32_t offset, int32_t value) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    *reinterpret_cast<int32_t *>(&progs_globals[offset]) = value;
}

[[nodiscard]] inline edict_t *progs_global_edict_get(int32_t offset) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    return progs_to_edict(progs_global_integer_get(offset));
}

[[nodiscard]] inline int32_t progs_global_edict_number_get(int32_t offset) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    return edict_to_number(progs_global_edict_get(offset));
}

[[nodiscard]] inline float *progs_global_vector_get(int32_t offset) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset + 2 < progs->globals_count); // a vector is three words
    return &progs_globals[offset];
}

[[nodiscard]] inline const char *progs_global_string_get(int32_t offset) {
    assert_true(progs_globals != nullptr);
    assert_true(offset >= 0 && offset < progs->globals_count);
    return progs_string_get(*reinterpret_cast<string_offset_t *>(&progs_globals[offset]));
}

// the edict field at a float offset, read as a string
[[nodiscard]] inline const char *edict_string_get(edict_t *edict, int32_t offset) {
    assert_true(edict != nullptr);
    assert_true(offset >= 0 && offset < progs->entity_fields);
    float *field = &reinterpret_cast<float *>(&edict->v)[offset];
    return progs_string_get(*reinterpret_cast<string_offset_t *>(field));
}

#endif // PROGS_ACCESS_H
