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
// math_library.cpp -- math primitives

#include <math.h>
#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"

vector_3_t vector_3_origin = {0, 0, 0};
int32_t not_a_number_mask = 255 << 23;

/*-----------------------------------------------------------------*/

[[nodiscard]] static double degrees_to_radians(double first) {
    const double radians = (first * M_PI) / static_cast<double>(180.0F);
    return radians;
}

static void
project_point_on_plane(vector_3_t destination, const vector_3_t vector, const vector_3_t normal) {
    assert_true(destination != nullptr);
    assert_true(vector != nullptr && normal != nullptr);
    assert_true(vector_dot(normal, normal) > 0.0F);

    float inverse_denominator = 1.0F / vector_dot(normal, normal);

    float delta = vector_dot(normal, vector) * inverse_denominator;

    vector_3_t count;
    count[0] = normal[0] * inverse_denominator;
    count[1] = normal[1] * inverse_denominator;
    count[2] = normal[2] * inverse_denominator;

    destination[0] = vector[0] - delta * count[0];
    destination[1] = vector[1] - delta * count[1];
    destination[2] = vector[2] - delta * count[2];
}

/*
** assumes "src" is normalized
*/
static void perpendicular_vector(vector_3_t destination, const vector_3_t source) {
    assert_true(destination != nullptr && source != nullptr);
    assert_true(vector_dot(source, source) > 0.0F);
    float min_element = 1.0F;

    int32_t position;
    int32_t i;
    /*
	** find the smallest magnitude axially aligned vector
	*/
    for (position = 0, i = 0; i < 3; i++) {
        if (fabs(static_cast<double>(source[i])) < static_cast<double>(min_element)) {
            position = i;
            min_element = static_cast<float>(fabs(static_cast<double>(source[i])));
        }
    }
    vector_3_t temporary_vector;
    temporary_vector[0] = temporary_vector[1] = temporary_vector[2] = 0.0F;
    temporary_vector[position] = 1.0F;

    /*
	** project the point onto the plane defined by src
	*/
    project_point_on_plane(destination, temporary_vector, source);

    /*
	** normalize the result
	*/
    vector_normalize_direction(destination);
}

void rotate_point_around_vector(
    vector_3_t destination, const vector_3_t direction, const vector_3_t point, float degrees
) {
    assert_true(destination != nullptr);
    assert_true(direction != nullptr && point != nullptr);
    float matrix[3][3];
    float matrix_inverse[3][3];
    float z_rotation[3][3];
    float temporary_matrix[3][3];
    float rotation[3][3];
    int32_t i;
    vector_3_t right;
    vector_3_t up_vector;
    vector_3_t forward;

    forward[0] = direction[0];
    forward[1] = direction[1];
    forward[2] = direction[2];

    perpendicular_vector(right, direction);
    // NOLINTNEXTLINE(readability-suspicious-call-argument): right x forward = up, the order is the definition
    vector_cross(right, forward, up_vector);

    matrix[0][0] = right[0];
    matrix[1][0] = right[1];
    matrix[2][0] = right[2];

    matrix[0][1] = up_vector[0];
    matrix[1][1] = up_vector[1];
    matrix[2][1] = up_vector[2];

    matrix[0][2] = forward[0];
    matrix[1][2] = forward[1];
    matrix[2][2] = forward[2];

    memory_copy(matrix_inverse, matrix, sizeof(matrix_inverse));

    matrix_inverse[0][1] = matrix[1][0];
    matrix_inverse[0][2] = matrix[2][0];
    matrix_inverse[1][0] = matrix[0][1];
    matrix_inverse[1][2] = matrix[2][1];
    matrix_inverse[2][0] = matrix[0][2];
    matrix_inverse[2][1] = matrix[1][2];

    memory_set(z_rotation, 0, sizeof(z_rotation));
    z_rotation[0][0] = z_rotation[1][1] = z_rotation[2][2] = 1.0F;

    z_rotation[0][0] = static_cast<float>(cos(degrees_to_radians(static_cast<double>(degrees))));
    z_rotation[0][1] = static_cast<float>(sin(degrees_to_radians(static_cast<double>(degrees))));
    z_rotation[1][0] = static_cast<float>(-sin(degrees_to_radians(static_cast<double>(degrees))));
    z_rotation[1][1] = static_cast<float>(cos(degrees_to_radians(static_cast<double>(degrees))));

    render_concatenate_rotations(matrix, z_rotation, temporary_matrix);
    render_concatenate_rotations(temporary_matrix, matrix_inverse, rotation);

    for (i = 0; i < 3; i++) {
        destination[i] =
            rotation[i][0] * point[0] + rotation[i][1] * point[1] + rotation[i][2] * point[2];
    }
}

/*-----------------------------------------------------------------*/

float angle_modulo(float first) {
    // The scaled angle becomes a 32 bit integer number of 1/65536 turns. A
    // scaled value outside that range (or not a number) converts to the
    // x86 "integer indefinite", INT32_MIN, which is 0 turns after the mask;
    // a huge angle from a console variable is valid input, so it is not
    // asserted away.
    const double scaled = static_cast<double>(first) * (65536 / 360.0);
    const int32_t turns = (scaled > -2147483648.0 && scaled < 2147483648.0)
                              ? static_cast<int32_t>(scaled)
                              : INT32_MIN;
    first = static_cast<float>((360.0 / 65536) * (turns & 65535));
    assert_true(first >= 0.0F && first < 360.0F);
    return first;
}

/*
==================
box_on_plane_side

Returns 1, 2, or 1 + 2
==================
*/
int32_t box_on_plane_side(
    const vector_3_t entity_minimums, const vector_3_t entity_maximums, plane_memory_t *plane
) {
    assert_true(entity_minimums != nullptr && entity_maximums != nullptr);
    assert_true(plane != nullptr);
    assert_true(plane->sign_bits < 8);
    // general case: each axis takes the box corner that is farthest along
    // the normal for distance_1 and the nearest for distance_2
    float corner_1[3];
    float corner_2[3];
    for (int32_t axis = 0; axis < 3; axis++) {
        const bool negative = (plane->sign_bits & (1U << axis)) != 0;
        corner_1[axis] = negative ? entity_minimums[axis] : entity_maximums[axis];
        corner_2[axis] = negative ? entity_maximums[axis] : entity_minimums[axis];
    }
    const float distance_1 = plane->normal[0] * corner_1[0] + plane->normal[1] * corner_1[1] +
                             plane->normal[2] * corner_1[2];
    const float distance_2 = plane->normal[0] * corner_2[0] + plane->normal[1] * corner_2[1] +
                             plane->normal[2] * corner_2[2];

    int32_t sides = 0;
    if (distance_1 >= plane->distance) {
        sides = 1;
    }
    if (distance_2 < plane->distance) {
        sides |= 2;
    }

    assert_true(sides >= 0 && sides <= 3);
    return sides;
}

void angle_vectors(const vector_3_t angles, vector_3_t forward, vector_3_t right, vector_3_t up) {
    assert_true(angles != nullptr && forward != nullptr);
    assert_true(right != nullptr && up != nullptr);

    float angle = static_cast<float>(static_cast<double>(angles[ANGLE_YAW]) * (M_PI * 2 / 360));
    float sin_yaw = static_cast<float>(sin(static_cast<double>(angle)));
    float cos_yaw = static_cast<float>(cos(static_cast<double>(angle)));
    angle = static_cast<float>(static_cast<double>(angles[ANGLE_PITCH]) * (M_PI * 2 / 360));
    float sin_pitch = static_cast<float>(sin(static_cast<double>(angle)));
    float cos_pitch = static_cast<float>(cos(static_cast<double>(angle)));
    angle = static_cast<float>(static_cast<double>(angles[ANGLE_ROLL]) * (M_PI * 2 / 360));
    float sin_roll = static_cast<float>(sin(static_cast<double>(angle)));
    float cos_roll = static_cast<float>(cos(static_cast<double>(angle)));

    forward[0] = cos_pitch * cos_yaw;
    forward[1] = cos_pitch * sin_yaw;
    forward[2] = -sin_pitch;
    right[0] = (-1 * sin_roll * sin_pitch * cos_yaw + -1 * cos_roll * -sin_yaw);
    right[1] = (-1 * sin_roll * sin_pitch * sin_yaw + -1 * cos_roll * cos_yaw);
    right[2] = -1 * sin_roll * cos_pitch;
    up[0] = (cos_roll * sin_pitch * cos_yaw + -sin_roll * -sin_yaw);
    up[1] = (cos_roll * sin_pitch * sin_yaw + -sin_roll * cos_yaw);
    assert_true(forward[2] >= -1.0F && forward[2] <= 1.0F);
    up[2] = cos_roll * cos_pitch;
}

int32_t vector_compare(vector_3_t vector_1, vector_3_t vector_2) {
    assert_true(vector_1 != nullptr);
    assert_true(vector_2 != nullptr);

    for (int32_t i = 0; i < 3; i++) {
        if (!float_is_exactly(vector_1[i], vector_2[i])) {
            return 0;
        }
    }

    return 1;
}

void vector_multiply_add(
    const vector_3_t vector_a, float scale, const vector_3_t vector_b, vector_3_t vector_c
) {
    assert_true(vector_a != nullptr && vector_b != nullptr);
    assert_true(vector_c != nullptr);
    vector_c[0] = vector_a[0] + scale * vector_b[0];
    vector_c[1] = vector_a[1] + scale * vector_b[1];
    vector_c[2] = vector_a[2] + scale * vector_b[2];
}

void vector_cross(const vector_3_t vector_1, const vector_3_t vector_2, vector_3_t cross) {
    assert_true(vector_1 != nullptr && vector_2 != nullptr);
    assert_true(cross != nullptr && cross != vector_1 && cross != vector_2);
    cross[0] = vector_1[1] * vector_2[2] - vector_1[2] * vector_2[1];
    cross[1] = vector_1[2] * vector_2[0] - vector_1[0] * vector_2[2];
    cross[2] = vector_1[0] * vector_2[1] - vector_1[1] * vector_2[0];
}

double sqrt(double x);

vector_component_t vector_length(const vector_3_t vector) {
    assert_true(vector != nullptr);

    float length = 0;
    for (int32_t i = 0; i < 3; i++) {
        length += vector[i] * vector[i];
    }
    length = static_cast<float>(sqrt(static_cast<double>(length))); // FIXME

    assert_true(length >= 0.0F);
    return length;
}

void vector_normalize_direction(vector_3_t vector) {
    assert_true(vector != nullptr);
    // vector_normalize returns the length the vector had; here only the unit
    // direction it leaves in place is wanted, so the length is dropped once,
    // in this function, rather than at every such call.
    (void)vector_normalize(vector);
    assert_true(vector_dot(vector, vector) <= 1.001F);
}

float vector_normalize(vector_3_t vector) {
    assert_true(vector != nullptr);

    float length = vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2];
    length = static_cast<float>(sqrt(static_cast<double>(length))); // FIXME

    if (static_cast<bool>(length)) {
        float length_inverse = 1 / length;
        vector[0] *= length_inverse;
        vector[1] *= length_inverse;
        vector[2] *= length_inverse;
    }

    assert_true(length >= 0.0F);
    return length;
}

void vector_negate(vector_3_t vector) {
    assert_true(vector != nullptr);
    vector[0] = -vector[0];
    vector[1] = -vector[1];
    vector[2] = -vector[2];
}

void vector_scale(const vector_3_t input, vector_component_t scale, vector_3_t output) {
    assert_true(input != nullptr && output != nullptr);
    output[0] = input[0] * scale;
    output[1] = input[1] * scale;
    output[2] = input[2] * scale;
}

int32_t integer_log_2(int32_t value) {
    assert_true(value > 0);
    int32_t answer = 0;
    for (int32_t iteration = 0; loop_iteration_check(
             (value >>= 1) != 0, iteration, static_cast<int32_t>(sizeof(value) * 8)
         );
         iteration++) {
        answer++;
    }
    assert_true(answer >= 0 && answer < 31);
    return answer;
}

/*
================
render_concatenate_rotations
================
*/
void render_concatenate_rotations(float input_1[3][3], float input_2[3][3], float output[3][3]) {
    assert_true(input_1 != nullptr && input_2 != nullptr);
    assert_true(output != nullptr && output != input_1 && output != input_2);
    output[0][0] = input_1[0][0] * input_2[0][0] + input_1[0][1] * input_2[1][0] +
                   input_1[0][2] * input_2[2][0];
    output[0][1] = input_1[0][0] * input_2[0][1] + input_1[0][1] * input_2[1][1] +
                   input_1[0][2] * input_2[2][1];
    output[0][2] = input_1[0][0] * input_2[0][2] + input_1[0][1] * input_2[1][2] +
                   input_1[0][2] * input_2[2][2];
    output[1][0] = input_1[1][0] * input_2[0][0] + input_1[1][1] * input_2[1][0] +
                   input_1[1][2] * input_2[2][0];
    output[1][1] = input_1[1][0] * input_2[0][1] + input_1[1][1] * input_2[1][1] +
                   input_1[1][2] * input_2[2][1];
    output[1][2] = input_1[1][0] * input_2[0][2] + input_1[1][1] * input_2[1][2] +
                   input_1[1][2] * input_2[2][2];
    output[2][0] = input_1[2][0] * input_2[0][0] + input_1[2][1] * input_2[1][0] +
                   input_1[2][2] * input_2[2][0];
    output[2][1] = input_1[2][0] * input_2[0][1] + input_1[2][1] * input_2[1][1] +
                   input_1[2][2] * input_2[2][1];
    output[2][2] = input_1[2][0] * input_2[0][2] + input_1[2][1] * input_2[1][2] +
                   input_1[2][2] * input_2[2][2];
}

/*
================
render_concatenate_transforms
================
*/
void render_concatenate_transforms(float input_1[3][4], float input_2[3][4], float output[3][4]) {
    assert_true(input_1 != nullptr && input_2 != nullptr);
    assert_true(output != nullptr && output != input_1 && output != input_2);
    output[0][0] = input_1[0][0] * input_2[0][0] + input_1[0][1] * input_2[1][0] +
                   input_1[0][2] * input_2[2][0];
    output[0][1] = input_1[0][0] * input_2[0][1] + input_1[0][1] * input_2[1][1] +
                   input_1[0][2] * input_2[2][1];
    output[0][2] = input_1[0][0] * input_2[0][2] + input_1[0][1] * input_2[1][2] +
                   input_1[0][2] * input_2[2][2];
    output[0][3] = input_1[0][0] * input_2[0][3] + input_1[0][1] * input_2[1][3] +
                   input_1[0][2] * input_2[2][3] + input_1[0][3];
    output[1][0] = input_1[1][0] * input_2[0][0] + input_1[1][1] * input_2[1][0] +
                   input_1[1][2] * input_2[2][0];
    output[1][1] = input_1[1][0] * input_2[0][1] + input_1[1][1] * input_2[1][1] +
                   input_1[1][2] * input_2[2][1];
    output[1][2] = input_1[1][0] * input_2[0][2] + input_1[1][1] * input_2[1][2] +
                   input_1[1][2] * input_2[2][2];
    output[1][3] = input_1[1][0] * input_2[0][3] + input_1[1][1] * input_2[1][3] +
                   input_1[1][2] * input_2[2][3] + input_1[1][3];
    output[2][0] = input_1[2][0] * input_2[0][0] + input_1[2][1] * input_2[1][0] +
                   input_1[2][2] * input_2[2][0];
    output[2][1] = input_1[2][0] * input_2[0][1] + input_1[2][1] * input_2[1][1] +
                   input_1[2][2] * input_2[2][1];
    output[2][2] = input_1[2][0] * input_2[0][2] + input_1[2][1] * input_2[1][2] +
                   input_1[2][2] * input_2[2][2];
    output[2][3] = input_1[2][0] * input_2[0][3] + input_1[2][1] * input_2[1][3] +
                   input_1[2][2] * input_2[2][3] + input_1[2][3];
}

/*
===================
floor_divide_modulo

Returns mathematically correct (floor-based) quotient and remainder for
numer and denom, both of which should contain no fractional part. The
quotient must fit in 32 bits.
====================
*/

void floor_divide_modulo(
    double numerator, double denominator, int32_t *quotient, int32_t *remainder
) {
    assert_true(quotient != nullptr && remainder != nullptr);
    int32_t quotient_floor;
    int32_t result;
    double x;

    if (denominator <= 0.0) {
        system_error("FloorDivMod: bad denominator %f\n", denominator);
    }

    //	if ((floor(numer) != numer) || (floor(denom) != denom))
    //		system_error ("floor_divide_modulo: non-integer numer or denom %f %f\n",
    //				numer, denom);

    if (numerator >= 0.0) {
        x = floor(numerator / denominator);
        quotient_floor = static_cast<int32_t>(x);
        result = static_cast<int32_t>(floor(numerator - (x * denominator)));
    } else {
        //
        // perform operations with positive values, and fix mod to make floor-based
        //
        x = floor(-numerator / denominator);
        quotient_floor = -static_cast<int32_t>(x);
        result = static_cast<int32_t>(floor(-numerator - (x * denominator)));
        if (result != 0) {
            quotient_floor--;
            result = static_cast<int32_t>(denominator) - result;
        }
    }

    assert_true(result >= 0 && result < static_cast<int32_t>(denominator));
    *quotient = quotient_floor;
    *remainder = result;
}

/*
===================
greatest_common_divisor
====================
*/
int32_t greatest_common_divisor(int32_t index_1, int32_t index_2) {
    assert_true(index_1 >= 0);
    assert_true(index_2 >= 0);
    int32_t step;

    // Euclid's algorithm: the smaller operand at least halves every two
    // steps, so 64 steps cover any pair of ints.
    for (step = 0; step < 64; step++) {
        if (index_1 > index_2) {
            if (index_2 == 0) {
                return index_1;
            }
            int32_t next = index_1 % index_2;
            index_1 = index_2;
            index_2 = next;
        } else {
            if (index_1 == 0) {
                return index_2;
            }
            index_2 = index_2 % index_1;
        }
    }
    system_error("GreatestCommonDivisor: no result after %d steps", step);
}

// TODO: move to nonintel.c

/*
===================
color_24_to_16_invert

Inverts an 8.24 value to a 16.16 value
====================
*/

fixed_16_t color_24_to_16_invert(fixed_16_t value) {
    assert_true(value >= 0);
    if (value < 256) {
        return (static_cast<fixed_16_t>(0xFFFFFFFF));
    }

    return static_cast<fixed_16_t>(
        // NOLINTNEXTLINE(bugprone-incorrect-roundings): round-half-up of a non-negative value, as the original computed it
        (static_cast<double>(0x10000) * static_cast<double>(0x1000000) /
         static_cast<double>(value)) +
        0.5
    );
}
