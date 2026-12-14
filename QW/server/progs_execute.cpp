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

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

// each level of a QuakeC call runs at most this many statements (runaway)
constexpr int32_t PROGS_STATEMENTS_PER_CALL_MAX = 100000;

/*

*/

typedef struct {
    int32_t s;
    function_disk_t *f;
} progs_stack_frame_t;

constexpr int32_t STACK_DEPTH_MAX = 32;
// one frame more than STACK_DEPTH_MAX: the stack trace of a stack overflow
// records the running function in the slot above the top frame
static progs_stack_frame_t progs_stack[STACK_DEPTH_MAX + 1];
static int32_t progs_depth;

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
static void progs_statement_print(statement_disk_t *statement) {
    assert_true(statement != nullptr);
    assert_true(
        statement >= progs_statements && statement < progs_statements + progs->statements_count
    );
    int32_t i;

    if (static_cast<uint32_t>(statement->opcode) <
        sizeof(progs_opcode_names) / sizeof(progs_opcode_names[0])) {
        console_printf("%s ", progs_opcode_names[statement->opcode]);
        i = static_cast<int32_t>(strlen(progs_opcode_names[statement->opcode]));
        for (; i < 10; i++) {
            console_printf(" ");
        }
    }

    if (statement->opcode == OPCODE_IF || statement->opcode == OPCODE_IF_NOT) {
        console_printf("%sbranch %i", progs_global_string(statement->a), statement->b);
    } else if (statement->opcode == OPCODE_GOTO) {
        console_printf("branch %i", statement->a);
    } else if (static_cast<uint32_t>(statement->opcode - OPCODE_STORE_FLOAT) < 6) {
        console_printf("%s", progs_global_string(statement->a));
        console_printf("%s", progs_global_string_no_contents(statement->b));
    } else {
        if (statement->a) {
            console_printf("%s", progs_global_string(statement->a));
        }
        if (statement->b) {
            console_printf("%s", progs_global_string(statement->b));
        }
        if (statement->c) {
            console_printf("%s", progs_global_string_no_contents(statement->c));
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
    assert_true(progs_depth >= 0 && progs_depth <= STACK_DEPTH_MAX);
    assert_true(progs != nullptr);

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
    assert_true(progs != nullptr);
    assert_true(progs_functions != nullptr);
    function_disk_t *function;
    function_disk_t *best = nullptr;

    int32_t number = 0;
    int32_t max;
    for (int32_t iteration = 0;
         loop_iteration_check(iteration == 0 || best != nullptr, iteration, PROGS_FUNCTIONS_MAX);
         iteration++) {
        max = 0;
        best = nullptr;
        for (int32_t i = 0; i < loop_bound_check(progs->functions_count, PROGS_FUNCTIONS_MAX);
             i++) {
            function = &progs_functions[i];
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
        }
    }
}

/*
============
progs_error_run

Aborts the currently executing function
============
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
__attribute__((format(printf, 1, 2))) void progs_error_run(const char *error, ...) {
    assert_true(error != nullptr);
    assert_true(progs_statement_current >= 0 && progs_statement_current < progs->statements_count);
    assert_true(progs_depth >= 0 && progs_depth <= STACK_DEPTH_MAX);

    va_list argument_pointer;
    va_start(argument_pointer, error);
    char string[1024];
    string_format_arguments_truncate(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);

    progs_statement_print(progs_statements + progs_statement_current);
    progs_stack_trace();
    console_printf("%s\n", string);

    progs_depth = 0; // dump the stack so server_error can shutdown functions

    server_error("Program error");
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

Returns the new program statement counter
====================
*/
[[nodiscard]] static int32_t progs_function_enter(function_disk_t *function) {
    assert_true(function != nullptr);
    assert_true(progs_depth >= 0 && progs_depth < STACK_DEPTH_MAX);
    assert_true(
        function->statement_first > 0 && function->statement_first < progs->statements_count
    );

    progs_stack[progs_depth].s = progs_statement_current;
    progs_stack[progs_depth].f = progs_function_current;
    progs_depth++;
    if (progs_depth >= STACK_DEPTH_MAX) {
        progs_error_run("stack overflow");
    }

    int32_t character;
    // save off any locals that the new function steps on
    character = function->locals;
    if (local_stack_used + character > LOCAL_STACK_SIZE) {
        progs_error_run("PR_ExecuteProgram: locals stack overflow\n");
    }

    // the locals are a run of progs globals, and the parameters follow the same table
    assert_true(character >= 0 && local_stack_used >= 0);
    assert_true(
        function->parameter_start >= 0 &&
        function->parameter_start + character <= progs->globals_count
    );
    assert_true(function->parameters_count >= 0 && function->parameters_count <= PARAMETERS_MAX);
    for (int32_t i = 0; i < loop_bound_check(character, LOCAL_STACK_SIZE); i++) {
        local_stack[local_stack_used + i] =
            (reinterpret_cast<int32_t *>(progs_globals))[function->parameter_start + i];
    }
    local_stack_used += character;

    int32_t origin;
    // copy parameters
    origin = function->parameter_start;
    for (int32_t i = 0; i < loop_bound_check(function->parameters_count, PARAMETERS_MAX); i++) {
        for (int32_t j = 0; j < loop_bound_check(function->parameter_size[i], PROGS_TYPE_WORDS_MAX);
             j++) {
            (reinterpret_cast<int32_t *>(progs_globals))[origin] =
                (reinterpret_cast<int32_t *>(progs_globals))[OFFSET_PARAMETER_0 + i * 3 + j];
            origin++;
        }
    }

    progs_function_current = function;
    assert_true(origin <= progs->globals_count);
    return function->statement_first - 1; // offset the s++
}

/*
====================
progs_function_leave
====================
*/
[[nodiscard]] static int32_t progs_function_leave(void) {
    assert_true(progs_depth <= STACK_DEPTH_MAX);
    assert_true(progs_function_current != nullptr || progs_depth <= 0);

    if (progs_depth <= 0) {
        server_error("prog stack underflow");
    }

    int32_t character;
    // restore locals from the stack
    character = progs_function_current->locals;
    local_stack_used -= character;
    if (local_stack_used < 0) {
        progs_error_run("PR_ExecuteProgram: locals stack underflow\n");
    }

    for (int32_t i = 0; i < loop_bound_check(character, LOCAL_STACK_SIZE); i++) {
        (reinterpret_cast<int32_t *>(progs_globals))[progs_function_current->parameter_start + i] =
            local_stack[local_stack_used + i];
    }

    // up stack
    progs_depth--;
    progs_function_current = progs_stack[progs_depth].f;
    assert_true(
        progs_stack[progs_depth].s >= 0 && progs_stack[progs_depth].s < progs->statements_count
    );
    return progs_stack[progs_depth].s;
}

[[nodiscard]] static bool progs_opcode_scalar_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    switch (text->opcode) {
        case OPCODE_DIVIDE_FLOAT:
            result->float_value = first->float_value / second->float_value;
            break;

        case OPCODE_BIT_AND:
            result->float_value = static_cast<float>(
                static_cast<int32_t>(first->float_value) & static_cast<int32_t>(second->float_value)
            );
            break;

        case OPCODE_BIT_OR:
            result->float_value = static_cast<float>(
                static_cast<int32_t>(first->float_value) | static_cast<int32_t>(second->float_value)
            );
            break;

        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool progs_opcode_arithmetic_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    switch (text->opcode) {
        case OPCODE_ADD_FLOAT:
            result->float_value = first->float_value + second->float_value;
            break;
        case OPCODE_ADD_VECTOR:
            result->vector[0] = first->vector[0] + second->vector[0];
            result->vector[1] = first->vector[1] + second->vector[1];
            result->vector[2] = first->vector[2] + second->vector[2];
            break;

        case OPCODE_SUBTRACT_FLOAT:
            result->float_value = first->float_value - second->float_value;
            break;
        case OPCODE_SUBTRACT_VECTOR:
            result->vector[0] = first->vector[0] - second->vector[0];
            result->vector[1] = first->vector[1] - second->vector[1];
            result->vector[2] = first->vector[2] - second->vector[2];
            break;

        case OPCODE_MULTIPLY_FLOAT:
            result->float_value = first->float_value * second->float_value;
            break;
        case OPCODE_MULTIPLY_VECTOR:
            result->float_value = first->vector[0] * second->vector[0] +
                                  first->vector[1] * second->vector[1] +
                                  first->vector[2] * second->vector[2];
            break;
        case OPCODE_MULTIPLY_FLOAT_VECTOR:
            result->vector[0] = first->float_value * second->vector[0];
            result->vector[1] = first->float_value * second->vector[1];
            result->vector[2] = first->float_value * second->vector[2];
            break;
        case OPCODE_MULTIPLY_VECTOR_FLOAT:
            result->vector[0] = second->float_value * first->vector[0];
            result->vector[1] = second->float_value * first->vector[1];
            result->vector[2] = second->float_value * first->vector[2];
            break;

        default:
            return false;
    }
    return true;
}

// A QuakeC comparison result: 1.0 for true, 0.0 for false.
[[nodiscard]] static float progs_float_from_bool(bool value) {
    return value ? 1.0F : 0.0F;
}

[[nodiscard]] static bool progs_opcode_comparison_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    switch (text->opcode) {
        case OPCODE_GREATER_EQUAL:
            result->float_value = progs_float_from_bool(first->float_value >= second->float_value);
            break;
        case OPCODE_LESS_EQUAL:
            result->float_value = progs_float_from_bool(first->float_value <= second->float_value);
            break;
        case OPCODE_GREATER:
            result->float_value = progs_float_from_bool(first->float_value > second->float_value);
            break;
        case OPCODE_LESS:
            result->float_value = progs_float_from_bool(first->float_value < second->float_value);
            break;
        case OPCODE_AND:
            result->float_value = progs_float_from_bool(
                static_cast<bool>(first->float_value) && static_cast<bool>(second->float_value)
            );
            break;
        case OPCODE_OR:
            result->float_value = progs_float_from_bool(
                static_cast<bool>(first->float_value) || static_cast<bool>(second->float_value)
            );
            break;

        case OPCODE_NOT_FLOAT:
            result->float_value = progs_float_from_bool(!static_cast<bool>(first->float_value));
            break;
        case OPCODE_NOT_VECTOR:
            result->float_value = progs_float_from_bool(
                !static_cast<bool>(first->vector[0]) && !static_cast<bool>(first->vector[1]) &&
                !static_cast<bool>(first->vector[2])
            );
            break;
        case OPCODE_NOT_STRING:
            result->float_value = progs_float_from_bool(
                first->string == 0 || *progs_string_get(first->string) == '\0'
            );
            break;
        case OPCODE_NOT_FUNCTION:
            result->float_value = progs_float_from_bool(first->function == 0);
            break;
        case OPCODE_NOT_ENTITY:
            result->float_value =
                progs_float_from_bool((progs_to_edict(first->edict) == server.edicts));
            break;

        default:
            return false;
    }
    return true;
}

// id's `!=` on strings yields the strcmp difference itself, not 0 or 1; QuakeC only tests it
// for zero, but the value is kept so that behavior does not change.
[[nodiscard]] static float progs_string_difference(const char *first, const char *second) {
    assert_true(first != nullptr && second != nullptr);
    // NOLINTBEGIN(bugprone-suspicious-string-compare)
    const int32_t difference = strcmp(first, second);
    // NOLINTEND(bugprone-suspicious-string-compare)
    return static_cast<float>(difference);
}

[[nodiscard]] static bool progs_opcode_equality_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    switch (text->opcode) {
        case OPCODE_EQUAL_FLOAT:
            result->float_value =
                progs_float_from_bool(float_is_exactly(first->float_value, second->float_value));
            break;
        case OPCODE_EQUAL_VECTOR:
            result->float_value = progs_float_from_bool(
                (float_is_exactly(first->vector[0], second->vector[0])) &&
                (float_is_exactly(first->vector[1], second->vector[1])) &&
                (float_is_exactly(first->vector[2], second->vector[2]))
            );
            break;
        case OPCODE_EQUAL_STRING:
            result->float_value = progs_float_from_bool(
                strcmp(progs_string_get(first->string), progs_string_get(second->string)) == 0
            );
            break;
        case OPCODE_EQUAL_ENTITY:
            result->float_value =
                progs_float_from_bool(first->integer_value == second->integer_value);
            break;
        case OPCODE_EQUAL_FUNCTION:
            result->float_value = progs_float_from_bool(first->function == second->function);
            break;

        case OPCODE_NOT_EQUAL_FLOAT:
            result->float_value =
                progs_float_from_bool(!float_is_exactly(first->float_value, second->float_value));
            break;
        case OPCODE_NOT_EQUAL_VECTOR:
            result->float_value = progs_float_from_bool(
                (!float_is_exactly(first->vector[0], second->vector[0])) ||
                (!float_is_exactly(first->vector[1], second->vector[1])) ||
                (!float_is_exactly(first->vector[2], second->vector[2]))
            );
            break;
        case OPCODE_NOT_EQUAL_STRING:
            result->float_value = progs_string_difference(
                progs_string_get(first->string), progs_string_get(second->string)
            );
            break;
        case OPCODE_NOT_EQUAL_ENTITY:
            result->float_value =
                progs_float_from_bool(first->integer_value != second->integer_value);
            break;
        case OPCODE_NOT_EQUAL_FUNCTION:
            result->float_value = progs_float_from_bool(first->function != second->function);
            break;

        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool progs_opcode_store_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    switch (text->opcode) {
            //==================
        case OPCODE_STORE_FLOAT:
        case OPCODE_STORE_ENTITY:
        case OPCODE_STORE_FIELD: // integers
        case OPCODE_STORE_STRING:
        case OPCODE_STORE_FUNCTION: // pointers
            second->integer_value = first->integer_value;
            break;
        case OPCODE_STORE_VECTOR:
            second->vector[0] = first->vector[0];
            second->vector[1] = first->vector[1];
            second->vector[2] = first->vector[2];
            break;

        case OPCODE_STORE_POINTER_FLOAT:
        case OPCODE_STORE_POINTER_ENTITY:
        case OPCODE_STORE_POINTER_FIELD: // integers
        case OPCODE_STORE_POINTER_STRING:
        case OPCODE_STORE_POINTER_FUNCTION: { // pointers
            assert_true(
                second->integer_value >= 0 && second->integer_value < EDICTS_MAX * progs_edict_size
            );
            progs_value_t *pointer = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<uint8_t *>(server.edicts) + second->integer_value
            );
            pointer->integer_value = first->integer_value;
            break;
        }
        case OPCODE_STORE_POINTER_VECTOR: {
            assert_true(
                second->integer_value >= 0 && second->integer_value < EDICTS_MAX * progs_edict_size
            );
            progs_value_t *pointer = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<uint8_t *>(server.edicts) + second->integer_value
            );
            pointer->vector[0] = first->vector[0];
            pointer->vector[1] = first->vector[1];
            pointer->vector[2] = first->vector[2];
            break;
        }

        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool progs_opcode_load_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    switch (text->opcode) {
        case OPCODE_ADDRESS: {
            assert_true(first->edict >= 0 && first->edict < EDICTS_MAX * progs_edict_size);
            assert_true(second->integer_value >= 0 && second->integer_value < progs->entity_fields);
            edict_t *edict = progs_to_edict(first->edict);
            if (edict == server.edicts && server.state == SERVER_STATE_ACTIVE) {
                progs_error_run("assignment to world entity");
            }
            result->integer_value =
                reinterpret_cast<uint8_t *>(
                    reinterpret_cast<int32_t *>(&edict->v) + second->integer_value
                ) -
                reinterpret_cast<uint8_t *>(server.edicts);
            break;
        }

        case OPCODE_LOAD_FLOAT:
        case OPCODE_LOAD_FIELD:
        case OPCODE_LOAD_ENTITY:
        case OPCODE_LOAD_STRING:
        case OPCODE_LOAD_FUNCTION: {
            assert_true(first->edict >= 0 && first->edict < EDICTS_MAX * progs_edict_size);
            assert_true(second->integer_value >= 0 && second->integer_value < progs->entity_fields);
            edict_t *edict = progs_to_edict(first->edict);
            first = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<int32_t *>(&edict->v) + second->integer_value
            );
            result->integer_value = first->integer_value;
            break;
        }

        case OPCODE_LOAD_VECTOR: {
            assert_true(first->edict >= 0 && first->edict < EDICTS_MAX * progs_edict_size);
            assert_true(second->integer_value >= 0 && second->integer_value < progs->entity_fields);
            edict_t *edict = progs_to_edict(first->edict);
            first = reinterpret_cast<progs_value_t *>(
                reinterpret_cast<int32_t *>(&edict->v) + second->integer_value
            );
            result->vector[0] = first->vector[0];
            result->vector[1] = first->vector[1];
            result->vector[2] = first->vector[2];
            break;
        }

        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool progs_opcode_data_execute(
    const statement_disk_t *text, progs_value_t *first, progs_value_t *second, progs_value_t *result
) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(second != nullptr && result != nullptr);
    return progs_opcode_arithmetic_execute(text, first, second, result) ||
           progs_opcode_scalar_execute(text, first, second, result) ||
           progs_opcode_comparison_execute(text, first, second, result) ||
           progs_opcode_equality_execute(text, first, second, result) ||
           progs_opcode_store_execute(text, first, second, result) ||
           progs_opcode_load_execute(text, first, second, result);
}

[[nodiscard]] static int32_t
progs_call_execute(const statement_disk_t *text, const progs_value_t *first, int32_t size) {
    assert_true(text != nullptr && first != nullptr);
    assert_true(size >= 0 && size < progs->statements_count);
    progs_argument_count = text->opcode - OPCODE_CALL_0;
    if (!first->function) {
        progs_error_run("NULL function");
    }

    assert_true(first->function > 0 && first->function < progs->functions_count);
    function_disk_t *function_new = &progs_functions[first->function];

    if (function_new->statement_first < 0) { // negative statements are built in functions
        int32_t builtin_number = -function_new->statement_first;
        if (builtin_number >= PROGS_BUILTINS_COUNT) {
            progs_error_run("Bad builtin call number");
        }
        progs_call_builtin(builtin_number);
        return size;
    }

    return progs_function_enter(function_new);
}

static void progs_state_execute(const progs_value_t *first, const progs_value_t *second) {
    assert_true(first != nullptr && second != nullptr);
    assert_true(
        progs_global_struct->self >= 0 && progs_global_struct->self < EDICTS_MAX * progs_edict_size
    );
    assert_true(second->function >= 0 && second->function < progs->functions_count);
    edict_t *edict = progs_to_edict(progs_global_struct->self);
    edict->v.nextthink = static_cast<float>(static_cast<double>(progs_global_struct->time) + 0.1);
    if (!float_is_exactly(first->float_value, edict->v.frame)) {
        edict->v.frame = first->float_value;
    }
    edict->v.think = second->function;
}

enum progs_step_t {
    PROGS_STEP_NEXT,       // the statement was executed, go on with the next one
    PROGS_STEP_DONE,       // the function that was entered has returned
    PROGS_STEP_NOT_CONTROL // not a control opcode: a data opcode
};

// The opcodes that move the statement counter or the call stack.
[[nodiscard]] static progs_step_t progs_opcode_control_execute(
    const statement_disk_t *text,
    const progs_value_t *first,
    const progs_value_t *second,
    int32_t *size,
    int32_t exit_depth
) {
    assert_true(text != nullptr && first != nullptr && second != nullptr);
    assert_true(size != nullptr && *size >= 0 && *size < progs->statements_count);
    switch (text->opcode) {
        case OPCODE_IF_NOT:
            if (!first->integer_value) {
                *size += text->b - 1; // offset the s++
            }
            return PROGS_STEP_NEXT;

        case OPCODE_IF:
            if (first->integer_value) {
                *size += text->b - 1; // offset the s++
            }
            return PROGS_STEP_NEXT;

        case OPCODE_GOTO:
            *size += text->a - 1; // offset the s++
            return PROGS_STEP_NEXT;

        case OPCODE_CALL_0:
        case OPCODE_CALL_1:
        case OPCODE_CALL_2:
        case OPCODE_CALL_3:
        case OPCODE_CALL_4:
        case OPCODE_CALL_5:
        case OPCODE_CALL_6:
        case OPCODE_CALL_7:
        case OPCODE_CALL_8:
            *size = progs_call_execute(text, first, *size);
            return PROGS_STEP_NEXT;

        case OPCODE_DONE:
        case OPCODE_RETURN:
            assert_true(text->a >= 0 && text->a + 2 < progs->globals_count);
            progs_globals[OFFSET_RETURN] = progs_globals[text->a];
            progs_globals[OFFSET_RETURN + 1] = progs_globals[text->a + 1];
            progs_globals[OFFSET_RETURN + 2] = progs_globals[text->a + 2];

            *size = progs_function_leave();
            if (progs_depth == exit_depth) {
                return PROGS_STEP_DONE; // all done
            }
            return PROGS_STEP_NEXT;

        case OPCODE_STATE:
            progs_state_execute(first, second);
            return PROGS_STEP_NEXT;

        default:
            return PROGS_STEP_NOT_CONTROL;
    }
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
// each level runs at most 100000 statements (runaway).
void progs_program_execute(function_index_t function_number) {
    assert_true(progs != nullptr && progs_functions != nullptr);
    assert_true(progs_depth >= 0 && progs_depth < STACK_DEPTH_MAX);
    if (!function_number || function_number >= progs->functions_count) {
        if (progs_global_struct->self) {
            edict_print(progs_to_edict(progs_global_struct->self));
        }
        server_error("PR_ExecuteProgram: NULL function");
    }

    function_disk_t *function = &progs_functions[function_number];

    int32_t runaway = PROGS_STATEMENTS_PER_CALL_MAX;
    progs_trace = false;

    // make a stack frame
    int32_t exit_depth = progs_depth;

    int32_t size = progs_function_enter(function);

    for (int32_t iteration = 0;
         loop_iteration_check(true, iteration, PROGS_STATEMENTS_PER_CALL_MAX);
         iteration++) {
        size++; // next statement

        // the statement counter comes from the progs jump offsets
        assert_true(size >= 0 && size < progs->statements_count);
        statement_disk_t *text = &progs_statements[size];
        progs_value_t *first = reinterpret_cast<progs_value_t *>(&progs_globals[text->a]);
        progs_value_t *second = reinterpret_cast<progs_value_t *>(&progs_globals[text->b]);
        progs_value_t *result = reinterpret_cast<progs_value_t *>(&progs_globals[text->c]);

        if (--runaway == 0) {
            progs_error_run("runaway loop error");
        }

        progs_function_current->profile++;
        progs_statement_current = size;

        if (progs_trace) {
            progs_statement_print(text);
        }

        progs_step_t step = progs_opcode_control_execute(text, first, second, &size, exit_depth);
        if (step == PROGS_STEP_DONE) {
            return;
        }
        if (step == PROGS_STEP_NOT_CONTROL &&
            !progs_opcode_data_execute(text, first, second, result)) {
            progs_error_run("Bad opcode %i", text->opcode);
        }
    }
}

/*----------------------*/

const char *progs_string_table[PROGS_STRING_MAX];
int32_t progs_string_count;

// The text a QuakeC string number names. A negative number indexes
// progs_string_table, where progs_string_set registered the engine strings
// outside the progs string table (temporary text, client and map names,
// info values); the registered pointer is the engine's own. A number that is
// not negative is an offset from progs_strings, which must land in the progs
// string table or in the memory block (the hunk copies edict_string_new
// makes). Either way the text must end in a NUL within its region.
const char *progs_string_get(int32_t number) {
    assert_true(number > -PROGS_STRING_MAX);
    assert_true(number >= 0 || -number <= progs_string_count);
    assert_true(progs_strings != nullptr);
    const char *text = nullptr;
    int32_t remaining = TEXT_LENGTH_MAX; // registered strings: capacity unknown
    if (number < 0) {
        text = progs_string_table[-number];
        assert_true(text != nullptr);
    } else {
        text = progs_strings + number;
        if (number < progs->strings_count) {
            remaining = progs->strings_count - number;
        } else {
            remaining = memory_block_remaining(text);
            assert_true(remaining > 0); // the number names no engine string
        }
    }
    assert_true(remaining <= FILE_LENGTH_MAX);
    bool terminated = false;
    for (int32_t i = 0; i < loop_bound_check(remaining, FILE_LENGTH_MAX); i++) {
        if (text[i] == '\0') {
            terminated = true;
            break;
        }
    }
    assert_true(terminated); // the text ends inside its region
    return text;
}

// True when the string can be named by its offset from progs_strings: it lies
// at or above the table (so the offset is not negative) in the progs string
// table or the memory block. The test is on the address range, not on the sign
// of a pointer difference: the difference wraps in 32 bits when the memory
// block and a static buffer are more than 2 GiB apart.
[[nodiscard]] static bool progs_string_offset_usable(const char *string) {
    assert_true(string != nullptr);
    assert_true(progs_strings != nullptr);
    if (string < progs_strings) {
        return false;
    }
    if (string < progs_strings + progs->strings_count) {
        return true;
    }
    return memory_block_remaining(string) > 0;
}

int32_t progs_string_set(const char *string) {
    assert_true(string != nullptr);
    assert_true(progs_string_count >= 0 && progs_string_count < PROGS_STRING_MAX);

    if (!progs_string_offset_usable(string)) {
        int32_t i;
        for (i = 0; i <= loop_bound_check(progs_string_count, PROGS_STRING_MAX); i++) {
            if (progs_string_table[i] == string) {
                break;
            }
        }
        if (i < progs_string_count) {
            return -i;
        }
        if (progs_string_count == PROGS_STRING_MAX - 1) {
            system_error("MAX_PRSTR");
        }
        progs_string_count++;
        progs_string_table[progs_string_count] = string;
        //console_debug_printf("SET:%d == %s\n", -progs_string_count, s);
        return -progs_string_count;
    }
    return (string - progs_strings);
}
