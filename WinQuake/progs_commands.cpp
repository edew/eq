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
===============================================================================

						BUILT-IN FUNCTIONS

===============================================================================
*/

[[nodiscard]] static char *builtin_variable_string(int32_t first) {
    assert_true(first >= 0);
    assert_true(progs_argument_count <= PARAMETERS_MAX);
    int32_t i;
    static char output[256];

    output[0] = 0;
    for (i = first; i < progs_argument_count; i++) {
        const char *piece = progs_global_string((OFFSET_PARAMETER_0 + i * 3));
        // the strings the progs print must fit the output buffer
        assert_true(strlen(output) + strlen(piece) < sizeof(output));
        string_concatenate(output, piece); // the result is the destination pointer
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
static void builtin_error(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;
    edict_t *edict;

    string = builtin_variable_string(0);
    console_printf(
        "======SERVER ERROR in %s:\n%s\n",
        progs_string_get(progs_function_current->sound_name),
        string
    );
    edict = progs_to_edict(progs_global_variables->self);
    edict_print(edict);

    host_error_raise("Program error");
}

/*
=================
builtin_object_error

Dumps out self, then an error message.  The program is aborted and self is
removed, but the level can continue.

objerror(value)
=================
*/
static void builtin_object_error(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;
    edict_t *edict;

    string = builtin_variable_string(0);
    console_printf(
        "======OBJECT ERROR in %s:\n%s\n",
        progs_string_get(progs_function_current->sound_name),
        string
    );
    edict = progs_to_edict(progs_global_variables->self);
    edict_print(edict);
    edict_free(edict);

    host_error_raise("Program error");
}

/*
==============
builtin_vectors_make

Writes new values for v_forward, v_up, and v_right based on angles
makevectors(vector)
==============
*/
static void builtin_vectors_make(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    angle_vectors(
        progs_global_vector(OFFSET_PARAMETER_0),
        progs_global_variables->v_forward,
        progs_global_variables->v_right,
        progs_global_variables->v_up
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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    float *origin_2;

    edict = progs_global_edict(OFFSET_PARAMETER_0);
    origin_2 = progs_global_vector(OFFSET_PARAMETER_1);
    vector_copy(origin_2, edict->v.origin);
    server_link_edict(edict, false);
}

static void window_size_rotated_bounds(
    const edict_t *edict,
    const float *min,
    const float *max,
    float *result_minimums,
    float *result_maximums
) {
    assert_true(edict != nullptr);
    assert_true(min != nullptr && max != nullptr);
    assert_true(result_minimums != nullptr && result_maximums != nullptr);
    // find min / max for rotations
    const float *angles = edict->v.angles;

    float value = static_cast<float>(static_cast<double>(angles[1] / 180) * M_PI);

    float x_vector[2];
    float y_vector[2];
    x_vector[0] = static_cast<float>(cos(static_cast<double>(value)));
    x_vector[1] = static_cast<float>(sin(static_cast<double>(value)));
    y_vector[0] = static_cast<float>(-sin(static_cast<double>(value)));
    y_vector[1] = static_cast<float>(cos(static_cast<double>(value)));

    float bounds[2][3];
    vector_copy(min, bounds[0]);
    vector_copy(max, bounds[1]);

    result_minimums[0] = result_minimums[1] = result_minimums[2] = 9999;
    result_maximums[0] = result_maximums[1] = result_maximums[2] = -9999;

    for (int32_t i = 0; i <= 1; i++) {
        vector_3_t base;
        base[0] = bounds[i][0];
        for (int32_t j = 0; j <= 1; j++) {
            base[1] = bounds[j][1];
            for (int32_t k = 0; k <= 1; k++) {
                base[2] = bounds[k][2];

                // transform the point
                vector_3_t transformed;
                transformed[0] = x_vector[0] * base[0] + y_vector[0] * base[1];
                transformed[1] = x_vector[1] * base[0] + y_vector[1] * base[1];
                transformed[2] = base[2];

                for (int32_t length = 0; length < 3; length++) {
                    if (transformed[length] < result_minimums[length]) {
                        result_minimums[length] = transformed[length];
                    }
                    if (transformed[length] > result_maximums[length]) {
                        result_maximums[length] = transformed[length];
                    }
                }
            }
        }
    }
}

static void window_size_hints_set(edict_t *edict, float *min, float *max, bool rotate) {
    assert_true(edict != nullptr);
    assert_true(min != nullptr);
    assert_true(max != nullptr);

    for (int32_t i = 0; i < 3; i++) {
        if (min[i] > max[i]) {
            progs_error_run("backwards mins/maxs");
            return;
        }
    }

    rotate = false; // FIXME: implement rotation properly again

    vector_3_t result_minimums;
    vector_3_t result_maximums;
    if (!rotate) {
        vector_copy(min, result_minimums);
        vector_copy(max, result_maximums);
    } else {
        window_size_rotated_bounds(edict, min, max, result_minimums, result_maximums);
    }

    // set derived values
    vector_copy(result_minimums, edict->v.mins);
    vector_copy(result_maximums, edict->v.maxs);
    vector_subtract(max, min, edict->v.size);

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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    float *min;
    float *max;

    edict = progs_global_edict(OFFSET_PARAMETER_0);
    min = progs_global_vector(OFFSET_PARAMETER_1);
    max = progs_global_vector(OFFSET_PARAMETER_2);
    window_size_hints_set(edict, min, max, false);
}

/*
=================
builtin_model_set

setmodel(entity, model)
=================
*/
static void builtin_model_set(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    char *model_name;
    model_t *model;
    int32_t i;

    edict = progs_global_edict(OFFSET_PARAMETER_0);
    model_name = progs_global_string(OFFSET_PARAMETER_1);

    // check to see if model was properly precached
    for (i = 0; i < MODELS_MAX && server.model_precache[i]; i++) {
        if (!strcmp(server.model_precache[i], model_name)) {
            break;
        }
    }

    if (i == MODELS_MAX || !server.model_precache[i]) {
        progs_error_run("no precache: %s\n", model_name);
        return;
    }

    edict->v.model = model_name - progs_strings;
    edict->v.modelindex = static_cast<float>(i); //server_model_index (m);

    assert_true((static_cast<int32_t>(edict->v.modelindex)) >= 0);
    assert_true((static_cast<int32_t>(edict->v.modelindex)) < array_count(server.models));
    model = server.models[static_cast<int32_t>(edict->v.modelindex)]; // model_for_name (m, true);

    if (model) {
        window_size_hints_set(edict, model->minimums, model->maximums, true);
    } else {
        window_size_hints_set(edict, vector_3_origin, vector_3_origin, true);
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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;

    string = builtin_variable_string(0);
    server_broadcast_printf("%s", string);
}

/*
=================
builtin_client_print

single print to a specific client

sprint(clientent, value)
=================
*/
static void builtin_client_print(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;
    server_client_t *client;
    int32_t entity_number;

    entity_number = progs_global_edict_number(OFFSET_PARAMETER_0);
    string = builtin_variable_string(1);

    if (entity_number < 1 || entity_number > server_static.clients_max) {
        console_printf("tried to sprint to a non-client\n");
        return;
    }

    client = &server_static.clients[entity_number - 1];

    message_char_write(&client->message, SERVER_TO_CLIENT_PRINT);
    message_string_write(&client->message, string);
}

/*
=================
builtin_center_print

single print to a specific client

centerprint(clientent, value)
=================
*/
static void builtin_center_print(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;
    server_client_t *client;
    int32_t entity_number;

    entity_number = progs_global_edict_number(OFFSET_PARAMETER_0);
    string = builtin_variable_string(1);

    if (entity_number < 1 || entity_number > server_static.clients_max) {
        console_printf("tried to sprint to a non-client\n");
        return;
    }

    client = &server_static.clients[entity_number - 1];

    message_char_write(&client->message, SERVER_TO_CLIENT_CENTER_PRINT);
    message_string_write(&client->message, string);
}

/*
=================
builtin_normalize

vector normalize(vector)
=================
*/
static void builtin_normalize(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *value_1;
    vector_3_t new_value;
    float new_item;

    value_1 = progs_global_vector(OFFSET_PARAMETER_0);

    new_item = value_1[0] * value_1[0] + value_1[1] * value_1[1] + value_1[2] * value_1[2];
    new_item = static_cast<float>(sqrt(static_cast<double>(new_item)));

    if (float_is_exactly(new_item, 0)) {
        new_value[0] = new_value[1] = new_value[2] = 0;
    } else {
        new_item = 1 / new_item;
        new_value[0] = value_1[0] * new_item;
        new_value[1] = value_1[1] * new_item;
        new_value[2] = value_1[2] * new_item;
    }

    vector_copy(new_value, progs_global_vector(OFFSET_RETURN));
}

/*
=================
builtin_vector_length

scalar vlen(vector)
=================
*/
static void builtin_vector_length(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *value_1;
    float new_item;

    value_1 = progs_global_vector(OFFSET_PARAMETER_0);

    new_item = value_1[0] * value_1[0] + value_1[1] * value_1[1] + value_1[2] * value_1[2];
    new_item = static_cast<float>(sqrt(static_cast<double>(new_item)));

    progs_global_float(OFFSET_RETURN) = new_item;
}

/*
=================
builtin_vector_to_yaw

float vectoyaw(vector)
=================
*/
static void builtin_vector_to_yaw(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *value_1;
    float yaw;

    value_1 = progs_global_vector(OFFSET_PARAMETER_0);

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

    progs_global_float(OFFSET_RETURN) = yaw;
}

/*
=================
builtin_vector_to_angles

vector vectoangles(vector)
=================
*/
static void builtin_vector_to_angles(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *value_1;
    float forward;
    float yaw;
    float pitch;

    value_1 = progs_global_vector(OFFSET_PARAMETER_0);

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

    progs_global_float(OFFSET_RETURN + 0) = pitch;
    progs_global_float(OFFSET_RETURN + 1) = yaw;
    progs_global_float(OFFSET_RETURN + 2) = 0;
}

/*
=================
builtin_random

Returns a number from 0<= num < 1

random()
=================
*/
static void builtin_random(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    float number;

    number = static_cast<float>((random_integer() & 0x7fff)) / (static_cast<float>(0x7fff));

    progs_global_float(OFFSET_RETURN) = number;
}

/*
=================
builtin_particle

particle(origin, color, count)
=================
*/
static void builtin_particle(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *origin_2;
    float *direction;
    float color;
    float count;

    origin_2 = progs_global_vector(OFFSET_PARAMETER_0);
    direction = progs_global_vector(OFFSET_PARAMETER_1);
    color = progs_global_float(OFFSET_PARAMETER_2);
    count = progs_global_float(OFFSET_PARAMETER_3);
    server_particle_start(
        origin_2, direction, static_cast<int32_t>(color), static_cast<int32_t>(count)
    );
}

/*
=================
builtin_ambient_sound

=================
*/
static void builtin_ambient_sound(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *sample;
    float *position;
    float volume;
    float attenuation;
    int32_t i;
    int32_t sound_number;

    position = progs_global_vector(OFFSET_PARAMETER_0);
    sample = progs_global_string(OFFSET_PARAMETER_1);
    volume = progs_global_float(OFFSET_PARAMETER_2);
    attenuation = progs_global_float(OFFSET_PARAMETER_3);

    // check to see if samp was properly precached
    for (sound_number = 0; sound_number < SOUNDS_MAX && server.sound_precache[sound_number];
         sound_number++) {
        if (!strcmp(server.sound_precache[sound_number], sample)) {
            break;
        }
    }

    if (sound_number == SOUNDS_MAX || !server.sound_precache[sound_number]) {
        console_printf("no precache: %s\n", sample);
        return;
    }

    // add an SERVER_TO_CLIENT_SPAWN_STATIC_SOUND command to the level signon packet

    message_byte_write(&server.signon, SERVER_TO_CLIENT_SPAWN_STATIC_SOUND);
    for (i = 0; i < 3; i++) {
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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *sample;
    int32_t channel;
    edict_t *edict;
    int32_t volume;
    float attenuation;

    edict = progs_global_edict(OFFSET_PARAMETER_0);
    channel = static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_1));
    sample = progs_global_string(OFFSET_PARAMETER_2);
    volume = static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_3) * 255);
    attenuation = progs_global_float(OFFSET_PARAMETER_4);

    if (volume < 0 || volume > 255) {
        system_error("SV_StartSound: volume = %i", volume);
    }

    if (attenuation < 0 || attenuation > 4) {
        system_error("SV_StartSound: attenuation = %f", static_cast<double>(attenuation));
    }

    if (channel < 0 || channel > 7) {
        system_error("SV_StartSound: channel = %i", channel);
    }

    server_sound_start(edict, channel, sample, volume, attenuation);
}

/*
=================
builtin_break

break()
=================
*/
[[noreturn]] static void builtin_break(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *vector_1;
    float *vector_2;
    trace_t trace;
    int32_t no_monsters;
    edict_t *edict;

    vector_1 = progs_global_vector(OFFSET_PARAMETER_0);
    vector_2 = progs_global_vector(OFFSET_PARAMETER_1);
    no_monsters = static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_2));
    edict = progs_global_edict(OFFSET_PARAMETER_3);

    trace = server_move(vector_1, vector_3_origin, vector_3_origin, vector_2, no_monsters, edict);

    progs_global_variables->trace_allsolid = static_cast<float>(trace.all_solid);
    progs_global_variables->trace_startsolid = static_cast<float>(trace.start_solid);
    progs_global_variables->trace_fraction = trace.fraction;
    progs_global_variables->trace_inwater = static_cast<float>(trace.in_water);
    progs_global_variables->trace_inopen = static_cast<float>(trace.in_open);
    vector_copy(trace.end_position, progs_global_variables->trace_endpos);
    vector_copy(trace.plane.normal, progs_global_variables->trace_plane_normal);
    progs_global_variables->trace_plane_dist = trace.plane.distance;
    if (trace.entity) {
        progs_global_variables->trace_ent = edict_to_progs(trace.entity);
    } else {
        progs_global_variables->trace_ent = edict_to_progs(server.edicts);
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
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
}

//============================================================================

static uint8_t check_pvs[MAP_LEAFS_MAX / 8];

// Finds the next live client after check, wrapping around; returns check when none is left.
[[nodiscard]] static int32_t builtin_client_check_next(int32_t check) {
    assert_true(check >= 1);
    assert_true(check <= server_static.clients_max);
    int32_t i;
    if (check == server_static.clients_max) {
        i = 1;
    } else {
        i = check + 1;
    }

    // the search visits each client slot at most once, and ends back at check
    for (int32_t step = 0; loop_iteration_check(true, step, SCOREBOARD_MAX + 1); step++, i++) {
        assert_true(step < server_static.clients_max + 1);
        if (i == server_static.clients_max + 1) {
            i = 1;
        }

        const edict_t *edict = edict_from_number(i);

        if (i == check) {
            break; // didn't find anything else
        }

        if (edict->free) {
            continue;
        }
        if (edict->v.health <= 0) {
            continue;
        }
        if (static_cast<int32_t>(edict->v.flags) & ENTITY_FLAG_NO_TARGET) {
            continue;
        }

        // anything that is a client, or has a client as an enemy
        break;
    }
    return i;
}

[[nodiscard]] static int32_t builtin_client_check_new(int32_t check) {
    assert_true(server.world_model != nullptr);
    assert_true(server_static.clients_max >= 1);

    // cycle to the next one

    if (check < 1) {
        check = 1;
    }
    if (check > server_static.clients_max) {
        check = server_static.clients_max;
    }

    int32_t i = builtin_client_check_next(check);
    const edict_t *edict = edict_from_number(i);

    // get the PVS for the entity
    vector_3_t origin_2;
    vector_add(edict->v.origin, edict->v.view_ofs, origin_2);
    leaf_memory_t *leaf = model_leaf_for_point(origin_2, server.world_model);
    uint8_t *pvs = model_leaf_pvs(leaf, server.world_model);
    assert_true(((server.world_model->leafs_count + 7) >> 3) <= array_count(check_pvs));
    // the result is the destination pointer
    (void)memcpy(check_pvs, pvs, static_cast<size_t>((server.world_model->leafs_count + 7) >> 3));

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
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    edict_t *edict;
    edict_t *self;
    leaf_memory_t *leaf;
    int32_t length;
    vector_3_t view;

    // find a new check if on a new frame
    if (server.time - server.check_time_last >= 0.1) {
        server.check_last = builtin_client_check_new(server.check_last);
        server.check_time_last = server.time;
    }

    // return check if it might be visible
    edict = edict_from_number(server.check_last);
    if (edict->free || edict->v.health <= 0) {
        progs_return_edict_set(server.edicts);
        return;
    }

    // if current entity can't possibly see the check entity, return 0
    self = progs_to_edict(progs_global_variables->self);
    vector_add(self->v.origin, self->v.view_ofs, view);
    leaf = model_leaf_for_point(view, server.world_model);
    length = (leaf - server.world_model->leafs) - 1;
    if ((length < 0) || !(check_pvs[length >> 3] & (1 << (length & 7)))) {
        not_visible_count++;
        progs_return_edict_set(server.edicts);
        return;
    }

    // might be able to see it
    invisible_count++;
    progs_return_edict_set(edict);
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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    int32_t entity_number;
    char *string;
    server_client_t *old;

    entity_number = progs_global_edict_number(OFFSET_PARAMETER_0);
    if (entity_number < 1 || entity_number > server_static.clients_max) {
        progs_error_run("Parm 0 not a client");
        return;
    }
    string = progs_global_string(OFFSET_PARAMETER_1);

    old = host_client;
    host_client = &server_static.clients[entity_number - 1];
    host_client_commands("%s", string);
    host_client = old;
}

/*
=================
builtin_local_command

Sends text over to the client's execution buffer

localcmd (string)
=================
*/
static void builtin_local_command(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;

    string = progs_global_string(OFFSET_PARAMETER_0);
    command_buffer_text_add(string);
}

/*
=================
builtin_console_variable

float cvar (string)
=================
*/
static void builtin_console_variable(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;

    string = progs_global_string(OFFSET_PARAMETER_0);

    progs_global_float(OFFSET_RETURN) = console_variable_value(string);
}

/*
=================
builtin_console_variable_set

float cvar (string)
=================
*/
static void builtin_console_variable_set(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *variable;
    char *value;

    variable = progs_global_string(OFFSET_PARAMETER_0);
    value = progs_global_string(OFFSET_PARAMETER_1);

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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    edict_t *chain;
    float radius;
    float *origin_2;
    vector_3_t entity_origin;
    int32_t i;
    int32_t j;

    chain = server.edicts;

    origin_2 = progs_global_vector(OFFSET_PARAMETER_0);
    radius = progs_global_float(OFFSET_PARAMETER_1);

    edict = edict_next(server.edicts);
    assert_true(server.edicts_count <= EDICTS_MAX);
    for (i = 1; i < server.edicts_count; i++, edict = edict_next(edict)) {
        if (edict->free) {
            continue;
        }
        if (float_is_exactly(edict->v.solid, SOLID_NOT)) {
            continue;
        }
        for (j = 0; j < 3; j++) {
            entity_origin[j] = static_cast<vector_component_t>(
                static_cast<double>(origin_2[j]) -
                (static_cast<double>(edict->v.origin[j]) +
                 (static_cast<double>(edict->v.mins[j] + edict->v.maxs[j])) * 0.5)
            );
        }
        if (vector_length(entity_origin) > radius) {
            continue;
        }

        edict->v.chain = edict_to_progs(chain);
        chain = edict;
    }

    progs_return_edict_set(chain);
}

/*
=========
builtin_debug_print
=========
*/
static void builtin_debug_print(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    console_debug_printf("%s", builtin_variable_string(0));
}

static void builtin_float_to_string(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float value;
    value = progs_global_float(OFFSET_PARAMETER_0);

    if (float_is_exactly(value, static_cast<float>(static_cast<int32_t>(value)))) {
        // text longer than the buffer is cut
        (void)snprintf(
            progs_string_temporary,
            sizeof(progs_string_temporary),
            "%d",
            static_cast<int32_t>(value)
        );
    } else {
        // text longer than the buffer is cut
        (void)snprintf(
            progs_string_temporary,
            sizeof(progs_string_temporary),
            "%5.1f",
            static_cast<double>(value)
        );
    }
    progs_global_integer(OFFSET_RETURN) = progs_string_temporary - progs_strings;
}

static void builtin_absolute(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float value;
    value = progs_global_float(OFFSET_PARAMETER_0);
    progs_global_float(OFFSET_RETURN) = static_cast<float>(fabs(static_cast<double>(value)));
}

static void builtin_vector_to_string(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    // text longer than the buffer is cut
    (void)snprintf(
        progs_string_temporary,
        sizeof(progs_string_temporary),
        "'%5.1f %5.1f %5.1f'",
        static_cast<double>(progs_global_vector(OFFSET_PARAMETER_0)[0]),
        static_cast<double>(progs_global_vector(OFFSET_PARAMETER_0)[1]),
        static_cast<double>(progs_global_vector(OFFSET_PARAMETER_0)[2])
    );
    progs_global_integer(OFFSET_RETURN) = progs_string_temporary - progs_strings;
}

static void builtin_spawn(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    edict_t *edict;
    edict = edict_allocate();
    progs_return_edict_set(edict);
}

static void builtin_remove(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;

    edict = progs_global_edict(OFFSET_PARAMETER_0);
    edict_free(edict);
}

// entity (entity start, .string field, string match) find = #5;
static void builtin_find(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    int32_t entity_index;
    int32_t frame;
    char *string;
    char *name;
    edict_t *edict;

    entity_index = progs_global_edict_number(OFFSET_PARAMETER_0);
    frame = progs_global_integer(OFFSET_PARAMETER_1);
    string = progs_global_string(OFFSET_PARAMETER_2);
    assert_true(frame >= 0); // the field offset comes from the progs
    assert_true(frame < progs->entity_fields);
    if (!string) {
        progs_error_run("PF_Find: bad search string");
        return;
    }

    assert_true(server.edicts_count <= EDICTS_MAX);
    for (entity_index++; entity_index < server.edicts_count; entity_index++) {
        edict = edict_from_number(entity_index);
        if (edict->free) {
            continue;
        }
        name = edict_field_string(edict, frame);
        if (!name) {
            continue;
        }
        if (!strcmp(name, string)) {
            progs_return_edict_set(edict);
            return;
        }
    }

    progs_return_edict_set(server.edicts);
}

static void progs_empty_string_check(const char *string) {
    assert_true(string != nullptr);
    assert_true(progs_function_current != nullptr);

    if (string[0] <= ' ') {
        progs_error_run("Bad string");
    }
}

static void
builtin_file_precache(void) { // precache_file is only used to copy files with qcc, it does nothing
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    progs_global_integer(OFFSET_RETURN) = progs_global_integer(OFFSET_PARAMETER_0);
}

static void builtin_sound_precache(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;
    int32_t i;

    if (server.state != SERVER_STATE_LOADING) {
        progs_error_run("PF_Precache_*: Precache can only be done in spawn functions");
        return;
    }

    string = progs_global_string(OFFSET_PARAMETER_0);
    progs_global_integer(OFFSET_RETURN) = progs_global_integer(OFFSET_PARAMETER_0);
    progs_empty_string_check(string);
    if (host_error_state.pending) {
        return;
    }

    for (i = 0; i < SOUNDS_MAX; i++) {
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
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;
    int32_t i;

    if (server.state != SERVER_STATE_LOADING) {
        progs_error_run("PF_Precache_*: Precache can only be done in spawn functions");
        return;
    }

    string = progs_global_string(OFFSET_PARAMETER_0);
    progs_global_integer(OFFSET_RETURN) = progs_global_integer(OFFSET_PARAMETER_0);
    progs_empty_string_check(string);
    if (host_error_state.pending) {
        return;
    }

    for (i = 0; i < MODELS_MAX; i++) {
        if (!server.model_precache[i]) {
            server.model_precache[i] = string;
            server.models[i] = model_for_name(string, true);
            return;
        }
        if (!strcmp(server.model_precache[i], string)) {
            return;
        }
    }
    progs_error_run("PF_precache_model: overflow");
}

static void builtin_core_dump(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    edict_print_all();
}

static void builtin_trace_on(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    progs_trace = true;
}

static void builtin_trace_off(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    progs_trace = false;
}

static void builtin_entity_print(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_number_print(progs_global_edict_number(OFFSET_PARAMETER_0));
}

/*
===============
builtin_walk_move

float(float yaw, float dist) walkmove
===============
*/
static void builtin_walk_move(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    float yaw;
    float distance;
    vector_3_t move;
    function_disk_t *old_function;
    int32_t old_self;
    bool moved;

    edict = progs_to_edict(progs_global_variables->self);
    yaw = progs_global_float(OFFSET_PARAMETER_0);
    distance = progs_global_float(OFFSET_PARAMETER_1);

    if (!(static_cast<int32_t>(edict->v.flags) &
          (ENTITY_FLAG_ON_GROUND | ENTITY_FLAG_FLY | ENTITY_FLAG_SWIM))) {
        progs_global_float(OFFSET_RETURN) = 0;
        return;
    }

    yaw = static_cast<float>(static_cast<double>(yaw) * M_PI * 2 / 360);

    move[0] = static_cast<vector_component_t>(
        cos(static_cast<double>(yaw)) * static_cast<double>(distance)
    );
    move[1] = static_cast<vector_component_t>(
        sin(static_cast<double>(yaw)) * static_cast<double>(distance)
    );
    move[2] = 0;

    // save program state, because server_move_step may call other progs
    old_function = progs_function_current;
    old_self = progs_global_variables->self;

    moved = server_move_step(edict, move, true);
    if (host_error_state.pending) {
        return;
    }
    progs_global_float(OFFSET_RETURN) = static_cast<float>(moved);

    // restore program state
    progs_function_current = old_function;
    progs_global_variables->self = old_self;
}

/*
===============
builtin_drop_to_floor

void() droptofloor
===============
*/
static void builtin_drop_to_floor(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    edict_t *edict;
    vector_3_t end;
    trace_t trace;

    edict = progs_to_edict(progs_global_variables->self);

    vector_copy(edict->v.origin, end);
    end[2] -= 256;

    trace = server_move(edict->v.origin, edict->v.mins, edict->v.maxs, end, 0, edict);

    if (float_is_exactly(trace.fraction, 1) || trace.all_solid) {
        progs_global_float(OFFSET_RETURN) = 0;
    } else {
        vector_copy(trace.end_position, edict->v.origin);
        server_link_edict(edict, false);
        if (host_error_state.pending) {
            return;
        }
        edict->v.flags =
            static_cast<float>(static_cast<int32_t>(edict->v.flags) | ENTITY_FLAG_ON_GROUND);
        edict->v.groundentity = edict_to_progs(trace.entity);
        progs_global_float(OFFSET_RETURN) = 1;
    }
}

/*
===============
builtin_light_style_set

void(float style, string value) lightstyle
===============
*/
static void builtin_light_style_set(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    int32_t style;
    char *value;
    server_client_t *client;
    int32_t j;

    style = static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_0));
    value = progs_global_string(OFFSET_PARAMETER_1);

    // change the string in the server
    assert_true(style >= 0); // the style number comes from the progs
    assert_true(style < array_count(server.light_styles));
    server.light_styles[style] = value;

    // send message to all clients on this server
    if (server.state != SERVER_STATE_ACTIVE) {
        return;
    }

    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    for (j = 0, client = server_static.clients; j < server_static.clients_max; j++, client++) {
        if (client->active || client->spawned) {
            message_char_write(&client->message, SERVER_TO_CLIENT_LIGHT_STYLE);
            message_char_write(&client->message, style);
            message_string_write(&client->message, value);
        }
    }
}

static void builtin_round(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float value;
    value = progs_global_float(OFFSET_PARAMETER_0);
    if (value > 0) {
        progs_global_float(OFFSET_RETURN) =
            // Adding 0.5 and truncating is the original rounding; lround rounds negative halves differently.
            // NOLINTNEXTLINE(bugprone-incorrect-roundings)
            static_cast<float>(static_cast<int32_t>(static_cast<double>(value) + 0.5));
    } else {
        progs_global_float(OFFSET_RETURN) =
            static_cast<float>(static_cast<int32_t>(static_cast<double>(value) - 0.5));
    }
}

static void builtin_floor(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    progs_global_float(OFFSET_RETURN) =
        static_cast<float>(floor(static_cast<double>(progs_global_float(OFFSET_PARAMETER_0))));
}

static void builtin_ceiling(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    progs_global_float(OFFSET_RETURN) =
        static_cast<float>(ceil(static_cast<double>(progs_global_float(OFFSET_PARAMETER_0))));
}

/*
=============
builtin_bottom_check
=============
*/
static void builtin_bottom_check(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;

    edict = progs_global_edict(OFFSET_PARAMETER_0);

    progs_global_float(OFFSET_RETURN) = static_cast<float>(server_bottom_check(edict));
}

/*
=============
builtin_point_contents
=============
*/
static void builtin_point_contents(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    float *vertex;

    vertex = progs_global_vector(OFFSET_PARAMETER_0);

    progs_global_float(OFFSET_RETURN) = static_cast<float>(server_point_contents(vertex));
}

/*
=============
builtin_entity_next

entity nextent(entity)
=============
*/
static void builtin_entity_next(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    int32_t i;
    edict_t *edict;

    i = progs_global_edict_number(OFFSET_PARAMETER_0);
    for (int32_t step = 0; loop_iteration_check(true, step, EDICTS_MAX + 1); step++) {
        i++;
        if (i == server.edicts_count) {
            progs_return_edict_set(server.edicts);
            return;
        }
        edict = edict_from_number(i);
        if (!edict->free) {
            progs_return_edict_set(edict);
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
console_variable_t server_aim = {"sv_aim", "0.93"};

// Finds the damageable entity closest to the view direction that can be shot from start.
[[nodiscard]] static edict_t *builtin_aim_target_find(edict_t *edict, float *start) {
    assert_true(edict != nullptr);
    assert_true(start != nullptr);
    float best_distance = server_aim.value;
    edict_t *best_entity = nullptr;

    edict_t *check = edict_next(server.edicts);
    assert_true(server.edicts_count <= EDICTS_MAX);
    for (int32_t i = 1; i < server.edicts_count; i++, check = edict_next(check)) {
        if (!float_is_exactly(check->v.takedamage, DAMAGE_AIM)) {
            continue;
        }
        if (check == edict) {
            continue;
        }
        if (static_cast<bool>(team_play.value) && edict->v.team > 0 &&
            float_is_exactly(edict->v.team, check->v.team)) {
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
        // only the direction is needed, not the length
        (void)vector_normalize(direction);
        float distance = vector_dot(direction, progs_global_variables->v_forward);
        if (distance < best_distance) {
            continue; // to far to turn
        }
        trace_t trace = server_move(start, vector_3_origin, vector_3_origin, end, 0, edict);
        if (trace.entity == check) { // can shoot at this one
            best_distance = distance;
            best_entity = check;
        }
    }
    return best_entity;
}

static void builtin_aim(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);

    edict_t *edict = progs_global_edict(OFFSET_PARAMETER_0);
    (void)progs_global_float(OFFSET_PARAMETER_1);

    vector_3_t start;
    vector_copy(edict->v.origin, start);
    start[2] += 20;

    // try sending a trace straight
    vector_3_t direction;
    vector_copy(progs_global_variables->v_forward, direction);
    vector_3_t end;
    vector_multiply_add(start, 2048, direction, end);
    trace_t trace = server_move(start, vector_3_origin, vector_3_origin, end, 0, edict);
    if (trace.entity && float_is_exactly(trace.entity->v.takedamage, DAMAGE_AIM) &&
        (!static_cast<bool>(team_play.value) || edict->v.team <= 0 ||
         !float_is_exactly(edict->v.team, trace.entity->v.team))) {
        vector_copy(progs_global_variables->v_forward, progs_global_vector(OFFSET_RETURN));
        return;
    }

    // try all possible entities
    edict_t *best_entity = builtin_aim_target_find(edict, start);

    if (best_entity) {
        vector_subtract(best_entity->v.origin, edict->v.origin, direction);
        float distance = vector_dot(direction, progs_global_variables->v_forward);
        vector_scale(progs_global_variables->v_forward, distance, end);
        end[2] = direction[2];
        // only the direction is needed, not the length
        (void)vector_normalize(end);
        vector_copy(end, progs_global_vector(OFFSET_RETURN));
    } else {
        vector_copy(direction, progs_global_vector(OFFSET_RETURN));
    }
}

/*
==============
builtin_yaw_change

This was a major timewaster in progs, so it was converted to C
==============
*/
void builtin_yaw_change(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    edict_t *edict;
    float ideal;
    float current;
    float move;
    float speed;

    edict = progs_to_edict(progs_global_variables->self);
    current = angle_modulo(edict->v.angles[1]);
    ideal = edict->v.ideal_yaw;
    speed = edict->v.yaw_speed;

    if (float_is_exactly(current, ideal)) {
        return;
    }
    move = ideal - current;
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

    edict->v.angles[1] = angle_modulo(current + move);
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

[[nodiscard]] static sized_buffer_t *message_destination_get(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    int32_t entity_number;
    int32_t destination;
    edict_t *edict;

    destination = static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_0));
    switch (destination) {
        case MESSAGE_BROADCAST:
            return &server.datagram;

        case MESSAGE_ONE:
            edict = progs_to_edict(progs_global_variables->msg_entity);
            entity_number = edict_to_number(edict);
            if (entity_number < 1 || entity_number > server_static.clients_max) {
                progs_error_run("WriteDest: not a client");
                return NULL;
            }
            return &server_static.clients[entity_number - 1].message;

        case MESSAGE_ALL:
            return &server.reliable_datagram;

        case MESSAGE_INITIALIZE:
            return &server.signon;

        default:
            progs_error_run("WriteDest: bad destination");
            return NULL;
    }

    return NULL;
}

static void builtin_byte_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_byte_write(destination, static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_1)));
}

static void builtin_char_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_char_write(destination, static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_1)));
}

static void builtin_short_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_short_write(destination, static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_1)));
}

static void builtin_long_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_long_write(destination, static_cast<int32_t>(progs_global_float(OFFSET_PARAMETER_1)));
}

static void builtin_angle_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_angle_write(destination, progs_global_float(OFFSET_PARAMETER_1));
}

static void builtin_coordinate_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_coordinate_write(destination, progs_global_float(OFFSET_PARAMETER_1));
}

static void builtin_string_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_string_write(destination, progs_global_string(OFFSET_PARAMETER_1));
}

static void builtin_entity_write(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    sized_buffer_t *destination = message_destination_get();
    if (host_error_state.pending) {
        return;
    }
    message_short_write(destination, progs_global_edict_number(OFFSET_PARAMETER_1));
}

//=============================================================================

static void builtin_static_make(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    int32_t i;

    edict = progs_global_edict(OFFSET_PARAMETER_0);

    message_byte_write(&server.signon, SERVER_TO_CLIENT_SPAWN_STATIC);

    message_byte_write(&server.signon, server_model_index(progs_string_get(edict->v.model)));

    message_byte_write(&server.signon, static_cast<int32_t>(edict->v.frame));
    message_byte_write(&server.signon, static_cast<int32_t>(edict->v.colormap));
    message_byte_write(&server.signon, static_cast<int32_t>(edict->v.skin));
    for (i = 0; i < 3; i++) {
        message_coordinate_write(&server.signon, edict->v.origin[i]);
        message_angle_write(&server.signon, edict->v.angles[i]);
    }

    // throw the entity away now
    edict_free(edict);
}

//=============================================================================

/*
==============
builtin_spawn_parameters_set
==============
*/
static void builtin_spawn_parameters_set(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    edict_t *edict;
    int32_t i;
    server_client_t *client;

    edict = progs_global_edict(OFFSET_PARAMETER_0);
    i = edict_to_number(edict);
    if (i < 1 || i > server_static.clients_max) {
        progs_error_run("Entity is not a client");
        return;
    }

    // copy spawn parms out of the server_client_t
    client = server_static.clients + (i - 1);

    for (i = 0; i < SPAWN_PARAMETERS_COUNT; i++) {
        // parm1 to parm16 are consecutive floats in the progs.dat globals layout.
        // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
        (&progs_global_variables->parm1)[i] = client->spawn_parameters[i];
    }
}

/*
==============
builtin_level_change
==============
*/
static void builtin_level_change(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(progs_argument_count >= 0 && progs_argument_count <= PARAMETERS_MAX);
    char *string;

    // make sure we don't issue two changelevels
    if (server_static.change_level_issued) {
        return;
    }
    server_static.change_level_issued = true;

    string = progs_global_string(OFFSET_PARAMETER_0);
    command_buffer_text_add(string_format_temporary("changelevel %s\n", string));
}

static void builtin_unimplemented(void) {
    assert_true(progs_function_current != nullptr);
    assert_true(server.edicts != nullptr);
    progs_error_run("unimplemented bulitin");
}

static void progs_call_builtin_entity(int32_t number) {
    assert_true(number >= 0);
    assert_true(number < PROGS_BUILTINS_COUNT);
    switch (number) {
        case 5:
            builtin_unimplemented();
            break;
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
            break;
        case 11:
            builtin_object_error();
            break;
        case 12:
            builtin_vector_length();
            break;
        case 13:
            builtin_vector_to_yaw();
            break;
        case 14:
            builtin_spawn();
            break;
        case 15:
            builtin_remove();
            break;
        default:
            progs_error_run("Bad builtin call number");
    }
}

static void progs_call_builtin_print(int32_t number) {
    assert_true(number >= 16);
    assert_true(number < PROGS_BUILTINS_COUNT);
    switch (number) {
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
        case 30:
            builtin_trace_off();
            break;
        case 31:
            builtin_entity_print();
            break;
        default:
            progs_error_run("Bad builtin call number");
    }
}

static void progs_call_builtin_world(int32_t number) {
    assert_true(number >= 32);
    assert_true(number < PROGS_BUILTINS_COUNT);
    switch (number) {
        case 32:
            builtin_walk_move();
            break;
        case 39:
            builtin_unimplemented();
            break;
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
        case 40:
            builtin_bottom_check();
            break;
        case 41:
            builtin_point_contents();
            break;
        case 43:
            builtin_absolute();
            break;
        case 44:
            builtin_aim();
            break;
        case 45:
            builtin_console_variable();
            break;
        case 46:
            builtin_local_command();
            break;
        case 47:
            builtin_entity_next();
            break;
        default:
            progs_error_run("Bad builtin call number");
    }
}

static void progs_call_builtin_message(int32_t number) {
    assert_true(number >= 48);
    assert_true(number < PROGS_BUILTINS_COUNT);
    switch (number) {
        case 50:
            builtin_unimplemented();
            break;
        case 48:
            builtin_particle();
            break;
        case 49:
            builtin_yaw_change();
            break;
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
            progs_error_run("Bad builtin call number");
    }
}

static void progs_call_builtin_level(int32_t number) {
    assert_true(number >= 64);
    assert_true(number < PROGS_BUILTINS_COUNT);
    switch (number) {
        case 71:
            builtin_unimplemented();
            break;
        case 67:
            server_goal_move_to();
            break;
        case 77:
            builtin_file_precache();
            break;
        case 69:
            builtin_static_make();
            break;
        case 70:
            builtin_level_change();
            break;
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
        case 78:
            builtin_spawn_parameters_set();
            break;
        default:
            progs_error_run("Bad builtin call number");
    }
}

// QuakeC builtin #num, as the progs call it. The numbers are the ones qcc
// compiles in.
void progs_call_builtin(int32_t number) {
    assert_true(number > 0);
    assert_true(number < PROGS_BUILTINS_COUNT);
    if (number < 16) {
        progs_call_builtin_entity(number);
    } else if (number < 32) {
        progs_call_builtin_print(number);
    } else if (number < 48) {
        progs_call_builtin_world(number);
    } else if (number < 64) {
        progs_call_builtin_message(number);
    } else {
        progs_call_builtin_level(number);
    }
}

const int32_t PROGS_BUILTINS_COUNT = 79;
