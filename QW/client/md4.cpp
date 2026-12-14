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
/* GLOBAL.H - RSAREF types and constants */

#include <string.h>

#include "md4.h"
#include "libc_checked.h"
#include "loop_bound.h"

/* md4_pointer_t defines a generic pointer type */
typedef uint8_t *md4_pointer_t;

/* md4_half_word_t defines a two byte word */
typedef uint16_t md4_half_word_t;

/* md4_word_t defines a four byte word */
typedef uint32_t md4_word_t;

/* MD4.H - header file for MD4C.C */

/* Copyright (C) 1991-2, RSA Data Security, Inc. Created 1991. 

All rights reserved.
  
License to copy and use this software is granted provided that it is identified as the "RSA Data Security, Inc. MD4 Message-Digest Algorithm" in all material mentioning or referencing this software or this function.
License is also granted to make and use derivative works provided that such works are identified as "derived from the RSA Data Security, Inc. MD4 Message-Digest Algorithm" in all material mentioning or referencing the derived work.
RSA Data Security, Inc. makes no representations concerning either the merchantability of this software or the suitability of this software for any particular purpose. It is provided "as is" without express or implied warranty of any kind.
  
These notices must be retained in any copies of any part of this documentation and/or software. */

/* MD4 context. */
typedef struct {
    md4_word_t state[4]; /* state (ABCD) */
    md4_word_t count[2]; /* number of bits, modulo 2^64 (lsb first) */
    uint8_t buffer[64];  /* input buffer */
} md4_context_t;

/* MD4C.C - RSA Data Security, Inc., MD4 message-digest algorithm */
/* Copyright (C) 1990-2, RSA Data Security, Inc. All rights reserved.
  
License to copy and use this software is granted provided that it is identified as the
RSA Data Security, Inc. MD4 Message-Digest Algorithm
 in all material mentioning or referencing this software or this function.
License is also granted to make and use derivative works provided that such works are identified as 
derived from the RSA Data Security, Inc. MD4 Message-Digest Algorithm
in all material mentioning or referencing the derived work.
RSA Data Security, Inc. makes no representations concerning either the merchantability of this software or the suitability of this software for any particular purpose. It is provided
as is without express or implied warranty of any kind.
  
These notices must be retained in any copies of any part of this documentation and/or software. */

/* Constants for md4_transform routine.  */
// md4_update hashes a file or a packet, never a gigabyte; the loop over its
// 64 byte blocks stops there, and md4_update refuses longer input.
constexpr uint32_t MD4_INPUT_LENGTH_MAX = 1U << 30;
// md4_encode and md4_decode convert at most one 64 byte block
constexpr int32_t MD4_BLOCK_BYTES_MAX = 64;

constexpr int32_t S11 = 3;
constexpr int32_t S12 = 7;
constexpr int32_t S13 = 11;
constexpr int32_t S14 = 19;
constexpr int32_t S21 = 3;
constexpr int32_t S22 = 5;
constexpr int32_t S23 = 9;
constexpr int32_t S24 = 13;
constexpr int32_t S31 = 3;
constexpr int32_t S32 = 9;
constexpr int32_t S33 = 11;
constexpr int32_t S34 = 15;

static void md4_transform(md4_word_t state[4], const uint8_t block[64]);
static void encode(uint8_t *output, const md4_word_t *input, uint32_t length);
static void decode(md4_word_t *output, const uint8_t *input, uint32_t length);

static uint8_t padding[64] = {0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                              0,    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                              0,    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

/* F, G and H are basic MD4 functions. */
[[nodiscard]] static md4_word_t md4_function_select(md4_word_t x, md4_word_t y, md4_word_t z) {
    return (x & y) | (~x & z);
}

[[nodiscard]] static md4_word_t md4_function_majority(md4_word_t x, md4_word_t y, md4_word_t z) {
    return (x & y) | (x & z) | (y & z);
}

[[nodiscard]] static md4_word_t md4_function_parity(md4_word_t x, md4_word_t y, md4_word_t z) {
    return x ^ y ^ z;
}

/* rotate_left rotates x left n bits. */
[[nodiscard]] static md4_word_t rotate_left(md4_word_t x, uint32_t count) {
    assert_true(count > 0);
    assert_true(count < 32); // a shift by the word width is undefined
    return (x << count) | (x >> (32 - count));
}

/* FF, GG and HH are transformations for rounds 1, 2 and 3. Each step updates
   one state word from the other three; the caller rotates which word that is. */
/* Rotation is separate from addition to prevent recomputation */
static void md4_round_one(
    md4_word_t &updated,
    md4_word_t input_1,
    md4_word_t input_2,
    md4_word_t input_3,
    md4_word_t x,
    uint32_t size
) {
    assert_true(size >= 3); // the rotation counts S11..S34 lie in 3..19
    assert_true(size <= 19);
    updated += md4_function_select(input_1, input_2, input_3) + x;
    updated = rotate_left(updated, size);
}

static void md4_round_two(
    md4_word_t &updated,
    md4_word_t input_1,
    md4_word_t input_2,
    md4_word_t input_3,
    md4_word_t x,
    uint32_t size
) {
    assert_true(size >= 3); // the rotation counts S11..S34 lie in 3..19
    assert_true(size <= 19);
    updated +=
        md4_function_majority(input_1, input_2, input_3) + x + static_cast<md4_word_t>(0x5a827999);
    updated = rotate_left(updated, size);
}

static void md4_round_three(
    md4_word_t &updated,
    md4_word_t input_1,
    md4_word_t input_2,
    md4_word_t input_3,
    md4_word_t x,
    uint32_t size
) {
    assert_true(size >= 3); // the rotation counts S11..S34 lie in 3..19
    assert_true(size <= 19);
    updated +=
        md4_function_parity(input_1, input_2, input_3) + x + static_cast<md4_word_t>(0x6ed9eba1);
    updated = rotate_left(updated, size);
}

/* MD4 initialization. Begins an MD4 operation, writing a new context. */
static void md4_initialize(md4_context_t *context) {
    assert_true(context != nullptr);
    context->count[0] = context->count[1] = 0;

    /* Load magic initialization constants.*/
    context->state[0] = 0x67452301;
    context->state[1] = 0xefcdab89;
    context->state[2] = 0x98badcfe;
    context->state[3] = 0x10325476;
}

/* MD4 block update operation. Continues an MD4 message-digest operation, processing another message block, and updating the context. */
static void md4_update(md4_context_t *context, uint8_t *input, uint32_t input_length) {
    assert_true(context != nullptr);
    assert_true(input != nullptr || input_length == 0);
    if (input_length > MD4_INPUT_LENGTH_MAX) {
        system_error("md4_update: %u bytes is more than %u", input_length, MD4_INPUT_LENGTH_MAX);
    }

    /* Compute number of bytes mod 64 */
    uint32_t index = static_cast<uint32_t>((context->count[0] >> 3) & 0x3F);

    /* Update number of bits */
    context->count[0] += static_cast<md4_word_t>(input_length) << 3;
    if (context->count[0] < (static_cast<md4_word_t>(input_length) << 3)) {
        context->count[1]++;
    }

    context->count[1] += (static_cast<md4_word_t>(input_length) >> 29);

    uint32_t part_length = 64 - index;

    /* Transform as many times as possible.*/
    uint32_t i;
    if (input_length >= part_length) {
        memory_copy(
            static_cast<md4_pointer_t>(&context->buffer[index]),
            static_cast<md4_pointer_t>(input),
            part_length
        );
        md4_transform(context->state, context->buffer);

        for (i = part_length; i < MD4_INPUT_LENGTH_MAX && i + 63 < input_length; i += 64) {
            md4_transform(context->state, &input[i]);
        }

        index = 0;
    } else {
        i = 0;
    }

    assert_true(i <= input_length);
    assert_true(index + (input_length - i) <= sizeof(context->buffer));

    /* Buffer remaining input */
    memory_copy(
        static_cast<md4_pointer_t>(&context->buffer[index]),
        static_cast<md4_pointer_t>(&input[i]),
        input_length - i
    );
}

/* MD4 finalization. Ends an MD4 message-digest operation, writing the the message digest and zeroizing the context. */
static void md4_final(uint8_t digest[16], md4_context_t *context) {
    assert_true(digest != nullptr);
    assert_true(context != nullptr);
    uint8_t bits[8];

    /* Save number of bits */
    encode(bits, context->count, 8);

    /* Pad out to 56 mod 64.*/
    uint32_t index = static_cast<uint32_t>((context->count[0] >> 3) & 0x3f);
    uint32_t pad_length = (index < 56) ? (56 - index) : (120 - index);
    md4_update(context, padding, pad_length);

    /* Append length (before padding) */
    md4_update(context, bits, 8);

    /* Store state in digest */
    encode(digest, context->state, 16);

    assert_true(((context->count[0] >> 3) & 0x3f) == 0); // padding ended on a block boundary
    /* Zeroize sensitive information.*/
    memory_set(reinterpret_cast<md4_pointer_t>(context), 0, sizeof(*context));
}

/* MD4 round 1. */
static void md4_rounds_one(
    md4_word_t &first,
    md4_word_t &second,
    md4_word_t &third,
    md4_word_t &fourth,
    const md4_word_t x[16]
) {
    assert_true(x != nullptr);
    assert_true(&first != &second && &third != &fourth);
    /* Round 1 */
    md4_round_one(first, second, third, fourth, x[0], S11);  /* 1 */
    md4_round_one(fourth, first, second, third, x[1], S12);  /* 2 */
    md4_round_one(third, fourth, first, second, x[2], S13);  /* 3 */
    md4_round_one(second, third, fourth, first, x[3], S14);  /* 4 */
    md4_round_one(first, second, third, fourth, x[4], S11);  /* 5 */
    md4_round_one(fourth, first, second, third, x[5], S12);  /* 6 */
    md4_round_one(third, fourth, first, second, x[6], S13);  /* 7 */
    md4_round_one(second, third, fourth, first, x[7], S14);  /* 8 */
    md4_round_one(first, second, third, fourth, x[8], S11);  /* 9 */
    md4_round_one(fourth, first, second, third, x[9], S12);  /* 10 */
    md4_round_one(third, fourth, first, second, x[10], S13); /* 11 */
    md4_round_one(second, third, fourth, first, x[11], S14); /* 12 */
    md4_round_one(first, second, third, fourth, x[12], S11); /* 13 */
    md4_round_one(fourth, first, second, third, x[13], S12); /* 14 */
    md4_round_one(third, fourth, first, second, x[14], S13); /* 15 */
    md4_round_one(second, third, fourth, first, x[15], S14); /* 16 */
}

/* MD4 round 2. */
static void md4_rounds_two(
    md4_word_t &first,
    md4_word_t &second,
    md4_word_t &third,
    md4_word_t &fourth,
    const md4_word_t x[16]
) {
    assert_true(x != nullptr);
    assert_true(&first != &second && &third != &fourth);
    /* Round 2 */
    md4_round_two(first, second, third, fourth, x[0], S21);  /* 17 */
    md4_round_two(fourth, first, second, third, x[4], S22);  /* 18 */
    md4_round_two(third, fourth, first, second, x[8], S23);  /* 19 */
    md4_round_two(second, third, fourth, first, x[12], S24); /* 20 */
    md4_round_two(first, second, third, fourth, x[1], S21);  /* 21 */
    md4_round_two(fourth, first, second, third, x[5], S22);  /* 22 */
    md4_round_two(third, fourth, first, second, x[9], S23);  /* 23 */
    md4_round_two(second, third, fourth, first, x[13], S24); /* 24 */
    md4_round_two(first, second, third, fourth, x[2], S21);  /* 25 */
    md4_round_two(fourth, first, second, third, x[6], S22);  /* 26 */
    md4_round_two(third, fourth, first, second, x[10], S23); /* 27 */
    md4_round_two(second, third, fourth, first, x[14], S24); /* 28 */
    md4_round_two(first, second, third, fourth, x[3], S21);  /* 29 */
    md4_round_two(fourth, first, second, third, x[7], S22);  /* 30 */
    md4_round_two(third, fourth, first, second, x[11], S23); /* 31 */
    md4_round_two(second, third, fourth, first, x[15], S24); /* 32 */
}

/* MD4 round 3. */
static void md4_rounds_three(
    md4_word_t &first,
    md4_word_t &second,
    md4_word_t &third,
    md4_word_t &fourth,
    const md4_word_t x[16]
) {
    assert_true(x != nullptr);
    assert_true(&first != &second && &third != &fourth);
    /* Round 3 */
    md4_round_three(first, second, third, fourth, x[0], S31);  /* 33 */
    md4_round_three(fourth, first, second, third, x[8], S32);  /* 34 */
    md4_round_three(third, fourth, first, second, x[4], S33);  /* 35 */
    md4_round_three(second, third, fourth, first, x[12], S34); /* 36 */
    md4_round_three(first, second, third, fourth, x[2], S31);  /* 37 */
    md4_round_three(fourth, first, second, third, x[10], S32); /* 38 */
    md4_round_three(third, fourth, first, second, x[6], S33);  /* 39 */
    md4_round_three(second, third, fourth, first, x[14], S34); /* 40 */
    md4_round_three(first, second, third, fourth, x[1], S31);  /* 41 */
    md4_round_three(fourth, first, second, third, x[9], S32);  /* 42 */
    md4_round_three(third, fourth, first, second, x[5], S33);  /* 43 */
    md4_round_three(second, third, fourth, first, x[13], S34); /* 44 */
    md4_round_three(first, second, third, fourth, x[3], S31);  /* 45 */
    md4_round_three(fourth, first, second, third, x[11], S32); /* 46 */
    md4_round_three(third, fourth, first, second, x[7], S33);  /* 47 */
    md4_round_three(second, third, fourth, first, x[15], S34); /* 48 */
}

/* MD4 basic transformation. Transforms state based on block. */
static void md4_transform(md4_word_t state[4], const uint8_t block[64]) {
    assert_true(state != nullptr);
    assert_true(block != nullptr);
    md4_word_t first = state[0];
    md4_word_t second = state[1];
    md4_word_t third = state[2];
    md4_word_t fourth = state[3];
    md4_word_t x[16];

    decode(x, block, 64);

    md4_rounds_one(first, second, third, fourth, x);
    md4_rounds_two(first, second, third, fourth, x);
    md4_rounds_three(first, second, third, fourth, x);

    state[0] += first;
    state[1] += second;
    state[2] += third;
    state[3] += fourth;

    /* Zeroize sensitive information.*/
    memory_set(reinterpret_cast<md4_pointer_t>(x), 0, sizeof(x));
}

/* Encodes input (md4_word_t) into output (unsigned char). Assumes len is a multiple of 4. */
static void encode(uint8_t *output, const md4_word_t *input, uint32_t length) {
    assert_true(output != nullptr && input != nullptr);
    assert_true(length % 4 == 0);
    uint32_t i = 0;
    uint32_t j = 0;

    for (;
         j <
         static_cast<uint32_t>(loop_bound_check(static_cast<int32_t>(length), MD4_BLOCK_BYTES_MAX));
         i++, j += 4) {
        output[j] = static_cast<uint8_t>(input[i] & 0xff);
        output[j + 1] = static_cast<uint8_t>((input[i] >> 8) & 0xff);
        output[j + 2] = static_cast<uint8_t>((input[i] >> 16) & 0xff);
        output[j + 3] = static_cast<uint8_t>((input[i] >> 24) & 0xff);
    }
}

/* Decodes input (unsigned char) into output (md4_word_t). Assumes len is a multiple of 4. */
static void decode(md4_word_t *output, const uint8_t *input, uint32_t length) {
    assert_true(output != nullptr && input != nullptr);
    assert_true(length % 4 == 0);
    uint32_t i = 0;
    uint32_t j = 0;

    for (;
         j <
         static_cast<uint32_t>(loop_bound_check(static_cast<int32_t>(length), MD4_BLOCK_BYTES_MAX));
         i++, j += 4) {
        output[i] = (static_cast<md4_word_t>(input[j])) |
                    ((static_cast<md4_word_t>(input[j + 1])) << 8) |
                    ((static_cast<md4_word_t>(input[j + 2])) << 16) |
                    ((static_cast<md4_word_t>(input[j + 3])) << 24);
    }
}

//===================================================================

uint32_t block_checksum(void *buffer, int32_t length) {
    assert_true(buffer != nullptr || length == 0);
    assert_true(length >= 0);
    md4_context_t md4_context;

    md4_initialize(&md4_context);
    md4_update(&md4_context, static_cast<uint8_t *>(buffer), static_cast<uint32_t>(length));
    int32_t digest[4];
    md4_final(reinterpret_cast<uint8_t *>(digest), &md4_context);

    uint32_t value = static_cast<uint32_t>(digest[0] ^ digest[1] ^ digest[2] ^ digest[3]);

    return value;
}
