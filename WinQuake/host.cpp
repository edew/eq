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
// host.cpp -- coordinates spawning and killing of local servers

#include "quake_definitions.h"
#include "simulator_link.h"
#include "render_local.h"

/*

A server can allways be started, even if the system started out as a client
to a remote system.

A client can NOT be started if the system started as a dedicated server.

Memory is cleared / released when a server or client begins, not when they end.

*/

quake_parameters_t host_parameters;

bool host_initialized; // true if into command execution

double host_frame_time;
double host_time;
double real_time;            // without any filtering or bounding
static double real_time_old; // last frame run
int32_t host_frame_count;

static int32_t host_hunk_level;

int32_t minimum_memory;

server_client_t *host_client; // current client

host_error_state_t host_error_state;

uint8_t *host_base_palette;
uint8_t *host_color_map;

static console_variable_t host_frame_rate = {"host_framerate", "0"}; // set for slow motion
static console_variable_t host_speeds = {"host_speeds", "0"};        // set for running times

console_variable_t system_tick_rate = {"sys_ticrate", "0.05"};
static console_variable_t server_profile = {"serverprofile", "0"};

console_variable_t frag_limit = {"fraglimit", "0", false, true};
console_variable_t time_limit = {"timelimit", "0", false, true};
console_variable_t team_play = {"teamplay", "0", false, true};

static console_variable_t same_level = {"samelevel", "0"};
static console_variable_t no_exit = {"noexit", "0", false, true};

console_variable_t developer = {"developer", "0"};

console_variable_t skill = {"skill", "1"};           // 0 - 3
console_variable_t deathmatch = {"deathmatch", "0"}; // 0, 1, or 2
console_variable_t cooperative = {"coop", "0"};      // 0 or 1

console_variable_t pausable = {"pausable", "1"};

static console_variable_t temporary_1 = {"temp1", "0"};

/*
================
host_game_end

Records a pending error and returns. The caller must return too, all the way
up to host_frame_once, which clears it.
================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void host_game_end(const char *message, ...) {
    assert_true(message != nullptr);
    assert_true(message[0] != 0);

    va_list argument_pointer;

    if (host_error_state.pending) {
        system_error("Host_EndGame: an error is already pending");
    }

    va_start(argument_pointer, message);
    // text longer than the buffer is cut
    (void)vsnprintf(
        host_error_state.message, sizeof(host_error_state.message), message, argument_pointer
    );
    va_end(argument_pointer);
    console_debug_printf("Host_EndGame: %s\n", host_error_state.message);

    if (server.active) {
        host_server_shutdown(false);
        if (host_error_state.pending) {
            return; // an error inside the shutdown replaced this one
        }
    }

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        system_error("Host_EndGame: %s\n", host_error_state.message); // dedicated servers exit
    }

    if (client_static.demo_number != -1) {
        client_demo_next();
    } else {
        client_disconnect();
    }
    if (host_error_state.pending) {
        return;
    }

    host_error_state.pending = true;
    assert_true(host_error_state.message[array_count(host_error_state.message) - 1] == 0);
}

/*
================
host_error_raise

This shuts down both the client and server, records a pending error and
returns. The caller must return too, all the way up to host_frame_once.
================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void host_error_raise(const char *error, ...) {
    assert_true(error != nullptr);
    assert_true(error[0] != 0);

    va_list argument_pointer;
    static bool in_error = false;

    if (in_error) {
        system_error("Host_Error: recursively entered");
    }
    if (host_error_state.pending) {
        system_error("Host_Error: an error is already pending");
    }
    in_error = true;

    screen_loading_plaque_end(); // reenable screen updates

    va_start(argument_pointer, error);
    // text longer than the buffer is cut
    (void)vsnprintf(
        host_error_state.message, sizeof(host_error_state.message), error, argument_pointer
    );
    va_end(argument_pointer);
    console_printf("Host_Error: %s\n", host_error_state.message);

    if (server.active) {
        host_server_shutdown(false);
    }

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        system_error("Host_Error: %s\n", host_error_state.message); // dedicated servers exit
    }

    client_disconnect();
    client_static.demo_number = -1;

    in_error = false;

    host_error_state.pending = true;
    assert_true(host_error_state.message[array_count(host_error_state.message) - 1] == 0);
    assert_true(client_static.demo_number == -1);
}

/*
================
host_max_clients_find
================
*/
static void host_max_clients_find(void) {
    int32_t i;

    // runs once, before the clients are allocated
    assert_true(server_static.clients == nullptr);
    assert_true(command_line_argument_count >= 0);

    server_static.clients_max = 1;

    i = argument_find("-dedicated");
    if (i) {
        client_static.state = CLIENT_CONNECTION_STATE_DEDICATED;
        if (i != (command_line_argument_count - 1)) {
            assert_true((i + 1) >= 0);
            assert_true((i + 1) < array_count(command_line_argument_values));
            server_static.clients_max = string_to_integer(command_line_argument_values[i + 1]);
        } else {
            server_static.clients_max = 8;
        }
    } else {
        client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;
    }

    i = argument_find("-listen");
    if (i) {
        if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
            system_error("Only one of -dedicated or -listen can be specified");
        }
        if (i != (command_line_argument_count - 1)) {
            server_static.clients_max = string_to_integer(command_line_argument_values[i + 1]);
        } else {
            server_static.clients_max = 8;
        }
    }
    if (server_static.clients_max < 1) {
        server_static.clients_max = 8;
    } else if (server_static.clients_max > SCOREBOARD_MAX) {
        server_static.clients_max = SCOREBOARD_MAX;
    }

    assert_true(server_static.clients_max >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    server_static.clients_max_limit = server_static.clients_max;
    if (server_static.clients_max_limit < 4) {
        server_static.clients_max_limit = 4;
    }
    server_static.clients = static_cast<struct server_client_t *>(hunk_name_allocate(
        static_cast<int32_t>(
            static_cast<uint32_t>(server_static.clients_max_limit) * sizeof(server_client_t)
        ),
        "clients"
    ));

    if (server_static.clients_max > 1) {
        console_variable_value_set("deathmatch", 1.0);
    } else {
        console_variable_value_set("deathmatch", 0.0);
    }
    assert_true(server_static.clients != nullptr);
}

/*
=======================
host_local_initialize
======================
*/
static void host_local_initialize(void) {
    assert_true(!host_initialized);
    assert_true(host_time == 0.0 || host_time == 1.0);

    host_commands_initialize();

    console_variable_register(&host_frame_rate);
    console_variable_register(&host_speeds);

    console_variable_register(&system_tick_rate);
    console_variable_register(&server_profile);

    console_variable_register(&frag_limit);
    console_variable_register(&time_limit);
    console_variable_register(&team_play);
    console_variable_register(&same_level);
    console_variable_register(&no_exit);
    console_variable_register(&skill);
    console_variable_register(&developer);
    console_variable_register(&deathmatch);
    console_variable_register(&cooperative);

    console_variable_register(&pausable);

    console_variable_register(&temporary_1);

    host_max_clients_find();

    host_time = 1.0; // so a think at time 0 won't get called
    assert_true(server_static.clients != nullptr);
    assert_true(server_static.clients_max_limit >= server_static.clients_max);
}

/*
===============
host_configuration_write

Writes key bindings and archived cvars to config.cfg
===============
*/
static void host_configuration_write(void) {
    assert_true(file_game_directory[0] != 0 || !host_initialized);
    assert_true(string_length(file_game_directory) < OPERATING_SYSTEM_PATH_MAX);

    FILE *file;

    // dedicated servers initialize the host but don't parse and set the
    // config.cfg cvars
    if (static_cast<int>(host_initialized) & static_cast<int>(!is_dedicated)) {
        file = fopen(string_format_temporary("%s/config.cfg", file_game_directory), "w");
        if (!file) {
            console_printf("Couldn't write config.cfg.\n");
            return;
        }

        key_bindings_write(file);
        console_variable_write_all(file);

        // a failed close of a config file already written is not reported to the player
        (void)fclose(file);
    }
}

/*
=================
server_client_printf

Sends text across to be displayed 
FIXME: make this just a stuffed echo?
=================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void server_client_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(host_client != nullptr);

    va_list argument_pointer;
    char string[1024];

    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    (void)vsnprintf(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    message_byte_write(&host_client->message, SERVER_TO_CLIENT_PRINT);
    message_string_write(&host_client->message, string);
}

/*
=================
server_broadcast_printf

Sends text to all active clients
=================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void server_broadcast_printf(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    va_list argument_pointer;
    char string[1024];
    int32_t i;

    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    (void)vsnprintf(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    for (i = 0; i < server_static.clients_max; i++) {
        if (server_static.clients[i].active && server_static.clients[i].spawned) {
            message_byte_write(&server_static.clients[i].message, SERVER_TO_CLIENT_PRINT);
            message_string_write(&server_static.clients[i].message, string);
        }
    }
}

/*
=================
host_client_commands

Send text over to the client to be executed
=================
*/
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 1, 2))) void host_client_commands(const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(host_client != nullptr);

    va_list argument_pointer;
    char string[1024];

    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    (void)vsnprintf(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    message_byte_write(&host_client->message, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(&host_client->message, string);
}

/*
=====================
server_client_drop

Called when the player is getting totally kicked off the host
if (crash = true), don't bother sending signofs
=====================
*/
void server_client_drop(bool crash) {
    assert_true(host_client != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    int32_t save_self;
    int32_t i;
    server_client_t *client;

    if (!crash) {
        // send any final messages (don't check for errors)
        if (network_can_send_message(host_client->network_connection)) {
            message_byte_write(&host_client->message, SERVER_TO_CLIENT_DISCONNECT);
            // a dead connection is noticed, and the client dropped, when it is next read
            (void)network_message_send(host_client->network_connection, &host_client->message);
        }

        if (host_client->edict && host_client->spawned) {
            // call the prog function for removing a client
            // this will set the body to a dead frame, among other things
            save_self = progs_global_variables->self;
            progs_global_variables->self = edict_to_progs(host_client->edict);
            progs_program_execute(progs_global_variables->ClientDisconnect);
            if (host_error_state.pending) {
                return;
            }
            progs_global_variables->self = save_self;
        }

        system_printf("Client %s removed\n", host_client->name);
    }

    // break the net connection
    network_close(host_client->network_connection);
    host_client->network_connection = NULL;

    // free the client (the body stays around)
    host_client->active = false;
    host_client->name[0] = 0;
    host_client->frags_old = -999999;
    network_active_connections--;

    // send notification to all clients
    assert_true(server_static.clients_max >= 0);
    for (i = 0, client = server_static.clients; i < server_static.clients_max; i++, client++) {
        if (!client->active) {
            continue;
        }
        message_byte_write(&client->message, SERVER_TO_CLIENT_UPDATE_NAME);
        message_byte_write(&client->message, host_client - server_static.clients);
        message_string_write(&client->message, "");
        message_byte_write(&client->message, SERVER_TO_CLIENT_UPDATE_FRAGS);
        message_byte_write(&client->message, host_client - server_static.clients);
        message_short_write(&client->message, 0);
        message_byte_write(&client->message, SERVER_TO_CLIENT_UPDATE_COLORS);
        message_byte_write(&client->message, host_client - server_static.clients);
        message_byte_write(&client->message, 0);
    }
}

// Sends what the clients still have queued, for at most three seconds.
static void host_client_messages_flush(void) {
    assert_true(server_static.clients_max >= 0);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    // flush any pending messages - like the score!!!
    double start = system_float_time();
    // the three second limit below ends this long before the passes run out
    for (int32_t pass = 0; loop_iteration_check(true, pass, POLL_PASSES_MAX); pass++) {
        int32_t count = 0;
        assert_true(server_static.clients_max <= SCOREBOARD_MAX);
        host_client = server_static.clients;
        for (int32_t i = 0; i < server_static.clients_max; i++, host_client++) {
            if (host_client->active && host_client->message.size_current) {
                if (network_can_send_message(host_client->network_connection)) {
                    // a dead connection is noticed, and the client dropped, when it is next read
                    (void)network_message_send(
                        host_client->network_connection, &host_client->message
                    );
                    sized_buffer_clear(&host_client->message);
                } else {
                    // the message is read only to drain the connection
                    (void)network_message_get(host_client->network_connection);
                    count++;
                }
            }
        }
        if ((system_float_time() - start) > 3.0) {
            break;
        }
        if (!count) {
            break;
        }
    }
}

/*
==================
host_server_shutdown

This only happens at the end of a game, not between levels
==================
*/
void host_server_shutdown(bool crash) {
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    assert_true(server_static.clients_max >= 0);

    if (!server.active) {
        return;
    }

    server.active = false;

    // stop all client sounds immediately
    if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
        client_disconnect_client();
    }

    host_client_messages_flush();

    // make sure all the clients know we're disconnecting
    char message[4];
    sized_buffer_t buffer;
    buffer.data = reinterpret_cast<uint8_t *>(message);
    buffer.size_max = 4;
    buffer.size_current = 0;
    message_byte_write(&buffer, SERVER_TO_CLIENT_DISCONNECT);
    int32_t count = network_send_to_all(&buffer, 5);
    if (count) {
        console_printf("Host_ShutdownServer: NET_SendToAll failed for %u clients\n", count);
    }

    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    host_client = server_static.clients;
    for (int32_t i = 0; i < server_static.clients_max; i++, host_client++) {
        if (host_client->active) {
            server_client_drop(crash);
            if (host_error_state.pending) {
                return;
            }
        }
    }

    //
    // clear structures
    //
    // the result is the destination pointer
    (void)memset(&server, 0, sizeof(server));
    (void)memset(
        server_static.clients,
        0,
        static_cast<uint32_t>(server_static.clients_max_limit) * sizeof(server_client_t)
    );
    assert_true(!server.active);
    assert_true(server_static.clients_max_limit >= server_static.clients_max);
}

/*
================
host_memory_clear

This clears all the memory used by both the client and server, but does
not reinitialize anything.
================
*/
void host_memory_clear(void) {
    assert_true(host_hunk_level >= 0);
    assert_true(host_hunk_level <= hunk_low_mark());

    console_debug_printf("Clearing memory\n");
    surface_cache_flush();
    model_clear_all();
    if (host_hunk_level) {
        hunk_low_mark_free_to(host_hunk_level);
    }

    client_static.signon = 0;
    // the result is the destination pointer
    (void)memset(&server, 0, sizeof(server));
    (void)memset(&client_state, 0, sizeof(client_state));
    assert_true(!server.active);
    assert_true(client_static.signon == 0);
}

//============================================================================

/*
===================
host_filter_time

Returns false if the time is too short to run a frame
===================
*/
[[nodiscard]] static bool host_filter_time(float time) {
    assert_true(time >= -FLT_MAX && time <= FLT_MAX); // not a NaN or an infinity
    assert_true(real_time >= real_time_old);

    real_time += static_cast<double>(time);

    if (!client_static.timedemo && !static_cast<bool>(system_fixed_frame_time) &&
        !simulator_active && real_time - real_time_old < 1.0 / 72.0) {
        return false; // framerate is too high
    }

    host_frame_time = real_time - real_time_old;
    real_time_old = real_time;

    if (host_frame_rate.value > 0) {
        host_frame_time = static_cast<double>(host_frame_rate.value);
    } else { // don't allow really long or short frames
        if (host_frame_time > 0.1) {
            host_frame_time = 0.1;
        }
        if (host_frame_time < 0.001) {
            host_frame_time = 0.001;
        }
    }

    assert_true(host_frame_time > 0.0);
    return true;
}

/*
===================
host_console_commands_get

Add them exactly as if they had been typed at the console
===================
*/
static void host_console_commands_get(void) {
    assert_true(command_text.data != nullptr);
    assert_true(!host_error_state.pending);

    char *command;

    for (int32_t lines = 0; loop_iteration_check(true, lines, INPUT_EVENTS_PER_CALL_MAX); lines++) {
        command = system_console_input();
        if (!command) {
            break;
        }
        command_buffer_text_add(command);
    }
}

/*
==================
host_server_frame

==================
*/

void host_server_frame(void) {
    assert_true(server.active);
    assert_true(progs_global_variables != nullptr);

    // run the world state
    progs_global_variables->frametime = static_cast<float>(host_frame_time);

    // set the time and clear the general datagram
    server_datagram_clear();

    // check for new clients
    server_check_for_new_clients();
    if (host_error_state.pending) {
        return;
    }

    // read client messages
    server_clients_run();
    if (host_error_state.pending) {
        return;
    }

    // move things around and think
    // always pause in single player if in console or menus
    if (!server.paused &&
        (server_static.clients_max > 1 || key_destination == KEY_DESTINATION_GAME)) {
        server_physics();
        if (host_error_state.pending) {
            return;
        }
    }

    // send all messages to the clients
    server_client_messages_send();
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
}

/*
==================
host_frame

Runs all active servers
==================
*/
// Runs the server side of a frame. Returns false when the frame ends here.
[[nodiscard]] static bool host_frame_server_operations(void) {
    assert_true(!host_error_state.pending);
    assert_true(host_initialized);
    // if running the server locally, make intentions now
    if (server.active) {
        client_command_send();
        if (host_error_state.pending) {
            return false;
        }
    }

    //-------------------
    //
    // server operations
    //
    //-------------------

    // check for commands typed to the host
    host_console_commands_get();

    if (server.active) {
        host_server_frame();
        if (host_error_state.pending) {
            return false;
        }
    }

    //-------------------
    //
    // client operations
    //
    //-------------------

    // if running the server remotely, send intentions now after
    // the incoming messages have been read
    if (!server.active) {
        client_command_send();
        if (host_error_state.pending) {
            return false;
        }
    }
    return true;
}

// The part of a frame that reads input and runs the server. Returns false when the frame ends here.
[[nodiscard]] static bool host_frame_input_and_server(float time) {
    assert_true(!host_error_state.pending);
    assert_true(host_initialized);

    if (client_static.quit_after_demo) {
        client_disconnect();
        if (host_error_state.pending) {
            return false;
        }
        host_server_shutdown(false);
        if (host_error_state.pending) {
            return false;
        }
        system_quit();
    }

    // keep the random time dependent
    // only the generator state is wanted, not the value
    (void)random_integer();

    // decide the simulation time
    if (!host_filter_time(time)) {
        return false; // don't run too fast, or packets will flood out
    }

    // get new key events
    system_key_events_send();
    if (host_error_state.pending) {
        return false;
    }

    // allow mice or other external controllers to add commands
    input_commands_process();

    // process console commands
    command_buffer_execute();
    if (host_error_state.pending) {
        return false;
    }

    network_poll();

    return host_frame_server_operations();
}

static void host_frame_client_and_audio(void) {
    static double time_1 = 0;
    static double time_2 = 0;
    static double time_3 = 0;
    assert_true(!host_error_state.pending);
    assert_true(host_initialized);

    host_time += host_frame_time;

    // fetch results from server
    if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
        // a failed read is reported through host_error_state.pending, tested next
        (void)client_server_read();
        if (host_error_state.pending) {
            return;
        }
    }

    // update video
    if (static_cast<bool>(host_speeds.value)) {
        time_1 = system_float_time();
    }

    screen_update();

    if (static_cast<bool>(host_speeds.value)) {
        time_2 = system_float_time();
    }

    // update audio
    if (client_static.signon == SIGNONS) {
        sound_update(render_origin, view_plane_normal, view_right, view_up);
        client_lights_decay();
    } else {
        sound_update(vector_3_origin, vector_3_origin, vector_3_origin, vector_3_origin);
    }

    cd_audio_update();

    if (static_cast<bool>(host_speeds.value)) {
        int32_t pass_1 = static_cast<int32_t>((time_1 - time_3) * 1000);
        time_3 = system_float_time();
        int32_t pass_2 = static_cast<int32_t>((time_2 - time_1) * 1000);
        int32_t pass_3 = static_cast<int32_t>((time_3 - time_2) * 1000);
        console_printf(
            "%3i tot %3i server %3i gfx %3i snd\n", pass_1 + pass_2 + pass_3, pass_1, pass_2, pass_3
        );
    }

    host_frame_count++;
    assert_true(host_frame_count > 0);
    assert_true(host_time > 0.0);
}

static void host_frame_body(float time) {
    assert_true(!host_error_state.pending);
    assert_true(host_initialized);

    if (!host_frame_input_and_server(time)) {
        return;
    }
    host_frame_client_and_audio();
}

/*
==================
host_frame_once

The frame loop. An error raised anywhere in the frame (host_error_raise,
host_game_end) has already done its cleanup and unwound back here, so all that
is left is to forget it.
==================
*/
static void host_frame_once(float time) {
    assert_true(time >= -FLT_MAX && time <= FLT_MAX); // not a NaN or an infinity
    assert_true(!host_error_state.pending);

    host_frame_body(time);

    // something bad happened, or the server disconnected
    host_error_state.pending = false;
    assert_true(!host_error_state.pending);
}

void host_frame(float time) {
    double time_1;
    double time_2;
    static double time_total;
    static int32_t time_count;
    int32_t i;
    int32_t character;
    int32_t value;

    assert_true(time >= -FLT_MAX && time <= FLT_MAX); // not a NaN or an infinity
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    if (!static_cast<bool>(server_profile.value)) {
        host_frame_once(time);
        return;
    }

    time_1 = system_float_time();
    host_frame_once(time);
    time_2 = system_float_time();

    time_total += time_2 - time_1;
    time_count++;

    if (time_count < 1000) {
        return;
    }

    value = static_cast<int32_t>(time_total * 1000 / time_count);
    time_count = 0;
    time_total = 0;
    character = 0;
    assert_true(time_count == 0);
    for (i = 0; i < server_static.clients_max; i++) {
        if (server_static.clients[i].active) {
            character++;
        }
    }

    console_printf("serverprofile: %2i clients %2i msec\n", character, value);
}

//============================================================================

constexpr int32_t VCR_SIGNATURE = 0x56435231;

// "VCR1"

// The arguments read back from a vcr file live in static storage, one slot for
// each argument the command line can hold, so that nothing is allocated.
constexpr int32_t VCR_ARGUMENT_LENGTH_MAX = 256;
static char vcr_argument_storage[COMMAND_LINE_ARGUMENT_VALUES_MAX][VCR_ARGUMENT_LENGTH_MAX];

static void host_vcr_playback_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(command_line_argument_count >= 0);
    if (command_line_argument_count != 2) {
        system_error("No other parameters allowed with -playback\n");
    }

    // only the handle is needed; -1 in the handle reports a missing file
    (void)system_file_open_read("quake.vcr", &vcr_file);
    if (vcr_file == -1) {
        system_error("playback file not found\n");
    }

    int32_t signature;
    system_file_read_exact(vcr_file, &signature, sizeof(int32_t));
    if (signature != VCR_SIGNATURE) {
        system_error("Invalid signature in vcr file\n");
    }

    system_file_read_exact(vcr_file, &command_line_argument_count, sizeof(int32_t));
    if (command_line_argument_count < 0 ||
        command_line_argument_count >= COMMAND_LINE_ARGUMENT_VALUES_MAX) {
        system_error("Invalid argument count in vcr file\n");
    }
    for (int32_t i = 0; i < command_line_argument_count; i++) {
        int32_t length;
        system_file_read_exact(vcr_file, &length, sizeof(int32_t));
        if (length < 1 || length > VCR_ARGUMENT_LENGTH_MAX) {
            system_error("Invalid argument length in vcr file\n");
        }
        char *cursor = vcr_argument_storage[i];
        system_file_read_exact(vcr_file, cursor, length);
        command_line_argument_values[i + 1] = cursor;
    }
    command_line_argument_count++; /* add one for arg[0] */
    parameters->argument_count = command_line_argument_count;
    assert_true(vcr_file >= 0);
}

// Writes the command line to the recording; the -record argument is stored as -playback.
static void host_vcr_record_initialize(int32_t record_index) {
    assert_true(record_index > 0);
    assert_true(record_index < command_line_argument_count);
    vcr_file = system_file_open_write("quake.vcr");

    int32_t value = VCR_SIGNATURE;
    system_file_write_exact(vcr_file, &value, sizeof(int32_t));
    value = command_line_argument_count - 1;
    system_file_write_exact(vcr_file, &value, sizeof(int32_t));
    for (int32_t i = 1; i < command_line_argument_count; i++) {
        if (i == record_index) {
            int32_t length = 10;
            system_file_write_exact(vcr_file, &length, sizeof(int32_t));
            system_file_write_exact(vcr_file, "-playback", length);
            continue;
        }
        int32_t length = string_length(command_line_argument_values[i]) + 1;
        assert_true(length >= 1);
        system_file_write_exact(vcr_file, &length, sizeof(int32_t));
        system_file_write_exact(vcr_file, command_line_argument_values[i], length);
    }
}

static void host_vcr_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);

    assert_true(parameters->argument_count == command_line_argument_count);
    assert_true(command_line_argument_count >= 0);

    if (argument_find("-playback")) {
        host_vcr_playback_initialize(parameters);
    }

    int32_t count = argument_find("-record");
    if (count != 0) {
        host_vcr_record_initialize(count);
    }
}

static void host_subsystems_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_base != nullptr);
    memory_initialize(parameters->memory_base, parameters->memory_size);
    command_buffer_initialize();
    command_initialize();
    view_initialize();
    chase_initialize();
    host_vcr_initialize(parameters);
    common_initialize(parameters->base_directory);
    host_local_initialize();
    wad_file_load("gfx.wad");
    key_initialize();
    console_initialize();
    menu_initialize();
    progs_initialize();
    model_initialize();
    network_initialize();
    server_initialize();
}

static void host_client_subsystems_initialize(void) {
    assert_true(client_static.state != CLIENT_CONNECTION_STATE_DEDICATED);
    assert_true(!host_initialized);
    host_base_palette = file_hunk_load("gfx/palette.lmp");
    if (!host_base_palette) {
        system_error("Couldn't load gfx/palette.lmp");
    }
    host_color_map = file_hunk_load("gfx/colormap.lmp");
    if (!host_color_map) {
        system_error("Couldn't load gfx/colormap.lmp");
    }

    input_initialize();
    video_initialize(host_base_palette);

    draw_initialize();
    screen_initialize();
    render_initialize();
    sound_initialize();
    // a machine without a CD drive plays on; cd_audio_enabled records the outcome
    (void)cd_audio_initialize();
    status_bar_initialize();
    client_initialize();
}

/*
====================
host_initialize
====================
*/
void host_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_base != nullptr);
    assert_true(!host_initialized);

    if (standard_quake) {
        minimum_memory = MEMORY_MIN;
    } else {
        minimum_memory = MIN_MEMORY_LEVEL_PAK;
    }

    if (argument_find("-minmemory")) {
        parameters->memory_size = minimum_memory;
    }

    host_parameters = *parameters;

    if (parameters->memory_size < minimum_memory) {
        system_error(
            "Only %4.1f megs of memory available, can't execute game",
            static_cast<double>(
                static_cast<float>(parameters->memory_size) / static_cast<float>(0x100000)
            )
        );
    }

    command_line_argument_count = parameters->argument_count;

    host_subsystems_initialize(parameters);

    console_printf("Exe: " __TIME__ " " __DATE__ "\n");
    console_printf("%4.1f megabyte heap\n", parameters->memory_size / (1024 * 1024.0));

    render_textures_initialize(); // needed even for dedicated servers

    if (client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        host_client_subsystems_initialize();
    }

    command_buffer_text_insert("exec quake.rc\n");

    // a zero size allocation only names the hunk level; its address is not used
    (void)hunk_name_allocate(0, "-HOST_HUNKLEVEL-");
    host_hunk_level = hunk_low_mark();

    host_initialized = true;
    assert_true(host_hunk_level > 0);

    system_printf("========Quake Initialized=========\n");
}

/*
===============
host_shutdown

FIXME: this is a callback from system_quit and system_error.  It would be better
to run quit through here before the final handoff to the sys code.
===============
*/
void host_shutdown(void) {
    static bool is_down = false;

    assert_true(file_game_directory[0] != 0 || !host_initialized);

    if (is_down) {
        // a failed write to the console cannot be reported anywhere else
        (void)printf("recursive shutdown\n");
        return;
    }
    is_down = true;

    // keep console_printf from trying to update the screen
    screen_disabled_for_loading = true;

    host_configuration_write();

    cd_audio_shutdown();
    network_shutdown();
    sound_shutdown();
    input_shutdown();

    if (client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        video_shutdown();
    }
    assert_true(is_down);
}
