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
// common.cpp -- misc functions used in client and server

#include "quake_definitions.h"

constexpr int32_t SAFE_ARGUMENT_VALUES_COUNT = SAFE_ARGUMENT_VALUES_COUNT_MAX;

static const char *argument_values_dummy = " ";

static const char *safe_argument_values[SAFE_ARGUMENT_VALUES_COUNT] = {
    "-stdvid", "-nolan", "-nosound", "-nocdaudio", "-nojoy", "-nomouse", "-dibonly"
};

console_variable_t registered = {"registered", "0"};
static console_variable_t command_line = {"cmdline", "0", false, true};

static bool file_modified; // set true if using non-id files

static bool progs_hack;

static int32_t static_registered = 1; // only for startup check, then set

bool message_suppress_1 = false;

static void file_system_initialize(void);

// if a packfile directory differs from this, it is assumed to be hacked
constexpr int32_t PAK_0_COUNT = 339;
constexpr int32_t PAK_0_CRC = 32981;

char token_buffer[1024];
int32_t command_line_argument_count;
const char *command_line_argument_values[COMMAND_LINE_ARGUMENT_VALUES_CAPACITY];

constexpr int32_t COMMAND_LINE_LENGTH = 256;
static char command_line_text[COMMAND_LINE_LENGTH];

bool standard_quake = true, rogue, hipnotic;

// this graphic needs to be in the pak file to use registered features
static uint16_t pop[] = {
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x6600, 0x0000,
    0x0000, 0x0000, 0x6600, 0x0000, 0x0000, 0x0066, 0x0000, 0x0000, 0x0000, 0x0000, 0x0067, 0x0000,
    0x0000, 0x6665, 0x0000, 0x0000, 0x0000, 0x0000, 0x0065, 0x6600, 0x0063, 0x6561, 0x0000, 0x0000,
    0x0000, 0x0000, 0x0061, 0x6563, 0x0064, 0x6561, 0x0000, 0x0000, 0x0000, 0x0000, 0x0061, 0x6564,
    0x0064, 0x6564, 0x0000, 0x6469, 0x6969, 0x6400, 0x0064, 0x6564, 0x0063, 0x6568, 0x6200, 0x0064,
    0x6864, 0x0000, 0x6268, 0x6563, 0x0000, 0x6567, 0x6963, 0x0064, 0x6764, 0x0063, 0x6967, 0x6500,
    0x0000, 0x6266, 0x6769, 0x6a68, 0x6768, 0x6a69, 0x6766, 0x6200, 0x0000, 0x0062, 0x6566, 0x6666,
    0x6666, 0x6666, 0x6562, 0x0000, 0x0000, 0x0000, 0x0062, 0x6364, 0x6664, 0x6362, 0x0000, 0x0000,
    0x0000, 0x0000, 0x0000, 0x0062, 0x6662, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0061,
    0x6661, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x6500, 0x0000, 0x0000, 0x0000,
    0x0000, 0x0000, 0x0000, 0x0000, 0x6400, 0x0000, 0x0000, 0x0000
};

/*


All of Quake's data access is through a hierchal file system, but the contents of the file system can be transparently merged from several sources.

The "base directory" is the path to the directory holding the quake.exe and all game directories.  The system_* files pass this to host_initialize in quake_parameters_t->basedir.  This can be overridden with the "-basedir" command line parm to allow code debugging in a different directory.  The base directory is
only used during filesystem initialization.

The "game directory" is the first tree on the search path and directory that all generated files (savegames, screenshots, demos, config files) will be saved to.  This can be overridden with the "-game" command line parameter.  The game directory can never be changed while quake is executing.  This is a precacution against having a malicious server instruct clients to write files over areas they shouldn't.

The "cache directory" is only used during development to save network bandwidth, especially over ISDN / T1 lines.  If there is a cache directory
specified, when a file is found by the normal search path, it will be mirrored
into the cache directory, then opened there.



FIXME:
The file "parms.txt" will be read out of the game directory and appended to the current command line arguments to allow different games to initialize startup parms differently.  This could be used to add a "-sspeed 22050" for the high quality sound edition.  Because they are added at the end, they will not override an explicit setting on the original command line.
	
*/

//============================================================================

// link_clear is used for new headnodes
void link_clear(list_link_t *link) {
    assert_true(link != nullptr);
    assert_true(reinterpret_cast<uintptr_t>(link) % alignof(list_link_t) == 0);

    link->previous = link->next = link;
}

void link_remove(list_link_t *link) {
    assert_true(link != nullptr);
    // a link that is in a list has both neighbours, and they point back at it
    assert_true(link->next != nullptr && link->previous != nullptr);
    assert_true(link->next->previous == link && link->previous->next == link);

    link->next->previous = link->previous;
    link->previous->next = link->next;
}

void link_before_insert(list_link_t *link, list_link_t *before) {
    assert_true(link != nullptr);
    assert_true(before != nullptr);

    link->next = before;
    link->previous = before->previous;
    link->previous->next = link;
    link->next->previous = link;
}

void link_after_insert(list_link_t *link, list_link_t *after) {
    assert_true(link != nullptr);
    assert_true(after != nullptr);

    link->next = after->next;
    link->previous = after;
    link->previous->next = link;
    link->next->previous = link;
}

/*
============================================================================

					LIBRARY REPLACEMENT FUNCTIONS

============================================================================
*/

void memory_set(void *destination, int32_t fill, int32_t count) {
    assert_true(destination != nullptr);
    assert_true(count >= 0);

    if (((reinterpret_cast<int32_t>(destination) | count) & 3) == 0) {
        count >>= 2;
        fill = fill | (fill << 8) | (fill << 16) | (fill << 24);
        for (int32_t i = 0; i < count; i++) {
            (static_cast<int32_t *>(destination))[i] = fill;
        }
    } else {
        for (int32_t i = 0; i < count; i++) {
            (static_cast<uint8_t *>(destination))[i] = static_cast<uint8_t>(fill);
        }
    }
}

void memory_copy(void *destination, const void *source, int32_t count) {
    assert_true(destination != nullptr);
    assert_true(source != nullptr);
    assert_true(count >= 0);

    if (((reinterpret_cast<int32_t>(destination) | reinterpret_cast<int32_t>(source) | count) &
         3) == 0) {
        count >>= 2;
        for (int32_t i = 0; i < count; i++) {
            static_cast<int32_t *>(destination)[i] = static_cast<const int32_t *>(source)[i];
        }
    } else {
        for (int32_t i = 0; i < count; i++) {
            static_cast<uint8_t *>(destination)[i] = static_cast<const uint8_t *>(source)[i];
        }
    }
}

[[nodiscard]] int32_t memory_compare(void *first, void *second, int32_t count) {
    assert_true(first != nullptr);
    assert_true(second != nullptr);
    assert_true(count >= 0);

    for (; count > 0; count--) {
        if ((static_cast<uint8_t *>(first))[count - 1] !=
            (static_cast<uint8_t *>(second))[count - 1]) {
            return -1;
        }
    }
    return 0;
}

void string_copy(char *destination, const char *source) {
    assert_true(source != nullptr);
    assert_true(destination != nullptr);

    for (int32_t copied = 0; loop_iteration_check(*source != 0, copied, TEXT_LENGTH_MAX);
         copied++) {
        *destination++ = *source++;
    }
    *destination++ = 0;
}

void string_copy_limited(char *destination, const char *source, int32_t count) {
    assert_true(source != nullptr);
    assert_true(destination != nullptr);
    assert_true(count >= 0);

    int32_t copied = 0;
    for (; copied < TEXT_LENGTH_MAX && *source; copied++) {
        if (!count--) {
            break;
        }
        *destination++ = *source++;
    }
    assert_true(copied < TEXT_LENGTH_MAX);
    if (count) {
        *destination++ = 0;
    }
}

[[nodiscard]] int32_t string_length(const char *string) {
    assert_true(string != nullptr);

    int32_t count = 0;
    for (; loop_iteration_check(string[count] != 0, count, TEXT_LENGTH_MAX); count++) {
    }

    assert_true(count >= 0);
    assert_true(string[count] == 0);
    return count;
}

[[nodiscard]] char *string_find_last_character(char *string, char character) {
    assert_true(string != nullptr);
    assert_true(character != 0);

    int32_t length = string_length(string);
    string += length;
    for (; length > 0; length--) {
        if (*--string == character) {
            return string;
        }
    }
    return nullptr;
}

void string_concatenate(char *destination, const char *source) {
    assert_true(destination != nullptr);
    assert_true(source != nullptr);

    destination += string_length(destination);
    string_copy(destination, source);
}

[[nodiscard]] int32_t string_compare(const char *string_1, const char *string_2) {
    assert_true(string_1 != nullptr);
    assert_true(string_2 != nullptr);

    for (int32_t compared = 0; loop_iteration_check(true, compared, TEXT_LENGTH_MAX); compared++) {
        if (*string_1 != *string_2) {
            return -1; // strings not equal
        }
        if (!*string_1) {
            return 0; // strings are equal
        }
        string_1++;
        string_2++;
    }
    system_error("string_compare: string is longer than %d characters", TEXT_LENGTH_MAX);
}

[[nodiscard]] int32_t string_compare_limited(char *string_1, const char *string_2, int32_t count) {
    assert_true(string_1 != nullptr);
    assert_true(string_2 != nullptr);
    assert_true(count >= 0);

    for (int32_t compared = 0; loop_iteration_check(true, compared, TEXT_LENGTH_MAX); compared++) {
        if (!count--) {
            return 0;
        }
        if (*string_1 != *string_2) {
            return -1; // strings not equal
        }
        if (!*string_1) {
            return 0; // strings are equal
        }
        string_1++;
        string_2++;
    }
    system_error("string_compare_limited: string is longer than %d characters", TEXT_LENGTH_MAX);
}

[[nodiscard]] int32_t
string_compare_case_insensitive_limited(const char *string_1, const char *string_2, int32_t count) {
    assert_true(count >= 0);
    assert_true(string_1 != nullptr);
    assert_true(string_2 != nullptr);

    for (int32_t compared = 0; loop_iteration_check(true, compared, TEXT_LENGTH_MAX); compared++) {
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        int32_t character_1 = *string_1++;
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        int32_t character_2 = *string_2++;

        if (!count--) {
            return 0; // strings are equal until end point
        }

        if (character_1 != character_2) {
            if (character_1 >= 'a' && character_1 <= 'z') {
                character_1 -= ('a' - 'A');
            }
            if (character_2 >= 'a' && character_2 <= 'z') {
                character_2 -= ('a' - 'A');
            }
            if (character_1 != character_2) {
                return -1; // strings not equal
            }
        }
        if (!character_1) {
            return 0; // strings are equal
        }
        //              s1++;
        //              s2++;
    }
    system_error(
        "string_compare_case_insensitive_limited: string is longer than %d characters",
        TEXT_LENGTH_MAX
    );
}

[[nodiscard]] int32_t string_compare_case_insensitive(const char *string_1, const char *string_2) {
    assert_true(string_1 != nullptr);
    assert_true(string_2 != nullptr);

    return string_compare_case_insensitive_limited(string_1, string_2, 99999);
}

[[nodiscard]] int32_t string_to_integer(const char *string) {
    assert_true(string != nullptr);
    assert_true(string_length(string) < TEXT_LENGTH_MAX);

    int32_t sign;
    if (*string == '-') {
        sign = -1;
        string++;
    } else {
        sign = 1;
    }

    int32_t value = 0;

    //
    // check for hex
    //
    int32_t character;
    if (string[0] == '0' && (string[1] == 'x' || string[1] == 'X')) {
        string += 2;
        for (int32_t digits = 0; loop_iteration_check(true, digits, TEXT_LENGTH_MAX); digits++) {
            // Plain char is signed on this target and the original code relies on the sign extension.
            // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
            character = *string++;
            if (character >= '0' && character <= '9') {
                value = (value << 4) + character - '0';
            } else if (character >= 'a' && character <= 'f') {
                value = (value << 4) + character - 'a' + 10;
            } else if (character >= 'A' && character <= 'F') {
                value = (value << 4) + character - 'A' + 10;
            } else {
                return value * sign;
            }
        }
    }

    //
    // check for character
    //
    if (string[0] == '\'') {
        return sign * string[1];
    }

    //
    // assume decimal
    //
    for (int32_t digits = 0; loop_iteration_check(true, digits, TEXT_LENGTH_MAX); digits++) {
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        character = *string++;
        if (character < '0' || character > '9') {
            return value * sign;
        }
        value = value * 10 + character - '0';
    }
    system_error("string_to_integer: number is longer than %d characters", TEXT_LENGTH_MAX);
}

// Parses the digits of a hexadecimal number, after its 0x prefix.
[[nodiscard]] static float string_hex_to_float(const char *string, int32_t sign) {
    assert_true(string != nullptr);
    assert_true(sign == 1 || sign == -1);

    double value = 0;
    for (int32_t digits = 0; loop_iteration_check(true, digits, TEXT_LENGTH_MAX); digits++) {
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        int32_t character = *string++;
        if (character >= '0' && character <= '9') {
            value = (value * 16) + character - '0';
        } else if (character >= 'a' && character <= 'f') {
            value = (value * 16) + character - 'a' + 10;
        } else if (character >= 'A' && character <= 'F') {
            value = (value * 16) + character - 'A' + 10;
        } else {
            return static_cast<float>(value * sign);
        }
    }
    system_error("string_hex_to_float: number is longer than %d characters", TEXT_LENGTH_MAX);
}

[[nodiscard]] int32_t string_decimal_to_integer(const char *string) {
    assert_true(string != nullptr);

    return static_cast<int32_t>(strtol(string, nullptr, 10));
}

[[nodiscard]] double string_decimal_to_float(const char *string) {
    assert_true(string != nullptr);

    return strtod(string, nullptr);
}

[[nodiscard]] float string_to_float(const char *string) {
    assert_true(string != nullptr);
    assert_true(string_length(string) < TEXT_LENGTH_MAX);

    int32_t sign;
    if (*string == '-') {
        sign = -1;
        string++;
    } else {
        sign = 1;
    }

    double value = 0;

    //
    // check for hex
    //
    if (string[0] == '0' && (string[1] == 'x' || string[1] == 'X')) {
        return string_hex_to_float(string + 2, sign);
    }

    //
    // check for character
    //
    if (string[0] == '\'') {
        return static_cast<float>(sign * string[1]);
    }

    //
    // assume decimal
    //
    int32_t decimal = -1;
    int32_t total = 0;
    for (int32_t digits = 0; loop_iteration_check(true, digits, TEXT_LENGTH_MAX); digits++) {
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        int32_t character = *string++;
        if (character == '.') {
            decimal = total;
            continue;
        }
        if (character < '0' || character > '9') {
            break;
        }
        value = value * 10 + character - '0';
        total++;
    }

    if (decimal == -1) {
        return static_cast<float>(value * sign);
    }
    for (int32_t places = total - decimal; places > 0; places--) {
        value /= 10;
    }

    return static_cast<float>(value * sign);
}

/*
============================================================================

					BYTE ORDER FUNCTIONS

============================================================================
*/

bool big_endian;

[[nodiscard]] int16_t endian_big_short(int16_t value) {
    // the engine runs on a little endian host: the big endian form is a swap
    assert_true(!big_endian);

    uint8_t byte_1 = value & 255;
    uint8_t byte_2 = (value >> 8) & 255;

    const int16_t swapped = static_cast<int16_t>((byte_1 << 8) + byte_2);
    // swapping twice gives the value back
    assert_true(static_cast<int16_t>(((swapped & 255) << 8) + ((swapped >> 8) & 255)) == value);
    return swapped;
}

[[nodiscard]] int16_t endian_little_short(int16_t value) {
    assert_true(!big_endian);
    assert_true(endian_big_short(endian_big_short(value)) == value);

    return value;
}

[[nodiscard]] int32_t endian_big_long(int32_t value) {
    // the engine runs on a little endian host: the big endian form is a swap
    assert_true(!big_endian);

    uint8_t byte_1 = value & 255;
    uint8_t byte_2 = (value >> 8) & 255;
    uint8_t byte_3 = (value >> 16) & 255;
    uint8_t byte_4 = (value >> 24) & 255;

    const int32_t swapped = (static_cast<int32_t>(byte_1) << 24) +
                            (static_cast<int32_t>(byte_2) << 16) +
                            (static_cast<int32_t>(byte_3) << 8) + byte_4;
    // the low byte of the value is the high byte of the result
    assert_true(((swapped >> 24) & 255) == (value & 255));
    return swapped;
}

[[nodiscard]] int32_t endian_little_long(int32_t value) {
    assert_true(!big_endian);
    assert_true(endian_big_long(endian_big_long(value)) == value);

    return value;
}

[[nodiscard]] float endian_big_float(float value) {
    union {
        float f;
        uint8_t b[4];
    } data_1, data_2;

    // the engine runs on a little endian host: the big endian form is a swap
    assert_true(!big_endian);

    data_1.f = value;
    data_2.b[0] = data_1.b[3];
    data_2.b[1] = data_1.b[2];
    data_2.b[2] = data_1.b[1];
    data_2.b[3] = data_1.b[0];
    assert_true(data_2.b[0] == data_1.b[3] && data_2.b[3] == data_1.b[0]);
    return data_2.f;
}

[[nodiscard]] float endian_little_float(float value) {
    assert_true(!big_endian);
    // the bits of the float survive two swaps (done on the integer, so that
    // no float register has a chance to change a signalling NaN)
    // the result is the destination pointer
    int32_t bits;
    (void)memcpy(&bits, &value, sizeof(bits));
    assert_true(endian_big_long(endian_big_long(bits)) == bits);

    return value;
}

/*
==============================================================================

			MESSAGE IO FUNCTIONS

Handles byte ordering and avoids alignment errors
==============================================================================
*/

//
// writing functions
//

void message_char_write(sized_buffer_t *buffer, int32_t character) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    uint8_t *space = static_cast<uint8_t *>(sized_buffer_space_get(buffer, 1));
    space[0] = static_cast<uint8_t>(character);
}

void message_byte_write(sized_buffer_t *buffer, int32_t character) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    uint8_t *space = static_cast<uint8_t *>(sized_buffer_space_get(buffer, 1));
    space[0] = static_cast<uint8_t>(character);
}

void message_short_write(sized_buffer_t *buffer, int32_t character) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    uint8_t *space = static_cast<uint8_t *>(sized_buffer_space_get(buffer, 2));
    space[0] = character & 0xff;
    space[1] = static_cast<uint8_t>(character >> 8);
}

void message_long_write(sized_buffer_t *buffer, int32_t character) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    uint8_t *space = static_cast<uint8_t *>(sized_buffer_space_get(buffer, 4));
    space[0] = character & 0xff;
    space[1] = (character >> 8) & 0xff;
    space[2] = (character >> 16) & 0xff;
    space[3] = static_cast<uint8_t>(character >> 24);
}

void message_float_write(sized_buffer_t *buffer, float value) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    union {
        float f;
        int32_t l;
    } data;

    data.f = value;
    data.l = endian_little_long(data.l);

    sized_buffer_write(buffer, &data.l, 4);
}

void message_string_write(sized_buffer_t *buffer, const char *string) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    if (!string) {
        sized_buffer_write(buffer, "", 1);
    } else {
        sized_buffer_write(buffer, string, string_length(string) + 1);
    }
}

void message_coordinate_write(sized_buffer_t *buffer, float value) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    message_short_write(buffer, static_cast<int32_t>(value * 8));
}

void message_angle_write(sized_buffer_t *buffer, float value) {
    assert_true(buffer != nullptr);
    assert_true(buffer->data != nullptr);

    message_byte_write(buffer, (static_cast<int32_t>(value) * 256 / 360) & 255);
}

//
// reading functions
//
int32_t message_read_position;
bool message_bad_read;

void message_reading_begin(void) {
    assert_true(network_message.data != nullptr);
    assert_true(network_message.size_current <= network_message.size_max);

    message_read_position = 0;
    message_bad_read = false;
}

// returns -1 and sets message_bad_read if no more characters are available
[[nodiscard]] int32_t message_char_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    if (message_read_position + 1 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    // Plain char is signed on this target and the original code relies on the sign extension.
    // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
    int32_t character = static_cast<signed char>(network_message.data[message_read_position]);
    message_read_position++;

    return character;
}

[[nodiscard]] int32_t message_byte_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    if (message_read_position + 1 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    int32_t character = network_message.data[message_read_position];
    message_read_position++;

    return character;
}

[[nodiscard]] int32_t message_short_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    if (message_read_position + 2 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    int32_t character = static_cast<int16_t>(
        network_message.data[message_read_position] +
        (network_message.data[message_read_position + 1] << 8)
    );

    message_read_position += 2;

    return character;
}

[[nodiscard]] int32_t message_long_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    if (message_read_position + 4 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    int32_t character = network_message.data[message_read_position] +
                        (network_message.data[message_read_position + 1] << 8) +
                        (network_message.data[message_read_position + 2] << 16) +
                        (network_message.data[message_read_position + 3] << 24);

    message_read_position += 4;

    return character;
}

[[nodiscard]] float message_float_read(void) {
    union {
        uint8_t b[4];
        float f;
        int32_t l;
    } data;

    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);
    // the four bytes are read without a test against the end of the message
    assert_true(message_read_position + 4 <= network_message.size_max);

    data.b[0] = network_message.data[message_read_position];
    data.b[1] = network_message.data[message_read_position + 1];
    data.b[2] = network_message.data[message_read_position + 2];
    data.b[3] = network_message.data[message_read_position + 3];
    message_read_position += 4;

    data.l = endian_little_long(data.l);

    return data.f;
}

[[nodiscard]] char *message_string_read(void) {
    static char string[2048];

    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    int32_t length = 0;
    for (; static_cast<uint32_t>(length) < sizeof(string) - 1; length++) {
        int32_t character = message_char_read();
        if (character == -1 || character == 0) {
            break;
        }
        string[length] = static_cast<char>(character);
    }

    string[length] = 0;

    assert_true(length >= 0);
    assert_true(length < array_count(string));
    return string;
}

[[nodiscard]] float message_coordinate_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    return static_cast<float>(message_short_read() * (1.0 / 8));
}

[[nodiscard]] float message_angle_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(message_read_position >= 0);

    return static_cast<float>(message_char_read() * (360.0 / 256));
}

//===========================================================================

void sized_buffer_allocate(sized_buffer_t *buffer, int32_t start_size) {
    assert_true(buffer != nullptr);
    assert_true(start_size >= 0);
    assert_true(start_size <= MEMORY_BLOCK_SIZE_MAX);

    if (start_size < 256) {
        start_size = 256;
    }
    buffer->data = static_cast<uint8_t *>(hunk_name_allocate(start_size, "sizebuf"));
    buffer->size_max = start_size;
    buffer->size_current = 0;
}

void sized_buffer_free(sized_buffer_t *buffer) {
    assert_true(buffer != nullptr);
    assert_true(buffer->size_current <= buffer->size_max);

    //      zone_free (buf->data);
    //      buf->data = NULL;
    //      buf->maxsize = 0;
    buffer->size_current = 0;
}

void sized_buffer_clear(sized_buffer_t *buffer) {
    assert_true(buffer != nullptr);
    assert_true(buffer->size_current <= buffer->size_max);

    buffer->size_current = 0;
}

[[nodiscard]] void *sized_buffer_space_get(sized_buffer_t *buffer, int32_t length) {
    assert_true(buffer != nullptr);
    assert_true(length >= 0);

    if (buffer->size_current + length > buffer->size_max) {
        if (!buffer->allow_overflow) {
            system_error("SZ_GetSpace: overflow without allowoverflow set");
        }

        if (length > buffer->size_max) {
            system_error("SZ_GetSpace: %i is > full buffer size", length);
        }

        buffer->overflowed = true;
        console_printf("SZ_GetSpace: overflow");
        sized_buffer_clear(buffer);
    }

    void *data = buffer->data + buffer->size_current;
    buffer->size_current += length;

    return data;
}

void sized_buffer_write(sized_buffer_t *buffer, const void *data, int32_t length) {
    assert_true(data != nullptr);
    assert_true(length >= 0);

    memory_copy(sized_buffer_space_get(buffer, length), data, length);
}

void sized_buffer_print(sized_buffer_t *buffer, const char *data) {
    assert_true(buffer != nullptr);
    assert_true(data != nullptr);

    int32_t length = string_length(data) + 1;

    // byte * cast to keep VC++ happy
    if (buffer->data[buffer->size_current - 1]) {
        memory_copy(
            static_cast<uint8_t *>(sized_buffer_space_get(buffer, length)), data, length
        ); // no trailing 0
    } else {
        memory_copy(
            static_cast<uint8_t *>(sized_buffer_space_get(buffer, length - 1)) - 1, data, length
        ); // write over trailing 0
    }
}

//============================================================================

/*
============
path_skip
============
*/
[[nodiscard]] char *path_skip(char *path_name) {
    assert_true(path_name != nullptr);

    char *const start = path_name;

    char *last = path_name;
    for (int32_t scanned = 0; loop_iteration_check(*path_name != 0, scanned, TEXT_LENGTH_MAX);
         scanned++, path_name++) {
        if (*path_name == '/') {
            last = path_name + 1;
        }
    }
    // the result is inside the name, or at its terminator
    assert_true(last >= start);
    assert_true(last <= path_name);
    return last;
}

/*
============
path_extension_strip
============
*/
void path_extension_strip(char *input, char *output) {
    assert_true(input != nullptr);
    assert_true(output != nullptr);

    for (int32_t copied = 0;
         loop_iteration_check((*input != 0) && *input != '.', copied, TEXT_LENGTH_MAX);
         copied++) {
        *output++ = *input++;
    }
    *output = 0;
}

/*
============
path_file_extension
============
*/
[[nodiscard]] static const char *path_file_extension(const char *input) {
    assert_true(input != nullptr);

    static char extension[8];

    assert_true(string_length(input) < TEXT_LENGTH_MAX);

    for (int32_t scanned = 0;
         loop_iteration_check((*input != 0) && *input != '.', scanned, TEXT_LENGTH_MAX);
         scanned++, input++) {
    }
    if (!*input) {
        return "";
    }
    input++;
    int32_t i;
    for (i = 0; i < 7 && *input; i++, input++) {
        extension[i] = *input;
    }
    extension[i] = 0;
    assert_true(i >= 0);
    assert_true(i < array_count(extension));
    return extension;
}

/*
============
path_file_base
============
*/
void path_file_base(const char *input, char *output, int32_t output_size) {
    assert_true(input != nullptr);
    assert_true(output != nullptr);
    assert_true(output_size >= 8); // room for the "?model?" placeholder

    const char *string = input + strlen(input) - 1;

    for (int32_t scanned = 0;
         loop_iteration_check(string != input && *string != '.', scanned, TEXT_LENGTH_MAX);
         scanned++, string--) {
    }

    // stop at the start of the string: a path with no '/' used to walk
    // back off the front of it
    const char *string_2 = string;
    for (int32_t scanned = 0;
         loop_iteration_check(string_2 != input && *string_2 != '/', scanned, TEXT_LENGTH_MAX);
         scanned++, string_2--) {
    }
    const char *start = (*string_2 == '/') ? string_2 + 1 : string_2;

    if (string - start < 1) {
        string_copy(output, "?model?");
    } else {
        // a base name longer than the caller's buffer is cut (it names a hunk block, which keeps 8 characters)
        (void)snprintf(
            output,
            static_cast<size_t>(output_size),
            "%.*s",
            static_cast<int>(string - start),
            start
        );
    }
    assert_true(string_length(output) < output_size);
}

/*
==================
path_extension_default
==================
*/
void path_extension_default(char *path, const char *extension) {
    assert_true(path != nullptr);
    assert_true(extension != nullptr);

    //
    // if path doesn't have a .EXT, append extension
    // (extension should include the .)
    //
    char *source = path + strlen(path) - 1;

    for (int32_t scanned = 0;
         loop_iteration_check(*source != '/' && source != path, scanned, TEXT_LENGTH_MAX);
         scanned++, source--) {
        if (*source == '.') {
            return; // it has an extension
        }
    }

    string_concatenate(path, extension);
}

/*
==============
token_parse

Parse a token out of a string
==============
*/
// Skips whitespace and // comments. Returns the first character of the next token,
// or NULL at the end of the data. character receives that first character.
[[nodiscard]] static const char *token_whitespace_skip(const char *data, int32_t &character) {
    assert_true(data != nullptr);
    assert_true(array_count(token_buffer) > 1);

    // every pass moves forward by at least a character
    for (int32_t pass = 0; loop_iteration_check(true, pass, TEXT_LENGTH_MAX); pass++) {
        for (int32_t skipped = 0;
             // Plain char is signed on this target and the original code relies on the sign extension.
             // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
             loop_iteration_check((character = *data) <= ' ', skipped, TEXT_LENGTH_MAX);
             skipped++, data++) {
            if (character == 0) {
                return NULL; // end of file;
            }
        }
        if (character != '/' || data[1] != '/') {
            break;
        }
        for (int32_t skipped = 0;
             loop_iteration_check((*data != 0) && *data != '\n', skipped, TEXT_LENGTH_MAX);
             skipped++, data++) {
        }
    }
    return data;
}

// A token is at most the token buffer less its terminator.
constexpr int32_t TOKEN_LENGTH_MAX = sizeof(token_buffer) - 1;

// Copies a quoted string, which starts after its opening quote, into the token buffer.
// Returns the data after the closing quote.
[[nodiscard]] static const char *token_quoted_parse(const char *data) {
    assert_true(data != nullptr);
    assert_true(token_buffer[array_count(token_buffer) - 1] == 0);

    int32_t length = 0;
    for (int32_t copied = 0; loop_iteration_check(true, copied, TOKEN_LENGTH_MAX + 1); copied++) {
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        int32_t character = *data++;
        if (character == '\"' || !character) {
            if (character == 0) {
                data--; // an unterminated quote ends at the NUL; never step past it
            }
            token_buffer[length] = 0;
            return data;
        }
        token_buffer[length] = static_cast<char>(character);
        length++;
    }
    system_error("token_quoted_parse: string is longer than %d characters", TOKEN_LENGTH_MAX);
}

[[nodiscard]] const char *token_parse(const char *data) {
    // the last byte of the buffer is never written: tokens stop one short of it
    assert_true(token_buffer[array_count(token_buffer) - 1] == 0);

    int32_t character = 0;
    int32_t length = 0;
    token_buffer[0] = 0;

    if (!data) {
        return NULL;
    }

    // skip whitespace and // comments
    data = token_whitespace_skip(data, character);
    if (!data) {
        return NULL;
    }

    // handle quoted strings specially
    if (character == '\"') {
        return token_quoted_parse(data + 1);
    }

    // parse single characters
    if (character == '{' || character == '}' || character == ')' || character == '(' ||
        character == '\'' || character == ':') {
        token_buffer[length] = static_cast<char>(character);
        length++;
        token_buffer[length] = 0;
        return data + 1;
    }

    // parse a regular word
    for (int32_t copied = 0; loop_iteration_check(true, copied, TOKEN_LENGTH_MAX); copied++) {
        token_buffer[length] = static_cast<char>(character);
        data++;
        length++;
        // Plain char is signed on this target and the original code relies on the sign extension.
        // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
        character = *data;
        if (character == '{' || character == '}' || character == ')' || character == '(' ||
            character == '\'' || character == ':') {
            break;
        }
        if (character <= 32) {
            break;
        }
    }

    assert_true(length >= 0);
    assert_true(length < array_count(token_buffer));
    token_buffer[length] = 0;
    return data;
}

/*
================
argument_find

Returns the position (1 to argc-1) in the program's argument list
where the given parameter apears, or 0 if not present
================
*/
[[nodiscard]] int32_t argument_find(const char *parameter) {
    assert_true(parameter != nullptr);
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);

    for (int32_t i = 1; i < command_line_argument_count; i++) {
        if (!command_line_argument_values[i]) {
            continue; // NEXTSTEP sometimes clears appkit vars.
        }
        if (!string_compare(parameter, command_line_argument_values[i])) {
            return i;
        }
    }

    return 0;
}

/*
================
registered_check

Looks for the pop.txt file and verifies it.
Sets the "registered" cvar.
Immediately exits out if an alternate game was attempted to be started without
being registered.
================
*/
static void registered_check(void) {
    // the check runs once, with the startup default still in place
    assert_true(static_registered == 1);
    assert_true(file_search_paths != nullptr);

    // only the handle is needed; -1 in the handle reports a missing file
    int32_t handle;
    (void)file_open("gfx/pop.lmp", &handle);
    static_registered = 0;

    if (handle == -1) {
        console_printf("Playing shareware version.\n");
        if (file_modified) {
            system_error("You must have the registered version to use modified games");
        }
        return;
    }

    assert_true(handle >= 0);
    uint16_t check[128];
    system_file_read_exact(handle, check, sizeof(check));
    file_close(handle);

    for (int32_t i = 0; i < 128; i++) {
        if (pop[i] != static_cast<uint16_t>(endian_big_short(static_cast<int16_t>(check[i])))) {
            system_error("Corrupted data file.");
        }
    }

    console_variable_set("cmdline", command_line_text);
    console_variable_set("registered", "1");
    static_registered = 1;
    console_printf("Playing registered version.\n");
}

// Reconstitutes the command line for the cmdline externally visible cvar.
static void command_line_text_build(int32_t argument_count, const char **argument_values) {
    assert_true(argument_count >= 0);
    assert_true(argument_values != nullptr);

    int32_t count = 0;

    for (int32_t j = 0; (j < COMMAND_LINE_ARGUMENT_VALUES_MAX) && (j < argument_count); j++) {
        // count grows with i, so i < COMMAND_LINE_LENGTH - 1 holds whenever count < ... does
        for (int32_t i = 0; (i < (COMMAND_LINE_LENGTH - 1)) &&
                            (count < (COMMAND_LINE_LENGTH - 1)) && argument_values[j][i];
             i++) {
            command_line_text[count++] = argument_values[j][i];
        }

        if (count < (COMMAND_LINE_LENGTH - 1)) {
            command_line_text[count++] = ' ';
        } else {
            break;
        }
    }

    command_line_text[count] = 0;
}

/*
================
argument_initialize
================
*/
void argument_initialize(int32_t argument_count, const char **argument_values) {
    assert_true(argument_count >= 0);
    assert_true(argument_values != nullptr);

    command_line_text_build(argument_count, argument_values);

    bool safe = false;

    for (command_line_argument_count = 0;
         (command_line_argument_count < COMMAND_LINE_ARGUMENT_VALUES_MAX) &&
         (command_line_argument_count < argument_count);
         command_line_argument_count++) {
        command_line_argument_values[command_line_argument_count] =
            argument_values[command_line_argument_count];
        if (!string_compare("-safe", argument_values[command_line_argument_count])) {
            safe = true;
        }
    }

    if (safe) {
        // force all the safe-mode switches. Note that we reserved extra space in
        // case we need to add these, so we don't need an overflow check
        for (int32_t i = 0; i < SAFE_ARGUMENT_VALUES_COUNT; i++) {
            command_line_argument_values[command_line_argument_count] = safe_argument_values[i];
            command_line_argument_count++;
        }
    }

    command_line_argument_values[command_line_argument_count] = argument_values_dummy;

    if (argument_find("-rogue")) {
        rogue = true;
        standard_quake = false;
    }

    if (argument_find("-hipnotic")) {
        hipnotic = true;
        standard_quake = false;
    }
}

/*
================
common_initialize
================
*/
void common_initialize(const char * /* basedir */) {
    // the arguments were stored by argument_initialize before this
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_values[command_line_argument_count] != nullptr);

    uint8_t swap_test[2] = {1, 0};

    // Big*/Little* are plain functions for a little-endian host; refuse to
    // run anywhere else rather than swap the wrong way.
    if (*reinterpret_cast<int16_t *>(swap_test) != 1) {
        system_error("COM_Init: big-endian hosts are not supported");
    }
    big_endian = false;

    console_variable_register(&registered);
    console_variable_register(&command_line);
    command_add("path", COMMAND_PATH_PRINT_COMMAND);

    file_system_initialize();
    assert_true(file_search_paths != nullptr);
    registered_check();
}

/*
============
va

does a varargs printf into a temp buffer, so I don't need to have
varargs versions of all text functions.
FIXME: make this buffer size safe someday
============
*/
[[nodiscard]] __attribute__((format(printf, 1, 2))) char *
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
string_format_temporary(const char *format, ...) {
    assert_true(format != nullptr);

    static char string[1024];

    va_list argument_pointer;
    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    (void)vsnprintf(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    // vsnprintf cuts the text to the buffer and terminates it
    assert_true(string[array_count(string) - 1] == 0);
    return string;
}

/// just for debugging

/*
=============================================================================

QUAKE FILESYSTEM

=============================================================================
*/

int32_t file_size;

//
// in memory
//

typedef struct {
    char name[QUAKE_PATH_MAX];
    int32_t file_position, file_length;
} pack_file_t;

typedef struct pack_archive_t {
    char file_name[OPERATING_SYSTEM_PATH_MAX];
    int32_t handle;
    int32_t files_count;
    pack_file_t *files;
} pack_archive_t;

//
// on disk
//
typedef struct {
    char name[56];
    int32_t file_position, file_length;
} pack_file_disk_t;

typedef struct {
    char identifier[4];
    int32_t directory_offset;
    int32_t directory_length;
} pack_header_disk_t;

constexpr int32_t FILES_IN_PACK_MAX = 2048;

static char file_cache_directory[OPERATING_SYSTEM_PATH_MAX];
char file_game_directory[OPERATING_SYSTEM_PATH_MAX];

typedef struct search_path_t {
    char file_name[OPERATING_SYSTEM_PATH_MAX];
    pack_archive_t *pack; // only one of filename / pack will be used
    struct search_path_t *next;
} search_path_t;

search_path_t *file_search_paths;

/*
============
path_print_command

============
*/
void path_print_command(void) {
    assert_true(file_search_paths != nullptr);
    assert_true(file_game_directory[0] != 0);

    console_printf("Current search path:\n");
    search_path_t *string = file_search_paths;
    for (int32_t walked = 0;
         loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, string = string->next) {
        if (string->pack) {
            console_printf("%s (%i files)\n", string->pack->file_name, string->pack->files_count);
        } else {
            console_printf("%s\n", string->file_name);
        }
    }
}

/*
============
file_write

The filename will be prefixed by the current game directory
============
*/
void file_write(const char *file_name, void *data, int32_t length) {
    assert_true(file_name != nullptr);
    assert_true(length >= 0);

    assert_true(data != nullptr);

    // text longer than the buffer is cut
    char name[OPERATING_SYSTEM_PATH_MAX];
    (void)snprintf(name, sizeof(name), "%s/%s", file_game_directory, file_name);

    int32_t handle = system_file_open_write(name);
    if (handle == -1) {
        system_printf("COM_WriteFile: failed on %s\n", name);
        return;
    }

    system_printf("COM_WriteFile: %s\n", name);
    system_file_write_exact(handle, data, length);
    system_file_close(handle);
}

/*
============
path_create

Only used for file_copy
============
*/
static void path_create(char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);

    char *offset = path + 1;
    for (int32_t scanned = 0; loop_iteration_check(*offset != 0, scanned, TEXT_LENGTH_MAX);
         scanned++, offset++) {
        if (*offset == '/') { // create the directory
            *offset = 0;
            system_directory_make(path);
            *offset = '/';
        }
    }
}

/*
===========
file_copy

Copies a file over from the net to the local cache, creating any directories
needed.  This is for the convenience of developers using ISDN from home.
===========
*/
static void file_copy(char *network_path, char *cache_path) {
    assert_true(network_path != nullptr);
    assert_true(cache_path != nullptr);

    int32_t count;

    int32_t input;
    int32_t remaining = system_file_open_read(network_path, &input);
    path_create(cache_path); // create directories up to the cache file
    int32_t output = system_file_open_write(cache_path);

    assert_true(input >= 0);
    assert_true(remaining <= FILE_LENGTH_MAX);
    char buffer[4096];
    const int32_t chunks_count = remaining > 0
                                     ? (remaining + static_cast<int32_t>(sizeof(buffer)) - 1) /
                                           static_cast<int32_t>(sizeof(buffer))
                                     : 0;
    for (int32_t chunk = 0; chunk < loop_bound_check(chunks_count, FILE_LENGTH_MAX); chunk++) {
        if (static_cast<uint32_t>(remaining) < sizeof(buffer)) {
            count = remaining;
        } else {
            count = sizeof(buffer);
        }
        system_file_read_exact(input, buffer, count);
        system_file_write_exact(output, buffer, count);
        remaining -= count;
    }

    system_file_close(input);
    system_file_close(output);
}

typedef struct {
    int32_t handle;
    FILE *file;
} file_found_t;

/*
===========
file_find

Finds the file in the search path.
Sets file_size and one of handle or file
===========
*/
// Looks for file_name in a pak file. Opens it and sets file_size when it is there.
[[nodiscard]] static bool
file_find_in_pack(pack_archive_t *pak, const char *file_name, bool stdio, file_found_t *found) {
    assert_true(pak != nullptr);
    assert_true(file_name != nullptr);
    assert_true(found != nullptr);
    assert_true(pak->files_count >= 0);
    assert_true(pak->files_count <= FILES_IN_PACK_MAX);

    // look through all the pak file elements
    for (int32_t i = 0; i < pak->files_count; i++) {
        if (!strcmp(pak->files[i].name, file_name)) { // found it!
            system_printf("PackFile: %s : %s\n", pak->file_name, file_name);
            if (!stdio) {
                found->handle = pak->handle;
                system_file_seek(pak->handle, pak->files[i].file_position);
            } else { // open a new file on the pakfile
                found->file = fopen(pak->file_name, "rb");
                if (found->file) {
                    if (fseek(found->file, pak->files[i].file_position, SEEK_SET) != 0) {
                        system_error("file_find: can't seek in %s", pak->file_name);
                    }
                }
            }
            file_size = pak->files[i].file_length;
            return true;
        }
    }
    return false;
}

// Looks for file_name in a directory of the search path. Opens it and sets file_size
// when it is there.
[[nodiscard]] static bool file_find_in_directory(
    const search_path_t *search, const char *file_name, bool stdio, file_found_t *found
) {
    assert_true(search != nullptr);
    assert_true(file_name != nullptr);
    assert_true(found != nullptr);

    // check a file in the directory tree
    if (!static_registered) { // if not a registered version, don't ever go beyond base
        if (strchr(file_name, '/') || strchr(file_name, '\\')) {
            return false;
        }
    }

    // text longer than the buffer is cut
    char network_path[OPERATING_SYSTEM_PATH_MAX];
    (void)snprintf(network_path, sizeof(network_path), "%s/%s", search->file_name, file_name);

    int32_t find_time = system_file_time(network_path);
    if (find_time == -1) {
        return false;
    }

    // see if the file needs to be updated in the cache
    if (file_cache_directory[0]) {
        // text longer than the buffer is cut
        char cache_path[OPERATING_SYSTEM_PATH_MAX];
        (void)snprintf(cache_path, sizeof(cache_path), "%s%s", file_cache_directory, network_path);

        int32_t cache_time = system_file_time(cache_path);

        if (cache_time < find_time) {
            file_copy(network_path, cache_path);
        }
        string_copy(network_path, cache_path);
    }

    system_printf("FindFile: %s\n", network_path);
    int32_t handle;
    file_size = system_file_open_read(network_path, &handle);
    if (!stdio) {
        found->handle = handle;
    } else {
        system_file_close(handle);
        found->file = fopen(network_path, "rb");
    }
    return true;
}

[[nodiscard]] static int32_t file_find(const char *file_name, bool stdio, file_found_t *found) {
    assert_true(file_name != nullptr);
    assert_true(found != nullptr);
    assert_true(file_search_paths != nullptr);

    //
    // search through the path, one element at a time
    //
    search_path_t *search = file_search_paths;
    if (progs_hack) { // gross hack to use quake 1 progs with quake 2 maps
        if (!strcmp(file_name, "progs.dat")) {
            search = search->next;
        }
    }

    for (int32_t walked = 0;
         loop_iteration_check(search != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, search = search->next) {
        // is the element a pak file?
        bool is_found = search->pack ? file_find_in_pack(search->pack, file_name, stdio, found)
                                     : file_find_in_directory(search, file_name, stdio, found);
        if (is_found) {
            return file_size;
        }
    }

    system_printf("FindFile: can't find %s\n", file_name);

    if (!stdio) {
        found->handle = -1;
    } else {
        found->file = NULL;
    }
    file_size = -1;
    return -1;
}

/*
===========
file_open

filename never has a leading slash, but may contain directory walks
returns a handle and a length
it may actually be inside a pak file
===========
*/
[[nodiscard]] int32_t file_open(const char *file_name, int32_t *handle) {
    assert_true(handle != nullptr);
    assert_true(file_name != nullptr);

    file_found_t found = {-1, NULL};
    int32_t length = file_find(file_name, false, &found);
    *handle = found.handle;
    // a found file has a length, a missing one has no handle
    assert_true((length >= 0) == (found.handle != -1));
    return length;
}

/*
===========
file_open_stdio

If the requested file is inside a packfile, a new FILE * will be opened
into the file.
===========
*/
[[nodiscard]] FILE *file_open_stdio(const char *file_name) {
    assert_true(file_name != nullptr);
    assert_true(file_search_paths != nullptr);

    file_found_t found = {-1, NULL};
    (void)file_find(file_name, true, &found); // the length is also left in file_size
    return found.file;
}

/*
============
file_close

If it is a pak file handle, don't really close it
============
*/
void file_close(int32_t handle) {
    assert_true(handle >= 0);
    assert_true(file_search_paths != nullptr);

    search_path_t *string = file_search_paths;
    for (int32_t walked = 0;
         loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, string = string->next) {
        if (string->pack && string->pack->handle == handle) {
            return;
        }
    }

    system_file_close(handle);
}

/*
============
file_load

Filename are reletive to the quake directory.
Allways appends a 0 byte.
============
*/
static cache_user_t *load_cache;
static uint8_t *load_buffer;
static int32_t load_size;

[[nodiscard]] static uint8_t *file_load(const char *path, int32_t use_hunk) {
    assert_true(path != nullptr);
    assert_true(use_hunk >= 0 && use_hunk <= 4);

    uint8_t *buffer = NULL; // quiet compiler warning

    // look for it in the filesystem or pack files
    int32_t handle;
    int32_t length = file_open(path, &handle);
    if (handle == -1) {
        return NULL;
    }

    // extract the filename base name for hunk tag
    char base[32];
    path_file_base(path, base, static_cast<int32_t>(sizeof(base)));

    if (use_hunk == 1) {
        buffer = static_cast<uint8_t *>(hunk_name_allocate(length + 1, base));
    } else if (use_hunk == 2) {
        buffer = static_cast<uint8_t *>(hunk_temporary_allocate(length + 1));
    } else if (use_hunk == 0) {
        buffer = static_cast<uint8_t *>(zone_allocate(length + 1));
    } else if (use_hunk == 3) {
        buffer = static_cast<uint8_t *>(cache_allocate(load_cache, length + 1, base));
    } else if (use_hunk == 4) {
        if (length + 1 > load_size) {
            buffer = static_cast<uint8_t *>(hunk_temporary_allocate(length + 1));
        } else {
            buffer = load_buffer;
        }
    } else {
        system_error("COM_LoadFile: bad usehunk");
    }

    if (!buffer) {
        system_error("COM_LoadFile: not enough space for %s", path);
    }

    assert_true(length >= 0);
    (buffer)[length] = 0;

    draw_disc_begin();
    system_file_read_exact(handle, buffer, length);
    file_close(handle);
    draw_disc_end();

    return buffer;
}

[[nodiscard]] uint8_t *file_hunk_load(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);

    return file_load(path, 1);
}

[[nodiscard]] uint8_t *file_temporary_load(const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);

    return file_load(path, 2);
}

void file_cache_load(char *path, struct cache_user_t *cache_user) {
    assert_true(path != nullptr);
    assert_true(cache_user != nullptr);

    load_cache = cache_user;
    // the data is delivered through load_cache, set just before
    (void)file_load(path, 3);
}

// uses temp hunk if larger than bufsize
[[nodiscard]] uint8_t *file_stack_load(const char *path, void *buffer, int32_t buffer_size) {
    assert_true(buffer_size >= 0);
    assert_true(path != nullptr);

    load_buffer = static_cast<uint8_t *>(buffer);
    load_size = buffer_size;
    uint8_t *loaded = file_load(path, 4);

    // the file is read into the caller's buffer or into the temporary hunk
    assert_true(loaded == nullptr || loaded == load_buffer || buffer_size < file_size + 1);
    return loaded;
}

/*
=================
pack_file_load

Takes an explicit (not game tree related) path to a pak file.

Loads the header and directory, adding the files at the beginning
of the list so they override previous pack files.
=================
*/
// Reads and checks the header of the pak file open as pack_handle.
[[nodiscard]] static pack_header_disk_t
pack_header_read(int32_t pack_handle, const char *pack_file) {
    assert_true(pack_handle >= 0);
    assert_true(pack_file != nullptr);

    pack_header_disk_t header;
    system_file_read_exact(pack_handle, &header, sizeof(header));
    if (header.identifier[0] != 'P' || header.identifier[1] != 'A' || header.identifier[2] != 'C' ||
        header.identifier[3] != 'K') {
        system_error("%s is not a packfile", pack_file);
    }
    header.directory_offset = endian_little_long(header.directory_offset);
    header.directory_length = endian_little_long(header.directory_length);
    return header;
}

// Reads the directory of the pak file into info, and flags the game as modified when
// its crc differs from the original file.
static void
pack_directory_read(int32_t pack_handle, const pack_header_disk_t *header, pack_file_disk_t *info) {
    assert_true(header != nullptr);
    assert_true(info != nullptr);
    assert_true(
        header->directory_length <= static_cast<int32_t>(FILES_IN_PACK_MAX * sizeof(*info))
    );

    system_file_seek(pack_handle, header->directory_offset);
    system_file_read_exact(pack_handle, info, header->directory_length);

    // crc the directory to check for modifications
    uint16_t crc;
    crc_initialize(&crc);
    for (int32_t i = 0; i < header->directory_length; i++) {
        crc_byte_process(&crc, (reinterpret_cast<uint8_t *>(info))[i]);
    }
    if (crc != PAK_0_CRC) {
        file_modified = true;
    }
}

[[nodiscard]] pack_archive_t *pack_file_load(const char *pack_file) {
    assert_true(pack_file != nullptr);

    int32_t pack_handle;
    if (system_file_open_read(pack_file, &pack_handle) == -1) {
        //              console_printf ("Couldn't open %s\n", packfile);
        return NULL;
    }
    pack_header_disk_t header = pack_header_read(pack_handle, pack_file);
    // the directory is read from inside the file, into the info array
    assert_true(header.directory_offset >= 0);
    assert_true(header.directory_length >= 0);

    int32_t pack_files_count = static_cast<int32_t>(
        static_cast<uint32_t>(header.directory_length) / sizeof(pack_file_disk_t)
    );

    if (pack_files_count > FILES_IN_PACK_MAX) {
        system_error("%s has %i files", pack_file, pack_files_count);
    }

    if (pack_files_count != PAK_0_COUNT) {
        file_modified = true; // not the original file
    }

    pack_file_t *new_files = static_cast<pack_file_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(pack_files_count) * sizeof(pack_file_t)),
        "packfile"
    ));

    pack_file_disk_t info[FILES_IN_PACK_MAX];
    pack_directory_read(pack_handle, &header, info);

    // parse the directory
    for (int32_t i = 0; i < pack_files_count; i++) {
        string_copy(new_files[i].name, info[i].name);
        new_files[i].file_position = endian_little_long(info[i].file_position);
        new_files[i].file_length = endian_little_long(info[i].file_length);
    }

    pack_archive_t *pack = static_cast<pack_archive_t *>(hunk_allocate(sizeof(pack_archive_t)));
    string_copy(pack->file_name, pack_file);
    pack->handle = pack_handle;
    pack->files_count = pack_files_count;
    pack->files = new_files;

    console_printf("Added packfile %s (%i files)\n", pack_file, pack_files_count);
    assert_true(pack->files_count == pack_files_count);
    assert_true(pack->handle >= 0);
    return pack;
}

/*
================
file_game_directory_add

Sets file_game_directory, adds the directory to the head of the path,
then loads and adds pak1.pak pak2.pak ... 
================
*/
static void file_game_directory_add(char *direction) {
    assert_true(direction != nullptr);

    char pak_file[OPERATING_SYSTEM_PATH_MAX];

    assert_true(direction[0] != 0);
    assert_true(string_length(direction) < OPERATING_SYSTEM_PATH_MAX);

    string_copy(file_game_directory, direction);

    //
    // add the directory to the search path
    //
    search_path_t *search = static_cast<search_path_t *>(hunk_allocate(sizeof(search_path_t)));
    string_copy(search->file_name, direction);
    search->next = file_search_paths;
    file_search_paths = search;

    //
    // add any pak files in the format pak0.pak pak1.pak, ...
    //
    // every pak file found adds a node to the search path list
    for (int32_t i = 0; loop_iteration_check(true, i, LINKED_LIST_LENGTH_MAX); i++) {
        // text longer than the buffer is cut
        (void)snprintf(pak_file, sizeof(pak_file), "%s/pak%i.pak", direction, i);
        pack_archive_t *pak = pack_file_load(pak_file);
        if (!pak) {
            break;
        }
        search = static_cast<search_path_t *>(hunk_allocate(sizeof(search_path_t)));
        search->pack = pak;
        search->next = file_search_paths;
        file_search_paths = search;
    }
    assert_true(file_search_paths != nullptr);

    //
    // add the contents of the parms.txt file to the end of the command line
    //
}

/*
================
file_system_initialize
================
*/
// Gets the base directory: -basedir <path> overrides the system supplied one (under GAME_NAME).
static void file_base_directory_get(char *base_directory) {
    assert_true(base_directory != nullptr);
    assert_true(host_parameters.base_directory != nullptr);

    int32_t i = argument_find("-basedir");
    if (i && i < command_line_argument_count - 1) {
        assert_true((i + 1) >= 0);
        assert_true((i + 1) < array_count(command_line_argument_values));
        string_copy(base_directory, command_line_argument_values[i + 1]);
    } else {
        string_copy(base_directory, host_parameters.base_directory);
    }

    int32_t j = static_cast<int32_t>(strlen(base_directory));

    if (j > 0) {
        if ((base_directory[j - 1] == '\\') || (base_directory[j - 1] == '/')) {
            base_directory[j - 1] = 0;
        }
    }
}

// Sets the cache directory: -cachedir <path> overrides the system supplied one (NULL or
// /qcache), and -cachedir - disables caching.
static void file_cache_directory_set(void) {
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_MAX);

    int32_t i = argument_find("-cachedir");
    if (i && i < command_line_argument_count - 1) {
        if (command_line_argument_values[i + 1][0] == '-') {
            file_cache_directory[0] = 0;
        } else {
            string_copy(file_cache_directory, command_line_argument_values[i + 1]);
        }
    } else if (host_parameters.cache_directory) {
        string_copy(file_cache_directory, host_parameters.cache_directory);
    } else {
        file_cache_directory[0] = 0;
    }
}

// -path <dir or packfile> [<dir or packfile>] ...
// Fully specifies the exact serach path, overriding the generated one.
static void file_search_path_override(int32_t path_argument) {
    assert_true(path_argument > 0);
    assert_true(path_argument < command_line_argument_count);

    file_modified = true;
    file_search_paths = NULL;
    for (int32_t i = path_argument + 1; i < command_line_argument_count; i++) {
        if (!command_line_argument_values[i] || command_line_argument_values[i][0] == '+' ||
            command_line_argument_values[i][0] == '-') {
            break;
        }

        search_path_t *search = static_cast<search_path_t *>(hunk_allocate(sizeof(search_path_t)));
        if (!strcmp(path_file_extension(command_line_argument_values[i]), "pak")) {
            assert_true(i >= 0);
            assert_true(i < array_count(command_line_argument_values));
            search->pack = pack_file_load(command_line_argument_values[i]);
            if (!search->pack) {
                system_error("Couldn't load packfile: %s", command_line_argument_values[i]);
            }
        } else {
            string_copy(search->file_name, command_line_argument_values[i]);
        }
        search->next = file_search_paths;
        file_search_paths = search;
    }
}

void file_system_initialize(void) {
    char base_directory[OPERATING_SYSTEM_PATH_MAX];
    file_base_directory_get(base_directory);

    file_cache_directory_set();

    //
    // start up with GAME_NAME by default (id1)
    //
    file_game_directory_add(string_format_temporary("%s/" GAME_NAME, base_directory));

    if (argument_find("-rogue")) {
        file_game_directory_add(string_format_temporary("%s/rogue", base_directory));
    }
    if (argument_find("-hipnotic")) {
        file_game_directory_add(string_format_temporary("%s/hipnotic", base_directory));
    }

    //
    // -game <gamedir>
    // Adds basedir/gamedir as an override game
    //
    int32_t game_argument = argument_find("-game");
    if (game_argument && game_argument < command_line_argument_count - 1) {
        file_modified = true;
        file_game_directory_add(string_format_temporary(
            "%s/%s", base_directory, command_line_argument_values[game_argument + 1]
        ));
    }

    int32_t path_argument = argument_find("-path");
    if (path_argument) {
        file_search_path_override(path_argument);
    }

    if (argument_find("-proghack")) {
        progs_hack = true;
    }
}
