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
// sv_edict.c -- entity dictionary

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

progs_header_disk_t *progs;
function_disk_t *progs_functions;
char *progs_strings;
definition_disk_t *progs_field_definitions;
definition_disk_t *progs_global_definitions;
statement_disk_t *progs_statements;
global_variables_t *progs_global_struct;
float *progs_globals;     // same as progs_global_struct
int32_t progs_edict_size; // in bytes

int32_t type_size[8] = {1, sizeof(void *) / 4, 1, 3, 1, 1, sizeof(void *) / 4, sizeof(void *) / 4};

[[nodiscard]] static definition_disk_t *edict_field_at_offset(int32_t offset);
[[nodiscard]] static bool
edict_key_value_parse(void *base, definition_disk_t *key, char *value_string);

// the progs value types (progs_value_type_t) that type_size has an entry for
constexpr int32_t VALUE_TYPES_COUNT = 8;

constexpr int32_t FIELD_LENGTH_MAX = 64;
constexpr int32_t EDICT_FIELD_VALUE_CACHE_SIZE = 2;

typedef struct {
    definition_disk_t *cache_pointer;
    char field[FIELD_LENGTH_MAX];
} edict_field_value_cache_t;

static edict_field_value_cache_t edict_field_value_cache[EDICT_FIELD_VALUE_CACHE_SIZE] = {
    {NULL, ""}, {NULL, ""}
};

function_index_t spectator_connect;
function_index_t spectator_think;
function_index_t spectator_disconnect;

/*
=================
edict_clear

Sets everything to NULL
=================
*/
static void edict_clear(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs->entity_fields >= 0);
    assert_true(progs_edict_size > 0);
    memory_set(&edict->v, 0, static_cast<size_t>(progs->entity_fields * 4));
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
edict_t *edict_allocate(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count >= 0 && server.edicts_count <= EDICTS_MAX);

    int32_t i;
    edict_t *edict;
    for (i = CLIENTS_MAX + 1; i < loop_bound_check(server.edicts_count, EDICTS_MAX); i++) {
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
        console_printf("WARNING: ED_Alloc: no free edicts\n");
        i--; // step on whatever is the last edict
        edict = edict_from_number(i);
        server_edict_unlink(edict);
    } else {
        server.edicts_count++;
    }
    assert_true(i > CLIENTS_MAX && i < EDICTS_MAX);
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
    assert_true(edict != nullptr);
    assert_true(server.edicts != nullptr);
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
    assert_true(progs != nullptr);
    assert_true(progs_global_definitions != nullptr);

    definition_disk_t *definition;
    int32_t i;
    for (i = 0; i < loop_bound_check(progs->global_definitions_count, PROGS_GLOBAL_DEFINITIONS_MAX);
         i++) {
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
static definition_disk_t *edict_field_at_offset(int32_t offset) {
    assert_true(progs != nullptr);
    assert_true(progs_field_definitions != nullptr);

    definition_disk_t *definition;
    int32_t i;
    for (i = 0; i < loop_bound_check(progs->field_definitions_count, PROGS_FIELD_DEFINITIONS_MAX);
         i++) {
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
    assert_true(name != nullptr);
    assert_true(progs_field_definitions != nullptr);

    definition_disk_t *definition;
    int32_t i;
    for (i = 0; i < loop_bound_check(progs->field_definitions_count, PROGS_FIELD_DEFINITIONS_MAX);
         i++) {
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
    assert_true(name != nullptr);
    assert_true(progs_global_definitions != nullptr);

    definition_disk_t *definition;
    int32_t i;
    for (i = 0; i < loop_bound_check(progs->global_definitions_count, PROGS_GLOBAL_DEFINITIONS_MAX);
         i++) {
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
    assert_true(name != nullptr);
    assert_true(progs_functions != nullptr);

    for (int32_t i = 0; i < loop_bound_check(progs->functions_count, PROGS_FUNCTIONS_MAX); i++) {
        function_disk_t *function = &progs_functions[i];
        if (!strcmp(progs_string_get(function->sound_name), name)) {
            return function;
        }
    }
    return NULL;
}

progs_value_t *edict_field_value_get(edict_t *edict, const char *field) {
    assert_true(edict != nullptr);
    assert_true(field != nullptr);
    definition_disk_t *definition = NULL;
    static int32_t reported = 0;

    int32_t i;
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
            string_copy(edict_field_value_cache[reported].field, field);
            reported ^= 1;
        }
    }

    if (!definition) {
        return NULL;
    }

    assert_true(definition->offset < progs->entity_fields);
    return reinterpret_cast<progs_value_t *>(
        reinterpret_cast<char *>(&edict->v) + definition->offset * 4
    );
}

/*
============
progs_value_string

Returns a string describing *data in a type specific manner
=============
*/
[[nodiscard]] static char *progs_value_string(int32_t type, progs_value_t *value) {
    assert_true(value != nullptr);
    assert_true(type >= 0);
    static char line[256];

    type &= ~DEFINITION_SAVE_GLOBAL;

    definition_disk_t *definition;
    function_disk_t *function;
    switch (type) {
        case PROGS_VALUE_TYPE_STRING:
            string_format(line, "%s", progs_string_get(value->string));
            break;
        case PROGS_VALUE_TYPE_ENTITY:
            assert_true(value->edict >= 0 && value->edict < server.edicts_count * progs_edict_size);
            string_format(line, "entity %i", edict_to_number(progs_to_edict(value->edict)));
            break;
        case PROGS_VALUE_TYPE_FUNCTION:
            assert_true(value->function >= 0 && value->function < progs->functions_count);
            function = progs_functions + value->function;
            string_format(line, "%s()", progs_string_get(function->sound_name));
            break;
        case PROGS_VALUE_TYPE_FIELD:
            definition = edict_field_at_offset(value->integer_value);
            assert_true(definition != nullptr); // a field value must name a field
            string_format(line, ".%s", progs_string_get(definition->sound_name));
            break;
        case PROGS_VALUE_TYPE_VOID:
            string_format(line, "void");
            break;
        case PROGS_VALUE_TYPE_FLOAT:
            string_format(line, "%5.1f", static_cast<double>(value->float_value));
            break;
        case PROGS_VALUE_TYPE_VECTOR:
            string_format(
                line,
                "'%5.1f %5.1f %5.1f'",
                static_cast<double>(value->vector[0]),
                static_cast<double>(value->vector[1]),
                static_cast<double>(value->vector[2])
            );
            break;
        case PROGS_VALUE_TYPE_POINTER:
            string_format(line, "pointer");
            break;
        default:
            string_format(line, "bad type %i", type);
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
    assert_true(value != nullptr);
    assert_true(type >= 0);
    static char line[256];

    type &= ~DEFINITION_SAVE_GLOBAL;

    definition_disk_t *definition;
    function_disk_t *function;
    switch (type) {
        case PROGS_VALUE_TYPE_STRING:
            string_format(line, "%s", progs_string_get(value->string));
            break;
        case PROGS_VALUE_TYPE_ENTITY:
            assert_true(value->edict >= 0 && value->edict < server.edicts_count * progs_edict_size);
            string_format(line, "%i", edict_to_number(progs_to_edict(value->edict)));
            break;
        case PROGS_VALUE_TYPE_FUNCTION:
            assert_true(value->function >= 0 && value->function < progs->functions_count);
            function = progs_functions + value->function;
            string_format(line, "%s", progs_string_get(function->sound_name));
            break;
        case PROGS_VALUE_TYPE_FIELD:
            definition = edict_field_at_offset(value->integer_value);
            assert_true(definition != nullptr); // a field value must name a field
            string_format(line, "%s", progs_string_get(definition->sound_name));
            break;
        case PROGS_VALUE_TYPE_VOID:
            string_format(line, "void");
            break;
        case PROGS_VALUE_TYPE_FLOAT:
            string_format(line, "%f", static_cast<double>(value->float_value));
            break;
        case PROGS_VALUE_TYPE_VECTOR:
            string_format(
                line,
                "%f %f %f",
                static_cast<double>(value->vector[0]),
                static_cast<double>(value->vector[1]),
                static_cast<double>(value->vector[2])
            );
            break;
        default:
            string_format(line, "bad type %i", type);
            break;
    }

    return line;
}

/*
============
progs_global_string

Returns a string with a description and the contents of a global,
padded to 20 field width
============
*/
char *progs_global_string(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(progs_globals != nullptr);
    static char line[128];

    progs_value_t *value = reinterpret_cast<progs_value_t *>(&progs_globals[offset]);
    definition_disk_t *definition = edict_global_at_offset(offset);
    char *string;
    if (!definition) {
        string_format(line, "%i(?\?\?)", offset);
    } else {
        string = progs_value_string(definition->type, value);
        string_format(line, "%i(%s)%s", offset, progs_string_get(definition->sound_name), string);
    }

    int32_t i = static_cast<int32_t>(strlen(line));
    for (; i < 20; i++) {
        string_append(line, " ");
    }
    string_append(line, " ");

    assert_true(strlen(line) > 20);
    return line;
}

char *progs_global_string_no_contents(int32_t offset) {
    assert_true(offset >= 0);
    assert_true(progs_globals != nullptr);
    static char line[128];

    definition_disk_t *definition = edict_global_at_offset(offset);
    if (!definition) {
        string_format(line, "%i(?\?\?)", offset);
    } else {
        string_format(line, "%i(%s)", offset, progs_string_get(definition->sound_name));
    }

    int32_t i = static_cast<int32_t>(strlen(line));
    for (; i < 20; i++) {
        string_append(line, " ");
    }
    string_append(line, " ");

    assert_true(strlen(line) > 20);
    return line;
}

/*
=============
edict_print

For debugging
=============
*/
void edict_print(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_field_definitions != nullptr);

    if (edict->free) {
        console_printf("FREE\n");
        return;
    }

    int32_t type;
    int32_t length;
    definition_disk_t *definition;
    int32_t *value;
    int32_t j;
    int32_t i;
    const char *name;
    for (i = 1; i < loop_bound_check(progs->field_definitions_count, PROGS_FIELD_DEFINITIONS_MAX);
         i++) {
        definition = &progs_field_definitions[i];
        name = progs_string_get(definition->sound_name);
        assert_true(strlen(name) >= 2); // a field name has at least a letter and a suffix to test
        if (name[strlen(name) - 2] == '_') {
            continue; // skip _x, _y, _z vars
        }

        value = reinterpret_cast<int32_t *>(
            reinterpret_cast<char *>(&edict->v) + definition->offset * 4
        );

        // if the value is still all 0, skip the field
        type = definition->type & ~DEFINITION_SAVE_GLOBAL;
        assert_true(type >= 0 && type < VALUE_TYPES_COUNT); // type indexes type_size

        for (j = 0; j < loop_bound_check(type_size[type], PROGS_TYPE_WORDS_MAX); j++) {
            if (value[j]) {
                break;
            }
        }
        if (j == type_size[type]) {
            continue;
        }

        console_printf("%s", name);
        length = static_cast<int32_t>(strlen(name));
        for (int32_t iteration = 0; loop_iteration_check(length++ < 15, iteration, 16);
             iteration++) {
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
    assert_true(file != nullptr);
    assert_true(edict != nullptr);

    file_print(file, "{\n");

    if (edict->free) {
        file_print(file, "}\n");
        return;
    }

    int32_t *value;
    int32_t j;
    int32_t i;
    const char *name;
    int32_t type;
    definition_disk_t *definition;
    for (i = 1; i < loop_bound_check(progs->field_definitions_count, PROGS_FIELD_DEFINITIONS_MAX);
         i++) {
        definition = &progs_field_definitions[i];
        name = progs_string_get(definition->sound_name);
        assert_true(strlen(name) >= 2); // a field name has at least a letter and a suffix to test
        if (name[strlen(name) - 2] == '_') {
            continue; // skip _x, _y, _z vars
        }

        value = reinterpret_cast<int32_t *>(
            reinterpret_cast<char *>(&edict->v) + definition->offset * 4
        );

        // if the value is still all 0, skip the field
        type = definition->type & ~DEFINITION_SAVE_GLOBAL;
        assert_true(type >= 0 && type < VALUE_TYPES_COUNT); // type indexes type_size
        for (j = 0; j < loop_bound_check(type_size[type], PROGS_TYPE_WORDS_MAX); j++) {
            if (value[j]) {
                break;
            }
        }
        if (j == type_size[type]) {
            continue;
        }

        file_print(file, "\"%s\" ", name);
        file_print(
            file,
            "\"%s\"\n",
            progs_ugly_value_string(definition->type, reinterpret_cast<progs_value_t *>(value))
        );
    }

    file_print(file, "}\n");
}

void edict_number_print(int32_t entity) {
    assert_true(entity >= 0 && entity < server.edicts_count);
    assert_true(server.edicts != nullptr);
    edict_print(edict_from_number(entity));
}

/*
=============
edict_print_all

For debugging, prints all the entities in the current server
=============
*/
void edict_print_all(void) {
    assert_true(server.edicts != nullptr);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);

    console_printf("%i entities\n", server.edicts_count);
    for (int32_t i = 0; i < loop_bound_check(server.edicts_count, EDICTS_MAX); i++) {
        console_printf("\nEDICT %i:\n", i);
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
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.edicts != nullptr);

    int32_t i = string_to_integer(command_argument_get(1));
    console_printf("\n EDICT %i:\n", i);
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
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);
    int32_t models = 0;
    int32_t solid = 0;
    int32_t step = 0;
    int32_t active = 0;
    for (int32_t i = 0; i < loop_bound_check(server.edicts_count, EDICTS_MAX); i++) {
        edict_t *entity = edict_from_number(i);
        if (entity->free) {
            continue;
        }
        active++;
        if (static_cast<bool>(entity->v.solid)) {
            solid++;
        }
        if (entity->v.model) {
            models++;
        }
        if (float_is_exactly(entity->v.movetype, MOVE_TYPE_STEP)) {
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
    assert_true(file != nullptr);
    assert_true(progs_globals != nullptr);

    file_print(file, "{\n");
    definition_disk_t *definition;
    int32_t i;
    const char *name;
    int32_t type;
    for (i = 0; i < loop_bound_check(progs->global_definitions_count, PROGS_GLOBAL_DEFINITIONS_MAX);
         i++) {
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
        assert_true(definition->offset < progs->globals_count);
        file_print(file, "\"%s\" ", name);
        file_print(
            file,
            "\"%s\"\n",
            progs_ugly_value_string(
                type, reinterpret_cast<progs_value_t *>(&progs_globals[definition->offset])
            )
        );
    }
    file_print(file, "}\n");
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
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MAP_ENTITY_STRING_MAX);
         iteration++) {
        // parse key
        data = token_parse(data);
        if (token_buffer[0] == '}') {
            break;
        }
        if (!data) {
            server_error("ED_ParseEntity: EOF without closing brace");
        }

        string_copy(key_name, token_buffer);

        // parse value
        data = token_parse(data);
        if (!data) {
            server_error("ED_ParseEntity: EOF without closing brace");
        }

        if (token_buffer[0] == '}') {
            server_error("ED_ParseEntity: closing brace without data");
        }

        key = edict_global_find(key_name);
        if (!key) {
            console_printf("%s is not a global\n", key_name);
            continue;
        }

        if (!edict_key_value_parse(progs_globals, key, token_buffer)) {
            server_error("ED_ParseGlobals: parse error");
        }
    }
}

//============================================================================

/*
=============
edict_string_new
=============
*/
char *edict_string_new(char *string) {
    assert_true(string != nullptr);
    assert_true(strlen(string) < PROGS_STRING_MAX);

    int32_t length = static_cast<int32_t>(strlen(string) + 1);
    char *item_new = static_cast<char *>(hunk_allocate(length));
    char *output_cursor = item_new;

    for (int32_t i = 0; i < loop_bound_check(length, PROGS_STRING_MAX); i++) {
        if (string[i] == '\\' && i < length - 1) {
            i++;
            if (string[i] == 'n') {
                *output_cursor++ = '\n';
            } else {
                *output_cursor++ = '\\';
            }
        } else {
            *output_cursor++ = string[i];
        }
    }

    assert_true(output_cursor - item_new <= length);
    return item_new;
}

/*
=============
edict_vector_parse

Parses three space separated floats of value_string into value.
=============
*/
static void edict_vector_parse(float *value, const char *value_string) {
    assert_true(value != nullptr);
    assert_true(value_string != nullptr);
    char string[128];
    string_copy(string, value_string);
    char *vector = string;
    char *word = string;
    for (int32_t i = 0; i < 3; i++) {
        for (int32_t iteration = 0;
             loop_iteration_check(*vector != '\0' && *vector != ' ', iteration, TEXT_LENGTH_MAX);
             iteration++) {
            vector++;
        }
        *vector = 0;
        value[i] = static_cast<float>(server_string_to_double(word));
        word = vector = vector + 1;
    }
}

/*
=============
edict_key_value_parse

Can parse either fields or globals
returns false if error
=============
*/
static bool edict_key_value_parse(void *base, definition_disk_t *key, char *value_string) {
    assert_true(base != nullptr);
    assert_true(key != nullptr);
    assert_true(value_string != nullptr);
    void *value = static_cast<int32_t *>(base) + key->offset;
    // the key's words must lie inside the edict fields or the progs globals
    assert_true(key->offset < progs->globals_count || key->offset < progs->entity_fields);

    switch (key->type & ~DEFINITION_SAVE_GLOBAL) {
        case PROGS_VALUE_TYPE_STRING:
            *static_cast<string_offset_t *>(value) =
                progs_string_set(edict_string_new(value_string));
            break;

        case PROGS_VALUE_TYPE_FLOAT:
            *static_cast<float *>(value) =
                static_cast<float>(server_string_to_double(value_string));
            break;

        case PROGS_VALUE_TYPE_VECTOR:
            edict_vector_parse(static_cast<float *>(value), value_string);
            break;

        case PROGS_VALUE_TYPE_ENTITY:
            *static_cast<int32_t *>(value) =
                edict_to_progs(edict_from_number(server_string_to_integer(value_string)));
            break;

        case PROGS_VALUE_TYPE_FIELD: {
            definition_disk_t *definition = edict_field_find(value_string);
            if (!definition) {
                console_printf("Can't find field %s\n", value_string);
                return false;
            }
            *static_cast<int32_t *>(value) = progs_global_integer_get(definition->offset);
            break;
        }

        case PROGS_VALUE_TYPE_FUNCTION: {
            function_disk_t *function = edict_function_find(value_string);
            if (!function) {
                console_printf("Can't find function %s\n", value_string);
                return false;
            }
            *static_cast<function_index_t *>(value) = function - progs_functions;
            assert_true(*static_cast<function_index_t *>(value) < progs->functions_count);
            break;
        }

        default:
            break;
    }
    return true;
}

/*
====================
edict_pair_key_read

Reads the key of the next pair into key_name, applying the QuakeEd hacks.
The token buffer holds a closing brace when the edict is finished.
====================
*/
[[nodiscard]] static const char *
edict_pair_key_read(const char *data, char (&key_name)[256], bool *angle_hack) {
    assert_true(angle_hack != nullptr);
    assert_true(progs != nullptr);
    // parse key
    data = token_parse(data);
    if (token_buffer[0] == '}') {
        return data;
    }
    if (!data) {
        server_error("ED_ParseEntity: EOF without closing brace");
    }

    // anglehack is to allow QuakeEd to write single scalar angles
    // and allow them to be turned into vectors. (FIXME...)
    if (!strcmp(token_buffer, "angle")) {
        string_copy(token_buffer, "angles");
        *angle_hack = true;
    } else {
        *angle_hack = false;
    }

    // FIXME: change light to _light to get rid of this hack
    if (!strcmp(token_buffer, "light")) {
        string_copy(token_buffer, "light_lev"); // hack for single light def
    }

    string_copy(key_name, token_buffer);
    return data;
}

[[nodiscard]] static const char *edict_pair_value_read(const char *data) {
    assert_true(progs != nullptr);
    assert_true(token_buffer[0] != '}');
    // parse value
    data = token_parse(data);
    if (!data) {
        server_error("ED_ParseEntity: EOF without closing brace");
    }

    if (token_buffer[0] == '}') {
        server_error("ED_ParseEntity: closing brace without data");
    }
    return data;
}

/*
====================
edict_parse

Parses an edict out of the given string, returning the new position
ed should be a properly initialized empty edict.
Used for initial level load and for savegames.
====================
*/
const char *edict_parse(const char *data, edict_t *entity) {
    assert_true(data != nullptr);
    assert_true(entity != nullptr);

    bool initialize = false;

    // clear it
    if (entity != server.edicts) { // hack
        memory_set(&entity->v, 0, static_cast<size_t>(progs->entity_fields * 4));
    }

    char key_name[256];
    // go through all the dictionary pairs
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MAP_ENTITY_STRING_MAX);
         iteration++) {
        bool angle_hack = false;
        data = edict_pair_key_read(data, key_name, &angle_hack);
        if (token_buffer[0] == '}') {
            break;
        }

        data = edict_pair_value_read(data);

        initialize = true;

        // keynames with a leading underscore are used for utility comments,
        // and are immediately discarded by quake
        if (key_name[0] == '_') {
            continue;
        }

        definition_disk_t *key = edict_field_find(key_name);
        if (!key) {
            console_printf("%s is not a field\n", key_name);
            continue;
        }

        if (angle_hack) {
            char temporary[32];
            string_copy(temporary, token_buffer);
            string_format(token_buffer, "0 %s 0", temporary);
        }

        if (!edict_key_value_parse(&entity->v, key, token_buffer)) {
            server_error("ED_ParseEdict: parse error");
        }
    }

    if (!initialize) {
        entity->free = true;
    }

    return data;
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
to call the spawn functions to let the objects initialize themselves.
================
*/
[[nodiscard]] static bool edict_spawn_call(edict_t *entity) {
    assert_true(entity != nullptr);
    assert_true(progs_global_struct != nullptr);
    // remove things from different skill levels or deathmatch
    if ((static_cast<int32_t>(entity->v.spawnflags) & SPAWN_FLAG_NOT_DEATHMATCH)) {
        edict_free(entity);
        return true;
    }

    //
    // immediately call spawn function
    //
    if (!entity->v.classname) {
        console_printf("No classname for:\n");
        edict_print(entity);
        edict_free(entity);
        return false;
    }

    // look for the spawn function
    function_disk_t *function = edict_function_find(progs_string_get(entity->v.classname));

    if (!function) {
        console_printf("No spawn function for:\n");
        edict_print(entity);
        edict_free(entity);
        return false;
    }

    progs_global_struct->self = edict_to_progs(entity);
    progs_program_execute(function - progs_functions);
    server_signon_flush();
    return false;
}

void edict_file_load(const char *data) {
    assert_true(data != nullptr);
    assert_true(progs_global_struct != nullptr);
    edict_t *entity = NULL;
    int32_t inhibit = 0;
    progs_global_struct->time = static_cast<float>(server.time);

    // parse ents
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MAP_ENTITY_STRING_MAX);
         iteration++) {
        // parse the opening brace
        data = token_parse(data);
        if (!data) {
            break;
        }
        if (token_buffer[0] != '{') {
            server_error("ED_LoadFromFile: found %s when expecting {", token_buffer);
        }

        if (!entity) {
            entity = edict_from_number(0);
        } else {
            entity = edict_allocate();
        }
        data = edict_parse(data, entity);

        if (edict_spawn_call(entity)) {
            inhibit++;
        }
    }

    console_debug_printf("%i entities inhibited\n", inhibit);
}

static void progs_header_bounds_check(void) {
    assert_true(progs != nullptr);
    assert_true(file_size >= 0);
    // every table the header describes must lie inside the file, or the
    // byte swapping and the lookups below would run off the end of it
    assert_true(progs->statements_count >= 0 && progs->functions_count >= 0);
    assert_true(progs->global_definitions_count >= 0 && progs->field_definitions_count >= 0);
    assert_true(progs->globals_count >= 0 && progs->entity_fields >= 0);
    assert_true(
        progs->offset_statements >= 0 &&
        static_cast<int64_t>(progs->offset_statements) +
                static_cast<int64_t>(progs->statements_count) *
                    static_cast<int64_t>(sizeof(statement_disk_t)) <=
            file_size
    );
    assert_true(
        progs->offset_functions >= 0 && static_cast<int64_t>(progs->offset_functions) +
                                                static_cast<int64_t>(progs->functions_count) *
                                                    static_cast<int64_t>(sizeof(function_disk_t)) <=
                                            file_size
    );
    assert_true(
        progs->offset_global_definitions >= 0 &&
        static_cast<int64_t>(progs->offset_global_definitions) +
                static_cast<int64_t>(progs->global_definitions_count) *
                    static_cast<int64_t>(sizeof(definition_disk_t)) <=
            file_size
    );
    assert_true(
        progs->offset_field_definitions >= 0 &&
        static_cast<int64_t>(progs->offset_field_definitions) +
                static_cast<int64_t>(progs->field_definitions_count) *
                    static_cast<int64_t>(sizeof(definition_disk_t)) <=
            file_size
    );
    assert_true(
        progs->offset_globals >= 0 && static_cast<int64_t>(progs->offset_globals) +
                                              static_cast<int64_t>(progs->globals_count) * 4 <=
                                          file_size
    );
    assert_true(
        progs->offset_strings >= 0 && progs->offset_strings + progs->strings_count <= file_size
    );
}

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

    progs_string_count = 0;

    progs_global_struct = reinterpret_cast<global_variables_t *>(
        reinterpret_cast<uint8_t *>(progs) + progs->offset_globals
    );
    progs_globals = reinterpret_cast<float *>(progs_global_struct);

    progs_edict_size = static_cast<int32_t>(
        static_cast<uint32_t>(progs->entity_fields * 4) + sizeof(edict_t) -
        sizeof(entity_variables_t)
    );
}

static void progs_tables_swap(void) {
    assert_true(progs != nullptr);
    assert_true(progs_global_struct != nullptr);
    // byte swap the lumps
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
            server_error("PR_LoadProgs: pr_fielddefs[i].type & DEF_SAVEGLOBAL");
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

static void progs_spectator_functions_find(void) {
    assert_true(progs != nullptr);
    assert_true(progs_functions != nullptr);
    // Zoid, find the spectator functions
    spectator_connect = spectator_think = spectator_disconnect = 0;

    function_disk_t *function = edict_function_find("SpectatorConnect");
    if (function != nullptr) {
        spectator_connect = static_cast<function_index_t>(function - progs_functions);
    }
    function = edict_function_find("SpectatorThink");
    if (function != nullptr) {
        spectator_think = static_cast<function_index_t>(function - progs_functions);
    }
    function = edict_function_find("SpectatorDisconnect");
    if (function != nullptr) {
        spectator_disconnect = static_cast<function_index_t>(function - progs_functions);
    }
    assert_true(spectator_connect >= 0 && spectator_connect < progs->functions_count);
    assert_true(spectator_think >= 0 && spectator_think < progs->functions_count);
    assert_true(spectator_disconnect >= 0 && spectator_disconnect < progs->functions_count);
}

/*
===============
progs_load
===============
*/
void progs_load(void) {
    assert_true(strlen(server_static.info) < SERVER_INFO_STRING_MAX);
    assert_true(EDICT_FIELD_VALUE_CACHE_SIZE > 0);

    // flush the non-C variable lookup cache
    for (int32_t i = 0; i < EDICT_FIELD_VALUE_CACHE_SIZE; i++) {
        edict_field_value_cache[i].field[0] = 0;
    }

    progs = reinterpret_cast<progs_header_disk_t *>(file_hunk_load("qwprogs.dat"));
    if (!progs) {
        progs = reinterpret_cast<progs_header_disk_t *>(file_hunk_load("progs.dat"));
    }
    if (!progs) {
        server_error("PR_LoadProgs: couldn't load progs.dat");
    }
    console_debug_printf("Programs occupy %iK.\n", file_size / 1024);
    // a file shorter than its header cannot be a progs.dat
    if (static_cast<size_t>(file_size) < sizeof(*progs)) {
        server_error("PR_LoadProgs: progs.dat is too short");
    }

    char number[32];
    // add prog crc to the serverinfo
    string_format(number, "%i", crc_block(reinterpret_cast<uint8_t *>(progs), file_size));
    info_value_set_star(server_static.info, "*progs", number, SERVER_INFO_STRING_MAX);

    // byte swap the header
    for (int32_t i = 0; static_cast<uint32_t>(i) < sizeof(*progs) / 4; i++) {
        (reinterpret_cast<int32_t *>(progs))[i] =
            endian_little_long((reinterpret_cast<int32_t *>(progs))[i]);
    }

    if (progs->version != PROGS_VERSION) {
        server_error(
            "progs.dat has wrong version number (%i should be %i)", progs->version, PROGS_VERSION
        );
    }
    if (progs->crc != PROGS_HEADER_CRC) {
        server_error("You must have the progs.dat from QuakeWorld installed");
    }
    progs_header_bounds_check();
    progs_tables_locate();
    progs_tables_swap();
    progs_spectator_functions_find();
}

/*
===============
progs_initialize
===============
*/
void progs_initialize(void) {
    assert_true(progs_string_count >= 0 && progs_string_count <= PROGS_STRING_MAX);
    assert_true(progs_edict_size >= 0);
    command_add("edict", COMMAND_EDICT_PRINT_COMMAND);
    command_add("edicts", COMMAND_EDICT_PRINT_ALL);
    command_add("edictcount", COMMAND_EDICT_COUNT);
    command_add("profile", COMMAND_PROGS_PROFILE_COMMAND);
}

edict_t *edict_from_number(int32_t count) {
    assert_true(server.edicts != nullptr);
    assert_true(progs_edict_size > 0);
    if (count < 0 || count >= EDICTS_MAX) {
        server_error("EDICT_NUM: bad number %i", count);
    }
    return reinterpret_cast<edict_t *>(
        reinterpret_cast<uint8_t *>(server.edicts) + (count)*progs_edict_size
    );
}

int32_t edict_to_number(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(progs_edict_size > 0);

    int32_t second =
        reinterpret_cast<uint8_t *>(edict) - reinterpret_cast<uint8_t *>(server.edicts);
    second = second / progs_edict_size;

    if (second < 0 || second >= server.edicts_count) {
        server_error("NUM_FOR_EDICT: bad pointer");
    }
    assert_true(second < EDICTS_MAX);
    return second;
}
