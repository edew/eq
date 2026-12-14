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
// math_library.h

#ifndef MATH_LIBRARY_H
#define MATH_LIBRARY_H

#include <float.h>
#include <stdint.h>

#include "assertion.h"

// The engine's random numbers: the C library generator, whose sequence the
// recorded demos and the golden runs depend on.
[[nodiscard]] int32_t random_integer(void);

typedef float vector_component_t;
typedef vector_component_t vector_3_t[3];
typedef vector_component_t vector_5_t[5];

typedef int32_t fixed_4_t;
typedef int32_t fixed_8_t;
typedef int32_t fixed_16_t;

struct plane_memory_t;

extern vector_3_t vector_3_origin;
extern int32_t not_a_number_mask;

// Bit-exact float equality, spelled so that -Wfloat-equal stays on for
// everything else. Only for the few places where "the same float" really is
// the question: a cached copy compared against its source (change detection),
// engine sentinels that are assigned exact constants (trace.fraction == 1),
// and QuakeC enum fields, which the progs VM can only store as floats.
// Same result as ==, including false for NaN.
[[nodiscard]] inline bool float_is_exactly(float value_1, float value_2) {
    // a NaN or an infinity in a compared value is corrupt data (a bad file or progs)
    assert_true(value_1 >= -FLT_MAX && value_1 <= FLT_MAX);
    assert_true(value_2 >= -FLT_MAX && value_2 <= FLT_MAX);
    return value_1 >= value_2 && value_1 <= value_2;
}

[[nodiscard]] inline bool float_is_exactly(double value_1, double value_2) {
    assert_true(value_1 >= -DBL_MAX && value_1 <= DBL_MAX);
    assert_true(value_2 >= -DBL_MAX && value_2 <= DBL_MAX);
    return value_1 >= value_2 && value_1 <= value_2;
}

[[nodiscard]] inline bool float_is_not_a_number(float value) {
    assert_true(not_a_number_mask == 255 << 23); // set once by its initializer, never changed
    return ((*reinterpret_cast<int32_t *>(&value)) & not_a_number_mask) == not_a_number_mask;
}

// Generic over the element types the engine mixes (float, double, short,
// int): each returns or stores exactly what the old macro expression did.
template <typename first_type, typename second_type>
[[nodiscard]] inline auto vector_dot(const first_type &vector_1, const second_type &vector_2) {
    vector_operand_check(vector_1);
    vector_operand_check(vector_2);
    return vector_1[0] * vector_2[0] + vector_1[1] * vector_2[1] + vector_1[2] * vector_2[2];
}

template <typename first_type, typename second_type, typename third_type>
inline void
vector_subtract(const first_type &source_1, const second_type &source_2, third_type &&destination) {
    vector_operand_check(source_1);
    vector_operand_check(source_2);
    vector_operand_check(destination);
    destination[0] = source_1[0] - source_2[0];
    destination[1] = source_1[1] - source_2[1];
    destination[2] = source_1[2] - source_2[2];
}

template <typename first_type, typename second_type, typename third_type>
inline void
vector_add(const first_type &source_1, const second_type &source_2, third_type &&destination) {
    vector_operand_check(source_1);
    vector_operand_check(source_2);
    vector_operand_check(destination);
    destination[0] = source_1[0] + source_2[0];
    destination[1] = source_1[1] + source_2[1];
    destination[2] = source_1[2] + source_2[2];
}

template <typename first_type, typename second_type>
inline void vector_copy(const first_type &source, second_type &&destination) {
    vector_operand_check(source);
    vector_operand_check(destination);
    destination[0] = source[0];
    destination[1] = source[1];
    destination[2] = source[2];
}

void vector_multiply_add(
    const vector_3_t vector_a, float scale, const vector_3_t vector_b, vector_3_t vector_c
);

[[nodiscard]] int32_t vector_compare(vector_3_t vector_1, vector_3_t vector_2);
[[nodiscard]] vector_component_t vector_length(vector_3_t vector);
void vector_cross(const vector_3_t vector_1, const vector_3_t vector_2, vector_3_t cross);
[[nodiscard]] float vector_normalize(vector_3_t vector); // returns vector length
void vector_negate(vector_3_t vector);
void vector_scale(const vector_3_t input, vector_component_t scale, vector_3_t output);
[[nodiscard]] int32_t integer_log_2(int32_t value);

void render_concatenate_rotations(float input_1[3][3], float input_2[3][3], float output[3][3]);
void render_concatenate_transforms(float input_1[3][4], float input_2[3][4], float output[3][4]);

void floor_divide_modulo(
    double numerator, double denominator, int32_t *quotient, int32_t *remainder
);
[[nodiscard]] fixed_16_t color_24_to_16_invert(fixed_16_t value);
[[nodiscard]] int32_t greatest_common_divisor(int32_t index_1, int32_t index_2);

void angle_vectors(const vector_3_t angles, vector_3_t forward, vector_3_t right, vector_3_t up);
[[nodiscard]] int32_t box_on_plane_side(
    const vector_3_t entity_minimums, const vector_3_t entity_maximums, struct plane_memory_t *value
);
[[nodiscard]] float angle_modulo(float angle);

void rotate_point_around_vector(
    vector_3_t destination, const vector_3_t direction, const vector_3_t point, float degrees
);

#endif
