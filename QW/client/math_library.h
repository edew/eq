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
#ifndef MATH_LIBRARY_H
#define MATH_LIBRARY_H

#include <float.h>

// math_library.h

// False for NaN and the infinities: every ordered comparison with NaN is false.
[[nodiscard]] inline bool double_is_finite(double value) {
    return value >= -DBL_MAX && value <= DBL_MAX;
}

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
[[nodiscard]] inline double double_maximum(double first, double second) {
    return first > second ? first : second;
}

[[nodiscard]] inline double double_minimum(double first, double second) {
    return first < second ? first : second;
}

[[nodiscard]] inline bool float_is_exactly(float first, float second) {
    return first >= second && first <= second;
}

[[nodiscard]] inline bool float_is_exactly(double first, double second) {
    return first >= second && first <= second;
}

[[nodiscard]] inline bool float_is_not_a_number(float value) {
    return (*reinterpret_cast<int32_t *>(&value) & not_a_number_mask) == not_a_number_mask;
}

// Generic over the element types the engine mixes (float, double, short,
// int): each returns or stores exactly what the old macro expression did.
template <typename first_t, typename second_t>
[[nodiscard]] inline auto vector_dot(const first_t &x, const second_t &y) {
    return x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
}

template <typename first_t, typename second_t, typename result_t>
inline void vector_subtract(const first_t &first, const second_t &second, result_t &&result) {
    result[0] = first[0] - second[0];
    result[1] = first[1] - second[1];
    result[2] = first[2] - second[2];
}

template <typename first_t, typename second_t, typename result_t>
inline void vector_add(const first_t &first, const second_t &second, result_t &&result) {
    result[0] = first[0] + second[0];
    result[1] = first[1] + second[1];
    result[2] = first[2] + second[2];
}

template <typename first_t, typename second_t>
inline void vector_copy(const first_t &first, second_t &&second) {
    second[0] = first[0];
    second[1] = first[1];
    second[2] = first[2];
}

void vector_multiply_add(
    const vector_3_t vector_a, float scale, const vector_3_t vector_b, vector_3_t vector_c
);

[[nodiscard]] int32_t vector_compare(vector_3_t vector_1, vector_3_t vector_2);
[[nodiscard]] vector_component_t vector_length(const vector_3_t vector);
void vector_cross(const vector_3_t vector_1, const vector_3_t vector_2, vector_3_t cross);
[[nodiscard]] float vector_normalize(vector_3_t vector); // returns vector length
void vector_normalize_direction(
    vector_3_t vector
); // as vector_normalize, for callers that need only the direction
void vector_negate(vector_3_t vector);
void vector_scale(const vector_3_t input, vector_component_t scale, vector_3_t output);
[[nodiscard]] int32_t integer_log_2(int32_t value);

void render_concatenate_rotations(float input_1[3][3], float input_2[3][3], float output[3][3]);
void render_concatenate_transforms(float input_1[3][4], float input_2[3][4], float output[3][4]);

void floor_divide_modulo(
    double numerator, double denominator, int32_t *quotient, int32_t *remainder
);
[[nodiscard]] fixed_16_t color_24_to_16_invert(fixed_16_t value);
[[nodiscard]] fixed_16_t multiply_fixed_16_30(fixed_16_t multiplier, fixed_16_t multiplicand);
[[nodiscard]] int32_t greatest_common_divisor(int32_t index_1, int32_t index_2);

void angle_vectors(const vector_3_t angles, vector_3_t forward, vector_3_t right, vector_3_t up);
[[nodiscard]] int32_t box_on_plane_side(
    const vector_3_t entity_minimums, const vector_3_t entity_maximums, struct plane_memory_t *plane
);
[[nodiscard]] float angle_modulo(float first);

void rotate_point_around_vector(
    vector_3_t destination, const vector_3_t direction, const vector_3_t point, float degrees
);

#endif // MATH_LIBRARY_H
