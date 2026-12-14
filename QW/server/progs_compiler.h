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

#ifndef PROGS_COMPILER_H
#define PROGS_COMPILER_H

// this file is shared by quake and qcc

typedef int32_t function_index_t;
typedef int32_t string_offset_t;

typedef enum {
    PROGS_VALUE_TYPE_VOID,
    PROGS_VALUE_TYPE_STRING,
    PROGS_VALUE_TYPE_FLOAT,
    PROGS_VALUE_TYPE_VECTOR,
    PROGS_VALUE_TYPE_ENTITY,
    PROGS_VALUE_TYPE_FIELD,
    PROGS_VALUE_TYPE_FUNCTION,
    PROGS_VALUE_TYPE_POINTER
} progs_value_type_t;

constexpr int32_t OFFSET_NULL = 0;
constexpr int32_t OFFSET_RETURN = 1;
constexpr int32_t OFFSET_PARAMETER_0 = 4; // leave 3 ofs for each parm to hold vectors
constexpr int32_t OFFSET_PARAMETER_1 = 7;
constexpr int32_t OFFSET_PARAMETER_2 = 10;
constexpr int32_t OFFSET_PARAMETER_3 = 13;
constexpr int32_t OFFSET_PARAMETER_4 = 16;
constexpr int32_t OFFSET_PARAMETER_5 = 19;
constexpr int32_t OFFSET_PARAMETER_6 = 22;
constexpr int32_t OFFSET_PARAMETER_7 = 25;
constexpr int32_t RESERVED_OFFSET = 28;

enum {
    OPCODE_DONE,
    OPCODE_MULTIPLY_FLOAT,
    OPCODE_MULTIPLY_VECTOR,
    OPCODE_MULTIPLY_FLOAT_VECTOR,
    OPCODE_MULTIPLY_VECTOR_FLOAT,
    OPCODE_DIVIDE_FLOAT,
    OPCODE_ADD_FLOAT,
    OPCODE_ADD_VECTOR,
    OPCODE_SUBTRACT_FLOAT,
    OPCODE_SUBTRACT_VECTOR,

    OPCODE_EQUAL_FLOAT,
    OPCODE_EQUAL_VECTOR,
    OPCODE_EQUAL_STRING,
    OPCODE_EQUAL_ENTITY,
    OPCODE_EQUAL_FUNCTION,

    OPCODE_NOT_EQUAL_FLOAT,
    OPCODE_NOT_EQUAL_VECTOR,
    OPCODE_NOT_EQUAL_STRING,
    OPCODE_NOT_EQUAL_ENTITY,
    OPCODE_NOT_EQUAL_FUNCTION,

    OPCODE_LESS_EQUAL,
    OPCODE_GREATER_EQUAL,
    OPCODE_LESS,
    OPCODE_GREATER,

    OPCODE_LOAD_FLOAT,
    OPCODE_LOAD_VECTOR,
    OPCODE_LOAD_STRING,
    OPCODE_LOAD_ENTITY,
    OPCODE_LOAD_FIELD,
    OPCODE_LOAD_FUNCTION,

    OPCODE_ADDRESS,

    OPCODE_STORE_FLOAT,
    OPCODE_STORE_VECTOR,
    OPCODE_STORE_STRING,
    OPCODE_STORE_ENTITY,
    OPCODE_STORE_FIELD,
    OPCODE_STORE_FUNCTION,

    OPCODE_STORE_POINTER_FLOAT,
    OPCODE_STORE_POINTER_VECTOR,
    OPCODE_STORE_POINTER_STRING,
    OPCODE_STORE_POINTER_ENTITY,
    OPCODE_STORE_POINTER_FIELD,
    OPCODE_STORE_POINTER_FUNCTION,

    OPCODE_RETURN,
    OPCODE_NOT_FLOAT,
    OPCODE_NOT_VECTOR,
    OPCODE_NOT_STRING,
    OPCODE_NOT_ENTITY,
    OPCODE_NOT_FUNCTION,
    OPCODE_IF,
    OPCODE_IF_NOT,
    OPCODE_CALL_0,
    OPCODE_CALL_1,
    OPCODE_CALL_2,
    OPCODE_CALL_3,
    OPCODE_CALL_4,
    OPCODE_CALL_5,
    OPCODE_CALL_6,
    OPCODE_CALL_7,
    OPCODE_CALL_8,
    OPCODE_STATE,
    OPCODE_GOTO,
    OPCODE_AND,
    OPCODE_OR,

    OPCODE_BIT_AND,
    OPCODE_BIT_OR
};

typedef struct statement_disk_t {
    uint16_t opcode;
    int16_t a, b, c;
} statement_disk_t;

typedef struct {
    uint16_t type; // if DEF_SAVEGLOBGAL bit is set
                   // the variable needs to be saved in savegames
    uint16_t offset;
    int32_t sound_name;
} definition_disk_t;

constexpr int32_t DEFINITION_SAVE_GLOBAL = (1 << 15);

constexpr int32_t PARAMETERS_MAX = 8;

typedef struct {
    int32_t statement_first; // negative numbers are builtins
    int32_t parameter_start;
    int32_t locals; // total ints of parms + locals

    int32_t profile; // runtime

    int32_t sound_name;
    int32_t sound_file; // source file defined in

    int32_t parameters_count;
    uint8_t parameter_size[PARAMETERS_MAX];
} function_disk_t;

constexpr int32_t PROGS_VERSION = 6;

typedef struct {
    int32_t version;
    int32_t crc; // check of header file

    int32_t offset_statements;
    int32_t statements_count; // statement 0 is an error

    int32_t offset_global_definitions;
    int32_t global_definitions_count;

    int32_t offset_field_definitions;
    int32_t field_definitions_count;

    int32_t offset_functions;
    int32_t functions_count; // function 0 is an empty

    int32_t offset_strings;
    int32_t strings_count; // first string is a null string

    int32_t offset_globals;
    int32_t globals_count;

    int32_t entity_fields;
} progs_header_disk_t;

#endif // PROGS_COMPILER_H
