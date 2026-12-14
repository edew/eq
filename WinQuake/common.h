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
// common.h  -- general definitions

#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>
#include <stdint.h>

//============================================================================

typedef struct sized_buffer_t {
    bool allow_overflow; // if false, do a system_error
    bool overflowed;     // set to true if the buffer size failed
    uint8_t *data;
    int32_t size_max;
    int32_t size_current;
} sized_buffer_t;

void sized_buffer_allocate(sized_buffer_t *buffer, int32_t start_size);
void sized_buffer_free(sized_buffer_t *buffer);
void sized_buffer_clear(sized_buffer_t *buffer);
[[nodiscard]] void *sized_buffer_space_get(sized_buffer_t *buffer, int32_t length);
void sized_buffer_write(sized_buffer_t *buffer, const void *data, int32_t length);
void sized_buffer_print(sized_buffer_t *buffer, const char *data); // strcats onto the sizebuf

//============================================================================

typedef struct list_link_t {
    struct list_link_t *previous, *next;
} list_link_t;

void link_clear(list_link_t *link);
void link_remove(list_link_t *link);
void link_before_insert(list_link_t *link, list_link_t *before);
void link_after_insert(list_link_t *link, list_link_t *after);

//============================================================================

extern bool big_endian;

[[nodiscard]] int16_t endian_big_short(int16_t value);
[[nodiscard]] int16_t endian_little_short(int16_t value);
[[nodiscard]] int32_t endian_big_long(int32_t value);
[[nodiscard]] int32_t endian_little_long(int32_t value);
[[nodiscard]] float endian_big_float(float value);
[[nodiscard]] float endian_little_float(float value);

//============================================================================

void message_char_write(sized_buffer_t *buffer, int32_t character);
void message_byte_write(sized_buffer_t *buffer, int32_t character);
void message_short_write(sized_buffer_t *buffer, int32_t character);
void message_long_write(sized_buffer_t *buffer, int32_t character);
void message_float_write(sized_buffer_t *buffer, float value);
void message_string_write(sized_buffer_t *buffer, const char *string);
void message_coordinate_write(sized_buffer_t *buffer, float value);
void message_angle_write(sized_buffer_t *buffer, float value);

extern int32_t message_read_position;
extern bool message_bad_read; // set if a read goes beyond end of message

void message_reading_begin(void);
[[nodiscard]] int32_t message_char_read(void);
[[nodiscard]] int32_t message_byte_read(void);
[[nodiscard]] int32_t message_short_read(void);
[[nodiscard]] int32_t message_long_read(void);
[[nodiscard]] float message_float_read(void);
[[nodiscard]] char *message_string_read(void);

[[nodiscard]] float message_coordinate_read(void);
[[nodiscard]] float message_angle_read(void);

//============================================================================

void memory_set(void *destination, int32_t fill, int32_t count);
void memory_copy(void *destination, const void *source, int32_t count);
[[nodiscard]] int32_t memory_compare(void *first, void *second, int32_t count);
void string_copy(char *destination, const char *source);
void string_copy_limited(char *destination, const char *source, int32_t count);
[[nodiscard]] int32_t string_length(const char *string);
[[nodiscard]] char *string_find_last_character(char *string, char character);
void string_concatenate(char *destination, const char *source);
[[nodiscard]] int32_t string_compare(const char *string_1, const char *string_2);
[[nodiscard]] int32_t string_compare_limited(char *string_1, const char *string_2, int32_t count);
[[nodiscard]] int32_t string_compare_case_insensitive(const char *string_1, const char *string_2);
[[nodiscard]] int32_t
string_compare_case_insensitive_limited(const char *string_1, const char *string_2, int32_t count);
[[nodiscard]] int32_t string_to_integer(const char *string);
[[nodiscard]] float string_to_float(const char *string);
// Decimal text to a number, as the C library's atoi and atof read it.
[[nodiscard]] int32_t string_decimal_to_integer(const char *string);
[[nodiscard]] double string_decimal_to_float(const char *string);

//============================================================================

extern char token_buffer[1024];
extern bool token_end_of_file;

[[nodiscard]] const char *token_parse(const char *data);

extern int32_t command_line_argument_count;
// Room for the arguments, the safe-mode switches argument_initialize may add, and
// the terminating dummy entry
constexpr int32_t SAFE_ARGUMENT_VALUES_COUNT_MAX = 7;
constexpr int32_t COMMAND_LINE_ARGUMENT_VALUES_CAPACITY =
    COMMAND_LINE_ARGUMENT_VALUES_MAX + SAFE_ARGUMENT_VALUES_COUNT_MAX + 1;
extern const char *command_line_argument_values[COMMAND_LINE_ARGUMENT_VALUES_CAPACITY];

[[nodiscard]] int32_t argument_find(const char *parameter);
void common_initialize(const char *path);
// argument_values is main()'s argv: the C runtime fixes its type, so this
// pointer-to-pointer stays; the arguments are copied into
// command_line_argument_values.
void argument_initialize(int32_t argument_count, const char **argument_values);

[[nodiscard]] char *path_skip(char *path_name);
void path_extension_strip(char *input, char *output);
void path_file_base(const char *input, char *output, int32_t output_size);
void path_extension_default(char *path, const char *extension);

[[nodiscard]] __attribute__((format(printf, 1, 2))) char *
string_format_temporary(const char *format, ...);
// does a varargs printf into a temp buffer

//============================================================================

extern int32_t file_size;
struct cache_user_t;

extern char file_game_directory[OPERATING_SYSTEM_PATH_MAX];

void file_write(const char *file_name, void *data, int32_t length);
[[nodiscard]] int32_t file_open(const char *file_name, int32_t *handle);
[[nodiscard]] FILE *file_open_stdio(const char *file_name);
void file_close(int32_t handle);

[[nodiscard]] uint8_t *file_stack_load(const char *path, void *buffer, int32_t buffer_size);
[[nodiscard]] uint8_t *file_temporary_load(const char *path);
[[nodiscard]] uint8_t *file_hunk_load(const char *path);
void file_cache_load(char *path, struct cache_user_t *cache_user);

extern struct console_variable_t registered;

extern bool standard_quake, rogue, hipnotic;

typedef struct pack_archive_t pack_archive_t;
typedef struct search_path_t search_path_t;

extern search_path_t *file_search_paths;
[[nodiscard]] pack_archive_t *pack_file_load(const char *pack_file);

#endif
