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

#include "quake_definitions.h"

/*

*/

typedef struct {
    int32_t s;
    function_disk_t *f;
} progs_stack_frame_t;

constexpr int32_t STACK_DEPTH_MAX = 32;
// one more frame than the depth limit: progs_stack_trace stores the current function in the frame above the top
static progs_stack_frame_t progs_stack[STACK_DEPTH_MAX + 1];
static int32_t progs_depth;

// The profile listing walks the function table once per listed function.
constexpr int32_t PROGS_FUNCTIONS_PROFILED_MAX = FILE_LENGTH_MAX / 40;

constexpr int32_t LOCAL_STACK_SIZE = 2048;
static int32_t local_stack[LOCAL_STACK_SIZE];
static int32_t local_stack_used;

bool progs_trace;
function_disk_t *progs_function_current;
int32_t progs_statement_current;

int32_t progs_argument_count;

static const char *progs_opcode_names[] = {
    "DONE",

    "MUL_F",    "MUL_V",    "MUL_FV",   "MUL_VF",

    "DIV",

    "ADD_F",    "ADD_V",

    "SUB_F",    "SUB_V",

    "EQ_F",     "EQ_V",     "EQ_S",     "EQ_E",       "EQ_FNC",

    "NE_F",     "NE_V",     "NE_S",     "NE_E",       "NE_FNC",

    "LE",       "GE",       "LT",       "GT",

    "INDIRECT", "INDIRECT", "INDIRECT", "INDIRECT",   "INDIRECT",   "INDIRECT",

    "ADDRESS",

    "STORE_F",  "STORE_V",  "STORE_S",  "STORE_ENT",  "STORE_FLD",  "STORE_FNC",

    "STOREP_F", "STOREP_V", "STOREP_S", "STOREP_ENT", "STOREP_FLD", "STOREP_FNC",

    "RETURN",

    "NOT_F",    "NOT_V",    "NOT_S",    "NOT_ENT",    "NOT_FNC",

    "IF",       "IFNOT",

    "CALL0",    "CALL1",    "CALL2",    "CALL3",      "CALL4",      "CALL5",
    "CALL6",    "CALL7",    "CALL8",

    "STATE",

    "GOTO",

    "AND",      "OR",

    "BITAND",   "BITOR"
};

//=============================================================================

/*
=================
progs_statement_print
=================
*/
static void progs_statement_print(statement_disk_t *string) {
    assert_true(string != nullptr);

    if (static_cast<uint32_t>(string->opcode) <
        sizeof(progs_opcode_names) / sizeof(progs_opcode_names[0])) {
        assert_true(string->opcode < array_count(progs_opcode_names));
        assert_true(progs_opcode_names[string->opcode] != nullptr);
        console_printf("%s ", progs_opcode_names[string->opcode]);
        int32_t i = static_cast<int32_t>(strlen(progs_opcode_names[string->opcode]));
        for (; i < 10; i++) {
            console_printf(" ");
        }
    }

    if (string->opcode == OPCODE_IF || string->opcode == OPCODE_IF_NOT) {
        console_printf("%sbranch %i", progs_global_describe(string->a), string->b);
    } else if (string->opcode == OPCODE_GOTO) {
        console_printf("branch %i", string->a);
    } else if (static_cast<uint32_t>(string->opcode - OPCODE_STORE_FLOAT) < 6) {
        console_printf("%s", progs_global_describe(string->a));
        console_printf("%s", progs_global_describe_no_contents(string->b));
    } else {
        if (string->a) {
            console_printf("%s", progs_global_describe(string->a));
        }
        if (string->b) {
            console_printf("%s", progs_global_describe(string->b));
        }
        if (string->c) {
            console_printf("%s", progs_global_describe_no_contents(string->c));
        }
    }
    console_printf("\n");
}

/*
============
progs_stack_trace
============
*/
static void progs_stack_trace(void) {
    assert_true(progs_depth >= 0);
    assert_true(progs_depth <= STACK_DEPTH_MAX);

    if (progs_depth == 0) {
        console_printf("<NO STACK>\n");
        return;
    }

    progs_stack[progs_depth].f = progs_function_current;
    for (int32_t i = progs_depth; i >= 0; i--) {
        function_disk_t *function = progs_stack[i].f;

        if (!function) {
            console_printf("<NO FUNCTION>\n");
        } else {
            console_printf(
                "%12s : %s\n",
                progs_string_get(function->sound_file),
                progs_string_get(function->sound_name)
            );
        }
    }
}

/*
============
progs_profile_command

============
*/
void progs_profile_command(void) {
    assert_true(progs_functions != nullptr);
    assert_true(progs->functions_count <= PROGS_FUNCTIONS_PROFILED_MAX);

    int32_t number = 0;
    // each pass zeroes the profile count of the busiest function, so there are
    // at most as many passes as functions, and one more to find none
    for (int32_t pass = 0; pass <= progs->functions_count; pass++) {
        int32_t max = 0;
        function_disk_t *best = NULL;
        for (int32_t i = 0; i < progs->functions_count; i++) {
            function_disk_t *function = &progs_functions[i];
            if (function->profile > max) {
                max = function->profile;
                best = function;
            }
        }
        if (best) {
            if (number < 10) {
                console_printf("%7i %s\n", best->profile, progs_string_get(best->sound_name));
            }
            number++;
            best->profile = 0;
        } else {
            break;
        }
    }
}

/*
============
progs_error_run

Aborts the currently executing function
============
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void progs_error_run(const char *error, ...) {
    assert_true(error != nullptr);
    assert_true(progs_statement_current >= 0);
    assert_true(progs_statement_current < progs->statements_count);

    va_list argument_pointer;
    va_start(argument_pointer, error);
    // an error text longer than the buffer is cut
    char string[1024];
    (void)vsnprintf(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);

    progs_statement_print(progs_statements + progs_statement_current);
    progs_stack_trace();
    console_printf("%s\n", string);

    progs_depth = 0; // dump the stack so host_error_state can shutdown functions

    host_error_raise("Program error");
}

/*
============================================================================
progs_program_execute

The interpretation main loop
============================================================================
*/

/*
====================
progs_function_enter

Returns the new program statement counter, or 0 with host_error_state.pending set if
the function could not be entered
====================
*/
[[nodiscard]] static int32_t progs_function_enter(function_disk_t *function) {
    assert_true(function >= progs_functions);
    assert_true(function < progs_functions + progs->functions_count);
    assert_true(function != nullptr);

    progs_stack[progs_depth].s = progs_statement_current;
    progs_stack[progs_depth].f = progs_function_current;
    progs_depth++;
    if (progs_depth >= STACK_DEPTH_MAX) {
        progs_error_run("stack overflow");
        return 0;
    }

    // the function record comes from progs.dat: its locals and statements must lie inside the file's tables
    assert_true(function->locals >= 0);
    assert_true(function->parameter_start >= 0);
    assert_true(function->parameter_start + function->locals <= progs->globals_count);
    assert_true(function->parameters_count >= 0 && function->parameters_count <= PARAMETERS_MAX);
    assert_true(function->statement_first < progs->statements_count);

    // save off any locals that the new function steps on
    int32_t character = function->locals;
    if (local_stack_used + character > LOCAL_STACK_SIZE) {
        progs_error_run("PR_ExecuteProgram: locals stack overflow\n");
        return 0;
    }
    assert_true(character <= LOCAL_STACK_SIZE);

    for (int32_t i = 0; i < character; i++) {
        local_stack[local_stack_used + i] =
            (reinterpret_cast<int32_t *>(progs_globals))[function->parameter_start + i];
    }
    local_stack_used += character;

    // copy parameters
    int32_t origin = function->parameter_start;
    for (int32_t i = 0; i < function->parameters_count; i++) {
        for (int32_t j = 0; j < function->parameter_size[i]; j++) {
            (reinterpret_cast<int32_t *>(progs_globals))[origin] =
                (reinterpret_cast<int32_t *>(progs_globals))[OFFSET_PARAMETER_0 + i * 3 + j];
            origin++;
        }
    }

    progs_function_current = function;
    return function->statement_first - 1; // offset the s++
}

/*
====================
progs_function_leave
====================
*/
[[nodiscard]] static int32_t progs_function_leave(void) {
    if (progs_depth <= 0) {
        system_error("prog stack underflow");
    }

    assert_true(progs_function_current != nullptr);
    assert_true(local_stack_used >= 0 && local_stack_used <= LOCAL_STACK_SIZE);

    // restore locals from the stack
    int32_t character = progs_function_current->locals;
    local_stack_used -= character;
    if (local_stack_used < 0) {
        progs_error_run("PR_ExecuteProgram: locals stack underflow\n");
        return 0;
    }
    assert_true(character <= LOCAL_STACK_SIZE);

    for (int32_t i = 0; i < character; i++) {
        (reinterpret_cast<int32_t *>(progs_globals))[progs_function_current->parameter_start + i] =
            local_stack[local_stack_used + i];
    }

    // up stack
    progs_depth--;
    assert_true(progs_depth >= 0);
    assert_true(progs_depth < array_count(progs_stack));
    progs_function_current = progs_stack[progs_depth].f;
    return progs_stack[progs_depth].s;
}

/*
====================
progs_program_execute
====================
*/
// Re-entrant by design: a builtin (setorigin, walkmove, ...) or the engine
// (touch, think) calls back into QuakeC while a function is running.  Every
// entry takes a frame on progs_stack in progs_function_enter, which raises a runtime
// error at STACK_DEPTH_MAX, so the nesting is at most STACK_DEPTH_MAX - 1 and
// each level runs at most RUNAWAY_STATEMENTS_MAX statements (runaway).
constexpr int32_t RUNAWAY_STATEMENTS_MAX = 100000;

// Vector arithmetic opcodes: the result goes to character.
static void progs_vector_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_ADD_VECTOR:
            character->vector[0] = value_1->vector[0] + value_2->vector[0];
            character->vector[1] = value_1->vector[1] + value_2->vector[1];
            character->vector[2] = value_1->vector[2] + value_2->vector[2];
            break;

        case OPCODE_SUBTRACT_VECTOR:
            character->vector[0] = value_1->vector[0] - value_2->vector[0];
            character->vector[1] = value_1->vector[1] - value_2->vector[1];
            character->vector[2] = value_1->vector[2] - value_2->vector[2];
            break;

        case OPCODE_MULTIPLY_VECTOR:
            character->float_value = value_1->vector[0] * value_2->vector[0] +
                                     value_1->vector[1] * value_2->vector[1] +
                                     value_1->vector[2] * value_2->vector[2];
            break;
        case OPCODE_MULTIPLY_FLOAT_VECTOR:
            character->vector[0] = value_1->float_value * value_2->vector[0];
            character->vector[1] = value_1->float_value * value_2->vector[1];
            character->vector[2] = value_1->float_value * value_2->vector[2];
            break;
        case OPCODE_MULTIPLY_VECTOR_FLOAT:
            character->vector[0] = value_2->float_value * value_1->vector[0];
            character->vector[1] = value_2->float_value * value_1->vector[1];
            character->vector[2] = value_2->float_value * value_1->vector[2];
            break;

        default:
            system_error("progs_vector_execute: bad opcode %i", opcode);
    }
}

// Scalar arithmetic and bit opcodes: the result goes to character.
static void progs_math_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_ADD_FLOAT:
            character->float_value = value_1->float_value + value_2->float_value;
            break;
        case OPCODE_SUBTRACT_FLOAT:
            character->float_value = value_1->float_value - value_2->float_value;
            break;
        case OPCODE_MULTIPLY_FLOAT:
            character->float_value = value_1->float_value * value_2->float_value;
            break;
        case OPCODE_DIVIDE_FLOAT:
            character->float_value = value_1->float_value / value_2->float_value;
            break;

        case OPCODE_BIT_AND:
            character->float_value = static_cast<float>(
                static_cast<int32_t>(value_1->float_value) &
                static_cast<int32_t>(value_2->float_value)
            );
            break;

        case OPCODE_BIT_OR:
            character->float_value = static_cast<float>(
                static_cast<int32_t>(value_1->float_value) |
                static_cast<int32_t>(value_2->float_value)
            );
            break;

        default:
            system_error("progs_math_execute: bad opcode %i", opcode);
    }
}

// Comparison and logic opcodes: the result goes to character.
static void progs_compare_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_GREATER_EQUAL:
            character->float_value =
                static_cast<float>(value_1->float_value >= value_2->float_value);
            break;
        case OPCODE_LESS_EQUAL:
            character->float_value =
                static_cast<float>(value_1->float_value <= value_2->float_value);
            break;
        case OPCODE_GREATER:
            character->float_value =
                static_cast<float>(value_1->float_value > value_2->float_value);
            break;
        case OPCODE_LESS:
            character->float_value =
                static_cast<float>(value_1->float_value < value_2->float_value);
            break;
        case OPCODE_AND:
            character->float_value = static_cast<float>(
                static_cast<bool>(value_1->float_value) && static_cast<bool>(value_2->float_value)
            );
            break;
        case OPCODE_OR:
            character->float_value = static_cast<float>(
                static_cast<bool>(value_1->float_value) || static_cast<bool>(value_2->float_value)
            );
            break;

        default:
            system_error("progs_compare_execute: bad opcode %i", opcode);
    }
}

// Negation opcodes: the result goes to character.
static void progs_not_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_NOT_FLOAT:
            character->float_value = static_cast<float>(!static_cast<bool>(value_1->float_value));
            break;
        case OPCODE_NOT_VECTOR:
            character->float_value = static_cast<float>(
                !static_cast<bool>(value_1->vector[0]) && !static_cast<bool>(value_1->vector[1]) &&
                !static_cast<bool>(value_1->vector[2])
            );
            break;
        case OPCODE_NOT_STRING:
            character->float_value = static_cast<float>(
                (value_1->string == 0) || (*progs_string_get(value_1->string)) == 0
            );
            break;
        case OPCODE_NOT_FUNCTION:
            character->float_value = static_cast<float>(value_1->function == 0);
            break;
        case OPCODE_NOT_ENTITY:
            character->float_value =
                static_cast<float>(progs_to_edict(value_1->edict) == server.edicts);
            break;

        default:
            system_error("progs_not_execute: bad opcode %i", opcode);
    }
}

// The result of comparing two string values for inequality: strcmp's own value, as
// QuakeC expects, so non-zero when the strings differ.
[[nodiscard]] static float
progs_string_difference(const progs_value_t *value_1, const progs_value_t *value_2) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);

    return static_cast<float>(
        // NOLINTNEXTLINE(bugprone-suspicious-string-compare)
        strcmp(progs_string_get(value_1->string), progs_string_get(value_2->string))
    );
}

// Equality opcodes: the result goes to character.
static void progs_equality_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_EQUAL_FLOAT:
            character->float_value =
                static_cast<float>(float_is_exactly(value_1->float_value, value_2->float_value));
            break;
        case OPCODE_EQUAL_VECTOR:
            character->float_value = static_cast<float>(
                (float_is_exactly(value_1->vector[0], value_2->vector[0])) &&
                (float_is_exactly(value_1->vector[1], value_2->vector[1])) &&
                (float_is_exactly(value_1->vector[2], value_2->vector[2]))
            );
            break;
        case OPCODE_EQUAL_STRING:
            character->float_value = static_cast<float>(
                strcmp(progs_string_get(value_1->string), progs_string_get(value_2->string)) == 0
            );
            break;
        case OPCODE_EQUAL_ENTITY:
            character->float_value =
                static_cast<float>(value_1->integer_value == value_2->integer_value);
            break;
        case OPCODE_EQUAL_FUNCTION:
            character->float_value = static_cast<float>(value_1->function == value_2->function);
            break;

        case OPCODE_NOT_EQUAL_FLOAT:
            character->float_value =
                static_cast<float>(!float_is_exactly(value_1->float_value, value_2->float_value));
            break;
        case OPCODE_NOT_EQUAL_VECTOR:
            character->float_value = static_cast<float>(
                (!float_is_exactly(value_1->vector[0], value_2->vector[0])) ||
                (!float_is_exactly(value_1->vector[1], value_2->vector[1])) ||
                (!float_is_exactly(value_1->vector[2], value_2->vector[2]))
            );
            break;
        case OPCODE_NOT_EQUAL_STRING:
            character->float_value = progs_string_difference(value_1, value_2);
            break;
        case OPCODE_NOT_EQUAL_ENTITY:
            character->float_value =
                static_cast<float>(value_1->integer_value != value_2->integer_value);
            break;
        case OPCODE_NOT_EQUAL_FUNCTION:
            character->float_value = static_cast<float>(value_1->function != value_2->function);
            break;

        default:
            system_error("progs_equality_execute: bad opcode %i", opcode);
    }
}

// Store opcodes: value_1 is copied to value_2, or to the field value_2 addresses.
static void progs_store_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_STORE_FLOAT:
        case OPCODE_STORE_ENTITY:
        case OPCODE_STORE_FIELD: // integers
        case OPCODE_STORE_STRING:
        case OPCODE_STORE_FUNCTION: // pointers
            value_2->integer_value = value_1->integer_value;
            break;
        case OPCODE_STORE_VECTOR:
            value_2->vector[0] = value_1->vector[0];
            value_2->vector[1] = value_1->vector[1];
            value_2->vector[2] = value_1->vector[2];
            break;

        case OPCODE_STORE_POINTER_FLOAT:
        case OPCODE_STORE_POINTER_ENTITY:
        case OPCODE_STORE_POINTER_FIELD: // integers
        case OPCODE_STORE_POINTER_STRING:
        case OPCODE_STORE_POINTER_FUNCTION: { // pointers
            assert_true(value_2->integer_value >= 0);
            assert_true(value_2->integer_value < server.edicts_max * progs_edict_size);
            progs_value_t *pointer = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<uint8_t *>(server.edicts) + value_2->integer_value
            );
            pointer->integer_value = value_1->integer_value;
        } break;
        case OPCODE_STORE_POINTER_VECTOR: {
            assert_true(value_2->integer_value >= 0);
            assert_true(value_2->integer_value < server.edicts_max * progs_edict_size);
            progs_value_t *pointer = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<uint8_t *>(server.edicts) + value_2->integer_value
            );
            pointer->vector[0] = value_1->vector[0];
            pointer->vector[1] = value_1->vector[1];
            pointer->vector[2] = value_1->vector[2];
        } break;

        default:
            system_error("progs_store_execute: bad opcode %i", opcode);
    }
}

// Address and load opcodes: character receives the address of a field of an entity, or a
// copy of the field. Returns false when the program stored into the world entity.
[[nodiscard]] static bool progs_load_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_ADDRESS: {
            edict_t *edict = progs_to_edict(value_1->edict);
            if (edict == server.edicts && server.state == SERVER_STATE_ACTIVE) {
                progs_error_run("assignment to world entity");
                return false;
            }
            assert_true(value_2->integer_value >= 0);
            assert_true(value_2->integer_value < progs->entity_fields);
            character->integer_value =
                reinterpret_cast<uint8_t *>(
                    reinterpret_cast<int32_t *>(&edict->v) + value_2->integer_value
                ) -
                reinterpret_cast<uint8_t *>(server.edicts);
        } break;

        case OPCODE_LOAD_FLOAT:
        case OPCODE_LOAD_FIELD:
        case OPCODE_LOAD_ENTITY:
        case OPCODE_LOAD_STRING:
        case OPCODE_LOAD_FUNCTION: {
            assert_true(value_2->integer_value >= 0);
            assert_true(value_2->integer_value < progs->entity_fields);
            edict_t *edict = progs_to_edict(value_1->edict);
            value_1 = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<int32_t *>(&edict->v) + value_2->integer_value
            );
            character->integer_value = value_1->integer_value;
        } break;

        case OPCODE_LOAD_VECTOR: {
            assert_true(value_2->integer_value >= 0);
            assert_true(value_2->integer_value + 2 < progs->entity_fields);
            edict_t *edict = progs_to_edict(value_1->edict);
            value_1 = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<int32_t *>(&edict->v) + value_2->integer_value
            );
            character->vector[0] = value_1->vector[0];
            character->vector[1] = value_1->vector[1];
            character->vector[2] = value_1->vector[2];
        } break;

        default:
            system_error("progs_load_execute: bad opcode %i", opcode);
    }
    return true;
}

// Executes the opcodes that only compute a value from their operands. Returns false when
// opcode is not one of them.
[[nodiscard]] static bool progs_value_opcode_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_ADD_VECTOR:
        case OPCODE_SUBTRACT_VECTOR:
        case OPCODE_MULTIPLY_VECTOR:
        case OPCODE_MULTIPLY_FLOAT_VECTOR:
        case OPCODE_MULTIPLY_VECTOR_FLOAT:
            progs_vector_execute(opcode, value_1, value_2, character);
            return true;

        case OPCODE_ADD_FLOAT:
        case OPCODE_SUBTRACT_FLOAT:
        case OPCODE_MULTIPLY_FLOAT:
        case OPCODE_DIVIDE_FLOAT:
        case OPCODE_BIT_AND:
        case OPCODE_BIT_OR:
            progs_math_execute(opcode, value_1, value_2, character);
            return true;

        case OPCODE_GREATER_EQUAL:
        case OPCODE_LESS_EQUAL:
        case OPCODE_GREATER:
        case OPCODE_LESS:
        case OPCODE_AND:
        case OPCODE_OR:
            progs_compare_execute(opcode, value_1, value_2, character);
            return true;

        case OPCODE_NOT_FLOAT:
        case OPCODE_NOT_VECTOR:
        case OPCODE_NOT_STRING:
        case OPCODE_NOT_FUNCTION:
        case OPCODE_NOT_ENTITY:
            progs_not_execute(opcode, value_1, value_2, character);
            return true;

        case OPCODE_EQUAL_FLOAT:
        case OPCODE_EQUAL_VECTOR:
        case OPCODE_EQUAL_STRING:
        case OPCODE_EQUAL_ENTITY:
        case OPCODE_EQUAL_FUNCTION:
        case OPCODE_NOT_EQUAL_FLOAT:
        case OPCODE_NOT_EQUAL_VECTOR:
        case OPCODE_NOT_EQUAL_STRING:
        case OPCODE_NOT_EQUAL_ENTITY:
        case OPCODE_NOT_EQUAL_FUNCTION:
            progs_equality_execute(opcode, value_1, value_2, character);
            return true;

        default:
            return false;
    }
}

// Executes the opcodes that read or write entity fields. Returns 0 when opcode is not one
// of them, 1 when it ran, and 2 when the program tried to store into the world entity.
[[nodiscard]] static int32_t progs_field_opcode_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(character != nullptr);

    switch (opcode) {
        case OPCODE_STORE_FLOAT:
        case OPCODE_STORE_ENTITY:
        case OPCODE_STORE_FIELD:
        case OPCODE_STORE_STRING:
        case OPCODE_STORE_FUNCTION:
        case OPCODE_STORE_VECTOR:
        case OPCODE_STORE_POINTER_FLOAT:
        case OPCODE_STORE_POINTER_ENTITY:
        case OPCODE_STORE_POINTER_FIELD:
        case OPCODE_STORE_POINTER_STRING:
        case OPCODE_STORE_POINTER_FUNCTION:
        case OPCODE_STORE_POINTER_VECTOR:
            progs_store_execute(opcode, value_1, value_2, character);
            return 1;

        case OPCODE_ADDRESS:
        case OPCODE_LOAD_FLOAT:
        case OPCODE_LOAD_FIELD:
        case OPCODE_LOAD_ENTITY:
        case OPCODE_LOAD_STRING:
        case OPCODE_LOAD_FUNCTION:
        case OPCODE_LOAD_VECTOR:
            return progs_load_execute(opcode, value_1, value_2, character) ? 1 : 2;

        default:
            return 0;
    }
}

// Calls the function value_1 names: a builtin runs at once, a QuakeC function takes a
// frame and moves index to its first statement. Returns false when the call failed.
[[nodiscard]] static bool progs_call_execute(
    const statement_disk_t *statement, const progs_value_t *value_1, int32_t &index
) {
    assert_true(statement != nullptr);
    assert_true(value_1 != nullptr);

    progs_argument_count = statement->opcode - OPCODE_CALL_0;
    if (!value_1->function) {
        progs_error_run("NULL function");
        return false;
    }

    assert_true(value_1->function > 0 && value_1->function < progs->functions_count);
    function_disk_t *new_function = &progs_functions[value_1->function];

    if (new_function->statement_first < 0) { // negative statements are built in functions
        int32_t builtin_number = -new_function->statement_first;
        if (builtin_number >= PROGS_BUILTINS_COUNT) {
            progs_error_run("Bad builtin call number");
            return false;
        }
        progs_call_builtin(builtin_number);
        return !host_error_state.pending;
    }

    index = progs_function_enter(new_function);
    return !host_error_state.pending;
}

// Returns from the running function with the value statement->a. Returns false when the
// outermost function returned or the stack was damaged.
[[nodiscard]] static bool
progs_return_execute(const statement_disk_t *statement, int32_t &index, int32_t exit_depth) {
    assert_true(statement != nullptr);
    assert_true(exit_depth >= 0);

    assert_true(statement->a >= 0);
    assert_true(statement->a + 2 < progs->globals_count);
    progs_globals[OFFSET_RETURN] = progs_globals[statement->a];
    progs_globals[OFFSET_RETURN + 1] = progs_globals[statement->a + 1];
    progs_globals[OFFSET_RETURN + 2] = progs_globals[statement->a + 2];

    index = progs_function_leave();
    if (host_error_state.pending) {
        return false;
    }
    return progs_depth != exit_depth; // all done when the outermost function returned
}

// Starts the state machine of the running entity: the frame, the think function and the
// time of the next think.
static void progs_state_execute(const progs_value_t *value_1, const progs_value_t *value_2) {
    assert_true(value_1 != nullptr);
    assert_true(value_2 != nullptr);

    edict_t *edict = progs_to_edict(progs_global_variables->self);
    edict->v.nextthink =
        static_cast<float>(static_cast<double>(progs_global_variables->time) + 0.1);
    if (!float_is_exactly(value_1->float_value, edict->v.frame)) {
        edict->v.frame = value_1->float_value;
    }
    edict->v.think = value_2->function;
}

// Executes an opcode that computes a value or touches entity fields. Returns false when
// the opcode is bad or the program stored into the world entity.
[[nodiscard]] static bool progs_data_opcode_execute(
    int32_t opcode, progs_value_t *value_1, progs_value_t *value_2, progs_value_t *character
) {
    assert_true(value_1 != nullptr);
    assert_true(character != nullptr);

    if (progs_value_opcode_execute(opcode, value_1, value_2, character)) {
        return true;
    }
    int32_t field_result = progs_field_opcode_execute(opcode, value_1, value_2, character);
    if (field_result == 0) {
        progs_error_run("Bad opcode %i", opcode);
    }
    return field_result == 1;
}

// Executes one statement. index is the statement, and is moved when it branches or calls.
// Returns false when the function is finished or failed.
[[nodiscard]] static bool
progs_statement_execute(const statement_disk_t *statement, int32_t &index, int32_t exit_depth) {
    assert_true(statement != nullptr);
    assert_true(exit_depth >= 0);

    progs_value_t *value_1 = reinterpret_cast<progs_value_t *>(&progs_globals[statement->a]);
    progs_value_t *value_2 = reinterpret_cast<progs_value_t *>(&progs_globals[statement->b]);
    progs_value_t *character = reinterpret_cast<progs_value_t *>(&progs_globals[statement->c]);

    switch (statement->opcode) {
        case OPCODE_IF_NOT:
            if (!value_1->integer_value) {
                index += statement->b - 1; // offset the s++
            }
            break;

        case OPCODE_IF:
            if (value_1->integer_value) {
                index += statement->b - 1; // offset the s++
            }
            break;

        case OPCODE_GOTO:
            index += statement->a - 1; // offset the s++
            break;

        case OPCODE_CALL_0:
        case OPCODE_CALL_1:
        case OPCODE_CALL_2:
        case OPCODE_CALL_3:
        case OPCODE_CALL_4:
        case OPCODE_CALL_5:
        case OPCODE_CALL_6:
        case OPCODE_CALL_7:
        case OPCODE_CALL_8:
            if (!progs_call_execute(statement, value_1, index)) {
                return false;
            }
            break;

        case OPCODE_DONE:
        case OPCODE_RETURN:
            if (!progs_return_execute(statement, index, exit_depth)) {
                return false;
            }
            break;

        case OPCODE_STATE:
            progs_state_execute(value_1, value_2);
            break;

        default:
            return progs_data_opcode_execute(statement->opcode, value_1, value_2, character);
    }
    return true;
}

void progs_program_execute(function_index_t function_number) {
    assert_true(progs_depth >= 0);
    assert_true(progs_depth < STACK_DEPTH_MAX);
    if (!function_number || function_number >= progs->functions_count) {
        if (progs_global_variables->self) {
            edict_print(progs_to_edict(progs_global_variables->self));
        }
        host_error_raise("PR_ExecuteProgram: NULL function");
        return;
    }

    function_disk_t *function = &progs_functions[function_number];

    int32_t runaway = RUNAWAY_STATEMENTS_MAX;
    progs_trace = false;

    // make a stack frame
    int32_t exit_depth = progs_depth;

    int32_t index = progs_function_enter(function);
    if (host_error_state.pending) {
        return;
    }

    // the runaway check below stops the function at the RUNAWAY_STATEMENTS_MAX-th statement
    for (uint32_t executed = 0; executed < static_cast<uint32_t>(RUNAWAY_STATEMENTS_MAX);
         executed++) {
        index++; // next statement

        // a branch offset or a missing return in progs.dat could leave the statement table
        assert_true(index > 0);
        assert_true(index < progs->statements_count);
        statement_disk_t *statement = &progs_statements[index];

        if (!--runaway) {
            progs_error_run("runaway loop error");
            return;
        }

        progs_function_current->profile++;
        progs_statement_current = index;

        if (progs_trace) {
            progs_statement_print(statement);
        }

        if (!progs_statement_execute(statement, index, exit_depth)) {
            return;
        }
    }
    progs_error_run("runaway loop error");
}
