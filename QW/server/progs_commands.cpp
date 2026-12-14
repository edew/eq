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

#include <math.h>

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

static void progs_return_edict(edict_t *edict) {
    assert_true(edict != nullptr);
    assert_true(reinterpret_cast<uint8_t *>(edict) >= reinterpret_cast<uint8_t *>(server.edicts));
    progs_global_integer_set(OFFSET_RETURN, edict_to_progs(edict));
}

static void progs_return_string(const char *string) {
    assert_true(string != nullptr);
    assert_true(progs_string_count >= 0 && progs_string_count < PROGS_STRING_MAX);
    progs_global_integer_set(OFFSET_RETURN, progs_string_set(string));
}

/*
===============================================================================

						BUILT-IN FUNCTIONS

===============================================================================
*/

[[nodiscard]] static char *builtin_variable_string(int32_t first) {
    assert_true(first >= 0 && first <= PARAMETERS_MAX);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    static char output[256];

    output[0] = 0;
    for (int32_t i = first; i < loop_bound_check(progs_argument_count, PARAMETERS_MAX); i++) {
        string_append(output, progs_global_string_get((OFFSET_PARAMETER_0 + i * 3)));
    }
    return output;
}

/*
=================
builtin_error

This is a TERMINAL error, which will kill off the entire server.
Dumps self.

error(value)
=================
*/
[[noreturn]] static void builtin_error(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_function_current != nullptr);
    assert_true(progs_global_struct != nullptr);

    char *string = builtin_variable_string(0);
    console_printf(
        "======SERVER ERROR in %s:\n%s\n",
        progs_string_get(progs_function_current->sound_name),
        string
    );
    edict_t *edict = progs_to_edict(progs_global_struct->self);
    edict_print(edict);

    server_error("Program error");
}

/*
=================
builtin_object_error

Dumps out self, then an error message.  The program is aborted and self is
removed, but the level can continue.

objerror(value)
=================
*/
[[noreturn]] static void builtin_object_error(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_function_current != nullptr);
    assert_true(progs_global_struct != nullptr);

    char *string = builtin_variable_string(0);
    console_printf(
        "======OBJECT ERROR in %s:\n%s\n",
        progs_string_get(progs_function_current->sound_name),
        string
    );
    edict_t *edict = progs_to_edict(progs_global_struct->self);
    edict_print(edict);
    edict_free(edict);

    server_error("Program error");
}

/*
==============
builtin_vectors_make

Writes new values for v_forward, v_up, and v_right based on angles
makevectors(vector)
==============
*/
static void builtin_vectors_make(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    angle_vectors(
        progs_global_vector_get(OFFSET_PARAMETER_0),
        progs_global_struct->v_forward,
        progs_global_struct->v_right,
        progs_global_struct->v_up
    );
}

/*
=================
builtin_origin_set

This is the only valid way to move an object without using the physics of the world (setting velocity and waiting).  Directly changing origin will not set internal links correctly, so clipping would be messed up.  This should be called when an object is spawned, and then only if it is teleported.

setorigin (entity, origin)
=================
*/
static void builtin_origin_set(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    edict_t *edict = progs_global_edict_get(OFFSET_PARAMETER_0);
    float *origin = progs_global_vector_get(OFFSET_PARAMETER_1);
    vector_copy(origin, edict->v.origin);
    server_link_edict(edict, false);
}

/*
=================
builtin_size_set

the size box is rotated by the current angle

setsize (entity, minvector, maxvector)
=================
*/
static void builtin_size_set(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    edict_t *edict = progs_global_edict_get(OFFSET_PARAMETER_0);
    float *min = progs_global_vector_get(OFFSET_PARAMETER_1);
    float *max = progs_global_vector_get(OFFSET_PARAMETER_2);
    vector_copy(min, edict->v.mins);
    vector_copy(max, edict->v.maxs);
    vector_subtract(max, min, edict->v.size);
    server_link_edict(edict, false);
}

/*
=================
builtin_model_set

setmodel(entity, model)
Also sets size, mins, and maxs for inline bmodels
=================
*/
static void builtin_model_set(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.model_precache[0] != nullptr);

    edict_t *edict = progs_global_edict_get(OFFSET_PARAMETER_0);
    const char *model_name = progs_global_string_get(OFFSET_PARAMETER_1);

    int32_t i;
    // check to see if model was properly precached
    i = 0;
    for (int32_t iteration = 0;
         loop_iteration_check(server.model_precache[i] != nullptr, iteration, MODELS_MAX);
         iteration++, i++) {
        if (!strcmp(server.model_precache[i], model_name)) {
            break;
        }
    }

    assert_true(i >= 0 && i < MODELS_MAX);
    if (!server.model_precache[i]) {
        progs_error_run("no precache: %s\n", model_name);
    }

    edict->v.model = progs_string_set(model_name);
    edict->v.modelindex = static_cast<float>(i);

    model_t *model;
    // if it is an inline model, get the size information for it
    if (model_name[0] == '*') {
        model = model_for_name(model_name, true);
        vector_copy(model->minimums, edict->v.mins);
        vector_copy(model->maximums, edict->v.maxs);
        vector_subtract(model->maximums, model->minimums, edict->v.size);
        server_link_edict(edict, false);
    }
}

/*
=================
builtin_broadcast_print

broadcast print to everyone on server

bprint(value)
=================
*/
static void builtin_broadcast_print(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    int32_t level = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_0));

    char *string = builtin_variable_string(1);
    server_broadcast_printf(level, "%s", string);
}

/*
=================
builtin_client_print

single print to a specific client

sprint(clientent, value)
=================
*/
static void builtin_client_print(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    int32_t entity_number = progs_global_edict_number_get(OFFSET_PARAMETER_0);
    int32_t level = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1));

    char *string = builtin_variable_string(2);

    if (entity_number < 1 || entity_number > CLIENTS_MAX) {
        console_printf("tried to sprint to a non-client\n");
        return;
    }

    server_client_t *client = &server_static.clients[entity_number - 1];

    server_client_printf(client, level, "%s", string);
}

/*
=================
builtin_center_print

single print to a specific client

centerprint(clientent, value)
=================
*/
static void builtin_center_print(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    int32_t entity_number = progs_global_edict_number_get(OFFSET_PARAMETER_0);
    char *string = builtin_variable_string(1);

    if (entity_number < 1 || entity_number > CLIENTS_MAX) {
        console_printf("tried to sprint to a non-client\n");
        return;
    }

    server_client_t *client = &server_static.clients[entity_number - 1];

    client_reliable_write_begin(
        client, SERVER_TO_CLIENT_CENTER_PRINT, static_cast<int32_t>(2 + strlen(string))
    );
    client_reliable_write_string(client, string);
}

/*
=================
builtin_normalize

vector normalize(vector)
=================
*/
static void builtin_normalize(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float *value_1 = progs_global_vector_get(OFFSET_PARAMETER_0);

    float item_new = value_1[0] * value_1[0] + value_1[1] * value_1[1] + value_1[2] * value_1[2];
    item_new = static_cast<float>(sqrt(static_cast<double>(item_new)));

    vector_3_t value_new;
    if (float_is_exactly(item_new, 0)) {
        value_new[0] = value_new[1] = value_new[2] = 0;
    } else {
        item_new = 1 / item_new;
        value_new[0] = value_1[0] * item_new;
        value_new[1] = value_1[1] * item_new;
        value_new[2] = value_1[2] * item_new;
    }

    vector_copy(value_new, progs_global_vector_get(OFFSET_RETURN));
}

/*
=================
builtin_vector_length

scalar vlen(vector)
=================
*/
static void builtin_vector_length(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float *value_1 = progs_global_vector_get(OFFSET_PARAMETER_0);

    float item_new = value_1[0] * value_1[0] + value_1[1] * value_1[1] + value_1[2] * value_1[2];
    item_new = static_cast<float>(sqrt(static_cast<double>(item_new)));

    progs_global_float_set(OFFSET_RETURN, item_new);
}

/*
=================
builtin_vector_to_yaw

float vectoyaw(vector)
=================
*/
static void builtin_vector_to_yaw(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float *value_1 = progs_global_vector_get(OFFSET_PARAMETER_0);

    float yaw;
    if (float_is_exactly(value_1[1], 0) && float_is_exactly(value_1[0], 0)) {
        yaw = 0;
    } else {
        yaw = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(value_1[1]), static_cast<double>(value_1[0])) * 180 / M_PI
        ));
        if (yaw < 0) {
            yaw += 360;
        }
    }

    progs_global_float_set(OFFSET_RETURN, yaw);
}

/*
=================
builtin_vector_to_angles

vector vectoangles(vector)
=================
*/
static void builtin_vector_to_angles(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float *value_1 = progs_global_vector_get(OFFSET_PARAMETER_0);

    float forward;
    float pitch;
    float yaw;
    if (float_is_exactly(value_1[1], 0) && float_is_exactly(value_1[0], 0)) {
        yaw = 0;
        if (value_1[2] > 0) {
            pitch = 90;
        } else {
            pitch = 270;
        }
    } else {
        yaw = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(value_1[1]), static_cast<double>(value_1[0])) * 180 / M_PI
        ));
        if (yaw < 0) {
            yaw += 360;
        }

        forward = static_cast<float>(
            sqrt(static_cast<double>(value_1[0] * value_1[0] + value_1[1] * value_1[1]))
        );
        pitch = static_cast<float>(static_cast<int32_t>(
            atan2(static_cast<double>(value_1[2]), static_cast<double>(forward)) * 180 / M_PI
        ));
        if (pitch < 0) {
            pitch += 360;
        }
    }

    progs_global_float_set(OFFSET_RETURN + 0, pitch);
    progs_global_float_set(OFFSET_RETURN + 1, yaw);
    progs_global_float_set(OFFSET_RETURN + 2, 0);
}

/*
=================
builtin_random

Returns a number from 0<= num < 1

random()
=================
*/
static void builtin_random(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float number =
        static_cast<float>(server_random_integer() & 0x7fff) / (static_cast<float>(0x7fff));

    progs_global_float_set(OFFSET_RETURN, number);
}

/*
=================
builtin_ambient_sound

=================
*/
static void builtin_ambient_sound(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float *position = progs_global_vector_get(OFFSET_PARAMETER_0);
    const char *sample = progs_global_string_get(OFFSET_PARAMETER_1);
    float volume = progs_global_float_get(OFFSET_PARAMETER_2);
    float attenuation = progs_global_float_get(OFFSET_PARAMETER_3);

    int32_t sound_number;
    // check to see if samp was properly precached
    sound_number = 0;
    for (int32_t iteration = 0; loop_iteration_check(
             server.sound_precache[sound_number] != nullptr, iteration, SOUNDS_MAX
         );
         iteration++, sound_number++) {
        if (!strcmp(server.sound_precache[sound_number], sample)) {
            break;
        }
    }

    assert_true(sound_number >= 0 && sound_number < SOUNDS_MAX);
    if (!server.sound_precache[sound_number]) {
        console_printf("no precache: %s\n", sample);
        return;
    }

    // add an svc_spawnambient command to the level signon packet

    message_byte_write(&server.signon, SERVER_TO_CLIENT_SPAWN_STATIC_SOUND);
    for (int32_t i = 0; i < 3; i++) {
        message_coordinate_write(&server.signon, position[i]);
    }

    message_byte_write(&server.signon, sound_number);

    message_byte_write(&server.signon, static_cast<int32_t>(volume * 255));
    message_byte_write(&server.signon, static_cast<int32_t>(attenuation * 64));
}

/*
=================
builtin_sound

Each entity can have eight independant sound sources, like voice,
weapon, feet, etc.

Channel 0 is an auto-allocate channel, the others override anything
allready running on that entity/channel pair.

An attenuation of 0 will play full volume everywhere in the level.
Larger attenuations will drop off.

=================
*/
static void builtin_sound(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    edict_t *entity = progs_global_edict_get(OFFSET_PARAMETER_0);
    int32_t channel = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1));
    const char *sample = progs_global_string_get(OFFSET_PARAMETER_2);
    int32_t volume = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_3) * 255);
    float attenuation = progs_global_float_get(OFFSET_PARAMETER_4);

    server_sound_start(entity, channel, sample, volume, attenuation);
}

/*
=================
builtin_break

break()
=================
*/
[[noreturn]] static void builtin_break(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_global_struct != nullptr);
    console_printf("break statement\n");
    __builtin_trap(); // dump to debugger
    //	progs_error_run ("break statement");
}

/*
=================
builtin_line_trace

Used for use tracing and shot targeting
Traces are blocked by bbox and exact bsp entityes, and also slide box entities
if the tryents flag is set.

traceline (vector1, vector2, tryents)
=================
*/
static void builtin_line_trace(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    float *vector_1 = progs_global_vector_get(OFFSET_PARAMETER_0);
    float *vector_2 = progs_global_vector_get(OFFSET_PARAMETER_1);
    int32_t no_monsters = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_2));
    edict_t *entity = progs_global_edict_get(OFFSET_PARAMETER_3);

    trace_t trace =
        server_move(vector_1, vector_3_origin, vector_3_origin, vector_2, no_monsters, entity);

    progs_global_struct->trace_allsolid = static_cast<float>(trace.all_solid);
    progs_global_struct->trace_startsolid = static_cast<float>(trace.start_solid);
    progs_global_struct->trace_fraction = trace.fraction;
    progs_global_struct->trace_inwater = static_cast<float>(trace.in_water);
    progs_global_struct->trace_inopen = static_cast<float>(trace.in_open);
    vector_copy(trace.end_position, progs_global_struct->trace_endpos);
    vector_copy(trace.plane.normal, progs_global_struct->trace_plane_normal);
    progs_global_struct->trace_plane_dist = trace.plane.distance;
    if (trace.entity) {
        progs_global_struct->trace_ent = edict_to_progs(trace.entity);
    } else {
        progs_global_struct->trace_ent = edict_to_progs(server.edicts);
    }
}

/*
=================
builtin_position_check

Returns true if the given entity can move to the given position from it's
current position by walking or rolling.
FIXME: make work...
scalar checkpos (entity, vector)
=================
*/
[[maybe_unused]] static void builtin_position_check(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
}

//============================================================================

static uint8_t check_pvs[MAP_LEAFS_MAX / 8];

[[nodiscard]] static int32_t builtin_client_check_new(int32_t check) {
    assert_true(server.world_model != nullptr);
    assert_true(server.edicts_count > CLIENTS_MAX);
    edict_t *entity = NULL;

    // cycle to the next one

    if (check < 1) {
        check = 1;
    }
    if (check > CLIENTS_MAX) {
        check = CLIENTS_MAX;
    }

    int32_t i = 1;
    if (check != CLIENTS_MAX) {
        i = check + 1;
    }

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, CLIENTS_MAX + 2);
         iteration++, i++) {
        if (i == CLIENTS_MAX + 1) {
            i = 1;
        }

        entity = edict_from_number(i);

        if (i == check) {
            break; // didn't find anything else
        }

        if (entity->free) {
            continue;
        }
        if (entity->v.health <= 0) {
            continue;
        }
        if (static_cast<int32_t>(entity->v.flags) & ENTITY_FLAG_NO_TARGET) {
            continue;
        }

        // anything that is a client, or has a client as an enemy
        break;
    }

    // get the PVS for the entity
    vector_3_t origin;
    vector_add(entity->v.origin, entity->v.view_ofs, origin);
    leaf_memory_t *leaf = model_leaf_for_point(origin, server.world_model);
    uint8_t *pvs = model_leaf_pvs(leaf, server.world_model);
    assert_true(pvs != nullptr);
    assert_true(
        ((server.world_model->leafs_count + 7) >> 3) <= static_cast<int32_t>(sizeof(check_pvs))
    );
    memory_copy(check_pvs, pvs, static_cast<size_t>((server.world_model->leafs_count + 7) >> 3));

    assert_true(i >= 1 && i <= CLIENTS_MAX);
    return i;
}

/*
=================
builtin_client_check

Returns a client (or object that has a client enemy) that would be a
valid target.

If there are more than one valid options, they are cycled each frame

If (self.origin + self.viewofs) is not in the PVS of the current target,
it is not returned at all.

name checkclient ()
=================
*/
static int32_t invisible_count, not_visible_count;

static void builtin_client_check(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.check_last >= 0 && server.check_last <= CLIENTS_MAX);

    // find a new check if on a new frame
    if (server.time - server.check_time_last >= 0.1) {
        server.check_last = builtin_client_check_new(server.check_last);
        server.check_time_last = server.time;
    }

    edict_t *entity;
    // return check if it might be visible
    entity = edict_from_number(server.check_last);
    if (entity->free || entity->v.health <= 0) {
        progs_return_edict(server.edicts);
        return;
    }

    edict_t *self;
    // if current entity can't possibly see the check entity, return 0
    self = progs_to_edict(progs_global_struct->self);
    vector_3_t view;
    vector_add(self->v.origin, self->v.view_ofs, view);
    leaf_memory_t *leaf = model_leaf_for_point(view, server.world_model);
    int32_t length = (leaf - server.world_model->leafs) - 1;
    assert_true(length < MAP_LEAFS_MAX);
    if ((length < 0) || !(check_pvs[length >> 3] & (1 << (length & 7)))) {
        not_visible_count++;
        progs_return_edict(server.edicts);
        return;
    }

    // might be able to see it
    invisible_count++;
    progs_return_edict(entity);
}

//============================================================================

/*
=================
builtin_command_stuff

Sends text over to the client's execution buffer

stuffcmd (clientent, value)
=================
*/
static void builtin_command_stuff(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    int32_t entity_number = progs_global_edict_number_get(OFFSET_PARAMETER_0);
    if (entity_number < 1 || entity_number > CLIENTS_MAX) {
        progs_error_run("Parm 0 not a client");
    }
    const char *string = progs_global_string_get(OFFSET_PARAMETER_1);

    server_client_t *client = &server_static.clients[entity_number - 1];

    if (strcmp(string, "disconnect\n") == 0) {
        // so long and thanks for all the fish
        client->drop = true;
        return;
    }

    client_reliable_write_begin(
        client, SERVER_TO_CLIENT_STUFF_TEXT, static_cast<int32_t>(2 + strlen(string))
    );
    client_reliable_write_string(client, string);
}

/*
=================
builtin_local_command

Sends text over to the client's execution buffer

localcmd (string)
=================
*/
static void builtin_local_command(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    const char *string = progs_global_string_get(OFFSET_PARAMETER_0);
    command_buffer_text_add(string);
}

/*
=================
builtin_console_variable

float console_variable (string)
=================
*/
static void builtin_console_variable(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    const char *string = progs_global_string_get(OFFSET_PARAMETER_0);

    progs_global_float_set(OFFSET_RETURN, console_variable_value(string));
}

/*
=================
builtin_console_variable_set

float console_variable (string)
=================
*/
static void builtin_console_variable_set(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    const char *variable = progs_global_string_get(OFFSET_PARAMETER_0);
    const char *value = progs_global_string_get(OFFSET_PARAMETER_1);

    console_variable_set(variable, value);
}

/*
=================
builtin_radius_find

Returns a chain of entities that have origins within a spherical area

findradius (origin, radius)
=================
*/
static void builtin_radius_find(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);

    edict_t *chain = server.edicts;

    float *origin = progs_global_vector_get(OFFSET_PARAMETER_0);
    float radius = progs_global_float_get(OFFSET_PARAMETER_1);

    edict_t *entity = edict_next(server.edicts);
    int32_t i;
    vector_3_t entity_origin;
    for (i = 1; i < loop_bound_check(server.edicts_count, EDICTS_MAX);
         i++, entity = edict_next(entity)) {
        if (entity->free) {
            continue;
        }
        if (float_is_exactly(entity->v.solid, SOLID_NOT)) {
            continue;
        }
        for (int32_t j = 0; j < 3; j++) {
            entity_origin[j] = static_cast<vector_component_t>(
                static_cast<double>(origin[j]) -
                (static_cast<double>(entity->v.origin[j]) +
                 (static_cast<double>(entity->v.mins[j] + entity->v.maxs[j])) * 0.5)
            );
        }
        if (vector_length(entity_origin) > radius) {
            continue;
        }

        entity->v.chain = edict_to_progs(chain);
        chain = entity;
    }

    progs_return_edict(chain);
}

/*
=========
builtin_debug_print
=========
*/
static void builtin_debug_print(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    console_printf("%s", builtin_variable_string(0));
}

static char progs_string_temporary[128];

static void builtin_float_to_string(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_string_count < PROGS_STRING_MAX);
    float vector = progs_global_float_get(OFFSET_PARAMETER_0);

    if (float_is_exactly(vector, static_cast<float>(static_cast<int32_t>(vector)))) {
        string_format(progs_string_temporary, "%d", static_cast<int32_t>(vector));
    } else {
        string_format(progs_string_temporary, "%5.1f", static_cast<double>(vector));
    }
    progs_global_integer_set(OFFSET_RETURN, progs_string_set(progs_string_temporary));
}

static void builtin_absolute(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    float vector = progs_global_float_get(OFFSET_PARAMETER_0);
    progs_global_float_set(OFFSET_RETURN, static_cast<float>(fabs(static_cast<double>(vector))));
}

static void builtin_vector_to_string(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    string_format(
        progs_string_temporary,
        "'%5.1f %5.1f %5.1f'",
        static_cast<double>(progs_global_vector_get(OFFSET_PARAMETER_0)[0]),
        static_cast<double>(progs_global_vector_get(OFFSET_PARAMETER_0)[1]),
        static_cast<double>(progs_global_vector_get(OFFSET_PARAMETER_0)[2])
    );
    progs_global_integer_set(OFFSET_RETURN, progs_string_set(progs_string_temporary));
}

static void builtin_spawn(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts_count >= 0 && server.edicts_count <= EDICTS_MAX);
    edict_t *edict = edict_allocate();
    progs_return_edict(edict);
}

static void builtin_remove(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    edict_t *edict = progs_global_edict_get(OFFSET_PARAMETER_0);
    edict_free(edict);
}

// entity (entity start, .string field, string match) find = #5;
static void builtin_find(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);

    int32_t index = progs_global_edict_number_get(OFFSET_PARAMETER_0);
    int32_t flags = progs_global_integer_get(OFFSET_PARAMETER_1);
    const char *string = progs_global_string_get(OFFSET_PARAMETER_2);
    if (!string) {
        progs_error_run("PF_Find: bad search string");
    }

    // the field offset comes from the progs and indexes the fields of every edict
    assert_true(flags >= 0 && flags < progs->entity_fields);
    assert_true(index >= 0 && index < server.edicts_count);
    for (index++; index < loop_bound_check(server.edicts_count, EDICTS_MAX); index++) {
        edict_t *edict = edict_from_number(index);
        if (edict->free) {
            continue;
        }
        const char *match = edict_string_get(edict, flags);
        if (!match) {
            continue;
        }
        if (!strcmp(match, string)) {
            progs_return_edict(edict);
            return;
        }
    }

    progs_return_edict(server.edicts);
}

static void progs_empty_string_check(const char *string) {
    assert_true(string != nullptr);
    assert_true(server.state == SERVER_STATE_LOADING);
    if (string[0] <= ' ') {
        progs_error_run("Bad string");
    }
}

static void
builtin_file_precache(void) { // precache_file is only used to copy files with qcc, it does nothing
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    progs_global_integer_set(OFFSET_RETURN, progs_global_integer_get(OFFSET_PARAMETER_0));
}

static void builtin_sound_precache(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    if (server.state != SERVER_STATE_LOADING) {
        progs_error_run("PF_Precache_*: Precache can only be done in spawn functions");
    }

    const char *string = progs_global_string_get(OFFSET_PARAMETER_0);
    progs_global_integer_set(OFFSET_RETURN, progs_global_integer_get(OFFSET_PARAMETER_0));
    progs_empty_string_check(string);

    for (int32_t i = 0; i < SOUNDS_MAX; i++) {
        if (!server.sound_precache[i]) {
            server.sound_precache[i] = string;
            return;
        }
        if (!strcmp(server.sound_precache[i], string)) {
            return;
        }
    }
    progs_error_run("PF_precache_sound: overflow");
}

static void builtin_model_precache(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    if (server.state != SERVER_STATE_LOADING) {
        progs_error_run("PF_Precache_*: Precache can only be done in spawn functions");
    }

    const char *string = progs_global_string_get(OFFSET_PARAMETER_0);
    progs_global_integer_set(OFFSET_RETURN, progs_global_integer_get(OFFSET_PARAMETER_0));
    progs_empty_string_check(string);

    for (int32_t i = 0; i < MODELS_MAX; i++) {
        if (!server.model_precache[i]) {
            server.model_precache[i] = string;
            return;
        }
        if (!strcmp(server.model_precache[i], string)) {
            return;
        }
    }
    progs_error_run("PF_precache_model: overflow");
}

static void builtin_core_dump(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);
    edict_print_all();
}

static void builtin_trace_on(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    progs_trace = true;
}

static void builtin_trace_off(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    progs_trace = false;
}

static void builtin_entity_print(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);
    edict_number_print(progs_global_edict_number_get(OFFSET_PARAMETER_0));
}

/*
===============
builtin_walk_move

float(float yaw, float dist) walkmove
===============
*/
static void builtin_walk_move(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(
        progs_global_struct->self >= 0 && progs_global_struct->self < EDICTS_MAX * progs_edict_size
    );

    edict_t *entity = progs_to_edict(progs_global_struct->self);
    float yaw = progs_global_float_get(OFFSET_PARAMETER_0);
    float distance = progs_global_float_get(OFFSET_PARAMETER_1);

    if (!(static_cast<int32_t>(entity->v.flags) &
          (ENTITY_FLAG_ON_GROUND | ENTITY_FLAG_FLY | ENTITY_FLAG_SWIM))) {
        progs_global_float_set(OFFSET_RETURN, 0);
        return;
    }

    yaw = static_cast<float>(static_cast<double>(yaw) * M_PI * 2 / 360);

    vector_3_t move;
    move[0] = static_cast<vector_component_t>(
        cos(static_cast<double>(yaw)) * static_cast<double>(distance)
    );
    move[1] = static_cast<vector_component_t>(
        sin(static_cast<double>(yaw)) * static_cast<double>(distance)
    );
    move[2] = 0;

    function_disk_t *function_old;
    // save program state, because server_move_step may call other progs
    function_old = progs_function_current;
    int32_t self_old = progs_global_struct->self;

    progs_global_float_set(OFFSET_RETURN, static_cast<float>(server_move_step(entity, move, true)));

    // restore program state
    progs_function_current = function_old;
    progs_global_struct->self = self_old;
}

/*
===============
builtin_drop_to_floor

void() droptofloor
===============
*/
static void builtin_drop_to_floor(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(
        progs_global_struct->self >= 0 && progs_global_struct->self < EDICTS_MAX * progs_edict_size
    );

    edict_t *entity = progs_to_edict(progs_global_struct->self);

    vector_3_t end;
    vector_copy(entity->v.origin, end);
    end[2] -= 256;

    trace_t trace =
        server_move(entity->v.origin, entity->v.mins, entity->v.maxs, end, MOVE_NORMAL, entity);

    if (float_is_exactly(trace.fraction, 1) || trace.all_solid) {
        progs_global_float_set(OFFSET_RETURN, 0);
    } else {
        assert_true(trace.entity != nullptr);
        vector_copy(trace.end_position, entity->v.origin);
        server_link_edict(entity, false);
        entity->v.flags =
            static_cast<float>(static_cast<int32_t>(entity->v.flags) | ENTITY_FLAG_ON_GROUND);
        entity->v.groundentity = edict_to_progs(trace.entity);
        progs_global_float_set(OFFSET_RETURN, 1);
    }
}

/*
===============
builtin_light_style_set

void(float style, string value) lightstyle
===============
*/
static void builtin_light_style_set(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    int32_t style = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_0));
    const char *value = progs_global_string_get(OFFSET_PARAMETER_1);

    // the style number comes from the progs and indexes the light style table
    assert_true(style >= 0 && style < LIGHT_STYLES_MAX);
    assert_true(value != nullptr);
    // change the string in sv
    server.light_styles[style] = value;

    // send message to all clients on this server
    if (server.state != SERVER_STATE_ACTIVE) {
        return;
    }

    server_client_t *client;
    int32_t j;
    for (j = 0, client = server_static.clients; j < CLIENTS_MAX; j++, client++) {
        if (client->state == CLIENT_SLOT_SPAWNED) {
            client_reliable_write_begin(
                client, SERVER_TO_CLIENT_LIGHT_STYLE, static_cast<int32_t>(strlen(value) + 3)
            );
            client_reliable_write_char(client, style);
            client_reliable_write_string(client, value);
        }
    }
}

static void builtin_round(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    float factor = progs_global_float_get(OFFSET_PARAMETER_0);
    // Round half away from zero: what adding or subtracting 0.5 and
    // truncating does, which lroundf spells out.
    progs_global_float_set(OFFSET_RETURN, static_cast<float>(lroundf(factor)));
}

static void builtin_floor(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    progs_global_float_set(
        OFFSET_RETURN,
        static_cast<float>(floor(static_cast<double>(progs_global_float_get(OFFSET_PARAMETER_0))))
    );
}

static void builtin_ceiling(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    progs_global_float_set(
        OFFSET_RETURN,
        static_cast<float>(ceil(static_cast<double>(progs_global_float_get(OFFSET_PARAMETER_0))))
    );
}

/*
=============
builtin_bottom_check
=============
*/
static void builtin_bottom_check(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);

    edict_t *entity = progs_global_edict_get(OFFSET_PARAMETER_0);

    progs_global_float_set(OFFSET_RETURN, static_cast<float>(server_bottom_check(entity)));
}

/*
=============
builtin_point_contents
=============
*/
static void builtin_point_contents(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.world_model != nullptr);

    float *vector = progs_global_vector_get(OFFSET_PARAMETER_0);

    progs_global_float_set(OFFSET_RETURN, static_cast<float>(server_point_contents(vector)));
}

/*
=============
builtin_entity_next

entity nextent(entity)
=============
*/
static void builtin_entity_next(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);

    int32_t i = progs_global_edict_number_get(OFFSET_PARAMETER_0);
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, EDICTS_MAX); iteration++) {
        i++;
        if (i == server.edicts_count) {
            progs_return_edict(server.edicts);
            return;
        }
        edict_t *entity = edict_from_number(i);
        if (!entity->free) {
            progs_return_edict(entity);
            return;
        }
    }
}

/*
=============
builtin_aim

Pick a vector for the player to shoot along
vector aim(entity, missilespeed)
=============
*/
//console_variable_t	server_aim = {"server_aim", "0.93"};
console_variable_t server_aim = {"sv_aim", "2"};

[[nodiscard]] static edict_t *
builtin_aim_target_find(edict_t *entity, vector_3_t start, float *best_distance) {
    assert_true(entity != nullptr && best_distance != nullptr);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);
    edict_t *best_entity = NULL;
    edict_t *check = edict_next(server.edicts);
    for (int32_t i = 1; i < loop_bound_check(server.edicts_count, EDICTS_MAX);
         i++, check = edict_next(check)) {
        if (!float_is_exactly(check->v.takedamage, DAMAGE_AIM)) {
            continue;
        }
        if (check == entity) {
            continue;
        }
        if (static_cast<bool>(team_play.value) && entity->v.team > 0 &&
            float_is_exactly(entity->v.team, check->v.team)) {
            continue; // don't aim at teammate
        }
        vector_3_t end;
        for (int32_t j = 0; j < 3; j++) {
            end[j] = static_cast<vector_component_t>(
                static_cast<double>(check->v.origin[j]) +
                0.5 * (static_cast<double>(check->v.mins[j] + check->v.maxs[j]))
            );
        }
        vector_3_t direction;
        vector_subtract(end, start, direction);
        vector_normalize_direction(direction);
        float distance = vector_dot(direction, progs_global_struct->v_forward);
        if (distance < *best_distance) {
            continue; // to far to turn
        }
        trace_t trace =
            server_move(start, vector_3_origin, vector_3_origin, end, MOVE_NORMAL, entity);
        if (trace.entity == check) { // can shoot at this one
            *best_distance = distance;
            best_entity = check;
        }
    }
    return best_entity;
}

static void builtin_aim(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts_count > 0 && server.edicts_count <= EDICTS_MAX);
    edict_t *entity = progs_global_edict_get(OFFSET_PARAMETER_0);
    (void)progs_global_float_get(OFFSET_PARAMETER_1);

    vector_3_t start;
    vector_copy(entity->v.origin, start);
    start[2] += 20;

    // noaim option
    int32_t i = edict_to_number(entity);
    if (i > 0 && i < CLIENTS_MAX) {
        const char *no_aim = info_value_get(server_static.clients[i - 1].user_info, "noaim");
        if (server_string_to_integer(no_aim) > 0) {
            vector_copy(progs_global_struct->v_forward, progs_global_vector_get(OFFSET_RETURN));
            return;
        }
    }

    // try sending a trace straight
    vector_3_t direction;
    vector_copy(progs_global_struct->v_forward, direction);
    vector_3_t end;
    vector_multiply_add(start, 2048, direction, end);
    trace_t trace = server_move(start, vector_3_origin, vector_3_origin, end, MOVE_NORMAL, entity);
    if (trace.entity && float_is_exactly(trace.entity->v.takedamage, DAMAGE_AIM) &&
        (!static_cast<bool>(team_play.value) || entity->v.team <= 0 ||
         !float_is_exactly(entity->v.team, trace.entity->v.team))) {
        vector_copy(progs_global_struct->v_forward, progs_global_vector_get(OFFSET_RETURN));
        return;
    }

    // try all possible entities
    vector_3_t best_directory;
    vector_copy(direction, best_directory);
    float best_distance = server_aim.value;
    edict_t *best_entity = builtin_aim_target_find(entity, start, &best_distance);

    if (best_entity) {
        vector_subtract(best_entity->v.origin, entity->v.origin, direction);
        float distance = vector_dot(direction, progs_global_struct->v_forward);
        vector_scale(progs_global_struct->v_forward, distance, end);
        end[2] = direction[2];
        vector_normalize_direction(end);
        vector_copy(end, progs_global_vector_get(OFFSET_RETURN));
    } else {
        vector_copy(best_directory, progs_global_vector_get(OFFSET_RETURN));
    }
}

/*
==============
builtin_yaw_change

This was a major timewaster in progs, so it was converted to C
==============
*/
void builtin_yaw_change(void) {
    assert_true(progs_global_struct != nullptr);
    assert_true(
        progs_global_struct->self >= 0 && progs_global_struct->self < EDICTS_MAX * progs_edict_size
    );

    edict_t *entity = progs_to_edict(progs_global_struct->self);
    float current = angle_modulo(entity->v.angles[1]);
    float ideal = entity->v.ideal_yaw;
    float speed = entity->v.yaw_speed;

    if (float_is_exactly(current, ideal)) {
        return;
    }
    float move = ideal - current;
    if (ideal > current) {
        if (move >= 180) {
            move = move - 360;
        }
    } else {
        if (move <= -180) {
            move = move + 360;
        }
    }
    if (move > 0) {
        if (move > speed) {
            move = speed;
        }
    } else {
        if (move < -speed) {
            move = -speed;
        }
    }

    entity->v.angles[1] = angle_modulo(current + move);
}

/*
===============================================================================

MESSAGE WRITING

===============================================================================
*/

constexpr int32_t MESSAGE_BROADCAST = 0;  // unreliable to all
constexpr int32_t MESSAGE_ONE = 1;        // reliable to one (msg_entity)
constexpr int32_t MESSAGE_ALL = 2;        // reliable to all
constexpr int32_t MESSAGE_INITIALIZE = 3; // write to the init string
constexpr int32_t MESSAGE_MULTICAST = 4;  // for multicast()

[[nodiscard]] static sized_buffer_t *message_destination_get(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    int32_t destination = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_0));
    switch (destination) {
        case MESSAGE_BROADCAST:
            return &server.datagram;

        case MESSAGE_ONE:
            server_error("Shouldn't be at MSG_ONE");

        case MESSAGE_ALL:
            return &server.reliable_datagram;

        case MESSAGE_INITIALIZE:
            if (server.state != SERVER_STATE_LOADING) {
                progs_error_run("PF_Write_*: MSG_INIT can only be written in spawn functions");
            }
            return &server.signon;

        case MESSAGE_MULTICAST:
            return &server.multicast;

        default:
            progs_error_run("WriteDest: bad destination");
    }

    return NULL;
}

[[nodiscard]] static server_client_t *write_client_get(void) {
    assert_true(progs_global_struct != nullptr);
    assert_true(
        progs_global_struct->msg_entity >= 0 &&
        progs_global_struct->msg_entity < EDICTS_MAX * progs_edict_size
    );

    edict_t *entity = progs_to_edict(progs_global_struct->msg_entity);
    int32_t entity_number = edict_to_number(entity);
    if (entity_number < 1 || entity_number > CLIENTS_MAX) {
        progs_error_run("WriteDest: not a client");
    }
    return &server_static.clients[entity_number - 1];
}

static void builtin_byte_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 1);
        client_reliable_write_byte(
            client, static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    } else {
        message_byte_write(
            message_destination_get(),
            static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    }
}

static void builtin_char_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 1);
        client_reliable_write_char(
            client, static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    } else {
        message_char_write(
            message_destination_get(),
            static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    }
}

static void builtin_short_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 2);
        client_reliable_write_short(
            client, static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    } else {
        message_short_write(
            message_destination_get(),
            static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    }
}

static void builtin_long_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 4);
        client_reliable_write_long(
            client, static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    } else {
        message_long_write(
            message_destination_get(),
            static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1))
        );
    }
}

static void builtin_angle_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 1);
        client_reliable_write_angle(client, progs_global_float_get(OFFSET_PARAMETER_1));
    } else {
        message_angle_write(message_destination_get(), progs_global_float_get(OFFSET_PARAMETER_1));
    }
}

static void builtin_coordinate_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 2);
        client_reliable_write_coordinate(client, progs_global_float_get(OFFSET_PARAMETER_1));
    } else {
        message_coordinate_write(
            message_destination_get(), progs_global_float_get(OFFSET_PARAMETER_1)
        );
    }
}

static void builtin_string_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(
            client, static_cast<int32_t>(1 + strlen(progs_global_string_get(OFFSET_PARAMETER_1)))
        );
        client_reliable_write_string(client, progs_global_string_get(OFFSET_PARAMETER_1));
    } else {
        message_string_write(
            message_destination_get(), progs_global_string_get(OFFSET_PARAMETER_1)
        );
    }
}

static void builtin_entity_write(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);
    if (float_is_exactly(progs_global_float_get(OFFSET_PARAMETER_0), MESSAGE_ONE)) {
        server_client_t *client = write_client_get();
        client_reliable_check_block(client, 2);
        client_reliable_write_short(client, progs_global_edict_number_get(OFFSET_PARAMETER_1));
    } else {
        message_short_write(
            message_destination_get(), progs_global_edict_number_get(OFFSET_PARAMETER_1)
        );
    }
}

//=============================================================================

static void builtin_static_make(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts_count >= 1);

    edict_t *entity = progs_global_edict_get(OFFSET_PARAMETER_0);

    message_byte_write(&server.signon, SERVER_TO_CLIENT_SPAWN_STATIC);

    message_byte_write(&server.signon, server_model_index(progs_string_get(entity->v.model)));

    message_byte_write(&server.signon, static_cast<int32_t>(entity->v.frame));
    message_byte_write(&server.signon, static_cast<int32_t>(entity->v.colormap));
    message_byte_write(&server.signon, static_cast<int32_t>(entity->v.skin));
    for (int32_t i = 0; i < 3; i++) {
        message_coordinate_write(&server.signon, entity->v.origin[i]);
        message_angle_write(&server.signon, entity->v.angles[i]);
    }

    // throw the entity away now
    edict_free(entity);
}

//=============================================================================

/*
==============
builtin_spawn_parameters_set
==============
*/
static void builtin_spawn_parameters_set(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    edict_t *entity = progs_global_edict_get(OFFSET_PARAMETER_0);
    int32_t i = edict_to_number(entity);
    if (i < 1 || i > CLIENTS_MAX) {
        progs_error_run("Entity is not a client");
    }

    server_client_t *client;
    // copy spawn parms out of the server_client_t
    client = server_static.clients + (i - 1);

    memory_copy(
        &progs_global_struct->parm1, client->spawn_parameters, sizeof(client->spawn_parameters)
    );
}

/*
==============
builtin_level_change
==============
*/
static void builtin_level_change(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server_static.spawn_count >= 0);
    static int32_t spawn_count_last;

    // make sure we don't issue two changelevels
    if (server_static.spawn_count == spawn_count_last) {
        return;
    }
    spawn_count_last = server_static.spawn_count;

    const char *string = progs_global_string_get(OFFSET_PARAMETER_0);
    command_buffer_text_add(string_format_temporary("map %s\n", string));
}

/*
==============
builtin_frag_log

logfrag (killer, killee)
==============
*/
static void builtin_frag_log(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server_static.log_sequence >= 0);

    edict_t *entity_1 = progs_global_edict_get(OFFSET_PARAMETER_0);
    edict_t *entity_2 = progs_global_edict_get(OFFSET_PARAMETER_1);

    int32_t number_1 = edict_to_number(entity_1);
    int32_t number_2 = edict_to_number(entity_2);

    if (number_1 < 1 || number_1 > CLIENTS_MAX || number_2 < 1 || number_2 > CLIENTS_MAX) {
        return;
    }

    char *string = string_format_temporary(
        "\\%s\\%s\\\n",
        server_static.clients[number_1 - 1].name,
        server_static.clients[number_2 - 1].name
    );

    sized_buffer_print(&server_static.log[server_static.log_sequence & 1], string);
    if (server_frag_log_file) {
        file_print(server_frag_log_file, "%s", string);
        file_flush(server_frag_log_file);
    }
}

/*
==============
builtin_info_key

string(entity e, string key) infokey
==============
*/
static void builtin_info_key(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(server.edicts != nullptr);
    static char buffer[256];

    edict_t *edict = progs_global_edict_get(OFFSET_PARAMETER_0);
    int32_t edict_number = edict_to_number(edict);
    const char *key = progs_global_string_get(OFFSET_PARAMETER_1);

    const char *value;
    if (edict_number == 0) {
        value = info_value_get(server_static.info, key);
        if (value == nullptr || *value == '\0') {
            value = info_value_get(local_info, key);
        }
    } else if (edict_number <= CLIENTS_MAX) {
        if (strcmp(key, "ip") == 0) {
            string_copy(
                buffer,
                network_base_address_to_string(
                    server_static.clients[edict_number - 1].network_channel.remote_address
                )
            );
            value = buffer;
        } else if (strcmp(key, "ping") == 0) {
            int32_t ping = server_ping_calculate(&server_static.clients[edict_number - 1]);
            string_format(buffer, "%d", ping);
            value = buffer;
        } else {
            value = info_value_get(server_static.clients[edict_number - 1].user_info, key);
        }
    } else {
        value = "";
    }

    assert_true(value != nullptr);
    progs_return_string(value);
}

/*
==============
builtin_string_to_float

float(string s) stof
==============
*/
static void builtin_string_to_float(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    const char *string = progs_global_string_get(OFFSET_PARAMETER_0);

    progs_global_float_set(OFFSET_RETURN, static_cast<float>(server_string_to_double(string)));
}

/*
==============
builtin_multicast

void(vector where, float set) multicast
==============
*/
static void builtin_multicast(void) {
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    assert_true(progs_global_struct != nullptr);

    float *origin = progs_global_vector_get(OFFSET_PARAMETER_0);
    int32_t to = static_cast<int32_t>(progs_global_float_get(OFFSET_PARAMETER_1));

    server_multicast(origin, to);
}

[[noreturn]] static void builtin_unimplemented(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_global_struct != nullptr);
    progs_error_run("unimplemented bulitin");
}

[[nodiscard]] static bool builtin_call_basic(int32_t number) {
    assert_true(number >= 0 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    switch (number) {
        case 0:
            builtin_unimplemented();
        case 1:
            builtin_vectors_make();
            break;
        case 2:
            builtin_origin_set();
            break;
        case 3:
            builtin_model_set();
            break;
        case 4:
            builtin_size_set();
            break;
        case 5:
            builtin_unimplemented();
        case 6:
            builtin_break();
        case 7:
            builtin_random();
            break;
        case 8:
            builtin_sound();
            break;
        case 9:
            builtin_normalize();
            break;
        case 10:
            builtin_error();
        case 11:
            builtin_object_error();
        case 12:
            builtin_vector_length();
            break;
        case 13:
            builtin_vector_to_yaw();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool builtin_call_world(int32_t number) {
    assert_true(number >= 0 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    switch (number) {
        case 14:
            builtin_spawn();
            break;
        case 15:
            builtin_remove();
            break;
        case 16:
            builtin_line_trace();
            break;
        case 17:
            builtin_client_check();
            break;
        case 18:
            builtin_find();
            break;
        case 19:
            builtin_sound_precache();
            break;
        case 20:
            builtin_model_precache();
            break;
        case 21:
            builtin_command_stuff();
            break;
        case 22:
            builtin_radius_find();
            break;
        case 23:
            builtin_broadcast_print();
            break;
        case 24:
            builtin_client_print();
            break;
        case 25:
            builtin_debug_print();
            break;
        case 26:
            builtin_float_to_string();
            break;
        case 27:
            builtin_vector_to_string();
            break;
        case 28:
            builtin_core_dump();
            break;
        case 29:
            builtin_trace_on();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool builtin_call_entity(int32_t number) {
    assert_true(number >= 0 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    switch (number) {
        case 30:
            builtin_trace_off();
            break;
        case 31:
            builtin_entity_print();
            break;
        case 32:
            builtin_walk_move();
            break;
        case 33:
            builtin_unimplemented();
        case 34:
            builtin_drop_to_floor();
            break;
        case 35:
            builtin_light_style_set();
            break;
        case 36:
            builtin_round();
            break;
        case 37:
            builtin_floor();
            break;
        case 38:
            builtin_ceiling();
            break;
        case 39:
            builtin_unimplemented();
        case 40:
            builtin_bottom_check();
            break;
        case 41:
            builtin_point_contents();
            break;
        case 42:
            builtin_unimplemented();
        case 43:
            builtin_absolute();
            break;
        case 44:
            builtin_aim();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool builtin_call_message(int32_t number) {
    assert_true(number >= 0 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    switch (number) {
        case 45:
            builtin_console_variable();
            break;
        case 46:
            builtin_local_command();
            break;
        case 47:
            builtin_entity_next();
            break;
        case 48:
            builtin_unimplemented();
        case 49:
            builtin_yaw_change();
            break;
        case 50:
            builtin_unimplemented();
        case 51:
            builtin_vector_to_angles();
            break;
        case 52:
            builtin_byte_write();
            break;
        case 53:
            builtin_char_write();
            break;
        case 54:
            builtin_short_write();
            break;
        case 55:
            builtin_long_write();
            break;
        case 56:
            builtin_coordinate_write();
            break;
        case 57:
            builtin_angle_write();
            break;
        case 58:
            builtin_string_write();
            break;
        case 59:
            builtin_entity_write();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool builtin_call_level(int32_t number) {
    assert_true(number >= 0 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    switch (number) {
        case 60:
        case 61:
        case 62:
        case 63:
        case 64:
        case 65:
        case 66:
            builtin_unimplemented();
        case 67:
            server_goal_move_to();
            break;
        case 68:
            builtin_file_precache();
            break;
        case 69:
            builtin_static_make();
            break;
        case 70:
            builtin_level_change();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool builtin_call_game(int32_t number) {
    assert_true(number >= 0 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    switch (number) {
        case 71:
            builtin_unimplemented();
        case 72:
            builtin_console_variable_set();
            break;
        case 73:
            builtin_center_print();
            break;
        case 74:
            builtin_ambient_sound();
            break;
        case 75:
            builtin_model_precache();
            break;
        case 76:
            builtin_sound_precache();
            break;
        case 77:
            builtin_file_precache();
            break;
        case 78:
            builtin_spawn_parameters_set();
            break;
        case 79:
            builtin_frag_log();
            break;
        case 80:
            builtin_info_key();
            break;
        case 81:
            builtin_string_to_float();
            break;
        case 82:
            builtin_multicast();
            break;
        default:
            return false;
    }
    return true;
}

// QuakeC builtin #num, as the progs call it. The numbers are the ones qcc
// compiles in.
void progs_call_builtin(int32_t number) {
    assert_true(number >= 1 && number < PROGS_BUILTINS_COUNT);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    if (builtin_call_basic(number)) {
        return;
    }
    if (builtin_call_world(number)) {
        return;
    }
    if (builtin_call_entity(number)) {
        return;
    }
    if (builtin_call_message(number)) {
        return;
    }
    if (builtin_call_level(number)) {
        return;
    }
    if (builtin_call_game(number)) {
        return;
    }
    progs_error_run("Bad builtin call number");
}

const int32_t PROGS_BUILTINS_COUNT = 83;
