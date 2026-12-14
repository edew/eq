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
#include <stdlib.h>
#include "quake_definitions.h"

[[nodiscard]] int32_t random_integer(void) {
    // The C library's rand(): the demos and golden runs depend on its sequence.
    // NOLINTNEXTLINE(cert-msc30-c,cert-msc50-cpp)
    return rand();
}

vector_3_t vector_3_origin = {0, 0, 0};
int32_t not_a_number_mask = 255 << 23;

/*-----------------------------------------------------------------*/

[[nodiscard]] static double degrees_to_radians(double value) {
    assert_true(__builtin_isfinite(value) != 0);

    const double radians = (value * M_PI) / static_cast<double>(180.0F);
    // pi / 180 is less than one: converting never makes the magnitude larger
    assert_true(__builtin_fabs(radians) <= __builtin_fabs(value));
    return radians;
}

static void
project_point_on_plane(vector_3_t destination, const vector_3_t point, const vector_3_t normal) {
    assert_true(destination != nullptr);
    assert_true(point != nullptr);
    assert_true(normal != nullptr);

    float distance;
    vector_3_t normal_2;
    float inverse_denominator;

    inverse_denominator = 1.0F / vector_dot(normal, normal);

    distance = vector_dot(normal, point) * inverse_denominator;

    normal_2[0] = normal[0] * inverse_denominator;
    normal_2[1] = normal[1] * inverse_denominator;
    normal_2[2] = normal[2] * inverse_denominator;

    destination[0] = point[0] - distance * normal_2[0];
    destination[1] = point[1] - distance * normal_2[1];
    destination[2] = point[2] - distance * normal_2[2];
}

/*
** assumes "src" is normalized
*/
static void perpendicular_vector(vector_3_t destination, const vector_3_t source) {
    assert_true(destination != nullptr);
    assert_true(source != nullptr);

    int32_t position;
    int32_t i;
    float min_element = 1.0F;
    vector_3_t temporary_vector;

    /*
	** find the smallest magnitude axially aligned vector
	*/
    for (position = 0, i = 0; i < 3; i++) {
        if (fabs(static_cast<double>(source[i])) < static_cast<double>(min_element)) {
            position = i;
            min_element = static_cast<float>(fabs(static_cast<double>(source[i])));
        }
    }
    temporary_vector[0] = temporary_vector[1] = temporary_vector[2] = 0.0F;
    temporary_vector[position] = 1.0F;

    /*
	** project the point onto the plane defined by src
	*/
    project_point_on_plane(destination, temporary_vector, source);

    /*
	** normalize the result
	*/
    // only the direction is needed, not the length
    (void)vector_normalize(destination);
}

static void matrix_z_rotation_build(float (&z_rotation)[3][3], float degrees) {
    assert_true(degrees > -1e9F);
    assert_true(isfinite(degrees));
    // the result is the destination pointer
    (void)memset(z_rotation, 0, sizeof(z_rotation));
    z_rotation[0][0] = z_rotation[1][1] = z_rotation[2][2] = 1.0F;

    z_rotation[0][0] = static_cast<float>(cos(degrees_to_radians(static_cast<double>(degrees))));
    z_rotation[0][1] = static_cast<float>(sin(degrees_to_radians(static_cast<double>(degrees))));
    z_rotation[1][0] = static_cast<float>(-sin(degrees_to_radians(static_cast<double>(degrees))));
    z_rotation[1][1] = static_cast<float>(cos(degrees_to_radians(static_cast<double>(degrees))));
}

void rotate_point_around_vector(
    vector_3_t destination, const vector_3_t direction, const vector_3_t point, float degrees
) {
    assert_true(destination != nullptr);
    assert_true(direction != nullptr);
    assert_true(point != nullptr);

    float matrix[3][3];
    float matrix_inverse[3][3];
    float z_rotation[3][3];
    float temporary_matrix[3][3];
    float rotation[3][3];
    vector_3_t right;
    vector_3_t up_vector;
    vector_3_t forward;

    forward[0] = direction[0];
    forward[1] = direction[1];
    forward[2] = direction[2];

    perpendicular_vector(right, direction);
    // The arguments are in the order the operation needs.
    // NOLINTNEXTLINE(readability-suspicious-call-argument)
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

    // the result is the destination pointer
    (void)memcpy(matrix_inverse, matrix, sizeof(matrix_inverse));

    matrix_inverse[0][1] = matrix[1][0];
    matrix_inverse[0][2] = matrix[2][0];
    matrix_inverse[1][0] = matrix[0][1];
    matrix_inverse[1][2] = matrix[2][1];
    matrix_inverse[2][0] = matrix[0][2];
    matrix_inverse[2][1] = matrix[1][2];

    matrix_z_rotation_build(z_rotation, degrees);

    render_concatenate_rotations(matrix, z_rotation, temporary_matrix);
    render_concatenate_rotations(temporary_matrix, matrix_inverse, rotation);

    for (int32_t i = 0; i < 3; i++) {
        destination[i] =
            rotation[i][0] * point[0] + rotation[i][1] * point[1] + rotation[i][2] * point[2];
    }
}

/*-----------------------------------------------------------------*/

[[nodiscard]] float angle_modulo(float angle) {
    // The scaled angle becomes a 32 bit integer number of 1/65536 turns. A
    // scaled value outside that range (or not a number) converts to the
    // x86 "integer indefinite", INT32_MIN, which is 0 turns after the mask;
    // a huge angle from a console variable is valid input, so it is not
    // asserted away.
    const double scaled = static_cast<double>(angle) * (65536 / 360.0);
    const int32_t turns = (scaled > -2147483648.0 && scaled < 2147483648.0)
                              ? static_cast<int32_t>(scaled)
                              : INT32_MIN;
    angle = static_cast<float>((360.0 / 65536) * (turns & 65535));
    assert_true(angle >= 0.0F);
    assert_true(angle < 360.0F);
    return angle;
}

/*
==================
box_on_plane_side

Returns 1, 2, or 1 + 2
==================
*/
[[nodiscard]] int32_t box_on_plane_side(
    const vector_3_t entity_minimums, const vector_3_t entity_maximums, plane_memory_t *value
) {
    assert_true(entity_minimums != nullptr);
    assert_true(entity_maximums != nullptr);
    assert_true(value != nullptr);

    if (value->sign_bits > 7) {
        system_error("BoxOnPlaneSide:  Bad signbits");
    }

    // general case: the sign bits tell which corner of the box is the nearest to the plane
    const int32_t bits = value->sign_bits;
    float distance_1 = value->normal[0] * ((bits & 1) ? entity_minimums[0] : entity_maximums[0]) +
                       value->normal[1] * ((bits & 2) ? entity_minimums[1] : entity_maximums[1]) +
                       value->normal[2] * ((bits & 4) ? entity_minimums[2] : entity_maximums[2]);
    float distance_2 = value->normal[0] * ((bits & 1) ? entity_maximums[0] : entity_minimums[0]) +
                       value->normal[1] * ((bits & 2) ? entity_maximums[1] : entity_minimums[1]) +
                       value->normal[2] * ((bits & 4) ? entity_maximums[2] : entity_minimums[2]);

    int32_t sides = 0;
    if (distance_1 >= value->distance) {
        sides = 1;
    }
    if (distance_2 < value->distance) {
        sides |= 2;
    }

    return sides;
}

void angle_vectors(const vector_3_t angles, vector_3_t forward, vector_3_t right, vector_3_t up) {
    assert_true(angles != nullptr);
    assert_true(forward != nullptr);
    assert_true(right != nullptr);
    assert_true(up != nullptr);

    float angle;
    float roll_sine;
    float pitch_sine;
    float yaw_sine;
    float roll_cosine;
    float pitch_cosine;
    float center_y;

    angle = static_cast<float>(static_cast<double>(angles[ANGLE_YAW]) * (M_PI * 2 / 360));
    yaw_sine = static_cast<float>(sin(static_cast<double>(angle)));
    center_y = static_cast<float>(cos(static_cast<double>(angle)));
    angle = static_cast<float>(static_cast<double>(angles[ANGLE_PITCH]) * (M_PI * 2 / 360));
    pitch_sine = static_cast<float>(sin(static_cast<double>(angle)));
    pitch_cosine = static_cast<float>(cos(static_cast<double>(angle)));
    angle = static_cast<float>(static_cast<double>(angles[ANGLE_ROLL]) * (M_PI * 2 / 360));
    roll_sine = static_cast<float>(sin(static_cast<double>(angle)));
    roll_cosine = static_cast<float>(cos(static_cast<double>(angle)));

    forward[0] = pitch_cosine * center_y;
    forward[1] = pitch_cosine * yaw_sine;
    forward[2] = -pitch_sine;
    right[0] = (-1 * roll_sine * pitch_sine * center_y + -1 * roll_cosine * -yaw_sine);
    right[1] = (-1 * roll_sine * pitch_sine * yaw_sine + -1 * roll_cosine * center_y);
    right[2] = -1 * roll_sine * pitch_cosine;
    up[0] = (roll_cosine * pitch_sine * center_y + -roll_sine * -yaw_sine);
    up[1] = (roll_cosine * pitch_sine * yaw_sine + -roll_sine * center_y);
    up[2] = roll_cosine * pitch_cosine;
}

[[nodiscard]] int32_t vector_compare(vector_3_t vector_1, vector_3_t vector_2) {
    assert_true(vector_1 != nullptr);
    assert_true(vector_2 != nullptr);

    int32_t i;

    for (i = 0; i < 3; i++) {
        if (!float_is_exactly(vector_1[i], vector_2[i])) {
            return 0;
        }
    }

    return 1;
}

void vector_multiply_add(
    const vector_3_t vector_a, float scale, const vector_3_t vector_b, vector_3_t vector_c
) {
    assert_true(vector_a != nullptr);
    assert_true(vector_b != nullptr);
    assert_true(vector_c != nullptr);

    vector_c[0] = vector_a[0] + scale * vector_b[0];
    vector_c[1] = vector_a[1] + scale * vector_b[1];
    vector_c[2] = vector_a[2] + scale * vector_b[2];
}

void vector_cross(const vector_3_t vector_1, const vector_3_t vector_2, vector_3_t cross) {
    assert_true(vector_1 != nullptr);
    assert_true(vector_2 != nullptr);
    assert_true(cross != nullptr);

    cross[0] = vector_1[1] * vector_2[2] - vector_1[2] * vector_2[1];
    cross[1] = vector_1[2] * vector_2[0] - vector_1[0] * vector_2[2];
    cross[2] = vector_1[0] * vector_2[1] - vector_1[1] * vector_2[0];
}

[[nodiscard]] vector_component_t vector_length(vector_3_t vector) {
    assert_true(vector != nullptr);
    assert_true(__builtin_isfinite(vector[0]) != 0);

    int32_t i;
    float length;

    length = 0;
    for (i = 0; i < 3; i++) {
        length += vector[i] * vector[i];
    }
    length = static_cast<float>(sqrt(static_cast<double>(length))); // FIXME

    assert_true(length >= 0.0F);
    return length;
}

[[nodiscard]] float vector_normalize(vector_3_t vector) {
    assert_true(vector != nullptr);
    assert_true(__builtin_isfinite(vector[0]) != 0);

    float length;
    float inverse_length;

    length = vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2];
    length = static_cast<float>(sqrt(static_cast<double>(length))); // FIXME

    if (static_cast<bool>(length)) {
        inverse_length = 1 / length;
        vector[0] *= inverse_length;
        vector[1] *= inverse_length;
        vector[2] *= inverse_length;
    }

    assert_true(length >= 0.0F);
    return length;
}

void vector_negate(vector_3_t vector) {
    assert_true(vector != nullptr);
    assert_true(__builtin_isfinite(vector[0]) != 0);
    assert_true(__builtin_isfinite(vector[1]) != 0);

    vector[0] = -vector[0];
    vector[1] = -vector[1];
    vector[2] = -vector[2];
}

void vector_scale(const vector_3_t input, vector_component_t scale, vector_3_t output) {
    assert_true(input != nullptr);
    assert_true(output != nullptr);

    output[0] = input[0] * scale;
    output[1] = input[1] * scale;
    output[2] = input[2] * scale;
}

[[nodiscard]] int32_t integer_log_2(int32_t value) {
    // the logarithm of zero or of a negative number does not exist
    assert_true(value > 0);

    int32_t answer = 0;
    // an int32_t has 31 bits below the sign
    for (int32_t shifts = 0; shifts < 32; shifts++) {
        value >>= 1;
        if (!value) {
            break;
        }
        answer++;
    }
    assert_true(answer >= 0);
    assert_true(answer <= 30);
    return answer;
}

/*
================
render_concatenate_rotations
================
*/
void render_concatenate_rotations(float input_1[3][3], float input_2[3][3], float output[3][3]) {
    assert_true(input_1 != nullptr);
    assert_true(input_2 != nullptr);
    assert_true(output != nullptr);
    // the destination may not be one of the sources: the products read both while writing
    assert_true(output != input_1);
    assert_true(output != input_2);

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
    assert_true(input_1 != nullptr);
    assert_true(input_2 != nullptr);
    assert_true(output != nullptr);
    // the destination may not be one of the sources: the products read both while writing
    assert_true(output != input_1);
    assert_true(output != input_2);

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
    assert_true(quotient != nullptr);
    assert_true(remainder != nullptr);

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

    *quotient = quotient_floor;
    *remainder = result;
}

/*
===================
greatest_common_divisor
====================
*/
[[nodiscard]] int32_t greatest_common_divisor(int32_t index_1, int32_t index_2) {
    // the remainder of a negative operand would be negative
    assert_true(index_1 >= 0);
    assert_true(index_2 >= 0);

    int32_t step;
    int32_t next;

    // Euclid's algorithm: the smaller operand at least halves every two
    // steps, so 64 steps cover any pair of ints.
    for (step = 0; step < 64; step++) {
        if (index_1 > index_2) {
            if (index_2 == 0) {
                return index_1;
            }
            next = index_1 % index_2;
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

[[nodiscard]] fixed_16_t color_24_to_16_invert(fixed_16_t value) {
    // a negative value would divide by a negative number below
    assert_true(value >= 0);

    if (value < 256) {
        return (static_cast<fixed_16_t>(0xFFFFFFFF));
    }

    const double inverse = (static_cast<double>(0x10000) * static_cast<double>(0x1000000) /
                            static_cast<double>(value)) +
                           0.5;
    // the inverse of a positive value is positive
    assert_true(inverse > 0.0);
    return static_cast<fixed_16_t>(inverse);
}
