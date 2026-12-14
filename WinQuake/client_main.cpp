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
// client_main.cpp  -- client main loop

#include "quake_definitions.h"

// we need to declare some mouse variables here, because the menu system
// references them even when on a unix system.

// these two are not intended to be set directly
console_variable_t client_name = {"_cl_name", "player", true};
console_variable_t client_color = {"_cl_color", "0", true};

console_variable_t client_show_network = {"cl_shownet", "0"}; // can be 0, 1, or 2
console_variable_t client_no_interpolation = {"cl_nolerp", "0"};

console_variable_t look_spring = {"lookspring", "0", true};
console_variable_t look_strafe = {"lookstrafe", "0", true};
console_variable_t sensitivity = {"sensitivity", "3", true};

console_variable_t mouse_pitch = {"m_pitch", "0.022", true};
console_variable_t mouse_yaw = {"m_yaw", "0.022", true};
console_variable_t mouse_forward = {"m_forward", "1", true};
console_variable_t mouse_side = {"m_side", "0.8", true};

client_static_t client_static;
client_state_t client_state;
// FIXME: put these on hunk?
entity_fragment_t client_entity_fragments[ENTITY_FRAGMENTS_MAX];
client_entity_t client_entities[EDICTS_MAX];
client_entity_t client_static_entities[STATIC_ENTITIES_MAX];
light_style_t client_light_style[LIGHT_STYLES_MAX];
dynamic_light_t client_dynamic_lights[DYNAMIC_LIGHTS_MAX];

int32_t client_visible_edicts_count;
client_entity_t *client_visible_edicts[VISIBLE_EDICTS_MAX];

/*
=====================
client_state_clear

=====================
*/
void client_state_clear(void) {
    assert_true(client_static.message.data != nullptr);
    assert_true(client_static.message.size_max > 0);

    int32_t i;

    if (!server.active) {
        host_memory_clear();
    }

    // wipe the entire client_state structure
    // the returned destination is already known
    (void)memset(&client_state, 0, sizeof(client_state));

    sized_buffer_clear(&client_static.message);

    // clear other arrays
    // the returned destination is already known
    (void)memset(client_entity_fragments, 0, sizeof(client_entity_fragments));
    // the returned destination is already known
    (void)memset(client_entities, 0, sizeof(client_entities));
    // the returned destination is already known
    (void)memset(client_dynamic_lights, 0, sizeof(client_dynamic_lights));
    // the returned destination is already known
    (void)memset(client_light_style, 0, sizeof(client_light_style));
    // the returned destination is already known
    (void)memset(client_temporary_entities, 0, sizeof(client_temporary_entities));
    // the returned destination is already known
    (void)memset(client_beams, 0, sizeof(client_beams));

    //
    // allocate the efrags and chain together into a free list
    //
    client_state.free_entity_fragments = client_entity_fragments;
    for (i = 0; i < ENTITY_FRAGMENTS_MAX - 1; i++) {
        client_state.free_entity_fragments[i].entity_next =
            &client_state.free_entity_fragments[i + 1];
    }
    client_state.free_entity_fragments[i].entity_next = NULL;
}

/*
=====================
client_disconnect

Sends a disconnect message to the server
This is also called on host_error_raise, so it shouldn't cause any errors
=====================
*/
// Everything client_disconnect does before it shuts the local server down.
// Returns true if the local server is to be shut down now.
[[nodiscard]] static bool client_disconnect_network(void) {
    assert_true(client_static.message.data != nullptr);
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );

    bool shutdown_server = false;

    // stop sounds (especially looping!)
    sound_all_stop(true);

    // bring the console down and fade the colors back to normal
    //	screen_console_bring_down ();

    // if running a local server, shut it down
    if (client_static.demo_playback) {
        client_playback_stop();
    } else if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
        if (client_static.demo_recording) {
            client_stop_command();
        }

        console_debug_printf("Sending clc_disconnect\n");
        sized_buffer_clear(&client_static.message);
        message_byte_write(&client_static.message, CLIENT_TO_SERVER_DISCONNECT);
        // an unreliable message that is lost is not retried
        (void)network_unreliable_message_send(
            client_static.network_connection, &client_static.message
        );
        sized_buffer_clear(&client_static.message);
        network_close(client_static.network_connection);

        client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;
        shutdown_server = server.active;
    }
    return shutdown_server;
}

static void client_disconnect_finish(void) {
    assert_true(client_static.signon >= 0);
    assert_true(client_static.signon <= SIGNONS);

    client_static.demo_playback = client_static.timedemo = false;
    client_static.signon = 0;
}

// Disconnects without shutting the local server down: host_server_shutdown
// calls this once it has cleared server.active, which is what client_disconnect did
// when it called back into it.  This keeps the two from recursing.
void client_disconnect_client(void) {
    assert_true(client_static.message.data != nullptr);
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );

    if (client_disconnect_network()) {
        system_error("CL_DisconnectClient: the server is still active");
    }
    client_disconnect_finish();
}

void client_disconnect(void) {
    assert_true(client_static.message.data != nullptr);
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );

    if (client_disconnect_network()) {
        host_server_shutdown(false);
        if (host_error_state.pending) {
            return;
        }
    }
    client_disconnect_finish();
}

void client_disconnect_command(void) {
    assert_true(client_static.message.data != nullptr);
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );

    client_disconnect();
    if (host_error_state.pending) {
        return;
    }
    if (server.active) {
        host_server_shutdown(false);
    }
}

/*
=====================
client_connection_establish

Host should be either "local" or a net address to be passed on
=====================
*/
void client_connection_establish(const char *host) {
    assert_true(client_static.message.data != nullptr);
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );
    assert_true(client_static.demo_number >= -1);

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return;
    }

    if (client_static.demo_playback) {
        return;
    }

    client_disconnect();
    if (host_error_state.pending) {
        return;
    }

    client_static.network_connection = network_connect(host);
    if (!client_static.network_connection) {
        host_error_raise("CL_Connect: connect failed\n");
        return;
    }
    console_debug_printf("CL_EstablishConnection: connected to %s\n", host);

    client_static.demo_number = -1; // not in the demo loop now
    client_static.state = CLIENT_CONNECTION_STATE_CONNECTED;
    client_static.signon = 0; // need all the signon messages before playing
}

/*
=====================
client_signon_reply

An SERVER_TO_CLIENT_SIGNON_NUMBER has been received, perform a client side setup
=====================
*/
void client_signon_reply(void) {
    assert_true(client_static.signon >= 0);
    assert_true(client_static.message.data != nullptr);

    char string[8192];

    console_debug_printf("CL_SignonReply: %i\n", client_static.signon);

    switch (client_static.signon) {
        case 1:
            message_byte_write(&client_static.message, CLIENT_TO_SERVER_STRING_COMMAND);
            message_string_write(&client_static.message, "prespawn");
            break;

        case 2:
            message_byte_write(&client_static.message, CLIENT_TO_SERVER_STRING_COMMAND);
            message_string_write(
                &client_static.message, string_format_temporary("name \"%s\"\n", client_name.string)
            );

            message_byte_write(&client_static.message, CLIENT_TO_SERVER_STRING_COMMAND);
            message_string_write(
                &client_static.message,
                string_format_temporary(
                    "color %i %i\n",
                    (static_cast<int32_t>(client_color.value)) >> 4,
                    (static_cast<int32_t>(client_color.value)) & 15
                )
            );

            message_byte_write(&client_static.message, CLIENT_TO_SERVER_STRING_COMMAND);
            // the text is truncated to fit the buffer
            (void)snprintf(string, sizeof(string), "spawn %s", client_static.spawn_parameters);
            message_string_write(&client_static.message, string);
            break;

        case 3:
            message_byte_write(&client_static.message, CLIENT_TO_SERVER_STRING_COMMAND);
            message_string_write(&client_static.message, "begin");
            cache_report(); // print remaining memory
            break;

        case 4:
            screen_loading_plaque_end(); // allow normal screen updates
            break;
        default:
            break;
    }
}

/*
=====================
client_demo_next

Called to play the next demo in the demo loop
=====================
*/
void client_demo_next(void) {
    char string[1024];

    if (client_static.demo_number == -1) {
        return; // don't play demos
    }

    screen_loading_plaque_begin();

    if (!client_static.demos[client_static.demo_number][0] ||
        client_static.demo_number == DEMOS_MAX) {
        client_static.demo_number = 0;
        if (!client_static.demos[client_static.demo_number][0]) {
            console_printf("No demos listed with startdemos\n");
            client_static.demo_number = -1;
            return;
        }
    }

    assert_true(client_static.demo_number >= 0);
    assert_true(client_static.demo_number < array_count(client_static.demos));
    // the text is truncated to fit the buffer
    (void)snprintf(
        string, sizeof(string), "playdemo %s\n", client_static.demos[client_static.demo_number]
    );
    command_buffer_text_insert(string);
    client_static.demo_number++;
}

/*
==============
client_entities_print_command
==============
*/
void client_entities_print_command(void) {
    assert_true(client_state.entities_count >= 0);
    assert_true(client_state.entities_count <= EDICTS_MAX);

    client_entity_t *entity;
    int32_t i;

    for (i = 0, entity = client_entities; i < client_state.entities_count; i++, entity++) {
        console_printf("%3i:", i);
        if (!entity->model) {
            console_printf("EMPTY\n");
            continue;
        }
        console_printf(
            "%s:%2i  (%5.1f,%5.1f,%5.1f) [%5.1f %5.1f %5.1f]\n",
            entity->model->name,
            entity->frame,
            static_cast<double>(entity->origin[0]),
            static_cast<double>(entity->origin[1]),
            static_cast<double>(entity->origin[2]),
            static_cast<double>(entity->angles[0]),
            static_cast<double>(entity->angles[1]),
            static_cast<double>(entity->angles[2])
        );
    }
}

/*
===============
palette_set

Debugging tool, just flashes the screen
===============
*/
static void palette_set(int32_t /* i */) {
    assert_true(client_visible_edicts_count >= 0);
    assert_true(client_visible_edicts_count <= VISIBLE_EDICTS_MAX);
}

/*
===============
client_dynamic_light_allocate

===============
*/
[[nodiscard]] dynamic_light_t *client_dynamic_light_allocate(int32_t key) {
    int32_t i;
    dynamic_light_t *light;

    // first look for an exact key match
    if (key) {
        light = client_dynamic_lights;
        for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, light++) {
            if (light->key == key) {
                // the returned destination is already known
                (void)memset(light, 0, sizeof(*light));
                light->key = key;
                assert_true(light >= client_dynamic_lights);
                assert_true(light < client_dynamic_lights + DYNAMIC_LIGHTS_MAX);
                return light;
            }
        }
    }

    // then look for anything else
    light = client_dynamic_lights;
    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, light++) {
        if (static_cast<double>(light->die) < client_state.time) {
            // the returned destination is already known
            (void)memset(light, 0, sizeof(*light));
            light->key = key;
            assert_true(light >= client_dynamic_lights);
            assert_true(light < client_dynamic_lights + DYNAMIC_LIGHTS_MAX);
            return light;
        }
    }

    light = &client_dynamic_lights[0];
    // the returned destination is already known
    (void)memset(light, 0, sizeof(*light));
    light->key = key;
    assert_true(light >= client_dynamic_lights);
    assert_true(light < client_dynamic_lights + DYNAMIC_LIGHTS_MAX);
    return light;
}

/*
===============
client_lights_decay

===============
*/
void client_lights_decay(void) {
    assert_true(__builtin_isfinite(client_state.time) != 0);
    assert_true(__builtin_isfinite(client_state.old_time) != 0);

    int32_t i;
    dynamic_light_t *light;
    float time;

    time = static_cast<float>(client_state.time - client_state.old_time);

    light = client_dynamic_lights;
    for (i = 0; i < DYNAMIC_LIGHTS_MAX; i++, light++) {
        if (static_cast<double>(light->die) < client_state.time ||
            !static_cast<bool>(light->radius)) {
            continue;
        }

        light->radius -= time * light->decay;
        if (light->radius < 0) {
            light->radius = 0;
        }
    }
}

/*
===============
client_interpolation_point

Determines the fraction between the last two messages that the objects
should be put at.
===============
*/
[[nodiscard]] static float client_interpolation_point(void) {
    assert_true(__builtin_isfinite(client_state.message_time[0]) != 0);
    assert_true(__builtin_isfinite(client_state.message_time[1]) != 0);

    float value;
    float fraction;

    value = static_cast<float>(client_state.message_time[0] - client_state.message_time[1]);

    if (!static_cast<bool>(value) || static_cast<bool>(client_no_interpolation.value) ||
        client_static.timedemo || server.active) {
        client_state.time = client_state.message_time[0];
        return 1;
    }

    if (static_cast<double>(value) > 0.1) { // dropped packet, or start of demo
        client_state.message_time[1] = client_state.message_time[0] - 0.1;
        value = static_cast<float>(0.1);
    }
    fraction = static_cast<float>(
        (client_state.time - client_state.message_time[1]) / static_cast<double>(value)
    );
    //console_printf ("frac: %f\n",frac);
    if (fraction < 0) {
        if (static_cast<double>(fraction) < -0.01) {
            palette_set(1);
            client_state.time = client_state.message_time[1];
            //				console_printf ("low frac\n");
        }
        fraction = 0;
    } else if (fraction > 1) {
        if (static_cast<double>(fraction) > 1.01) {
            palette_set(2);
            client_state.time = client_state.message_time[0];
            //				console_printf ("high frac\n");
        }
        fraction = 1;
    } else {
        palette_set(0);
    }

    return fraction;
}

/*
===============
client_entities_relink
===============
*/
// Interpolates the origin and angles of an entity between the last two server messages.
static void client_entity_interpolate(client_entity_t *entity, float fraction) {
    assert_true(entity != nullptr);
    assert_true(fraction >= 0.0F && fraction <= 1.0F);
    if (entity->force_link) { // the entity was not updated in the last message
        // so move to the final spot
        vector_copy(entity->message_origins[0], entity->origin);
        vector_copy(entity->message_angles[0], entity->angles);
        return;
    }
    // if the delta is large, assume a teleport and don't lerp
    float value = fraction;
    vector_3_t delta;
    for (int32_t j = 0; j < 3; j++) {
        delta[j] = entity->message_origins[0][j] - entity->message_origins[1][j];
        if (delta[j] > 100 || delta[j] < -100) {
            value = 1; // assume a teleportation, not a motion
        }
    }

    // interpolate the origin and angles
    for (int32_t j = 0; j < 3; j++) {
        entity->origin[j] = entity->message_origins[1][j] + value * delta[j];

        float distance = entity->message_angles[0][j] - entity->message_angles[1][j];
        if (distance > 180) {
            distance -= 360;
        } else if (distance < -180) {
            distance += 360;
        }
        entity->angles[j] = entity->message_angles[1][j] + value * distance;
    }
}

// Adds the dynamic light an entity's effect bits ask for.
static void client_entity_effect_lights_add(client_entity_t *entity, int32_t entity_number) {
    assert_true(entity != nullptr);
    assert_true(entity_number >= 0 && entity_number < EDICTS_MAX);
    if (entity->effects & EFFECT_MUZZLE_FLASH) {
        vector_3_t forward;
        vector_3_t right;
        vector_3_t up;

        dynamic_light_t *light = client_dynamic_light_allocate(entity_number);
        vector_copy(entity->origin, light->origin);
        light->origin[2] += 16;
        angle_vectors(entity->angles, forward, right, up);

        vector_multiply_add(light->origin, 18, forward, light->origin);
        light->radius = static_cast<float>(200 + (random_integer() & 31));
        light->light_min = 32;
        light->die = static_cast<float>(client_state.time + 0.1);
    }
    if (entity->effects & EFFECT_BRIGHT_LIGHT) {
        dynamic_light_t *light = client_dynamic_light_allocate(entity_number);
        vector_copy(entity->origin, light->origin);
        light->origin[2] += 16;
        light->radius = static_cast<float>(400 + (random_integer() & 31));
        light->die = static_cast<float>(client_state.time + 0.001);
    }
    if (entity->effects & EFFECT_DIM_LIGHT) {
        dynamic_light_t *light = client_dynamic_light_allocate(entity_number);
        vector_copy(entity->origin, light->origin);
        light->radius = static_cast<float>(200 + (random_integer() & 31));
        light->die = static_cast<float>(client_state.time + 0.001);
    }
}

// Leaves the trail that the model flags of an entity ask for.
static void
client_entity_trail_add(client_entity_t *entity, float *old_origin, int32_t entity_number) {
    assert_true(entity != nullptr && old_origin != nullptr);
    assert_true(entity_number >= 0 && entity_number < EDICTS_MAX);
    if (entity->model->flags & EFFECT_GIB) {
        render_rocket_trail(old_origin, entity->origin, 2);
    } else if (entity->model->flags & EFFECT_ZOMBIE_GIB) {
        render_rocket_trail(old_origin, entity->origin, 4);
    } else if (entity->model->flags & EFFECT_TRACER) {
        render_rocket_trail(old_origin, entity->origin, 3);
    } else if (entity->model->flags & EFFECT_TRACER_2) {
        render_rocket_trail(old_origin, entity->origin, 5);
    } else if (entity->model->flags & EFFECT_ROCKET) {
        render_rocket_trail(old_origin, entity->origin, 0);
        dynamic_light_t *light = client_dynamic_light_allocate(entity_number);
        vector_copy(entity->origin, light->origin);
        light->radius = 200;
        light->die = static_cast<float>(client_state.time + 0.01);
    } else if (entity->model->flags & EFFECT_GRENADE) {
        render_rocket_trail(old_origin, entity->origin, 1);
    } else if (entity->model->flags & EFFECT_TRACER_3) {
        render_rocket_trail(old_origin, entity->origin, 6);
    }
}

// Interpolates the player's velocity and, in demos, the view angles.
static void client_view_interpolate(float fraction) {
    assert_true(fraction >= 0.0F && fraction <= 1.0F);
    assert_true(client_state.entities_count >= 0);
    for (int32_t i = 0; i < 3; i++) {
        client_state.velocity[i] =
            client_state.message_velocity[1][i] +
            fraction * (client_state.message_velocity[0][i] - client_state.message_velocity[1][i]);
    }

    if (client_static.demo_playback) {
        // interpolate the angles
        for (int32_t j = 0; j < 3; j++) {
            float distance =
                client_state.message_view_angles[0][j] - client_state.message_view_angles[1][j];
            if (distance > 180) {
                distance -= 360;
            } else if (distance < -180) {
                distance += 360;
            }
            client_state.view_angles[j] =
                client_state.message_view_angles[1][j] + fraction * distance;
        }
    }
}

static void client_entities_relink(void) {
    assert_true(client_state.entities_count >= 0);
    assert_true(client_state.entities_count <= EDICTS_MAX);

    // determine partial update time
    float fraction = client_interpolation_point();

    client_visible_edicts_count = 0;

    client_view_interpolate(fraction); // interpolate player info

    float bob_rotation = angle_modulo(static_cast<float>(100 * client_state.time));

    // start on the entity after the world
    client_entity_t *entity = client_entities + 1;
    for (int32_t i = 1; i < client_state.entities_count; i++, entity++) {
        if (!entity->model) { // empty slot
            if (entity->force_link) {
                render_entity_fragments_remove(entity); // just became empty
            }
            continue;
        }

        // if the object wasn't included in the last packet, remove it
        if (!float_is_exactly(entity->message_time, client_state.message_time[0])) {
            entity->model = NULL;
            continue;
        }

        vector_3_t old_origin;
        vector_copy(entity->origin, old_origin);

        client_entity_interpolate(entity, fraction);

        // rotate binary objects locally
        if (entity->model->flags & EFFECT_ROTATE) {
            entity->angles[1] = bob_rotation;
        }

        if (entity->effects & EFFECT_BRIGHT_FIELD) {
            render_entity_particles(entity);
        }
        client_entity_effect_lights_add(entity, i);

        client_entity_trail_add(entity, old_origin, i);

        entity->force_link = false;

        if (i == client_state.view_entity && !static_cast<bool>(chase_active.value)) {
            continue;
        }

        if (client_visible_edicts_count < VISIBLE_EDICTS_MAX) {
            client_visible_edicts[client_visible_edicts_count] = entity;
            client_visible_edicts_count++;
        }
    }
}

/*
===============
client_server_read

Read all incoming data from the server
===============
*/
[[nodiscard]] int32_t client_server_read(void) {
    assert_true(client_static.state == CLIENT_CONNECTION_STATE_CONNECTED);
    assert_true(__builtin_isfinite(host_frame_time) != 0);

    int32_t result;

    client_state.old_time = client_state.time;
    client_state.time += host_frame_time;

    int32_t iteration = 0;
    for (; iteration < NETWORK_MESSAGES_PER_CALL_MAX; iteration++) {
        result = client_message_get();
        if (result == -1) {
            host_error_raise("CL_ReadFromServer: lost server connection");
            return 0;
        }
        if (!result) {
            break;
        }

        client_state.last_received_message = static_cast<float>(real_time);
        client_server_message_parse();
        if (host_error_state.pending) {
            return 0;
        }
        if (client_static.state != CLIENT_CONNECTION_STATE_CONNECTED) {
            break;
        }
    }
    assert_true(iteration < NETWORK_MESSAGES_PER_CALL_MAX);

    if (static_cast<bool>(client_show_network.value)) {
        console_printf("\n");
    }

    client_entities_relink();
    client_temporary_entities_update();

    //
    // bring the links up to date
    //
    return 0;
}

/*
=================
client_command_send
=================
*/
void client_command_send(void) {
    assert_true(client_static.message.data != nullptr);
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );
    assert_true(client_static.signon >= 0);

    user_command_t command;

    if (client_static.state != CLIENT_CONNECTION_STATE_CONNECTED) {
        return;
    }

    if (client_static.signon == SIGNONS) {
        // get basic movement from keyboard
        client_move_base(&command);

        // allow mice or other external controllers to add to the move
        input_move(&command);

        // send the unreliable message
        client_move_send(&command);
        if (host_error_state.pending) {
            return;
        }
    }

    if (client_static.demo_playback) {
        sized_buffer_clear(&client_static.message);
        return;
    }

    // send the reliable message
    if (!client_static.message.size_current) {
        return; // no message at all
    }

    if (!network_can_send_message(client_static.network_connection)) {
        console_debug_printf("CL_WriteToServer: can't send\n");
        return;
    }

    if (network_message_send(client_static.network_connection, &client_static.message) == -1) {
        host_error_raise("CL_WriteToServer: lost server connection");
        return;
    }

    sized_buffer_clear(&client_static.message);
}

/*
=================
client_initialize
=================
*/
void client_initialize(void) {
    assert_true(client_static.message.data == nullptr);
    assert_true(client_state.entities_count == 0);

    sized_buffer_allocate(&client_static.message, 1024);

    client_input_initialize();
    client_temporary_entities_initialize();

    //
    // register our commands
    //
    console_variable_register(&client_name);
    console_variable_register(&client_color);
    console_variable_register(&client_up_speed);
    console_variable_register(&client_forward_speed);
    console_variable_register(&client_back_speed);
    console_variable_register(&client_side_speed);
    console_variable_register(&client_move_speed_key);
    console_variable_register(&client_yaw_speed);
    console_variable_register(&client_pitch_speed);
    console_variable_register(&client_angle_speed_key);
    console_variable_register(&client_show_network);
    console_variable_register(&client_no_interpolation);
    console_variable_register(&look_spring);
    console_variable_register(&look_strafe);
    console_variable_register(&sensitivity);

    console_variable_register(&mouse_pitch);
    console_variable_register(&mouse_yaw);
    console_variable_register(&mouse_forward);
    console_variable_register(&mouse_side);

    //	console_variable_register (&client_auto_fire);

    command_add("entities", COMMAND_CLIENT_ENTITIES_PRINT_COMMAND);
    command_add("disconnect", COMMAND_CLIENT_DISCONNECT_COMMAND);
    command_add("record", COMMAND_CLIENT_RECORD_COMMAND);
    command_add("stop", COMMAND_CLIENT_STOP_COMMAND);
    command_add("playdemo", COMMAND_CLIENT_DEMO_PLAY_COMMAND);
    command_add("timedemo", COMMAND_CLIENT_TIMEDEMO_COMMAND);
}
