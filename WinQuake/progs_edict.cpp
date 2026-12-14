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
// progs_edict.cpp -- entity dictionary

#include "quake_definitions.h"

progs_header_disk_t *progs;
function_disk_t *progs_functions;
char *progs_strings;
char progs_string_temporary[128];
definition_disk_t *progs_field_definitions;
definition_disk_t *progs_global_definitions;
statement_disk_t *progs_statements;
global_variables_t *progs_global_variables;
float *progs_globals;     // same as progs_global_variables
int32_t progs_edict_size; // in bytes

uint16_t progs_crc;

int32_t type_size[8] = {
    1, sizeof(string_offset_t) / 4, 1, 3, 1, 1, sizeof(function_index_t) / 4, sizeof(void *) / 4
};

[[nodiscard]] static definition_disk_t *edict_field_at_offset(int32_t offset);
[[nodiscard]] static bool edict_key_value_parse(void *base, definition_disk_t *key, char *string);

static console_variable_t no_monsters = {"nomonsters", "0"};
static console_variable_t game_configuration = {"gamecfg", "0"};
static console_variable_t scratch_1 = {"scratch1", "0"};
static console_variable_t scratch_2 = {"scratch2", "0"};
static console_variable_t scratch_3 = {"scratch3", "0"};
static console_variable_t scratch_4 = {"scratch4", "0"};
static console_variable_t saved_game_configuration = {"savedgamecfg", "0", true};
static console_variable_t saved_1 = {"saved1", "0", true};
static console_variable_t saved_2 = {"saved2", "0", true};
static console_variable_t saved_3 = {"saved3", "0", true};
static console_variable_t saved_4 = {"saved4", "0", true};

constexpr int32_t FIELD_LENGTH_MAX = 64;
// A definition's offset is 16 bits wide, so a progs.dat has at most this many
// distinct global or field definitions that can be addressed.
constexpr int32_t PROGS_DEFINITIONS_MAX = 65536;
// Function records are as large as sizeof(function_disk_t) and lie in the file.
constexpr int32_t PROGS_FUNCTIONS_MAX = FILE_LENGTH_MAX / 40;
constexpr int32_t EDICT_FIELD_VALUE_CACHE_SIZE = 2;

typedef struct {
    definition_disk_t *cache_pointer;
    char field[FIELD_LENGTH_MAX];
} edict_field_value_cache_t;

static edict_field_value_cache_t edict_field_value_cache[EDICT_FIELD_VALUE_CACHE_SIZE] = {
    {NULL, ""}, {NULL, ""}
};

// The bytes from address to the end of the engine region it lies in, or 0.
// The regions are the ones the engine builds QuakeC strings from:
//  - the progs string table;
//  - the memory block, which holds the zone, the hunk copies edict_string_new
//    makes, and the client name arrays (server_static.clients is hunk-allocated);
//  - the temporary text of ftos and vtos;
//  - the map name, server.name;
//  - the world model's name, which lives in the static model table.
[[nodiscard]] static int32_t progs_string_region_remaining(const char *address) {
    assert_true(address != nullptr);
    assert_true(progs_strings != nullptr);
    constexpr int32_t REGIONS_COUNT = 4;
    const char *const regions_begin[REGIONS_COUNT] = {
        progs_strings,
        progs_string_temporary,
        server.name,
        server.world_model != nullptr ? server.world_model->name : nullptr,
    };
    const int32_t regions_size[REGIONS_COUNT] = {
        progs->strings_count,
        static_cast<int32_t>(sizeof(progs_string_temporary)),
        static_cast<int32_t>(sizeof(server.name)),
        static_cast<int32_t>(sizeof(server.world_model->name)),
    };
    for (int32_t region = 0; region < REGIONS_COUNT; region++) {
        const char *begin = regions_begin[region];
        if (begin != nullptr && address >= begin && address < begin + regions_size[region]) {
            return static_cast<int32_t>(begin + regions_size[region] - address);
        }
    }
    return memory_block_remaining(address);
}

[[nodiscard]] char *progs_string_get(string_offset_t offset) {
    assert_true(progs_strings != nullptr);
    assert_true(progs->strings_count > 0);
    // the address wraps the way the engine's own pointer subtraction does
    // The address is an integer by construction (a file offset or a code address).
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    char *address = reinterpret_cast<char *>(
        reinterpret_cast<uintptr_t>(progs_strings) +
        static_cast<uintptr_t>(static_cast<intptr_t>(offset))
    );
    const int32_t remaining = progs_string_region_remaining(address);
    assert_true(remaining > 0); // the offset names no engine string
    assert_true(remaining <= MEMORY_BLOCK_SIZE_MAX);
    bool terminated = false;
    for (int32_t i = 0; i < loop_bound_check(remaining, MEMORY_BLOCK_SIZE_MAX); i++) {
        if (address[i] == '\0') {
            terminated = true;
            break;
        }
    }
    assert_true(terminated); // the text ends inside its region
    return address;
}

/*
=================
edict_clear

Sets everything to NULL
=================
*/
static void edict_clear(edict_t *edict) {
    assert_true(progs != nullptr);
    assert_true(progs->entity_fields >= 0);
    assert_true(edict != nullptr);

    // the result is the destination pointer
    (void)memset(&edict->v, 0, static_cast<size_t>(progs->entity_fields * 4));
    edict->free = false;
}

/*
=================
edict_allocate

Either finds a free edict, or allocates a new one.
Try to avoid reusing an entity that was recently freed, because it
can cause the client to think the entity morphed into something else
instead of being removed and recreated, which can cause interpolated
angles and bad trails.
=================
*/
[[nodiscard]] edict_t *edict_allocate(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count <= EDICTS_MAX);
    int32_t i;
    edict_t *edict;

    for (i = server_static.clients_max + 1; i < server.edicts_count; i++) {
        edict = edict_from_number(i);
        // the first couple seconds of server time can involve a lot of
        // freeing and allocating, so relax the replacement policy
        if (edict->free &&
            (edict->free_time < 2 || server.time - static_cast<double>(edict->free_time) > 0.5)) {
            edict_clear(edict);
            return edict;
        }
    }

    if (i == EDICTS_MAX) {
        system_error("ED_Alloc: no free edicts");
    }

    server.edicts_count++;
    edict = edict_from_number(i);
    edict_clear(edict);

    return edict;
}

/*
=================
edict_free

Marks the edict as free
FIXME: walk all entities and NULL out references to this entity
=================
*/
void edict_free(edict_t *edict) {
    assert_true(server.edicts != nullptr);
    assert_true(edict != nullptr);

    server_edict_unlink(edict); // unlink from world bsp

    edict->free = true;
    edict->v.model = 0;
    edict->v.takedamage = 0;
    edict->v.modelindex = 0;
    edict->v.colormap = 0;
    edict->v.skin = 0;
    edict->v.frame = 0;
    vector_copy(vector_3_origin, edict->v.origin);
    vector_copy(vector_3_origin, edict->v.angles);
    edict->v.nextthink = -1;
    edict->v.solid = 0;

    edict->free_time = static_cast<float>(server.time);
}

//===========================================================================

/*
============
edict_global_at_offset
============
*/
[[nodiscard]] static definition_disk_t *edict_global_at_offset(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(progs_global_definitions != nullptr);
    assert_true(progs->global_definitions_count >= 0);
    definition_disk_t *definition;
    int32_t i;

    for (i = 0; i < progs->global_definitions_count; i++) {
        definition = &progs_global_definitions[i];
        if (definition->offset == offset) {
            return definition;
        }
    }
    return NULL;
}

/*
============
edict_field_at_offset
============
*/
[[nodiscard]] definition_disk_t *edict_field_at_offset(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(progs_field_definitions != nullptr);
    assert_true(progs->field_definitions_count >= 0);
    definition_disk_t *definition;
    int32_t i;

    for (i = 0; i < progs->field_definitions_count; i++) {
        definition = &progs_field_definitions[i];
        if (definition->offset == offset) {
            return definition;
        }
    }
    return NULL;
}

/*
============
edict_field_find
============
*/
[[nodiscard]] static definition_disk_t *edict_field_find(const char *name) {
    assert_true(progs_field_definitions != nullptr);
    assert_true(name != nullptr);
    assert_true(progs->field_definitions_count <= PROGS_DEFINITIONS_MAX);

    definition_disk_t *definition;
    int32_t i;

    for (i = 0; i < progs->field_definitions_count; i++) {
        definition = &progs_field_definitions[i];
        if (!strcmp(progs_string_get(definition->sound_name), name)) {
            return definition;
        }
    }
    return NULL;
}

/*
============
edict_global_find
============
*/
[[nodiscard]] static definition_disk_t *edict_global_find(char *name) {
    assert_true(progs_global_definitions != nullptr);
    assert_true(name != nullptr);
    assert_true(progs->global_definitions_count <= PROGS_DEFINITIONS_MAX);

    definition_disk_t *definition;
    int32_t i;

    for (i = 0; i < progs->global_definitions_count; i++) {
        definition = &progs_global_definitions[i];
        if (!strcmp(progs_string_get(definition->sound_name), name)) {
            return definition;
        }
    }
    return NULL;
}

/*
============
edict_function_find
============
*/
[[nodiscard]] static function_disk_t *edict_function_find(const char *name) {
    assert_true(progs_functions != nullptr);
    assert_true(name != nullptr);
    assert_true(progs->functions_count <= PROGS_FUNCTIONS_MAX);

    function_disk_t *function;
    int32_t i;

    for (i = 0; i < progs->functions_count; i++) {
        function = &progs_functions[i];
        if (!strcmp(progs_string_get(function->sound_name), name)) {
            return function;
        }
    }
    return NULL;
}

[[nodiscard]] progs_value_t *edict_field_value_get(edict_t *edict, const char *field) {
    assert_true(progs_strings != nullptr);
    assert_true(edict != nullptr);
    assert_true(field != nullptr);

    definition_disk_t *definition = NULL;
    int32_t i;
    static int32_t reported = 0;

    for (i = 0; i < EDICT_FIELD_VALUE_CACHE_SIZE; i++) {
        if (!strcmp(field, edict_field_value_cache[i].field)) {
            definition = edict_field_value_cache[i].cache_pointer;
            break;
        }
    }

    if (i == EDICT_FIELD_VALUE_CACHE_SIZE) {
        definition = edict_field_find(field);

        if (strlen(field) < FIELD_LENGTH_MAX) {
            edict_field_value_cache[reported].cache_pointer = definition;
            assert_true(reported >= 0);
            assert_true(reported < array_count(edict_field_value_cache));
            string_copy(edict_field_value_cache[reported].field, field);
            reported ^= 1;
        }
    }

    if (!definition) {
        return NULL;
    }

    return reinterpret_cast<progs_value_t *>(
        reinterpret_cast<char *>(&edict->v) + definition->offset * 4
    );
}

// Formats the reference-like value types (string, entity, function, field)
// into line.  Returns false for any other type.
[[nodiscard]] static bool
progs_value_reference_format(char *line, size_t line_size, int32_t type, progs_value_t *value) {
    assert_true(line != nullptr);
    assert_true(value != nullptr);

    switch (type) {
        case PROGS_VALUE_TYPE_STRING:
            // text longer than the buffer is cut
            (void)snprintf(line, line_size, "%s", progs_string_get(value->string));
            return true;
        case PROGS_VALUE_TYPE_ENTITY:
            // text longer than the buffer is cut
            (void)snprintf(
                line, line_size, "entity %i", edict_to_number(progs_to_edict(value->edict))
            );
            return true;
        case PROGS_VALUE_TYPE_FUNCTION: {
            assert_true(value->function >= 0 && value->function < progs->functions_count);
            function_disk_t *function = progs_functions + value->function;
            // text longer than the buffer is cut
            (void)snprintf(line, line_size, "%s()", progs_string_get(function->sound_name));
            return true;
        }
        case PROGS_VALUE_TYPE_FIELD: {
            definition_disk_t *definition = edict_field_at_offset(value->integer_value);
            assert_true(definition != nullptr);
            // text longer than the buffer is cut
            (void)snprintf(line, line_size, ".%s", progs_string_get(definition->sound_name));
            return true;
        }
        default:
            return false;
    }
}

/*
============
progs_value_string

Returns a string describing *data in a type specific manner
=============
*/
[[nodiscard]] static char *progs_value_string(int32_t type, progs_value_t *value) {
    assert_true(type >= 0);
    assert_true(progs_strings != nullptr);
    assert_true(value != nullptr);

    static char line[256];

    type &= ~DEFINITION_SAVE_GLOBAL;

    if (progs_value_reference_format(line, sizeof(line), type, value)) {
        return line;
    }

    switch (type) {
        case PROGS_VALUE_TYPE_VOID:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "void");
            break;
        case PROGS_VALUE_TYPE_FLOAT:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "%5.1f", static_cast<double>(value->float_value));
            break;
        case PROGS_VALUE_TYPE_VECTOR:
            // text longer than the buffer is cut
            (void)snprintf(
                line,
                sizeof(line),
                "'%5.1f %5.1f %5.1f'",
                static_cast<double>(value->vector[0]),
                static_cast<double>(value->vector[1]),
                static_cast<double>(value->vector[2])
            );
            break;
        case PROGS_VALUE_TYPE_POINTER:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "pointer");
            break;
        default:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "bad type %i", type);
            break;
    }

    return line;
}

/*
============
progs_ugly_value_string

Returns a string describing *data in a type specific manner
Easier to parse than progs_value_string
=============
*/
[[nodiscard]] static char *progs_ugly_value_string(int32_t type, progs_value_t *value) {
    assert_true(type >= 0);
    assert_true(progs_strings != nullptr);
    assert_true(value != nullptr);

    static char line[256];
    definition_disk_t *definition;
    function_disk_t *function;

    type &= ~DEFINITION_SAVE_GLOBAL;

    switch (type) {
        case PROGS_VALUE_TYPE_STRING:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "%s", progs_string_get(value->string));
            break;
        case PROGS_VALUE_TYPE_ENTITY:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "%i", edict_to_number(progs_to_edict(value->edict)));
            break;
        case PROGS_VALUE_TYPE_FUNCTION:
            assert_true(value->function >= 0 && value->function < progs->functions_count);
            function = progs_functions + value->function;
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "%s", progs_string_get(function->sound_name));
            break;
        case PROGS_VALUE_TYPE_FIELD:
            definition = edict_field_at_offset(value->integer_value);
            assert_true(definition != nullptr);
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "%s", progs_string_get(definition->sound_name));
            break;
        case PROGS_VALUE_TYPE_VOID:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "void");
            break;
        case PROGS_VALUE_TYPE_FLOAT:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "%f", static_cast<double>(value->float_value));
            break;
        case PROGS_VALUE_TYPE_VECTOR:
            // text longer than the buffer is cut
            (void)snprintf(
                line,
                sizeof(line),
                "%f %f %f",
                static_cast<double>(value->vector[0]),
                static_cast<double>(value->vector[1]),
                static_cast<double>(value->vector[2])
            );
            break;
        default:
            // text longer than the buffer is cut
            (void)snprintf(line, sizeof(line), "bad type %i", type);
            break;
    }

    return line;
}

/*
============
progs_global_describe

Returns a string with a description and the contents of a global,
padded to 20 field width
============
*/
[[nodiscard]] char *progs_global_describe(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);
    char *string;
    int32_t i;
    definition_disk_t *definition;
    progs_value_t *value;
    static char line[128];

    value = reinterpret_cast<progs_value_t *>(&progs_globals[offset]);
    definition = edict_global_at_offset(offset);
    if (!definition) {
        // text longer than the buffer is cut
        (void)snprintf(line, sizeof(line), "%i(?\?\?)", offset);
    } else {
        string = progs_value_string(definition->type, value);
        // text longer than the buffer is cut
        (void)snprintf(
            line, sizeof(line), "%i(%s)%s", offset, progs_string_get(definition->sound_name), string
        );
    }

    i = static_cast<int32_t>(strlen(line));
    for (; i < 20; i++) {
        string_concatenate(line, " ");
    }
    string_concatenate(line, " ");

    return line;
}

[[nodiscard]] char *progs_global_describe_no_contents(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(offset < progs->globals_count);
    int32_t i;
    definition_disk_t *definition;
    static char line[128];

    definition = edict_global_at_offset(offset);
    if (!definition) {
        // text longer than the buffer is cut
        (void)snprintf(line, sizeof(line), "%i(?\?\?)", offset);
    } else {
        // text longer than the buffer is cut
        (void)snprintf(
            line, sizeof(line), "%i(%s)", offset, progs_string_get(definition->sound_name)
        );
    }

    i = static_cast<int32_t>(strlen(line));
    for (; i < 20; i++) {
        string_concatenate(line, " ");
    }
    string_concatenate(line, " ");

    return line;
}

/*
=============
edict_print

For debugging
=============
*/
void edict_print(edict_t *edict) {
    assert_true(progs->field_definitions_count >= 0);
    assert_true(edict != nullptr);

    int32_t length;
    definition_disk_t *definition;
    int32_t *value;
    int32_t i;
    int32_t j;
    char *name;
    int32_t type;

    if (edict->free) {
        console_printf("FREE\n");
        return;
    }

    console_printf("\nEDICT %i:\n", edict_to_number(edict));
    for (i = 1; i < progs->field_definitions_count; i++) {
        definition = &progs_field_definitions[i];
        assert_true(definition->sound_name > 0 && definition->sound_name < progs->strings_count);
        name = progs_string_get(definition->sound_name);
        if (name[strlen(name) - 2] == '_') {
            continue; // skip _x, _y, _z vars
        }

        value = reinterpret_cast<int32_t *>(
            reinterpret_cast<char *>(&edict->v) + definition->offset * 4
        );

        // if the value is still all 0, skip the field
        type = definition->type & ~DEFINITION_SAVE_GLOBAL;
        // the type and offset come from progs.dat: reject a bad table instead of reading past type_size
        assert_true(type >= 0 && type < array_count(type_size));
        assert_true(definition->offset + type_size[type] <= progs->entity_fields);

        for (j = 0; j < type_size[type]; j++) {
            if (value[j]) {
                break;
            }
        }
        if (j == type_size[type]) {
            continue;
        }

        console_printf("%s", name);
        length = static_cast<int32_t>(strlen(name));
        for (; length < 15; length++) {
            console_printf(" ");
        }

        console_printf(
            "%s\n", progs_value_string(definition->type, reinterpret_cast<progs_value_t *>(value))
        );
    }
}

/*
=============
edict_write

For savegames
=============
*/
void edict_write(FILE *file, edict_t *edict) {
    assert_true(progs->field_definitions_count >= 0);
    assert_true(file != nullptr);
    assert_true(edict != nullptr);

    definition_disk_t *definition;
    int32_t *value;
    int32_t i;
    int32_t j;
    char *name;
    int32_t type;

    // a write error is sticky in the FILE and shows when the caller closes it
    (void)fprintf(file, "{\n");

    if (edict->free) {
        // a write error is sticky in the FILE and shows when the caller closes it
        (void)fprintf(file, "}\n");
        return;
    }

    for (i = 1; i < progs->field_definitions_count; i++) {
        definition = &progs_field_definitions[i];
        assert_true(definition->sound_name > 0 && definition->sound_name < progs->strings_count);
        name = progs_string_get(definition->sound_name);
        if (name[strlen(name) - 2] == '_') {
            continue; // skip _x, _y, _z vars
        }

        value = reinterpret_cast<int32_t *>(
            reinterpret_cast<char *>(&edict->v) + definition->offset * 4
        );

        // if the value is still all 0, skip the field
        type = definition->type & ~DEFINITION_SAVE_GLOBAL;
        // the type and offset come from progs.dat: reject a bad table instead of reading past type_size
        assert_true(type >= 0);
        assert_true(type < array_count(type_size));
        assert_true(definition->offset + type_size[type] <= progs->entity_fields);
        for (j = 0; j < type_size[type]; j++) {
            if (value[j]) {
                break;
            }
        }
        if (j == type_size[type]) {
            continue;
        }

        // a write error is sticky in the FILE and shows when the caller closes it
        (void)fprintf(file, "\"%s\" ", name);
        (void)fprintf(
            file,
            "\"%s\"\n",
            progs_ugly_value_string(definition->type, reinterpret_cast<progs_value_t *>(value))
        );
    }

    // a write error is sticky in the FILE and shows when the caller closes it
    (void)fprintf(file, "}\n");
}

void edict_number_print(int32_t entity) {
    assert_true(entity >= 0);
    assert_true(entity < server.edicts_count);
    edict_print(edict_from_number(entity));
}

/*
=============
edict_print_all

For debugging, prints all the entities in the current server
=============
*/
void edict_print_all(void) {
    assert_true(server.edicts_count >= 0);
    assert_true(server.edicts_count <= EDICTS_MAX);
    int32_t i;

    console_printf("%i entities\n", server.edicts_count);
    for (i = 0; i < server.edicts_count; i++) {
        edict_number_print(i);
    }
}

/*
=============
edict_print_command

For debugging, prints a single edicy
=============
*/
void edict_print_command(void) {
    assert_true(server.edicts != nullptr);
    assert_true(command_argument_count_get() >= 1);
    int32_t i;

    i = string_to_integer(command_argument_get(1));
    if (i >= server.edicts_count) {
        console_printf("Bad edict number\n");
        return;
    }
    edict_number_print(i);
}

/*
=============
edict_count

For debugging
=============
*/
void edict_count(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count <= EDICTS_MAX);
    int32_t i;
    edict_t *edict;
    int32_t active;
    int32_t models;
    int32_t solid;
    int32_t step;

    active = models = solid = step = 0;
    for (i = 0; i < server.edicts_count; i++) {
        edict = edict_from_number(i);
        if (edict->free) {
            continue;
        }
        active++;
        if (static_cast<bool>(edict->v.solid)) {
            solid++;
        }
        if (edict->v.model) {
            models++;
        }
        if (float_is_exactly(edict->v.movetype, MOVE_TYPE_STEP)) {
            step++;
        }
    }

    console_printf("num_edicts:%3i\n", server.edicts_count);
    console_printf("active    :%3i\n", active);
    console_printf("view      :%3i\n", models);
    console_printf("touch     :%3i\n", solid);
    console_printf("step      :%3i\n", step);
}

/*
==============================================================================

					ARCHIVING GLOBALS

FIXME: need to tag constants, doesn't really work
==============================================================================
*/

/*
=============
edict_globals_write
=============
*/
void edict_globals_write(FILE *file) {
    assert_true(progs_globals != nullptr);
    assert_true(progs->global_definitions_count >= 0);
    assert_true(file != nullptr);

    definition_disk_t *definition;
    int32_t i;
    char *name;
    int32_t type;

    // a write error is sticky in the FILE and shows when the caller closes it
    (void)fprintf(file, "{\n");
    for (i = 0; i < progs->global_definitions_count; i++) {
        definition = &progs_global_definitions[i];
        type = definition->type;
        if (!(definition->type & DEFINITION_SAVE_GLOBAL)) {
            continue;
        }
        type &= ~DEFINITION_SAVE_GLOBAL;

        if (type != PROGS_VALUE_TYPE_STRING && type != PROGS_VALUE_TYPE_FLOAT &&
            type != PROGS_VALUE_TYPE_ENTITY) {
            continue;
        }

        name = progs_string_get(definition->sound_name);
        // a write error is sticky in the FILE and shows when the caller closes it
        (void)fprintf(file, "\"%s\" ", name);
        // a write error is sticky in the FILE and shows when the caller closes it
        (void)fprintf(
            file,
            "\"%s\"\n",
            progs_ugly_value_string(
                type, reinterpret_cast<progs_value_t *>(&progs_globals[definition->offset])
            )
        );
    }
    // a write error is sticky in the FILE and shows when the caller closes it
    (void)fprintf(file, "}\n");
}

/*
=============
edict_globals_parse
=============
*/
void edict_globals_parse(const char *data) {
    assert_true(data != nullptr);
    assert_true(progs_globals != nullptr);
    char key_name[64];
    definition_disk_t *key;

    // every pair takes at least two characters out of the text
    for (int32_t pair = 0; loop_iteration_check(true, pair, TEXT_LENGTH_MAX); pair++) {
        // parse key
        data = token_parse(data);
        if (token_buffer[0] == '}') {
            break;
        }
        if (!data) {
            system_error("ED_ParseEntity: EOF without closing brace");
        }

        string_copy(key_name, token_buffer);

        // parse value
        data = token_parse(data);
        if (!data) {
            system_error("ED_ParseEntity: EOF without closing brace");
        }

        if (token_buffer[0] == '}') {
            system_error("ED_ParseEntity: closing brace without data");
        }

        key = edict_global_find(key_name);
        if (!key) {
            console_printf("'%s' is not a global\n", key_name);
            continue;
        }

        if (!edict_key_value_parse(progs_globals, key, token_buffer)) {
            host_error_raise("ED_ParseGlobals: parse error");
            return;
        }
    }
}

//============================================================================

/*
=============
edict_string_new
=============
*/
[[nodiscard]] char *edict_string_new(char *string) {
    assert_true(progs_strings != nullptr);
    assert_true(string != nullptr);

    char *new_item;
    char *new_p;
    int32_t i;
    int32_t length;

    length = static_cast<int32_t>(strlen(string) + 1);
    new_item = static_cast<char *>(hunk_allocate(length));
    new_p = new_item;

    // i moves on by one or two a pass, so no more than length passes
    i = 0;
    assert_true(length <= TEXT_LENGTH_MAX);
    for (int32_t pass = 0; pass < length && pass < TEXT_LENGTH_MAX && i < length; pass++, i++) {
        if (string[i] == '\\' && i < length - 1) {
            i++;
            if (string[i] == 'n') {
                *new_p++ = '\n';
            } else {
                *new_p++ = '\\';
            }
        } else {
            *new_p++ = string[i];
        }
    }

    return new_item;
}

// Parses "x y z" into the three floats at destination.
static void edict_vector_parse(float *destination, const char *text) {
    assert_true(destination != nullptr);
    assert_true(text != nullptr);

    char string[128];
    string_copy(string, text);
    char *value = string;
    char *word = string;
    for (int32_t i = 0; i < 3; i++) {
        for (int32_t scanned = 0;
             loop_iteration_check((*value != 0) && *value != ' ', scanned, sizeof(string));
             scanned++, value++) {
        }
        *value = 0;
        destination[i] = static_cast<float>(string_decimal_to_float(word));
        word = value = value + 1;
    }
}

/*
=============
edict_key_value_parse

Can parse either fields or globals
returns false if error
=============
*/
[[nodiscard]] bool edict_key_value_parse(void *base, definition_disk_t *key, char *string_2) {
    assert_true(base != nullptr);
    assert_true(
        key->offset < (base == progs_globals ? progs->globals_count : progs->entity_fields)
    );
    assert_true(key != nullptr);
    assert_true(string_2 != nullptr);

    definition_disk_t *definition;
    function_disk_t *function;

    void *destination = static_cast<int32_t *>(base) + key->offset;

    switch (key->type & ~DEFINITION_SAVE_GLOBAL) {
        case PROGS_VALUE_TYPE_STRING:
            *static_cast<string_offset_t *>(destination) =
                edict_string_new(string_2) - progs_strings;
            break;

        case PROGS_VALUE_TYPE_FLOAT:
            *static_cast<float *>(destination) =
                static_cast<float>(string_decimal_to_float(string_2));
            break;

        case PROGS_VALUE_TYPE_VECTOR:
            edict_vector_parse(static_cast<float *>(destination), string_2);
            break;

        case PROGS_VALUE_TYPE_ENTITY:
            *static_cast<int32_t *>(destination) =
                edict_to_progs(edict_from_number(string_decimal_to_integer(string_2)));
            break;

        case PROGS_VALUE_TYPE_FIELD:
            definition = edict_field_find(string_2);
            if (!definition) {
                console_printf("Can't find field %s\n", string_2);
                return false;
            }
            *static_cast<int32_t *>(destination) = progs_global_integer(definition->offset);
            break;

        case PROGS_VALUE_TYPE_FUNCTION:
            function = edict_function_find(string_2);
            if (!function) {
                console_printf("Can't find function %s\n", string_2);
                return false;
            }
            *static_cast<function_index_t *>(destination) = function - progs_functions;
            break;

        default:
            break;
    }
    return true;
}

// Copies the key just read into key_name, applying QuakeEd's hacks to
// token_buffer.  Returns true if it was a single scalar "angle".
[[nodiscard]] static bool edict_key_name_read(char *key_name) {
    assert_true(key_name != nullptr);
    assert_true(strlen(token_buffer) < sizeof(token_buffer));

    // anglehack is to allow QuakeEd to write single scalar angles
    // and allow them to be turned into vectors. (FIXME...)
    bool angle_hack = false;
    if (!strcmp(token_buffer, "angle")) {
        string_copy(token_buffer, "angles");
        angle_hack = true;
    }

    // FIXME: change light to _light to get rid of this hack
    if (!strcmp(token_buffer, "light")) {
        string_copy(token_buffer, "light_lev"); // hack for single light def
    }

    string_copy(key_name, token_buffer);

    // another hack to fix heynames with trailing spaces
    int32_t count = static_cast<int32_t>(strlen(key_name));
    for (; count > 0 && key_name[count - 1] == ' '; count--) {
        key_name[count - 1] = 0;
    }
    return angle_hack;
}

// Stores the value in token_buffer into the field named key_name.  Returns
// false if the value did not parse (a host error is then pending).
[[nodiscard]] static bool edict_pair_apply(edict_t *edict, const char *key_name, bool angle_hack) {
    assert_true(edict != nullptr);
    assert_true(key_name != nullptr);

    definition_disk_t *key = edict_field_find(key_name);
    if (!key) {
        console_printf("'%s' is not a field\n", key_name);
        return true;
    }

    if (angle_hack) {
        char temporary[32];
        string_copy(temporary, token_buffer);
        // text longer than the buffer is cut
        (void)snprintf(token_buffer, sizeof(token_buffer), "0 %s 0", temporary);
    }

    if (!edict_key_value_parse(&edict->v, key, token_buffer)) {
        host_error_raise("ED_ParseEdict: parse error");
        return false;
    }
    return true;
}

/*
====================
edict_parse

Parses an edict out of the given string, returning the new position
ed should be a properly initialized empty edict.
Used for initial level load and for savegames.
====================
*/
[[nodiscard]] const char *edict_parse(const char *data, edict_t *edict) {
    assert_true(data != nullptr);
    assert_true(progs_field_definitions != nullptr);
    assert_true(edict != nullptr);

    bool initialize = false;

    // clear it
    if (edict != server.edicts) { // hack
        // the result is the destination pointer
        (void)memset(&edict->v, 0, static_cast<size_t>(progs->entity_fields * 4));
    }

    // go through all the dictionary pairs; every pair takes at least two
    // characters out of the text
    for (int32_t pair = 0; loop_iteration_check(true, pair, TEXT_LENGTH_MAX); pair++) {
        // parse key
        data = token_parse(data);
        if (token_buffer[0] == '}') {
            break;
        }
        if (!data) {
            system_error("ED_ParseEntity: EOF without closing brace");
        }

        char key_name[256];
        bool angle_hack = edict_key_name_read(key_name);

        // parse value
        data = token_parse(data);
        if (!data) {
            system_error("ED_ParseEntity: EOF without closing brace");
        }

        if (token_buffer[0] == '}') {
            system_error("ED_ParseEntity: closing brace without data");
        }

        initialize = true;

        // keynames with a leading underscore are used for utility comments,
        // and are immediately discarded by quake
        if (key_name[0] == '_') {
            continue;
        }

        if (!edict_pair_apply(edict, key_name, angle_hack)) {
            return data;
        }
    }

    if (!initialize) {
        edict->free = true;
    }

    return data;
}

// True if the entity's spawn flags remove it at this skill / deathmatch.
[[nodiscard]] static bool edict_inhibited(const edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(current_skill >= 0);

    int32_t flags = static_cast<int32_t>(edict->v.spawnflags);
    if (static_cast<bool>(deathmatch.value)) {
        return (flags & SPAWN_FLAG_NOT_DEATHMATCH) != 0;
    }
    return (current_skill == 0 && ((flags & SPAWN_FLAG_NOT_EASY) != 0)) ||
           (current_skill == 1 && ((flags & SPAWN_FLAG_NOT_MEDIUM) != 0)) ||
           (current_skill >= 2 && ((flags & SPAWN_FLAG_NOT_HARD) != 0));
}

// Calls the entity's spawn function, or frees an entity that has no class
// or no spawn function.
static void edict_spawn(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_functions != nullptr);

    //
    // immediately call spawn function
    //
    if (!edict->v.classname) {
        console_printf("No classname for:\n");
        edict_print(edict);
        edict_free(edict);
        return;
    }

    // look for the spawn function
    function_disk_t *function = edict_function_find(progs_string_get(edict->v.classname));

    if (!function) {
        console_printf("No spawn function for:\n");
        edict_print(edict);
        edict_free(edict);
        return;
    }

    progs_global_variables->self = edict_to_progs(edict);
    progs_program_execute(function - progs_functions);
}

/*
================
edict_file_load

The entities are directly placed in the array, rather than allocated with
edict_allocate, because otherwise an error loading the map would have entity
number references out of order.

Creates a server's entity / program execution context by
parsing textual entity definitions out of an ent file.

Used for both fresh maps and savegame loads.  A fresh map would also need
to call edict_file_load () to let the objects initialize themselves.
================
*/
void edict_file_load(const char *data) {
    assert_true(data != nullptr);
    assert_true(progs_strings != nullptr);
    edict_t *edict = nullptr;
    int32_t inhibit = 0;
    progs_global_variables->time = static_cast<float>(server.time);

    // parse ents; every entity takes at least its braces out of the text
    for (int32_t entities = 0; loop_iteration_check(true, entities, TEXT_LENGTH_MAX); entities++) {
        // parse the opening brace
        data = token_parse(data);
        if (!data) {
            break;
        }
        if (token_buffer[0] != '{') {
            system_error("ED_LoadFromFile: found %s when expecting {", token_buffer);
        }

        if (!edict) {
            edict = edict_from_number(0);
        } else {
            edict = edict_allocate();
        }
        data = edict_parse(data, edict);
        if (host_error_state.pending) {
            return;
        }

        // remove things from different skill levels or deathmatch
        if (edict_inhibited(edict)) {
            edict_free(edict);
            inhibit++;
            continue;
        }

        //
        // immediately call spawn function
        //
        edict_spawn(edict);
        if (host_error_state.pending) {
            return;
        }
    }

    console_debug_printf("%i entities inhibited\n", inhibit);
}

// Rejects a progs.dat whose table lies partly outside the file: every offset,
// count and entity size in the header comes from the file.
static void progs_section_check(int32_t offset, int32_t count, int32_t record_size) {
    assert_true(record_size > 0);
    assert_true(offset >= 0 && offset <= file_size);
    assert_true(count >= 0);
    assert_true(count <= (file_size - offset) / record_size);
}

// Rejects a progs.dat with the wrong version, CRC or table bounds.
static void progs_header_validate(void) {
    assert_true(progs != nullptr);
    assert_true(file_size > 0);

    if (progs->version != PROGS_VERSION) {
        system_error(
            "progs.dat has wrong version number (%i should be %i)", progs->version, PROGS_VERSION
        );
    }
    if (progs->crc != PROGS_HEADER_CRC) {
        system_error(
            "progs.dat system vars have been modified, progs_definitions.h is out of date"
        );
    }

    progs_section_check(
        progs->offset_statements, progs->statements_count, sizeof(statement_disk_t)
    );
    progs_section_check(
        progs->offset_global_definitions, progs->global_definitions_count, sizeof(definition_disk_t)
    );
    progs_section_check(
        progs->offset_field_definitions, progs->field_definitions_count, sizeof(definition_disk_t)
    );
    progs_section_check(progs->offset_functions, progs->functions_count, sizeof(function_disk_t));
    progs_section_check(progs->offset_strings, progs->strings_count, 1);
    progs_section_check(progs->offset_globals, progs->globals_count, 4);
    assert_true(progs->entity_fields >= 0);
    assert_true(progs->entity_fields <= MEMORY_BLOCK_SIZE_MAX / 4 / EDICTS_MAX);
    assert_true(progs->field_definitions_count <= 65536);
}

// Points the table pointers at the sections of the loaded progs.dat.
static void progs_tables_locate(void) {
    assert_true(progs != nullptr);
    assert_true(progs->entity_fields >= 0);

    progs_functions = reinterpret_cast<function_disk_t *>(
        reinterpret_cast<uint8_t *>(progs) + progs->offset_functions
    );
    progs_strings = reinterpret_cast<char *>(progs) + progs->offset_strings;
    progs_global_definitions = reinterpret_cast<definition_disk_t *>(
        reinterpret_cast<uint8_t *>(progs) + progs->offset_global_definitions
    );
    progs_field_definitions = reinterpret_cast<definition_disk_t *>(
        reinterpret_cast<uint8_t *>(progs) + progs->offset_field_definitions
    );
    progs_statements = reinterpret_cast<statement_disk_t *>(
        reinterpret_cast<uint8_t *>(progs) + progs->offset_statements
    );

    progs_global_variables = reinterpret_cast<global_variables_t *>(
        reinterpret_cast<uint8_t *>(progs) + progs->offset_globals
    );
    progs_globals = reinterpret_cast<float *>(progs_global_variables);

    progs_edict_size = static_cast<int32_t>(
        static_cast<uint32_t>(progs->entity_fields * 4) + sizeof(edict_t) -
        sizeof(entity_variables_t)
    );
}

// Byte swaps every lump of the loaded progs.dat to host order.
static void progs_tables_byte_swap(void) {
    assert_true(progs != nullptr);
    assert_true(progs_statements != nullptr);

    for (int32_t i = 0; i < progs->statements_count; i++) {
        progs_statements[i].opcode = static_cast<uint16_t>(
            endian_little_short(static_cast<int16_t>(progs_statements[i].opcode))
        );
        progs_statements[i].a = endian_little_short(progs_statements[i].a);
        progs_statements[i].b = endian_little_short(progs_statements[i].b);
        progs_statements[i].c = endian_little_short(progs_statements[i].c);
    }

    for (int32_t i = 0; i < progs->functions_count; i++) {
        progs_functions[i].statement_first = endian_little_long(progs_functions[i].statement_first);
        progs_functions[i].parameter_start = endian_little_long(progs_functions[i].parameter_start);
        progs_functions[i].sound_name = endian_little_long(progs_functions[i].sound_name);
        progs_functions[i].sound_file = endian_little_long(progs_functions[i].sound_file);
        progs_functions[i].parameters_count =
            endian_little_long(progs_functions[i].parameters_count);
        progs_functions[i].locals = endian_little_long(progs_functions[i].locals);
    }

    for (int32_t i = 0; i < progs->global_definitions_count; i++) {
        progs_global_definitions[i].type = static_cast<uint16_t>(
            endian_little_short(static_cast<int16_t>(progs_global_definitions[i].type))
        );
        progs_global_definitions[i].offset = static_cast<uint16_t>(
            endian_little_short(static_cast<int16_t>(progs_global_definitions[i].offset))
        );
        progs_global_definitions[i].sound_name =
            endian_little_long(progs_global_definitions[i].sound_name);
    }

    for (int32_t i = 0; i < progs->field_definitions_count; i++) {
        progs_field_definitions[i].type = static_cast<uint16_t>(
            endian_little_short(static_cast<int16_t>(progs_field_definitions[i].type))
        );
        if (progs_field_definitions[i].type & DEFINITION_SAVE_GLOBAL) {
            system_error("PR_LoadProgs: pr_fielddefs[i].type & DEF_SAVEGLOBAL");
        }
        progs_field_definitions[i].offset = static_cast<uint16_t>(
            endian_little_short(static_cast<int16_t>(progs_field_definitions[i].offset))
        );
        progs_field_definitions[i].sound_name =
            endian_little_long(progs_field_definitions[i].sound_name);
    }

    for (int32_t i = 0; i < progs->globals_count; i++) {
        (reinterpret_cast<int32_t *>(progs_globals))[i] =
            endian_little_long((reinterpret_cast<int32_t *>(progs_globals))[i]);
    }
}

/*
===============
progs_load
===============
*/
void progs_load(void) {
    // flush the non-C variable lookup cache
    for (int32_t i = 0; i < EDICT_FIELD_VALUE_CACHE_SIZE; i++) {
        edict_field_value_cache[i].field[0] = 0;
    }

    crc_initialize(&progs_crc);

    progs = reinterpret_cast<progs_header_disk_t *>(file_hunk_load("progs.dat"));
    if (!progs) {
        system_error("PR_LoadProgs: couldn't load progs.dat");
    }
    console_debug_printf("Programs occupy %iK.\n", file_size / 1024);

    assert_true(file_size <= FILE_LENGTH_MAX);
    for (int32_t i = 0; i < file_size; i++) {
        crc_byte_process(&progs_crc, (reinterpret_cast<uint8_t *>(progs))[i]);
    }

    // byte swap the header
    for (uint32_t i = 0; i < sizeof(*progs) / 4; i++) {
        (reinterpret_cast<int32_t *>(progs))[i] =
            endian_little_long((reinterpret_cast<int32_t *>(progs))[i]);
    }

    progs_header_validate();
    progs_tables_locate();
    progs_tables_byte_swap();
    assert_true(progs != nullptr);
    assert_true(file_size >= static_cast<int32_t>(sizeof(*progs)));
}

/*
===============
progs_initialize
===============
*/
void progs_initialize(void) {
    assert_true(progs == nullptr); // no progs.dat is loaded before the server starts
    assert_true(progs_edict_size == 0);
    command_add("edict", COMMAND_EDICT_PRINT_COMMAND);
    command_add("edicts", COMMAND_EDICT_PRINT_ALL);
    command_add("edictcount", COMMAND_EDICT_COUNT);
    command_add("profile", COMMAND_PROGS_PROFILE_COMMAND);
    console_variable_register(&no_monsters);
    console_variable_register(&game_configuration);
    console_variable_register(&scratch_1);
    console_variable_register(&scratch_2);
    console_variable_register(&scratch_3);
    console_variable_register(&scratch_4);
    console_variable_register(&saved_game_configuration);
    console_variable_register(&saved_1);
    console_variable_register(&saved_2);
    console_variable_register(&saved_3);
    console_variable_register(&saved_4);
}

[[nodiscard]] edict_t *edict_from_number(int32_t count) {
    assert_true(count >= 0);

    assert_true(progs_edict_size > 0);
    if (count < 0 || count >= server.edicts_max) {
        system_error("EDICT_NUM: bad number %i", count);
    }
    assert_true(server.edicts != nullptr);
    return reinterpret_cast<edict_t *>(
        reinterpret_cast<uint8_t *>(server.edicts) + (count)*progs_edict_size
    );
}

[[nodiscard]] int32_t edict_to_number(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_edict_size > 0);
    int32_t value;

    value = reinterpret_cast<uint8_t *>(edict) - reinterpret_cast<uint8_t *>(server.edicts);
    value = value / progs_edict_size;

    if (value < 0 || value >= server.edicts_count) {
        system_error("NUM_FOR_EDICT: bad pointer");
    }
    assert_true(value < EDICTS_MAX);
    return value;
}
