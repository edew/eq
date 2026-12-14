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
// common.c -- misc functions used in client and server

#include <ctype.h>

#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"

constexpr int32_t SAFE_ARGUMENT_VALUES_COUNT = 6;
static_assert(
    COMMAND_LINE_ARGUMENT_VALUES_CAPACITY ==
    COMMAND_LINE_ARGUMENT_VALUES_MAX + SAFE_ARGUMENT_VALUES_COUNT + 1
);

user_command_t null_command; // guarenteed to be zero

static const char *argument_values_dummy = " ";

static const char *safe_argument_values[SAFE_ARGUMENT_VALUES_COUNT] = {
    "-stdvid", "-nolan", "-nosound", "-nocdaudio", "-nojoy", "-nomouse"
};

console_variable_t registered = {"registered", "0"};

static bool file_modified; // set true if using non-id files

static int32_t static_registered = 1; // only for startup check, then set

static void file_system_initialize(void);

// if a packfile directory differs from this, it is assumed to be hacked
constexpr int32_t PAK_0_COUNT = 339;
constexpr int32_t PAK_0_CRC = 52883;

bool standard_quake = true, rogue, hipnotic;

char game_directory_file[OPERATING_SYSTEM_PATH_MAX];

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

The "base directory" is the path to the directory holding the quake.exe and all game directories.  The sys_* files pass this to host_initialize in quake_parameters_t->basedir.  This can be overridden with the "-basedir" command line parm to allow code debugging in a different directory.  The base directory is
only used during filesystem initialization.

The "game directory" is the first tree on the search path and directory that all generated files (savegames, screenshots, demos, config files) will be saved to.  This can be overridden with the "-game" command line parameter.  The game directory can never be changed while quake is executing.  This is a precacution against having a malicious server instruct clients to write files over areas they shouldn't.

The "cache directory" is only used during development to save network bandwidth, especially over ISDN / T1 lines.  If there is a cache directory
specified, when a file is found by the normal search path, it will be mirrored
into the cache directory, then opened there.
	
*/

//============================================================================

// link_clear is used for new headnodes
void link_clear(list_link_t *link_entry) {
    assert_true(link_entry != nullptr);
    link_entry->previous = link_entry->next = link_entry;
}

void link_remove(list_link_t *link_entry) {
    assert_true(link_entry != nullptr);
    assert_true(link_entry->next != nullptr && link_entry->previous != nullptr);
    link_entry->next->previous = link_entry->previous;
    link_entry->previous->next = link_entry->next;
}

void link_before_insert(list_link_t *link_entry, list_link_t *before) {
    assert_true(link_entry != nullptr && before != nullptr);
    assert_true(link_entry != before);
    assert_true(before->previous != nullptr);
    link_entry->next = before;
    link_entry->previous = before->previous;
    link_entry->previous->next = link_entry;
    link_entry->next->previous = link_entry;
}

void link_after_insert(list_link_t *link_entry, list_link_t *after) {
    assert_true(link_entry != nullptr && after != nullptr);
    assert_true(link_entry != after);
    assert_true(after->next != nullptr);
    link_entry->next = after->next;
    link_entry->previous = after;
    link_entry->previous->next = link_entry;
    link_entry->next->previous = link_entry;
}

/*
============================================================================

					LIBRARY REPLACEMENT FUNCTIONS

============================================================================
*/

int32_t string_to_integer(const char *string) {
    assert_true(string != nullptr);
    assert_true(strlen(string) < static_cast<size_t>(TEXT_LENGTH_MAX));
    int32_t value;
    int32_t sign;
    int32_t character;

    if (*string == '-') {
        sign = -1;
        string++;
    } else {
        sign = 1;
    }

    value = 0;

    //
    // check for hex
    //
    if (string[0] == '0' && (string[1] == 'x' || string[1] == 'X')) {
        string += 2;
        for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
             iteration++) {
            character = character_sign_extend(*string++);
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
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        character = character_sign_extend(*string++);
        if (character < '0' || character > '9') {
            return value * sign;
        }
        value = value * 10 + character - '0';
    }
    system_error("string_to_integer: a number of more than %d characters", TEXT_LENGTH_MAX);
}

[[nodiscard]] static double string_hex_parse(const char *string) {
    assert_true(string != nullptr);
    assert_true(strlen(string) < static_cast<size_t>(TEXT_LENGTH_MAX));
    double value = 0;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        const int32_t character = character_sign_extend(*string++);
        if (character >= '0' && character <= '9') {
            value = (value * 16) + character - '0';
        } else if (character >= 'a' && character <= 'f') {
            value = (value * 16) + character - 'a' + 10;
        } else if (character >= 'A' && character <= 'F') {
            value = (value * 16) + character - 'A' + 10;
        } else {
            return value;
        }
    }
    return value;
}

[[nodiscard]] static double string_decimal_parse(const char *string) {
    assert_true(string != nullptr);
    assert_true(strlen(string) < static_cast<size_t>(TEXT_LENGTH_MAX));
    double value = 0;
    int32_t decimal = -1;
    int32_t total = 0;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        const int32_t character = character_sign_extend(*string++);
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
        return value;
    }
    for (int32_t iteration = 0; loop_iteration_check(total > decimal, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        value /= 10;
        total--;
    }
    return value;
}

float string_to_float(const char *string) {
    assert_true(string != nullptr);
    assert_true(strlen(string) < static_cast<size_t>(TEXT_LENGTH_MAX));
    int32_t sign = 1;
    if (*string == '-') {
        sign = -1;
        string++;
    }

    // check for hex
    if (string[0] == '0' && (string[1] == 'x' || string[1] == 'X')) {
        return static_cast<float>(string_hex_parse(string + 2) * sign);
    }

    // check for character
    if (string[0] == '\'') {
        return static_cast<float>(sign * string[1]);
    }

    // assume decimal
    return static_cast<float>(string_decimal_parse(string) * sign);
}

/*
============================================================================

					BYTE ORDER FUNCTIONS

============================================================================
*/

bool big_endian;

int16_t endian_big_short(int16_t length) {
    assert_true(!big_endian);
    uint8_t byte_1;
    uint8_t byte_2;

    byte_1 = length & 255;
    byte_2 = (length >> 8) & 255;

    return static_cast<int16_t>((byte_1 << 8) + byte_2);
}

int16_t endian_little_short(int16_t length) {
    assert_true(!big_endian);
    return length;
}

int32_t endian_big_long(int32_t length) {
    assert_true(!big_endian);
    uint8_t byte_1;
    uint8_t byte_2;
    uint8_t byte_3;
    uint8_t byte_4;

    byte_1 = length & 255;
    byte_2 = (length >> 8) & 255;
    byte_3 = (length >> 16) & 255;
    byte_4 = (length >> 24) & 255;

    return (static_cast<int32_t>(byte_1) << 24) + (static_cast<int32_t>(byte_2) << 16) +
           (static_cast<int32_t>(byte_3) << 8) + byte_4;
}

int32_t endian_little_long(int32_t length) {
    assert_true(!big_endian);
    return length;
}

float endian_big_float(float factor) {
    assert_true(!big_endian);

    union {
        float f;
        uint8_t b[4];
    } input, output;

    input.f = factor;
    output.b[0] = input.b[3];
    output.b[1] = input.b[2];
    output.b[2] = input.b[1];
    output.b[3] = input.b[0];
    return output.f;
}

float endian_little_float(float factor) {
    assert_true(!big_endian);
    return factor;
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

void message_char_write(sized_buffer_t *sized_buffer, int32_t character) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    uint8_t *buffer;

    buffer = static_cast<uint8_t *>(sized_buffer_space_get(sized_buffer, 1));
    buffer[0] = static_cast<uint8_t>(character);
}

void message_byte_write(sized_buffer_t *sized_buffer, int32_t character) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    uint8_t *buffer;

    buffer = static_cast<uint8_t *>(sized_buffer_space_get(sized_buffer, 1));
    buffer[0] = static_cast<uint8_t>(character);
}

void message_short_write(sized_buffer_t *sized_buffer, int32_t character) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    uint8_t *buffer;

    buffer = static_cast<uint8_t *>(sized_buffer_space_get(sized_buffer, 2));
    buffer[0] = character & 0xff;
    buffer[1] = static_cast<uint8_t>(character >> 8);
}

void message_long_write(sized_buffer_t *sized_buffer, int32_t character) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    uint8_t *buffer;

    buffer = static_cast<uint8_t *>(sized_buffer_space_get(sized_buffer, 4));
    buffer[0] = character & 0xff;
    buffer[1] = (character >> 8) & 0xff;
    buffer[2] = (character >> 16) & 0xff;
    buffer[3] = static_cast<uint8_t>(character >> 24);
}

void message_float_write(sized_buffer_t *sized_buffer, float factor) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );

    union {
        float f;
        int32_t l;
    } converter;

    converter.f = factor;
    converter.l = endian_little_long(converter.l);

    sized_buffer_write(sized_buffer, &converter.l, 4);
}

void message_string_write(sized_buffer_t *sized_buffer, const char *string) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    if (!string) {
        sized_buffer_write(sized_buffer, "", 1);
    } else {
        sized_buffer_write(sized_buffer, string, string_length(string) + 1);
    }
}

void message_coordinate_write(sized_buffer_t *sized_buffer, float factor) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    message_short_write(sized_buffer, static_cast<int32_t>(factor * 8));
}

void message_angle_write(sized_buffer_t *sized_buffer, float factor) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    message_byte_write(sized_buffer, static_cast<int32_t>(factor * 256 / 360) & 255);
}

void message_angle_16_write(sized_buffer_t *sized_buffer, float factor) {
    assert_true(sized_buffer != nullptr);
    assert_true(
        sized_buffer->size_current >= 0 && sized_buffer->size_current <= sized_buffer->size_max
    );
    message_short_write(sized_buffer, static_cast<int32_t>(factor * 65536 / 360) & 65535);
}

[[nodiscard]] static int32_t
user_command_delta_bits(const user_command_t *from, const user_command_t *command) {
    assert_true(from != nullptr);
    assert_true(command != nullptr);
    int32_t bits = 0;
    if (!float_is_exactly(command->angles[0], from->angles[0])) {
        bits |= CLIENT_MOVE_ANGLE_1;
    }
    if (!float_is_exactly(command->angles[1], from->angles[1])) {
        bits |= CLIENT_MOVE_ANGLE_2;
    }
    if (!float_is_exactly(command->angles[2], from->angles[2])) {
        bits |= CLIENT_MOVE_ANGLE_3;
    }
    if (command->forward_move != from->forward_move) {
        bits |= CLIENT_MOVE_FORWARD;
    }
    if (command->side_move != from->side_move) {
        bits |= CLIENT_MOVE_SIDE;
    }
    if (command->up_move != from->up_move) {
        bits |= CLIENT_MOVE_UP;
    }
    if (command->buttons != from->buttons) {
        bits |= CLIENT_MOVE_BUTTONS;
    }
    if (command->impulse != from->impulse) {
        bits |= CLIENT_MOVE_IMPULSE;
    }
    return bits;
}

void message_delta_user_command_write(
    sized_buffer_t *buffer, user_command_t *from, user_command_t *command
) {
    assert_true(buffer != nullptr);
    assert_true(from != nullptr && command != nullptr);
    assert_true(buffer->size_current >= 0 && buffer->size_current <= buffer->size_max);

    // send the movement message
    const int32_t bits = user_command_delta_bits(from, command);

    message_byte_write(buffer, bits);

    if (bits & CLIENT_MOVE_ANGLE_1) {
        message_angle_16_write(buffer, command->angles[0]);
    }
    if (bits & CLIENT_MOVE_ANGLE_2) {
        message_angle_16_write(buffer, command->angles[1]);
    }
    if (bits & CLIENT_MOVE_ANGLE_3) {
        message_angle_16_write(buffer, command->angles[2]);
    }

    if (bits & CLIENT_MOVE_FORWARD) {
        message_short_write(buffer, command->forward_move);
    }
    if (bits & CLIENT_MOVE_SIDE) {
        message_short_write(buffer, command->side_move);
    }
    if (bits & CLIENT_MOVE_UP) {
        message_short_write(buffer, command->up_move);
    }

    if (bits & CLIENT_MOVE_BUTTONS) {
        message_byte_write(buffer, command->buttons);
    }
    if (bits & CLIENT_MOVE_IMPULSE) {
        message_byte_write(buffer, command->impulse);
    }
    message_byte_write(buffer, command->milliseconds);
}

//
// reading functions
//
int32_t message_read_position;
bool message_bad_read;

void message_reading_begin(void) {
    assert_true(network_message.size_current >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    message_read_position = 0;
    message_bad_read = false;
}

int32_t message_read_count_get(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current >= 0);
    return message_read_position;
}

// returns -1 and sets message_bad_read if no more characters are available
int32_t message_char_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    int32_t character;

    if (message_read_position + 1 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    character =
        character_sign_extend(static_cast<char>(network_message.data[message_read_position]));
    message_read_position++;

    return character;
}

int32_t message_byte_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    int32_t character;

    if (message_read_position + 1 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    character = network_message.data[message_read_position];
    message_read_position++;

    return character;
}

int32_t message_short_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    int32_t character;

    if (message_read_position + 2 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    character = static_cast<int16_t>(
        network_message.data[message_read_position] +
        (network_message.data[message_read_position + 1] << 8)
    );

    message_read_position += 2;

    return character;
}

int32_t message_long_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    int32_t character;

    if (message_read_position + 4 > network_message.size_current) {
        message_bad_read = true;
        return -1;
    }

    character = network_message.data[message_read_position] +
                (network_message.data[message_read_position + 1] << 8) +
                (network_message.data[message_read_position + 2] << 16) +
                (network_message.data[message_read_position + 3] << 24);

    message_read_position += 4;

    return character;
}

float message_float_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(message_read_position + 4 <= network_message.size_max);

    union {
        uint8_t b[4];
        float f;
        int32_t l;
    } converter;

    converter.b[0] = network_message.data[message_read_position];
    converter.b[1] = network_message.data[message_read_position + 1];
    converter.b[2] = network_message.data[message_read_position + 2];
    converter.b[3] = network_message.data[message_read_position + 3];
    message_read_position += 4;

    converter.l = endian_little_long(converter.l);

    return converter.f;
}

char *message_string_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    static char string[2048];
    int32_t length;
    int32_t character;

    length = 0;
    for (; length < static_cast<int32_t>(sizeof(string)) - 1; length++) {
        character = message_char_read();
        if (character == -1 || character == 0) {
            break;
        }
        string[length] = static_cast<char>(character);
    }

    string[length] = 0;

    return string;
}

char *message_string_line_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    static char string[2048];
    int32_t length;
    int32_t character;

    length = 0;
    for (; length < static_cast<int32_t>(sizeof(string)) - 1; length++) {
        character = message_char_read();
        if (character == -1 || character == 0 || character == '\n') {
            break;
        }
        string[length] = static_cast<char>(character);
    }

    string[length] = 0;

    return string;
}

float message_coordinate_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current >= 0);
    return static_cast<float>(message_short_read() * (1.0 / 8));
}

float message_angle_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current >= 0);
    return static_cast<float>(message_char_read() * (360.0 / 256));
}

float message_angle_16_read(void) {
    assert_true(message_read_position >= 0);
    assert_true(network_message.size_current >= 0);
    return static_cast<float>(message_short_read() * (360.0 / 65536));
}

void message_delta_user_command_read(user_command_t *from, user_command_t *move) {
    assert_true(from != nullptr && move != nullptr);
    assert_true(from != move);
    assert_true(message_read_position >= 0);
    int32_t bits;

    memory_copy(move, from, sizeof(*move));

    bits = message_byte_read();

    // read current angles
    if (bits & CLIENT_MOVE_ANGLE_1) {
        move->angles[0] = message_angle_16_read();
    }
    if (bits & CLIENT_MOVE_ANGLE_2) {
        move->angles[1] = message_angle_16_read();
    }
    if (bits & CLIENT_MOVE_ANGLE_3) {
        move->angles[2] = message_angle_16_read();
    }

    // read movement
    if (bits & CLIENT_MOVE_FORWARD) {
        move->forward_move = static_cast<int16_t>(message_short_read());
    }
    if (bits & CLIENT_MOVE_SIDE) {
        move->side_move = static_cast<int16_t>(message_short_read());
    }
    if (bits & CLIENT_MOVE_UP) {
        move->up_move = static_cast<int16_t>(message_short_read());
    }

    // read buttons
    if (bits & CLIENT_MOVE_BUTTONS) {
        move->buttons = static_cast<uint8_t>(message_byte_read());
    }

    if (bits & CLIENT_MOVE_IMPULSE) {
        move->impulse = static_cast<uint8_t>(message_byte_read());
    }

    // read time to run command
    move->milliseconds = static_cast<uint8_t>(message_byte_read());
}

//===========================================================================

void sized_buffer_clear(sized_buffer_t *buffer) {
    assert_true(buffer != nullptr);
    assert_true(buffer->size_max >= 0);
    buffer->size_current = 0;
    buffer->overflowed = false;
}

void *sized_buffer_space_get(sized_buffer_t *buffer, int32_t length) {
    assert_true(buffer != nullptr);
    assert_true(length >= 0);
    assert_true(buffer->size_current >= 0 && buffer->size_current <= buffer->size_max);
    void *data;

    if (buffer->size_current + length > buffer->size_max) {
        if (!buffer->allow_overflow) {
            system_error("SZ_GetSpace: overflow without allowoverflow set (%d)", buffer->size_max);
        }

        if (length > buffer->size_max) {
            system_error("SZ_GetSpace: %i is > full buffer size", length);
        }

        system_printf("SZ_GetSpace: overflow\n"); // because console_printf may be redirected
        sized_buffer_clear(buffer);
        buffer->overflowed = true;
    }

    data = buffer->data + buffer->size_current;
    buffer->size_current += length;

    return data;
}

void sized_buffer_write(sized_buffer_t *buffer, const void *data, int32_t length) {
    assert_true(buffer != nullptr);
    assert_true(length >= 0);
    assert_true(data != nullptr || length == 0);
    memory_copy(sized_buffer_space_get(buffer, length), data, length);
}

void sized_buffer_print(sized_buffer_t *buffer, const char *data) {
    assert_true(buffer != nullptr);
    assert_true(data != nullptr);
    int32_t length;

    length = string_length(data) + 1;

    if (!buffer->size_current || buffer->data[buffer->size_current - 1]) {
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
char *path_skip(char *path_name) {
    assert_true(path_name != nullptr);
    assert_true(strlen(path_name) < static_cast<size_t>(TEXT_LENGTH_MAX));
    char *last;

    last = path_name;
    for (int32_t iteration = 0; loop_iteration_check(*path_name, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        if (*path_name == '/') {
            last = path_name + 1;
        }
        path_name++;
    }
    assert_true(last <= path_name);
    return last;
}

/*
============
path_extension_strip
============
*/
void path_extension_strip(char *input, char *output) {
    assert_true(input != nullptr && output != nullptr);
    assert_true(strlen(input) < static_cast<size_t>(TEXT_LENGTH_MAX));
    for (int32_t iteration = 0;
         loop_iteration_check(*input != 0 && *input != '.', iteration, TEXT_LENGTH_MAX);
         iteration++) {
        *output++ = *input++;
    }
    *output = 0;
}

/*
============
path_file_extension
============
*/
[[maybe_unused]] [[nodiscard]] static const char *path_file_extension(const char *input) {
    assert_true(input != nullptr);
    assert_true(strlen(input) < static_cast<size_t>(TEXT_LENGTH_MAX));
    static char extension[8];
    int32_t i;

    for (int32_t iteration = 0;
         loop_iteration_check(*input != 0 && *input != '.', iteration, TEXT_LENGTH_MAX);
         iteration++) {
        input++;
    }
    if (!*input) {
        return "";
    }
    input++;
    for (i = 0; i < 7 && *input; i++, input++) {
        extension[i] = *input;
    }
    extension[i] = 0;
    return extension;
}

/*
============
path_file_base
============
*/
void path_file_base(const char *input, char *output, int32_t output_capacity) {
    assert_true(input != nullptr);
    assert_true(output != nullptr);
    assert_true(output_capacity > 0);
    const char *string;
    const char *string_2;
    const char *start;

    string = input + strlen(input) - 1;

    for (int32_t iteration = 0;
         loop_iteration_check(string != input && *string != '.', iteration, TEXT_LENGTH_MAX);
         iteration++) {
        string--;
    }

    // stop at the start of the string: a path with no '/' used to walk
    // back off the front of it
    string_2 = string;
    for (int32_t iteration = 0;
         loop_iteration_check(string_2 != input && *string_2 != '/', iteration, TEXT_LENGTH_MAX);
         iteration++, string_2--) {
    }
    start = (*string_2 == '/') ? string_2 + 1 : string_2;

    if (string - start < 1) {
        string_copy_bounded(output, static_cast<size_t>(output_capacity), "?model?");
    } else {
        assert_true(string - start < output_capacity);
        string_copy_count(output, start, static_cast<size_t>(string - start));
        output[string - start] = 0;
    }
}

/*
==================
path_extension_default
==================
*/
void path_extension_default(char *path, int32_t path_capacity, const char *extension) {
    assert_true(path != nullptr);
    assert_true(extension != nullptr);
    assert_true(path_capacity > 0);
    char *source;
    //
    // if path doesn't have a .EXT, append extension
    // (extension should include the .)
    //
    source = path + strlen(path) - 1;

    for (int32_t iteration = 0;
         loop_iteration_check(*source != '/' && source != path, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        if (*source == '.') {
            return; // it has an extension
        }
        source--;
    }

    string_append_bounded(path, static_cast<size_t>(path_capacity), extension);
}

//============================================================================

char token_buffer[1024];

// search paths of the file system: the game directories and their pak files
constexpr int32_t SEARCH_PATHS_MAX = 128;
int32_t command_line_argument_count;
const char *command_line_argument_values[COMMAND_LINE_ARGUMENT_VALUES_CAPACITY];

/*
==============
token_parse

Parse a token out of a string
==============
*/
// Skips whitespace and // comments; returns nullptr at the end of the text.
[[nodiscard]] static const char *token_whitespace_skip(const char *data) {
    assert_true(data != nullptr);
    assert_true(data != token_buffer); // the token buffer is the output, never the input
    int32_t character = 0;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        for (int32_t skipped = 0; loop_iteration_check(
                 (character = character_sign_extend(*data)) <= ' ', skipped, TEXT_LENGTH_MAX
             );
             skipped++) {
            if (character == 0) {
                return nullptr; // end of file;
            }
            data++;
        }
        if (character != '/' || data[1] != '/') {
            break;
        }
        for (int32_t skipped = 0;
             loop_iteration_check(*data != 0 && *data != '\n', skipped, TEXT_LENGTH_MAX);
             skipped++) {
            data++;
        }
    }
    return data;
}

const char *token_parse(const char *data) {
    int32_t length = 0;
    token_buffer[0] = 0;

    if (!data) {
        return NULL;
    }

    data = token_whitespace_skip(data);
    if (data == nullptr) {
        return NULL;
    }
    int32_t character = character_sign_extend(*data);

    // handle quoted strings specially
    if (character == '\"') {
        data++;
        for (int32_t iteration = 0;
             loop_iteration_check(true, iteration, static_cast<int32_t>(sizeof(token_buffer)) - 1);
             iteration++) {
            character = character_sign_extend(*data++);
            if (character == '\"' || !character) {
                if (character == 0) {
                    data--; // an unterminated quote ends at the NUL; never step past it
                }
                assert_true(length >= 0 && length < static_cast<int32_t>(sizeof(token_buffer)));
                token_buffer[length] = 0;
                return data;
            }
            token_buffer[length] = static_cast<char>(character);
            length++;
        }
    }

    // parse a regular word
    for (int32_t iteration = 0;
         loop_iteration_check(true, iteration, static_cast<int32_t>(sizeof(token_buffer)) - 1);
         iteration++) {
        token_buffer[length] = static_cast<char>(character);
        data++;
        length++;
        character = character_sign_extend(*data);
        if (character <= 32) {
            break;
        }
    }

    assert_true(length >= 0 && length < static_cast<int32_t>(sizeof(token_buffer)));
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
int32_t argument_find(const char *parameter) {
    assert_true(parameter != nullptr);
    assert_true(
        command_line_argument_count >= 0 &&
        command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY
    );
    int32_t i;

    for (i = 1;
         i < loop_bound_check(command_line_argument_count, COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);
         i++) {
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
Sets the "registered" console_variable.
Immediately exits out if an alternate game was attempted to be started without
being registered.
================
*/
static void registered_check(void) {
    assert_true(static_registered == 0 || static_registered == 1);
    assert_true(file_game_directory[0] != 0);
    FILE *file;
    uint16_t check[128];
    int32_t i;

    file = file_open_stdio("gfx/pop.lmp").file;
    static_registered = 0;

    if (!file) {
        console_printf("Playing shareware version.\n");
        common_shareware_check(file_modified);
        return;
    }

    if (!file_read(check, 1, sizeof(check), file)) {
        system_error("Corrupted data file.");
    }
    file_close(file);

    for (i = 0; i < 128; i++) {
        if (pop[i] != static_cast<uint16_t>(endian_big_short(static_cast<int16_t>(check[i])))) {
            system_error("Corrupted data file.");
        }
    }

    console_variable_set("registered", "1");
    static_registered = 1;
    console_printf("Playing registered version.\n");
}

/*
================
argument_initialize
================
*/
// argument_values is main's argv, or this array itself when host_initialize
// passes it on: pointer to pointer because argv is.
void argument_initialize(int32_t argument_count, const char **argument_values) {
    assert_true(argument_values != nullptr);
    assert_true(argument_count >= 0);
    bool safe;
    int32_t i;

    safe = false;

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
        for (i = 0; i < SAFE_ARGUMENT_VALUES_COUNT; i++) {
            command_line_argument_values[command_line_argument_count] = safe_argument_values[i];
            command_line_argument_count++;
        }
    }

    assert_true(command_line_argument_count < COMMAND_LINE_ARGUMENT_VALUES_CAPACITY);
    command_line_argument_values[command_line_argument_count] = argument_values_dummy;
}

/*
================
argument_add

Adds the given string at the end of the current argument list
================
*/
void argument_add(const char *parameter) {
    assert_true(parameter != nullptr);
    assert_true(command_line_argument_count < COMMAND_LINE_ARGUMENT_VALUES_CAPACITY - 1);
    command_line_argument_values[command_line_argument_count++] = parameter;
}

/*
================
common_initialize
================
*/
void common_initialize(void) {
    assert_true(host_parameters.base_directory != nullptr);
    assert_true(command_line_argument_count >= 0);
    uint8_t swap_test[2] = {1, 0};

    // Big*/Little* are plain functions for a little-endian host; refuse to
    // run anywhere else rather than swap the wrong way.
    if (*reinterpret_cast<int16_t *>(swap_test) != 1) {
        system_error("COM_Init: big-endian hosts are not supported");
    }
    big_endian = false;

    console_variable_register(&registered);
    command_add("path", COMMAND_PATH_PRINT_COMMAND);

    file_system_initialize();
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
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
__attribute__((format(printf, 1, 2))) char *string_format_temporary(const char *format, ...) {
    assert_true(format != nullptr);
    va_list argument_pointer;
    static char string[1024];

    va_start(argument_pointer, format);
    string_format_arguments_truncate(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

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
    FILE *handle;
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

char file_game_directory[OPERATING_SYSTEM_PATH_MAX];
static char common_base_directory[OPERATING_SYSTEM_PATH_MAX];

typedef struct search_path_t {
    char file_name[OPERATING_SYSTEM_PATH_MAX];
    pack_archive_t *pack; // only one of filename / pack will be used
    struct search_path_t *next;
} search_path_t;

static search_path_t *file_search_paths;
static search_path_t *common_base_search_paths; // without gamedirs

/*
================
file_length
================
*/
[[nodiscard]] static int32_t file_length(FILE *file) {
    assert_true(file != nullptr);
    int32_t position;
    int32_t end;

    position = ftell(file);
    assert_true(position >= 0);
    file_seek(file, 0, SEEK_END);
    end = ftell(file);
    assert_true(end >= position);
    file_seek(file, position, SEEK_SET);

    return end;
}

[[nodiscard]] static file_open_result_t file_open_read(const char *path) {
    assert_true(path != nullptr);
    file_open_result_t result;

    result.file = fopen(path, "rb");
    result.size = result.file ? file_length(result.file) : -1;
    assert_true((result.file == nullptr) == (result.size == -1));
    return result;
}

/*
============
path_print_command

============
*/
void path_print_command(void) {
    assert_true(file_search_paths != nullptr);
    assert_true(common_base_search_paths != nullptr);
    search_path_t *search_path;

    console_printf("Current search path:\n");
    search_path = file_search_paths;
    for (int32_t iteration = 0; loop_iteration_check(search_path, iteration, SEARCH_PATHS_MAX);
         iteration++, search_path = search_path->next) {
        if (search_path == common_base_search_paths) {
            console_printf("----------\n");
        }
        if (search_path->pack) {
            console_printf(
                "%s (%i files)\n", search_path->pack->file_name, search_path->pack->files_count
            );
        } else {
            console_printf("%s\n", search_path->file_name);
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
    assert_true(data != nullptr || length == 0);
    FILE *file;
    char name[OPERATING_SYSTEM_PATH_MAX];

    string_format(name, "%s/%s", file_game_directory, file_name);

    file = fopen(name, "wb");
    if (!file) {
        system_directory_make(file_game_directory);
        file = fopen(name, "wb");
        if (!file) {
            system_error("Error opening %s", file_name);
        }
    }

    system_printf("COM_WriteFile: %s\n", name);
    file_write(data, 1, static_cast<size_t>(length), file);
    file_close(file);
}

/*
============
path_create

Only used for CopyFile and download
============
*/
void path_create(char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    char *offset;

    offset = path + 1;
    for (int32_t iteration = 0; loop_iteration_check(*offset, iteration, TEXT_LENGTH_MAX);
         iteration++, offset++) {
        if (*offset == '/') { // create the directory
            *offset = 0;
            system_directory_make(path);
            *offset = '/';
        }
    }
}

/*
===========
file_open_stdio

Finds the file in the search path.
Sets file_size and one of handle or file
===========
*/
int32_t file_from_pak; // global indicating file came from pack file ZOID

// Looks for the file inside a pack archive; true and fills the result if found.
[[nodiscard]] static bool
file_open_in_pack(const pack_archive_t *pack, const char *file_name, file_open_result_t *result) {
    assert_true(pack != nullptr && file_name != nullptr);
    assert_true(result != nullptr && pack->files_count >= 0);
    for (int32_t i = 0; i < pack->files_count; i++) {
        if (!strcmp(pack->files[i].name, file_name)) { // found it!
            system_printf("PackFile: %s : %s\n", pack->file_name, file_name);
            // open a new file on the pakfile
            result->file = fopen(pack->file_name, "rb");
            if (!result->file) {
                system_error("Couldn't reopen %s", pack->file_name);
            }
            file_seek(result->file, pack->files[i].file_position, SEEK_SET);
            file_size = pack->files[i].file_length;
            file_from_pak = 1;
            result->size = file_size;
            return true;
        }
    }
    return false;
}

// Looks for the file in a directory of the search path; true and fills the result if found.
[[nodiscard]] static bool file_open_in_directory(
    const search_path_t *search, const char *file_name, file_open_result_t *result
) {
    assert_true(search != nullptr && file_name != nullptr);
    assert_true(result != nullptr);
    if (!static_registered) { // if not a registered version, don't ever go beyond base
        if (strchr(file_name, '/') || strchr(file_name, '\\')) {
            return false;
        }
    }

    char network_path[OPERATING_SYSTEM_PATH_MAX];
    string_format(network_path, "%s/%s", search->file_name, file_name);

    const int32_t find_time = system_file_time(network_path);
    if (find_time == -1) {
        return false;
    }

    system_printf("FindFile: %s\n", network_path);

    result->file = fopen(network_path, "rb");
    assert_true(result->file != nullptr); // the file's time was just read
    result->size = file_length(result->file);
    return true;
}

file_open_result_t file_open_stdio(const char *file_name) {
    assert_true(file_name != nullptr);
    assert_true(file_search_paths != nullptr);
    file_open_result_t result;

    file_from_pak = 0;

    // search through the path, one element at a time
    search_path_t *search = file_search_paths;
    for (int32_t iteration = 0; loop_iteration_check(search, iteration, SEARCH_PATHS_MAX);
         iteration++, search = search->next) {
        const bool found = search->pack ? file_open_in_pack(search->pack, file_name, &result)
                                        : file_open_in_directory(search, file_name, &result);
        if (found) {
            return result;
        }
    }

    system_printf("FindFile: can't find %s\n", file_name);

    result.file = NULL;
    result.size = -1;
    file_size = -1;
    return result;
}

/*
============
file_load

Filename are reletive to the quake directory.
Allways appends a 0 byte to the loaded data.
============
*/
static cache_user_t *load_cache;
static uint8_t *load_buffer;
static int32_t load_size;

[[nodiscard]] static uint8_t *file_load(const char *path, int32_t use_hunk) {
    assert_true(path != nullptr);
    assert_true(use_hunk >= 0 && use_hunk <= 4);
    FILE *file;
    uint8_t *buffer;
    char base[32];
    int32_t length;

    buffer = NULL; // quiet compiler warning

    // look for it in the filesystem or pack files
    file_open_result_t opened = file_open_stdio(path);
    file = opened.file;
    length = file_size = opened.size;
    if (!file) {
        return NULL;
    }
    assert_true(length >= 0);

    // extract the filename base name for hunk tag
    path_file_base(path, base, sizeof(base));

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

    (buffer)[length] = 0;
    common_disc_icon_begin();
    if (!file_read(buffer, 1, static_cast<size_t>(length), file)) {
        system_error("Error reading %s", path);
    }
    file_close(file);
    common_disc_icon_end();

    return buffer;
}

uint8_t *file_hunk_load(const char *path) {
    assert_true(file_game_directory[0] != 0);
    assert_true(path != nullptr);
    return file_load(path, 1);
}

uint8_t *file_temporary_load(const char *path) {
    assert_true(file_game_directory[0] != 0);
    assert_true(path != nullptr);
    return file_load(path, 2);
}

void file_cache_load(char *path, struct cache_user_t *cache_user) {
    assert_true(path != nullptr);
    assert_true(cache_user != nullptr);
    load_cache = cache_user;
    // the file is loaded into the cache for later lookups; the pointer is not needed.
    (void)file_load(path, 3);
}

// uses temp hunk if larger than bufsize
uint8_t *file_stack_load(const char *path, void *buffer, int32_t buffer_size) {
    assert_true(path != nullptr);
    assert_true(buffer_size >= 0);
    assert_true(buffer != nullptr || buffer_size == 0);
    uint8_t *file_buffer;

    load_buffer = static_cast<uint8_t *>(buffer);
    load_size = buffer_size;
    file_buffer = file_load(path, 4);

    return file_buffer;
}

/*
=================
pack_file_load

Takes an explicit (not game tree related) path to a pak file.

Loads the header and directory, adding the files at the beginning
of the list so they override previous pack files.
=================
*/
static void pack_header_read(const char *pack_file, FILE *pack_handle, pack_header_disk_t *header) {
    assert_true(pack_file != nullptr && pack_handle != nullptr);
    assert_true(header != nullptr);
    if (!file_read(header, 1, sizeof(*header), pack_handle)) {
        system_error("%s is not a packfile", pack_file);
    }
    if (header->identifier[0] != 'P' || header->identifier[1] != 'A' ||
        header->identifier[2] != 'C' || header->identifier[3] != 'K') {
        system_error("%s is not a packfile", pack_file);
    }
    header->directory_offset = endian_little_long(header->directory_offset);
    header->directory_length = endian_little_long(header->directory_length);
    assert_true(header->directory_offset >= 0 && header->directory_length >= 0);
}

static void
pack_directory_parse(const pack_file_disk_t *info, int32_t files_count, pack_file_t *files_new) {
    assert_true(info != nullptr && files_new != nullptr);
    assert_true(files_count >= 0 && files_count <= FILES_IN_PACK_MAX);
    for (int32_t i = 0; i < files_count; i++) {
        string_copy(files_new[i].name, info[i].name);
        files_new[i].file_position = endian_little_long(info[i].file_position);
        files_new[i].file_length = endian_little_long(info[i].file_length);
    }
}

[[nodiscard]] static pack_archive_t *pack_file_load(const char *pack_file) {
    assert_true(pack_file != nullptr);
    pack_header_disk_t header;
    pack_file_t *files_new;
    int32_t pack_files_count;
    pack_file_disk_t info[FILES_IN_PACK_MAX];

    file_open_result_t opened = file_open_read(pack_file);
    if (opened.size == -1) {
        return NULL;
    }
    FILE *pack_handle = opened.file;

    pack_header_read(pack_file, pack_handle, &header);

    pack_files_count = static_cast<int32_t>(
        static_cast<uint32_t>(header.directory_length) / sizeof(pack_file_disk_t)
    );

    if (pack_files_count > FILES_IN_PACK_MAX) {
        system_error("%s has %i files", pack_file, pack_files_count);
    }

    if (pack_files_count != PAK_0_COUNT) {
        file_modified = true; // not the original file
    }

    files_new = static_cast<pack_file_t *>(zone_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(pack_files_count) * sizeof(pack_file_t))
    ));

    assert_true(static_cast<size_t>(header.directory_length) <= sizeof(info));
    file_seek(pack_handle, header.directory_offset, SEEK_SET);
    if (!file_read(&info, 1, static_cast<size_t>(header.directory_length), pack_handle)) {
        system_error("%s has a truncated directory", pack_file);
    }

    // crc the directory to check for modifications
    const uint16_t crc = crc_block(reinterpret_cast<uint8_t *>(info), header.directory_length);

    //	crc_initialize (&crc);
    //	for (i=0 ; i<header.dirlen ; i++)
    //		crc_byte_process (&crc, ((byte *)info)[i]);
    if (crc != PAK_0_CRC) {
        file_modified = true;
    }

    pack_directory_parse(info, pack_files_count, files_new);

    pack_archive_t *pack = static_cast<pack_archive_t *>(zone_allocate(sizeof(pack_archive_t)));
    string_copy(pack->file_name, pack_file);
    pack->handle = pack_handle;
    pack->files_count = pack_files_count;
    pack->files = files_new;

    console_printf("Added packfile %s (%i files)\n", pack_file, pack_files_count);
    return pack;
}

/*
================
file_game_directory_add

Sets file_game_directory, adds the directory to the head of the path,
then loads and adds pak1.pak pak2.pak ... 
================
*/
static void file_game_directory_add(char *directory) {
    assert_true(directory != nullptr);
    assert_true(strlen(directory) < OPERATING_SYSTEM_PATH_MAX);
    int32_t i;
    search_path_t *search;
    pack_archive_t *pack;
    char pack_file[OPERATING_SYSTEM_PATH_MAX];
    char *cursor;

    cursor = strrchr(directory, '/');
    if (cursor != NULL) {
        string_copy(game_directory_file, ++cursor);
    } else {
        string_copy(game_directory_file, cursor);
    }
    string_copy(file_game_directory, directory);

    //
    // add the directory to the search path
    //
    search = static_cast<search_path_t *>(hunk_allocate(sizeof(search_path_t)));
    string_copy(search->file_name, directory);
    search->next = file_search_paths;
    file_search_paths = search;

    //
    // add any pak files in the format pak0.pak pak1.pak, ...
    //
    i = 0;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, SEARCH_PATHS_MAX);
         iteration++, i++) {
        string_format(pack_file, "%s/pak%i.pak", directory, i);
        pack = pack_file_load(pack_file);
        if (!pack) {
            break;
        }
        search = static_cast<search_path_t *>(hunk_allocate(sizeof(search_path_t)));
        search->pack = pack;
        search->next = file_search_paths;
        file_search_paths = search;
    }
}

// Frees every search path added on top of the base search paths.
static void game_search_paths_free() {
    assert_true(common_base_search_paths != nullptr);
    assert_true(file_search_paths != nullptr);
    for (int32_t iteration = 0; loop_iteration_check(
             file_search_paths != common_base_search_paths, iteration, SEARCH_PATHS_MAX
         );
         iteration++) {
        if (file_search_paths->pack) {
            file_close(file_search_paths->pack->handle);
            zone_free(file_search_paths->pack->files);
            zone_free(file_search_paths->pack);
        }
        search_path_t *next = file_search_paths->next;
        zone_free(file_search_paths);
        file_search_paths = next;
    }
}

/*
================
game_directory_set

Sets the gamedir and path to a different directory.
================
*/
void game_directory_set(char *directory) {
    assert_true(directory != nullptr);
    assert_true(common_base_search_paths != nullptr);
    if (strstr(directory, "..") || strstr(directory, "/") || strstr(directory, "\\") ||
        strstr(directory, ":")) {
        console_printf("Gamedir should be a single filename, not a path\n");
        return;
    }

    if (!strcmp(game_directory_file, directory)) {
        return; // still the same
    }
    string_copy(game_directory_file, directory);

    game_search_paths_free();

    //
    // flush all data, so it will be forced to reload
    //
    cache_flush();

    if (!strcmp(directory, "id1") || !strcmp(directory, "qw")) {
        return;
    }

    string_format(file_game_directory, "%s/%s", common_base_directory, directory);

    //
    // add the directory to the search path
    //
    search_path_t *search = static_cast<search_path_t *>(zone_allocate(sizeof(search_path_t)));
    string_copy(search->file_name, file_game_directory);
    search->next = file_search_paths;
    file_search_paths = search;

    //
    // add any pak files in the format pak0.pak pak1.pak, ...
    //
    int32_t i = 0;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, SEARCH_PATHS_MAX);
         iteration++, i++) {
        char pack_file[OPERATING_SYSTEM_PATH_MAX];
        string_format(pack_file, "%s/pak%i.pak", file_game_directory, i);
        pack_archive_t *pack = pack_file_load(pack_file);
        if (!pack) {
            break;
        }
        search = static_cast<search_path_t *>(zone_allocate(sizeof(search_path_t)));
        search->pack = pack;
        search->next = file_search_paths;
        file_search_paths = search;
    }
}

/*
================
file_system_initialize
================
*/
static void file_system_initialize(void) {
    assert_true(
        command_line_argument_count >= 0 &&
        command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY
    );
    assert_true(host_parameters.base_directory != nullptr);
    int32_t i;

    //
    // -basedir <path>
    // Overrides the system supplied base directory (under id1)
    //
    i = argument_find("-basedir");
    if (i && i < command_line_argument_count - 1) {
        string_copy(common_base_directory, command_line_argument_values[i + 1]);
    } else {
        string_copy(common_base_directory, host_parameters.base_directory);
    }

    //
    // start up with id1 by default
    //
    file_game_directory_add(string_format_temporary("%s/id1", common_base_directory));
    file_game_directory_add(string_format_temporary("%s/qw", common_base_directory));

    // any set gamedirs will be freed up to here
    common_base_search_paths = file_search_paths;
}

/*
=====================================================================

  INFO STRINGS

=====================================================================
*/

/*
===============
info_value_get

Searches the string for the given
key and returns the associated value, or an empty string.
===============
*/
char *info_value_get(char *string, const char *key) {
    assert_true(string != nullptr);
    assert_true(key != nullptr);
    char key_scanned[512];
    static char value[4][512]; // use two buffers so compares
                               // work without stomping on each other
    static int32_t value_index;
    static char empty[1] = ""; // callers may write into the result
    char *origin;

    value_index = (value_index + 1) % 4;
    if (*string == '\\') {
        string++;
    }
    for (int32_t pair = 0; loop_iteration_check(true, pair, LOCAL_INFO_STRING_MAX); pair++) {
        origin = key_scanned;
        for (int32_t length = 0; loop_iteration_check(
                 *string != '\\', length, static_cast<int32_t>(sizeof(key_scanned)) - 1
             );
             length++) {
            if (!*string) {
                return empty;
            }
            *origin++ = *string++;
        }
        *origin = 0;
        string++;

        origin = value[value_index];

        for (int32_t length = 0; loop_iteration_check(
                 *string != '\\' && *string != 0, length, static_cast<int32_t>(sizeof(value[0])) - 1
             );
             length++) {
            if (!*string) {
                return empty;
            }
            *origin++ = *string++;
        }
        *origin = 0;

        if (!strcmp(key, key_scanned)) {
            return value[value_index];
        }

        if (!*string) {
            return empty;
        }
        string++;
    }
    system_error("info_value_for_key: more than %d pairs", LOCAL_INFO_STRING_MAX);
}

void info_key_remove(char *string, const char *key) {
    assert_true(string != nullptr);
    assert_true(key != nullptr);
    char *start;
    char key_scanned[512];
    char value[512];
    char *origin;

    if (strstr(key, "\\")) {
        console_printf("Can't use a key with a \\\n");
        return;
    }

    for (int32_t pair = 0; loop_iteration_check(true, pair, LOCAL_INFO_STRING_MAX); pair++) {
        start = string;
        if (*string == '\\') {
            string++;
        }
        origin = key_scanned;
        for (int32_t length = 0; loop_iteration_check(
                 *string != '\\', length, static_cast<int32_t>(sizeof(key_scanned)) - 1
             );
             length++) {
            if (!*string) {
                return;
            }
            *origin++ = *string++;
        }
        *origin = 0;
        string++;

        origin = value;
        for (int32_t length = 0; loop_iteration_check(
                 *string != '\\' && *string != 0, length, static_cast<int32_t>(sizeof(value)) - 1
             );
             length++) {
            if (!*string) {
                return;
            }
            *origin++ = *string++;
        }
        *origin = 0;

        if (!strcmp(key, key_scanned)) {
            memory_move(start, string, strlen(string) + 1); // remove this part (overlaps)
            return;
        }

        if (!*string) {
            return;
        }
    }
}

void info_keys_remove_prefixed(char *start, char prefix) {
    assert_true(start != nullptr);
    assert_true(prefix != 0);
    char *string;
    char key[512];
    char value[512];
    char *origin;

    string = start;

    for (int32_t pair = 0; loop_iteration_check(true, pair, LOCAL_INFO_STRING_MAX); pair++) {
        if (*string == '\\') {
            string++;
        }
        origin = key;
        for (int32_t length = 0;
             loop_iteration_check(*string != '\\', length, static_cast<int32_t>(sizeof(key)) - 1);
             length++) {
            if (!*string) {
                return;
            }
            *origin++ = *string++;
        }
        *origin = 0;
        string++;

        origin = value;
        for (int32_t length = 0; loop_iteration_check(
                 *string != '\\' && *string != 0, length, static_cast<int32_t>(sizeof(value)) - 1
             );
             length++) {
            if (!*string) {
                return;
            }
            *origin++ = *string++;
        }
        *origin = 0;

        if (key[0] == prefix) {
            info_key_remove(start, key);
            string = start;
        }

        if (!*string) {
            return;
        }
    }
}

// Prints the reason and returns false when the key or value cannot go in an info string.
[[nodiscard]] static bool info_key_value_is_valid(const char *key, const char *value) {
    assert_true(key != nullptr);
    assert_true(value != nullptr);
    if (strstr(key, "\\") || strstr(value, "\\")) {
        console_printf("Can't use keys or values with a \\\n");
        return false;
    }

    if (strstr(key, "\"") || strstr(value, "\"")) {
        console_printf("Can't use keys or values with a \"\n");
        return false;
    }

    if (strlen(key) > 63 || strlen(value) > 63) {
        console_printf("Keys and values must be < 64 characters.\n");
        return false;
    }
    return true;
}

void info_value_set_star(char *string, const char *key, const char *value, int32_t size_max) {
    assert_true(string != nullptr);
    assert_true(key != nullptr && value != nullptr);
    assert_true(size_max > 0);
    if (!info_key_value_is_valid(key, value)) {
        return;
    }
    const char *vector;
    char item_new[1024];

    // this next line is kinda trippy
    vector = info_value_get(string, key);
    if (*vector != 0) {
        // key exists, make sure we have enough room for new value, if we don't,
        // don't change it!
        if (strlen(value) - strlen(vector) + strlen(string) > static_cast<size_t>(size_max)) {
            console_printf("Info string length exceeded\n");
            return;
        }
    }
    info_key_remove(string, key);
    if (!value || !strlen(value)) {
        return;
    }

    string_format(item_new, "\\%s\\%s", key, value);

    if (static_cast<int32_t>(strlen(item_new) + strlen(string)) > size_max) {
        console_printf("Info string length exceeded\n");
        return;
    }

    // only copy ascii values
    string += strlen(string);
    vector = item_new;
    for (int32_t length = 0;
         loop_iteration_check(*vector, length, static_cast<int32_t>(sizeof(item_new)));
         length++) {
        int32_t character = static_cast<uint8_t>(*vector++);
        character = info_character_filter(key, character);
        if (character < 0) {
            continue;
        }
        //		c &= 127;		// strip high bits
        if (character > 13) { // && c < 127)
            *string++ = static_cast<char>(character);
        }
    }
    *string = 0;
}

void info_value_set(char *string, const char *key, const char *value, int32_t size_max) {
    assert_true(string != nullptr);
    assert_true(key != nullptr && value != nullptr);
    assert_true(size_max > 0);
    if (key[0] == '*') {
        console_printf("Can't set * keys\n");
        return;
    }

    info_value_set_star(string, key, value, size_max);
}

void info_print(char *string) {
    assert_true(string != nullptr);
    assert_true(strlen(string) < static_cast<size_t>(TEXT_LENGTH_MAX));
    char key[512];
    char value[512];
    char *origin;
    int32_t length;

    if (*string == '\\') {
        string++;
    }
    for (int32_t pair = 0; loop_iteration_check(*string, pair, LOCAL_INFO_STRING_MAX); pair++) {
        origin = key;
        for (int32_t scanned = 0; loop_iteration_check(
                 *string != 0 && *string != '\\', scanned, static_cast<int32_t>(sizeof(key)) - 1
             );
             scanned++) {
            *origin++ = *string++;
        }

        length = origin - key;
        if (length < 20) {
            memory_set(origin, ' ', static_cast<size_t>(20 - length));
            key[20] = 0;
        } else {
            *origin = 0;
        }
        console_printf("%s", key);

        if (!*string) {
            console_printf("MISSING VALUE\n");
            return;
        }

        origin = value;
        string++;
        for (int32_t scanned = 0; loop_iteration_check(
                 *string != 0 && *string != '\\', scanned, static_cast<int32_t>(sizeof(value)) - 1
             );
             scanned++) {
            *origin++ = *string++;
        }
        *origin = 0;

        if (*string) {
            string++;
        }
        console_printf("%s\n", value);
    }
}

static uint8_t check_table[1024 + 4] = {
    0x78,
    0xd2,
    0x94,
    0xe3,
    0x41,
    0xec,
    0xd6,
    0xd5,
    0xcb,
    0xfc,
    0xdb,
    0x8a,
    0x4b,
    0xcc,
    0x85,
    0x01,
    0x23,
    0xd2,
    0xe5,
    0xf2,
    0x29,
    0xa7,
    0x45,
    0x94,
    0x4a,
    0x62,
    0xe3,
    0xa5,
    0x6f,
    0x3f,
    0xe1,
    0x7a,
    0x64,
    0xed,
    0x5c,
    0x99,
    0x29,
    0x87,
    0xa8,
    0x78,
    0x59,
    0x0d,
    0xaa,
    0x0f,
    0x25,
    0x0a,
    0x5c,
    0x58,
    0xfb,
    0x00,
    0xa7,
    0xa8,
    0x8a,
    0x1d,
    0x86,
    0x80,
    0xc5,
    0x1f,
    0xd2,
    0x28,
    0x69,
    0x71,
    0x58,
    0xc3,
    0x51,
    0x90,
    0xe1,
    0xf8,
    0x6a,
    0xf3,
    0x8f,
    0xb0,
    0x68,
    0xdf,
    0x95,
    0x40,
    0x5c,
    0xe4,
    0x24,
    0x6b,
    0x29,
    0x19,
    0x71,
    0x3f,
    0x42,
    0x63,
    0x6c,
    0x48,
    0xe7,
    0xad,
    0xa8,
    0x4b,
    0x91,
    0x8f,
    0x42,
    0x36,
    0x34,
    0xe7,
    0x32,
    0x55,
    0x59,
    0x2d,
    0x36,
    0x38,
    0x38,
    0x59,
    0x9b,
    0x08,
    0x16,
    0x4d,
    0x8d,
    0xf8,
    0x0a,
    0xa4,
    0x52,
    0x01,
    0xbb,
    0x52,
    0xa9,
    0xfd,
    0x40,
    0x18,
    0x97,
    0x37,
    0xff,
    0xc9,
    0x82,
    0x27,
    0xb2,
    0x64,
    0x60,
    0xce,
    0x00,
    0xd9,
    0x04,
    0xf0,
    0x9e,
    0x99,
    0xbd,
    0xce,
    0x8f,
    0x90,
    0x4a,
    0xdd,
    0xe1,
    0xec,
    0x19,
    0x14,
    0xb1,
    0xfb,
    0xca,
    0x1e,
    0x98,
    0x0f,
    0xd4,
    0xcb,
    0x80,
    0xd6,
    0x05,
    0x63,
    0xfd,
    0xa0,
    0x74,
    0xa6,
    0x86,
    0xf6,
    0x19,
    0x98,
    0x76,
    0x27,
    0x68,
    0xf7,
    0xe9,
    0x09,
    0x9a,
    0xf2,
    0x2e,
    0x42,
    0xe1,
    0xbe,
    0x64,
    0x48,
    0x2a,
    0x74,
    0x30,
    0xbb,
    0x07,
    0xcc,
    0x1f,
    0xd4,
    0x91,
    0x9d,
    0xac,
    0x55,
    0x53,
    0x25,
    0xb9,
    0x64,
    0xf7,
    0x58,
    0x4c,
    0x34,
    0x16,
    0xbc,
    0xf6,
    0x12,
    0x2b,
    0x65,
    0x68,
    0x25,
    0x2e,
    0x29,
    0x1f,
    0xbb,
    0xb9,
    0xee,
    0x6d,
    0x0c,
    0x8e,
    0xbb,
    0xd2,
    0x5f,
    0x1d,
    0x8f,
    0xc1,
    0x39,
    0xf9,
    0x8d,
    0xc0,
    0x39,
    0x75,
    0xcf,
    0x25,
    0x17,
    0xbe,
    0x96,
    0xaf,
    0x98,
    0x9f,
    0x5f,
    0x65,
    0x15,
    0xc4,
    0x62,
    0xf8,
    0x55,
    0xfc,
    0xab,
    0x54,
    0xcf,
    0xdc,
    0x14,
    0x06,
    0xc8,
    0xfc,
    0x42,
    0xd3,
    0xf0,
    0xad,
    0x10,
    0x08,
    0xcd,
    0xd4,
    0x11,
    0xbb,
    0xca,
    0x67,
    0xc6,
    0x48,
    0x5f,
    0x9d,
    0x59,
    0xe3,
    0xe8,
    0x53,
    0x67,
    0x27,
    0x2d,
    0x34,
    0x9e,
    0x9e,
    0x24,
    0x29,
    0xdb,
    0x69,
    0x99,
    0x86,
    0xf9,
    0x20,
    0xb5,
    0xbb,
    0x5b,
    0xb0,
    0xf9,
    0xc3,
    0x67,
    0xad,
    0x1c,
    0x9c,
    0xf7,
    0xcc,
    0xef,
    0xce,
    0x69,
    0xe0,
    0x26,
    0x8f,
    0x79,
    0xbd,
    0xca,
    0x10,
    0x17,
    0xda,
    0xa9,
    0x88,
    0x57,
    0x9b,
    0x15,
    0x24,
    0xba,
    0x84,
    0xd0,
    0xeb,
    0x4d,
    0x14,
    0xf5,
    0xfc,
    0xe6,
    0x51,
    0x6c,
    0x6f,
    0x64,
    0x6b,
    0x73,
    0xec,
    0x85,
    0xf1,
    0x6f,
    0xe1,
    0x67,
    0x25,
    0x10,
    0x77,
    0x32,
    0x9e,
    0x85,
    0x6e,
    0x69,
    0xb1,
    0x83,
    0x00,
    0xe4,
    0x13,
    0xa4,
    0x45,
    0x34,
    0x3b,
    0x40,
    0xff,
    0x41,
    0x82,
    0x89,
    0x79,
    0x57,
    0xfd,
    0xd2,
    0x8e,
    0xe8,
    0xfc,
    0x1d,
    0x19,
    0x21,
    0x12,
    0x00,
    0xd7,
    0x66,
    0xe5,
    0xc7,
    0x10,
    0x1d,
    0xcb,
    0x75,
    0xe8,
    0xfa,
    0xb6,
    0xee,
    0x7b,
    0x2f,
    0x1a,
    0x25,
    0x24,
    0xb9,
    0x9f,
    0x1d,
    0x78,
    0xfb,
    0x84,
    0xd0,
    0x17,
    0x05,
    0x71,
    0xb3,
    0xc8,
    0x18,
    0xff,
    0x62,
    0xee,
    0xed,
    0x53,
    0xab,
    0x78,
    0xd3,
    0x65,
    0x2d,
    0xbb,
    0xc7,
    0xc1,
    0xe7,
    0x70,
    0xa2,
    0x43,
    0x2c,
    0x7c,
    0xc7,
    0x16,
    0x04,
    0xd2,
    0x45,
    0xd5,
    0x6b,
    0x6c,
    0x7a,
    0x5e,
    0xa1,
    0x50,
    0x2e,
    0x31,
    0x5b,
    0xcc,
    0xe8,
    0x65,
    0x8b,
    0x16,
    0x85,
    0xbf,
    0x82,
    0x83,
    0xfb,
    0xde,
    0x9f,
    0x36,
    0x48,
    0x32,
    0x79,
    0xd6,
    0x9b,
    0xfb,
    0x52,
    0x45,
    0xbf,
    0x43,
    0xf7,
    0x0b,
    0x0b,
    0x19,
    0x19,
    0x31,
    0xc3,
    0x85,
    0xec,
    0x1d,
    0x8c,
    0x20,
    0xf0,
    0x3a,
    0xfa,
    0x80,
    0x4d,
    0x2c,
    0x7d,
    0xac,
    0x60,
    0x09,
    0xc0,
    0x40,
    0xee,
    0xb9,
    0xeb,
    0x13,
    0x5b,
    0xe8,
    0x2b,
    0xb1,
    0x20,
    0xf0,
    0xce,
    0x4c,
    0xbd,
    0xc6,
    0x04,
    0x86,
    0x70,
    0xc6,
    0x33,
    0xc3,
    0x15,
    0x0f,
    0x65,
    0x19,
    0xfd,
    0xc2,
    0xd3,

    // map checksum goes here
    0x00,
    0x00,
    0x00,
    0x00
};

/*
====================
block_sequence_crc_byte

For proxy protecting
====================
*/
uint8_t block_sequence_crc_byte(uint8_t *base, int32_t length, int32_t sequence) {
    assert_true(length >= 0);
    assert_true(base != nullptr || length == 0);
    uint16_t crc;
    uint8_t *cursor;
    uint8_t check_byte[60 + 4];

    cursor = check_table + (static_cast<uint32_t>(sequence) % (sizeof(check_table) - 8));

    if (length > 60) {
        length = 60;
    }
    memory_copy(check_byte, base, static_cast<size_t>(length));

    check_byte[length] = (sequence & 0xff) ^ cursor[0];
    check_byte[length + 1] = cursor[1];
    check_byte[length + 2] = ((sequence >> 8) & 0xff) ^ cursor[2];
    check_byte[length + 3] = cursor[3];

    length += 4;

    crc = crc_block(check_byte, length);

    crc &= 0xff;

    return static_cast<uint8_t>(crc);
}

// char *date = "Oct 24 1996";
static const char *date = __DATE__;
static const char *mon[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static char monster[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

// returns days since Oct 24 1996
int32_t build_number_get(void) {
    assert_true(strlen(date) == 11);
    int32_t mask = 0;
    int32_t value = 0;
    int32_t y = 0;
    static int32_t second = 0;

    if (second != 0) {
        return second;
    }

    for (mask = 0; mask < 11; mask++) {
        if (string_compare_case_insensitive_limit(&date[0], mon[mask], 3) == 0) {
            break;
        }
        value += monster[mask];
    }

    value += string_integer_parse(&date[4]) - 1;

    y = string_integer_parse(&date[7]) - 1900;

    second = value + static_cast<int32_t>((y - 1) * 365.25);

    if (((y % 4) == 0) && mask > 1) {
        second += 1;
    }

    second -= 35778; // Dec 16 1998
    assert_true(second >= 0);

    return second;
}
