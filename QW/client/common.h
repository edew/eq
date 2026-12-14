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
#ifndef COMMON_H
#define COMMON_H

// comndef.h  -- general definitions

#include <stddef.h>
#include <stdint.h>

constexpr int32_t INFO_STRING_MAX = 196;
constexpr int32_t SERVER_INFO_STRING_MAX = 512;
constexpr int32_t LOCAL_INFO_STRING_MAX = 32768;

//============================================================================

typedef struct sized_buffer_t {
    bool allow_overflow; // if false, do a system_error
    bool overflowed;     // set to true if the buffer size failed
    uint8_t *data;
    int32_t size_max;
    int32_t size_current;
} sized_buffer_t;

void sized_buffer_clear(sized_buffer_t *buffer);
[[nodiscard]] void *sized_buffer_space_get(sized_buffer_t *buffer, int32_t length);
void sized_buffer_write(sized_buffer_t *buffer, const void *data, int32_t length);
void sized_buffer_print(sized_buffer_t *buffer, const char *data); // strcats onto the sized_buffer

//============================================================================

typedef struct list_link_t {
    struct list_link_t *previous, *next;
} list_link_t;

void link_clear(list_link_t *link_entry);
void link_remove(list_link_t *link_entry);
void link_before_insert(list_link_t *link_entry, list_link_t *before);
void link_after_insert(list_link_t *link_entry, list_link_t *after);

//============================================================================

constexpr char CHAR_VALUE_MAX = (static_cast<char>(0x7f));
constexpr int16_t SHORT_VALUE_MAX = (static_cast<int16_t>(0x7fff));
constexpr int32_t INTEGER_VALUE_MAX = (static_cast<int32_t>(0x7fffffff));
constexpr int32_t LONG_VALUE_MAX = (static_cast<int32_t>(0x7fffffff));
constexpr int32_t FLOAT_VALUE_MAX = (static_cast<int32_t>(0x7fffffff));

constexpr char CHAR_VALUE_MIN = (static_cast<char>(0x80));
constexpr int16_t SHORT_VALUE_MIN = (static_cast<int16_t>(0x8000));
constexpr int32_t INTEGER_VALUE_MIN = (static_cast<int32_t>(0x80000000));
constexpr int32_t LONG_VALUE_MIN = (static_cast<int32_t>(0x80000000));
constexpr int32_t FLOAT_VALUE_MIN = (static_cast<int32_t>(0x7fffffff));

//============================================================================

extern bool big_endian;

[[nodiscard]] int16_t endian_big_short(int16_t length);
[[nodiscard]] int16_t endian_little_short(int16_t length);
[[nodiscard]] int32_t endian_big_long(int32_t length);
[[nodiscard]] int32_t endian_little_long(int32_t length);
[[nodiscard]] float endian_big_float(float factor);
[[nodiscard]] float endian_little_float(float factor);

//============================================================================

struct user_command_t;

extern struct user_command_t null_command;

void message_char_write(sized_buffer_t *sized_buffer, int32_t character);
void message_byte_write(sized_buffer_t *sized_buffer, int32_t character);
void message_short_write(sized_buffer_t *sized_buffer, int32_t character);
void message_long_write(sized_buffer_t *sized_buffer, int32_t character);
void message_float_write(sized_buffer_t *sized_buffer, float factor);
void message_string_write(sized_buffer_t *sized_buffer, const char *string);
void message_coordinate_write(sized_buffer_t *sized_buffer, float factor);
void message_angle_write(sized_buffer_t *sized_buffer, float factor);
void message_angle_16_write(sized_buffer_t *sized_buffer, float factor);
void message_delta_user_command_write(
    sized_buffer_t *sized_buffer, struct user_command_t *from, struct user_command_t *command
);

extern int32_t message_read_position;
extern bool message_bad_read; // set if a read goes beyond end of message

void message_reading_begin(void);
[[nodiscard]] int32_t message_read_count_get(void);
[[nodiscard]] int32_t message_char_read(void);
[[nodiscard]] int32_t message_byte_read(void);
[[nodiscard]] int32_t message_short_read(void);
[[nodiscard]] int32_t message_long_read(void);
[[nodiscard]] float message_float_read(void);
[[nodiscard]] char *message_string_read(void);
[[nodiscard]] char *message_string_line_read(void);

[[nodiscard]] float message_coordinate_read(void);
[[nodiscard]] float message_angle_read(void);
[[nodiscard]] float message_angle_16_read(void);
void message_delta_user_command_read(struct user_command_t *from, struct user_command_t *move);

//============================================================================

inline void memory_set(
    void *destination,
    int32_t value,
    int32_t count,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(count >= 0, location_file, location_line);
    memory_set(destination, value, static_cast<size_t>(count), location_file, location_line);
}

inline void memory_copy(
    void *destination,
    const void *source,
    int32_t count,
    const char *location_file = __builtin_FILE(),
    int32_t location_line = __builtin_LINE()
) {
    assert_true(destination != nullptr, location_file, location_line);
    assert_true(count >= 0, location_file, location_line);
    memory_copy(destination, source, static_cast<size_t>(count), location_file, location_line);
}

[[nodiscard]] inline int32_t memory_compare(const void *first, const void *second, size_t count) {
    assert_true(first != nullptr && second != nullptr);
    assert_true(count > 0);
    return memcmp(first, second, count);
}

inline void string_copy_limit(char *destination, const char *source, size_t count) {
    assert_true(destination != nullptr && source != nullptr);
    assert_true(count > 0);
    string_copy_count(destination, source, count);
}

[[nodiscard]] inline int32_t string_length(const char *string) {
    assert_true(string != nullptr);
    const int32_t length = static_cast<int32_t>(strlen(string));
    assert_true(length >= 0);
    return length;
}

[[nodiscard]] inline const char *string_find_last(const char *string, int32_t character) {
    assert_true(string != nullptr);
    assert_true(character >= 0 && character <= 255);
    return strrchr(string, character);
}

[[nodiscard]] inline int32_t string_compare(const char *first, const char *second) {
    assert_true(first != nullptr);
    assert_true(second != nullptr);
    return strcmp(first, second);
}

[[nodiscard]] inline int32_t
string_compare_limit(const char *first, const char *second, int32_t count) {
    assert_true(first != nullptr && second != nullptr);
    assert_true(count >= 0);
    return strncmp(first, second, static_cast<size_t>(count));
}

[[nodiscard]] inline int32_t
string_compare_case_insensitive(const char *first, const char *second) {
    assert_true(first != nullptr);
    assert_true(second != nullptr);
    return strcasecmp(first, second);
}

[[nodiscard]] inline int32_t
string_compare_case_insensitive_limit(const char *first, const char *second, size_t count) {
    assert_true(first != nullptr && second != nullptr);
    assert_true(count > 0);
    return strncasecmp(first, second, count);
}

[[nodiscard]] int32_t string_to_integer(const char *string);
[[nodiscard]] float string_to_float(const char *string);

//============================================================================

extern char token_buffer[1024];
extern bool token_end_of_file;

[[nodiscard]] const char *token_parse(const char *data);

extern int32_t command_line_argument_count;
constexpr int32_t COMMAND_LINE_ARGUMENT_VALUES_MAX = 50;
// room for the -safe switches and a final dummy
constexpr int32_t COMMAND_LINE_ARGUMENT_VALUES_CAPACITY = COMMAND_LINE_ARGUMENT_VALUES_MAX + 6 + 1;
extern const char *command_line_argument_values[COMMAND_LINE_ARGUMENT_VALUES_CAPACITY];

[[nodiscard]] int32_t argument_find(const char *parameter);
void argument_add(const char *parameter);

void common_initialize(void);
void argument_initialize(int32_t argument_count, const char **argument_values);

[[nodiscard]] char *path_skip(char *path_name);
void path_extension_strip(char *input, char *output);
void path_file_base(const char *input, char *output, int32_t output_capacity);
void path_extension_default(char *path, int32_t path_capacity, const char *extension);

[[nodiscard]] __attribute__((format(printf, 1, 2))) char *
string_format_temporary(const char *format, ...);
// does a varargs printf into a temp buffer

//============================================================================

extern int32_t file_size;
struct cache_user_t;

extern char file_game_directory[OPERATING_SYSTEM_PATH_MAX];

void file_write(const char *file_name, void *data, int32_t length);

// What opening a file gives back: the handle (NULL if there is none) and the
// file's size in bytes, -1 if there is none.
typedef struct {
    FILE *file;
    int32_t size;
} file_open_result_t;

[[nodiscard]] file_open_result_t file_open_stdio(const char *file_name);

[[nodiscard]] uint8_t *file_stack_load(const char *path, void *buffer, int32_t buffer_size);
[[nodiscard]] uint8_t *file_temporary_load(const char *path);
[[nodiscard]] uint8_t *file_hunk_load(const char *path);
void file_cache_load(char *path, struct cache_user_t *cache_user);
void path_create(char *path);
void game_directory_set(char *directory);

extern struct console_variable_t registered;
extern bool standard_quake, rogue, hipnotic;

[[nodiscard]] char *info_value_get(char *string, const char *key);
void info_key_remove(char *string, const char *key);
void info_keys_remove_prefixed(char *start, char prefix);
void info_value_set(char *string, const char *key, const char *value, int32_t size_max);
void info_value_set_star(char *string, const char *key, const char *value, int32_t size_max);
void info_print(char *string);

#include "md4.h"
void block_checksum_full(void *buffer, int32_t length, uint8_t *out_buffer);
[[nodiscard]] uint8_t
block_sequence_check_byte(uint8_t *base, int32_t length, int32_t sequence, uint32_t map_check_sum);
[[nodiscard]] uint8_t block_sequence_crc_byte(uint8_t *base, int32_t length, int32_t sequence);

[[nodiscard]] int32_t build_number_get(void);

// Where glqwcl and qwsv differ, common.cpp calls these. common_client.cpp
// defines them for glqwcl and common_server.cpp for qwsv; the Makefile links
// one of the two into each program.

// glqwcl refuses to run with modified data files and no registered data;
// qwsv accepts both.
void common_shareware_check(bool files_modified);
// glqwcl shows the disc icon while a file loads; qwsv does nothing.
void common_disc_icon_begin(void);
void common_disc_icon_end(void);
// Returns the byte to store for a character of an info string value, or -1 to
// drop it. glqwcl strips high bits except in "name"; qwsv strips them unless
// sv_highchars is set.
[[nodiscard]] int32_t info_character_filter(const char *key, int32_t character);

extern int32_t file_from_pak;
extern char game_directory_file[OPERATING_SYSTEM_PATH_MAX];

#endif // COMMON_H
