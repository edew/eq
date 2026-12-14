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

quake_parameters_t host_parameters;

bool host_initialized; // true if into command execution (compatability)

double host_frame_time;
double real_time; // without any filtering or bounding

int32_t host_hunk_level;

network_address_t master_address[MASTERS_MAX]; // address of group servers

server_client_t *host_client; // current client

console_variable_t server_tic_min = {"sv_mintic", "0.03"}; // bound the size of the
console_variable_t server_tic_max = {"sv_maxtic", "0.1"};  // physics time tic

console_variable_t developer = {"developer", "0"}; // show extra messages

static console_variable_t timeout = {"timeout", "65"};       // seconds without any message
static console_variable_t zombie_time = {"zombietime", "2"}; // seconds to sink messages
                                                             // after disconnect

static console_variable_t remote_console_password = {
    "rcon_password", ""
}; // password for remote server commands
static console_variable_t password = {"password", ""}; // password for entering the game
static console_variable_t spectator_password = {
    "spectator_password", ""
}; // password for entering as a sepctator

console_variable_t allow_download = {"allow_download", "1"};
console_variable_t allow_download_skins = {"allow_download_skins", "1"};
console_variable_t allow_download_models = {"allow_download_models", "1"};
console_variable_t allow_download_sounds = {"allow_download_sounds", "1"};
console_variable_t allow_download_maps = {"allow_download_maps", "1"};

console_variable_t server_high_characters = {"sv_highchars", "1"};

console_variable_t server_phs = {"sv_phs", "1"};

console_variable_t pausable = {"pausable", "1"};

//
// game rules mirrored in server_static.info
//
console_variable_t frag_limit = {"fraglimit", "0", false, true};
console_variable_t time_limit = {"timelimit", "0", false, true};
console_variable_t team_play = {"teamplay", "0", false, true};
static console_variable_t same_level = {"samelevel", "0", false, true};
static console_variable_t clients_max = {"maxclients", "8", false, true};
static console_variable_t spectators_max = {"maxspectators", "8", false, true};
console_variable_t deathmatch = {"deathmatch", "1", false, true}; // 0, 1, or 2
console_variable_t spawn = {"spawn", "0", false, true};
static console_variable_t water_visibility = {"watervis", "0", false, true};

console_variable_t host_name = {"hostname", "unnamed", false, true};

FILE *server_log_file;
FILE *server_frag_log_file;

void server_accept_client(network_address_t address, int32_t user_identifier, char *user_info);
static void master_shutdown(void);

//============================================================================

bool server_is_paused(void) {
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    return server.paused;
}

/*
================
server_shutdown

Quake calls this before calling system_quit or system_error
================
*/
void server_shutdown(void) {
    assert_true(server_log_file == nullptr || server_log_file != server_frag_log_file);
    master_shutdown();
    if (server_log_file) {
        file_close(server_log_file);
        server_log_file = NULL;
    }
    if (server_frag_log_file) {
        file_close(server_frag_log_file);
        server_log_file = NULL;
    }
    network_shutdown();
}

/*
================
server_error

Sends a datagram to all the clients informing them of the server crash,
then exits
================
*/
// NOLINTNEXTLINE(cert-dcl50-cpp): printf-style API; a parameter pack needs the C++ library
__attribute__((format(printf, 1, 2))) void server_error(const char *error, ...) {
    assert_true(error != nullptr);
    static char string[1024];
    static bool in_error = false;

    if (in_error) {
        system_error("SV_Error: recursively entered (%s)", string);
    }

    in_error = true;

    va_list argument_pointer;
    va_start(argument_pointer, error);
    string_format_arguments_truncate(string, sizeof(string), error, argument_pointer);
    va_end(argument_pointer);

    console_printf("SV_Error: %s\n", string);

    server_final_message(string_format_temporary("server crashed: %s\n", string));

    server_shutdown();

    system_error("SV_Error: %s\n", string);
}

/*
==================
server_final_message

Used by server_error and server_quit_command to send a final message to all connected
clients before the server goes down.  The messages are sent immediately,
not just stuck on the outgoing message list, because the server is going
to totally exit after returning from this function.
==================
*/
void server_final_message(const char *message) {
    assert_true(message != nullptr);
    assert_true(network_message.data != nullptr);

    sized_buffer_clear(&network_message);
    message_byte_write(&network_message, SERVER_TO_CLIENT_PRINT);
    message_byte_write(&network_message, PRINT_HIGH);
    message_string_write(&network_message, message);
    message_byte_write(&network_message, SERVER_TO_CLIENT_DISCONNECT);

    int32_t i;
    server_client_t *client;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (client->state >= CLIENT_SLOT_SPAWNED) {
            network_channel_transmit(
                &client->network_channel, network_message.size_current, network_message.data
            );
        }
    }
}

/*
=====================
server_client_drop

Called when the player is totally leaving the server, either willingly
or unwillingly.  This is NOT called if the entire server is quiting
or crashing.
=====================
*/
void server_client_drop(server_client_t *drop) {
    assert_true(drop != nullptr);
    assert_true(drop >= server_static.clients && drop < server_static.clients + CLIENTS_MAX);
    assert_true(drop->edict != nullptr);
    // add the disconnect
    message_byte_write(&drop->network_channel.message, SERVER_TO_CLIENT_DISCONNECT);

    if (drop->state == CLIENT_SLOT_SPAWNED) {
        if (!drop->spectator) {
            // call the prog function for removing a client
            // this will set the body to a dead frame, among other things
            progs_global_struct->self = edict_to_progs(drop->edict);
            progs_program_execute(progs_global_struct->ClientDisconnect);
        } else if (spectator_disconnect) {
            // call the prog function for removing a client
            // this will set the body to a dead frame, among other things
            progs_global_struct->self = edict_to_progs(drop->edict);
            progs_program_execute(spectator_disconnect);
        }
    }

    if (drop->spectator) {
        console_printf("Spectator %s removed\n", drop->name);
    } else {
        console_printf("Client %s removed\n", drop->name);
    }

    if (drop->download) {
        file_close(drop->download);
        drop->download = NULL;
    }
    if (drop->upload) {
        file_close(drop->upload);
        drop->upload = NULL;
    }
    *drop->upload_file_name = 0;

    drop->state = CLIENT_SLOT_ZOMBIE;     // become free in a few seconds
    drop->connection_started = real_time; // for zombie timeout

    drop->frags_old = 0;
    drop->edict->v.frags = 0;
    drop->name[0] = 0;
    memory_set(drop->user_info, 0, sizeof(drop->user_info));

    // send notification to all remaining clients
    server_full_client_update(drop, &server.reliable_datagram);
}

//====================================================================

/*
===================
server_ping_calculate

===================
*/
int32_t server_ping_calculate(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client >= server_static.clients && client < server_static.clients + CLIENTS_MAX);

    float ping = 0;
    int32_t count = 0;
    int32_t i;
    client_frame_t *frame;
    for (frame = client->frames, i = 0; i < UPDATE_BACKUP; i++, frame++) {
        if (frame->ping_time > 0) {
            ping += frame->ping_time;
            count++;
        }
    }
    if (!count) {
        return 9999;
    }
    assert_true(count > 0 && count <= UPDATE_BACKUP);
    ping /= static_cast<float>(count);

    return static_cast<int32_t>(ping * 1000);
}

/*
===================
server_full_client_update

Writes all update values to a sized_buffer
===================
*/
void server_full_client_update(server_client_t *client, sized_buffer_t *buffer) {
    assert_true(client != nullptr && buffer != nullptr);
    assert_true(client >= server_static.clients && client < server_static.clients + CLIENTS_MAX);

    int32_t i = client - server_static.clients;

    assert_true(i >= 0 && i < CLIENTS_MAX);
    //system_printf("server_full_client_update:  Updated frags for client %d\n", i);

    message_byte_write(buffer, SERVER_TO_CLIENT_UPDATE_FRAGS);
    message_byte_write(buffer, i);
    message_short_write(buffer, client->frags_old);

    message_byte_write(buffer, SERVER_COMMAND_UPDATE_PING);
    message_byte_write(buffer, i);
    message_short_write(buffer, server_ping_calculate(client));

    message_byte_write(buffer, SERVER_COMMAND_UPDATE_PACKET_LOSS);
    message_byte_write(buffer, i);
    message_byte_write(buffer, client->loss_percentage);

    message_byte_write(buffer, SERVER_COMMAND_UPDATE_ENTER_TIME);
    message_byte_write(buffer, i);
    message_float_write(buffer, static_cast<float>(real_time - client->connection_started));

    char info[INFO_STRING_MAX];
    string_copy(info, client->user_info);
    info_keys_remove_prefixed(info, '_'); // server passwords, etc

    message_byte_write(buffer, SERVER_COMMAND_UPDATE_USER_INFO);
    message_byte_write(buffer, i);
    message_long_write(buffer, client->user_identifier);
    message_string_write(buffer, info);
}

/*
===================
server_full_client_update_to_client

Writes all update values to a client's reliable stream
===================
*/
void server_full_client_update_to_client(server_client_t *client, server_client_t *recipient) {
    assert_true(client != nullptr && recipient != nullptr);
    assert_true(
        recipient->back_buffer_count >= 0 && recipient->back_buffer_count <= BACK_BUFFERS_MAX
    );
    client_reliable_check_block(recipient, static_cast<int32_t>(24 + strlen(client->user_info)));
    if (recipient->back_buffer_count) {
        server_full_client_update(client, &recipient->back_buffer);
        client_reliable_write_finish(recipient);
    } else {
        server_full_client_update(client, &recipient->network_channel.message);
    }
}

/*
==============================================================================

CONNECTIONLESS COMMANDS

==============================================================================
*/

/*
================
server_connectionless_status

Responds with all the info that qplug or qspy can see
This message can be up to around 5k with worst case string lengths.
================
*/
static void server_connectionless_status(void) {
    assert_true(network_message.size_current >= 0);
    assert_true(strlen(server_static.info) <= SERVER_INFO_STRING_MAX);

    char status_command[] = "status";
    command_string_tokenize(status_command);
    server_redirect_begin(REDIRECT_PACKET);
    console_printf("%s\n", server_static.info);
    int32_t top;
    int32_t ping;
    int32_t bottom;
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        server_client_t *client = &server_static.clients[i];
        if ((client->state == CLIENT_SLOT_CONNECTED || client->state == CLIENT_SLOT_SPAWNED) &&
            !client->spectator) {
            top = server_string_to_integer(info_value_get(client->user_info, "topcolor"));
            bottom = server_string_to_integer(info_value_get(client->user_info, "bottomcolor"));
            top = top < 0 ? 0 : top;
            top = top > 13 ? 13 : top;
            bottom = bottom < 0 ? 0 : bottom;
            bottom = bottom > 13 ? 13 : bottom;
            ping = server_ping_calculate(client);
            console_printf(
                "%i %i %i %i \"%s\" \"%s\" %i %i\n",
                client->user_identifier,
                client->frags_old,
                static_cast<int32_t>(real_time - client->connection_started) / 60,
                ping,
                client->name,
                info_value_get(client->user_info, "skin"),
                top,
                bottom
            );
        }
    }
    server_redirect_end();
}

/*
===================
server_log_check

===================
*/
constexpr int32_t LOG_HIGH_WATER = 4096;
constexpr int32_t LOG_FLUSH = 10 * 60;

static void server_log_check(void) {
    assert_true(server_static.log_sequence >= 1);
    assert_true(server_static.log[0].data != nullptr && server_static.log[1].data != nullptr);

    sized_buffer_t *sized_buffer = &server_static.log[server_static.log_sequence & 1];

    // bump sequence if allmost full, or ten minutes have passed and
    // there is something still sitting there
    if (sized_buffer->size_current > LOG_HIGH_WATER ||
        (real_time - server_static.log_time > LOG_FLUSH && sized_buffer->size_current)) {
        // swap buffers and bump sequence
        server_static.log_time = real_time;
        server_static.log_sequence++;
        sized_buffer = &server_static.log[server_static.log_sequence & 1];
        assert_true(sized_buffer->data != nullptr);
        sized_buffer->size_current = 0;
        console_printf("beginning fraglog sequence %i\n", server_static.log_sequence);
    }
}

/*
================
server_connectionless_log

Responds with all the logged frags for ranking programs.
If a sequence number is passed as a parameter and it is
the same as the current sequence, an ANY_TO_ANY_NEGATIVE_ACKNOWLEDGE will be returned
instead of the data.
================
*/
static void server_connectionless_log(void) {
    assert_true(server_static.log_sequence >= 1);
    assert_true(command_argument_count_get() >= 1);

    int32_t sequence;
    if (command_argument_count_get() == 2) {
        sequence = server_string_to_integer(command_argument_get(1));
    } else {
        sequence = -1;
    }

    char data[DATAGRAM_MAX + 64];
    if (sequence == server_static.log_sequence - 1 ||
        !server_frag_log_file) { // they allready have this data, or we aren't logging frags
        data[0] = ANY_TO_ANY_NEGATIVE_ACKNOWLEDGE;
        network_packet_send(1, data, network_from);
        return;
    }

    console_debug_printf(
        "sending log %i to %s\n",
        server_static.log_sequence - 1,
        network_address_to_string(network_from)
    );

    assert_true(server_frag_log_file != nullptr);
    string_format(data, "stdlog %i\n", server_static.log_sequence - 1);
    string_append(
        data,
        reinterpret_cast<char *>(server_static.log_buffer[((server_static.log_sequence - 1) & 1)])
    );

    network_packet_send(static_cast<int32_t>(strlen(data) + 1), data, network_from);
}

/*
================
server_connectionless_ping

Just responds with an acknowledgement
================
*/
static void server_connectionless_ping(void) {
    assert_true(network_message.size_current >= 0);

    assert_true(network_message.data != nullptr);
    char data = ANY_TO_ANY_ACKNOWLEDGE;

    network_packet_send(1, &data, network_from);
}

/*
=================
server_connectionless_challenge_get

Returns a challenge number that can be used
in a subsequent client_connect command.
We do this to prevent denial of service attacks that
flood the server with invalid connection IPs.  With a
challenge, they must give a valid IP address.
=================
*/
static void server_connectionless_challenge_get(void) {
    assert_true(network_message.size_current >= 0);

    int32_t oldest = 0;
    int32_t oldest_time = 0x7fffffff;

    int32_t i;
    // see if we already have a challenge for this ip
    for (i = 0; i < CHALLENGES_MAX; i++) {
        if (network_base_address_compare(network_from, server_static.challenges[i].address)) {
            break;
        }
        if (server_static.challenges[i].time < oldest_time) {
            oldest_time = server_static.challenges[i].time;
            oldest = i;
        }
    }

    if (i == CHALLENGES_MAX) {
        // overwrite the oldest
        server_static.challenges[oldest].challenge =
            (server_random_integer() << 16) ^ server_random_integer();
        server_static.challenges[oldest].address = network_from;
        server_static.challenges[oldest].time = static_cast<int32_t>(real_time);
        i = oldest;
    }

    assert_true(i >= 0 && i < CHALLENGES_MAX);
    // send it back
    network_channel_out_of_band_print(
        network_from, "%c%i", SERVER_TO_CLIENT_CHALLENGE, server_static.challenges[i].challenge
    );
}

/*
==================
server_challenge_validate

Checks the challenge of a connection request against the one issued to the
address it came from.
==================
*/
[[nodiscard]] static bool server_challenge_validate(int32_t challenge) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    int32_t i = 0;
    for (; i < CHALLENGES_MAX; i++) {
        if (network_base_address_compare(network_from, server_static.challenges[i].address)) {
            if (challenge == server_static.challenges[i].challenge) {
                break; // good
            }
            network_channel_out_of_band_print(
                network_from, "%c\nBad challenge.\n", ANY_TO_CLIENT_PRINT
            );
            return false;
        }
    }
    if (i == CHALLENGES_MAX) {
        network_channel_out_of_band_print(
            network_from, "%c\nNo challenge for address.\n", ANY_TO_CLIENT_PRINT
        );
        return false;
    }
    return true;
}

/*
==================
server_connect_password_check

Checks the password or spectator_password of the user info and removes it.
Returns false when the connection is refused.
==================
*/
[[nodiscard]] static bool server_connect_password_check(char *user_info, bool *spectator) {
    assert_true(user_info != nullptr && spectator != nullptr);
    assert_true(strlen(user_info) < INFO_STRING_MAX);
    // check for password or spectator_password
    const char *string = info_value_get(user_info, "spectator");
    if (string[0] && strcmp(string, "0") != 0) {
        if (spectator_password.string[0] && strcasecmp(spectator_password.string, "none") != 0 &&
            strcmp(spectator_password.string, string) != 0) { // failed
            console_printf(
                "%s:spectator password failed\n", network_address_to_string(network_from)
            );
            network_channel_out_of_band_print(
                network_from, "%c\nrequires a spectator password\n\n", ANY_TO_CLIENT_PRINT
            );
            return false;
        }
        info_key_remove(user_info, "spectator"); // remove passwd
        info_value_set_star(user_info, "*spectator", "1", INFO_STRING_MAX);
        *spectator = true;
    } else {
        string = info_value_get(user_info, "password");
        if (password.string[0] && strcasecmp(password.string, "none") != 0 &&
            strcmp(password.string, string) != 0) {
            console_printf("%s:password failed\n", network_address_to_string(network_from));
            network_channel_out_of_band_print(
                network_from, "%c\nserver requires a password\n\n", ANY_TO_CLIENT_PRINT
            );
            return false;
        }
        *spectator = false;
        info_key_remove(user_info, "password"); // remove passwd
    }
    return true;
}

/*
==================
server_connect_user_info_copy

Copies the user info of a connection request into the new client, dropping
the high characters unless the server allows them.
==================
*/
static void server_connect_user_info_copy(server_client_t *client_new, const char *user_info_text) {
    assert_true(client_new != nullptr && user_info_text != nullptr);
    assert_true(strlen(user_info_text) < INFO_STRING_MAX);
    // works properly
    if (!static_cast<bool>(server_high_characters.value)) {
        uint8_t *cursor = reinterpret_cast<uint8_t *>(client_new->user_info);
        const uint8_t *input_cursor = reinterpret_cast<const uint8_t *>(user_info_text);
        for (int32_t iteration = 0; loop_iteration_check(
                 *input_cursor != 0 && cursor < reinterpret_cast<uint8_t *>(client_new->user_info) +
                                                    sizeof(client_new->user_info) - 1,
                 iteration,
                 TEXT_LENGTH_MAX
             );
             iteration++, input_cursor++) {
            if (*input_cursor > 31 && *input_cursor <= 127) {
                *cursor++ = *input_cursor;
            }
        }
    } else {
        string_copy_count(client_new->user_info, user_info_text, sizeof(client_new->user_info) - 1);
    }
}

/*
==================
server_connect_duplicate_check

If there is allready a slot for this ip, drop it. Returns true when the
request is a duplicate of a connection that is still being established.
==================
*/
[[nodiscard]] static bool
server_connect_duplicate_check(network_address_t address, int32_t query_port) {
    assert_true(query_port >= 0);
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    server_client_t *client = server_static.clients;
    for (int32_t i = 0; i < CLIENTS_MAX; i++, client++) {
        if (client->state == CLIENT_SLOT_FREE) {
            continue;
        }
        if (network_base_address_compare(address, client->network_channel.remote_address) &&
            (client->network_channel.query_port == query_port ||
             address.port == client->network_channel.remote_address.port)) {
            if (client->state == CLIENT_SLOT_CONNECTED) {
                console_printf("%s:dup connect\n", network_address_to_string(address));
                return true;
            }

            console_printf("%s:reconnect\n", network_address_to_string(address));
            server_client_drop(client);
            break;
        }
    }
    return false;
}

/*
==================
server_connect_full_check

Counts up the clients and spectators and refuses the connection at the
server limits.
==================
*/
[[nodiscard]] static bool server_connect_full_check(bool spectator, network_address_t address) {
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    assert_true(CLIENTS_MAX > 0);
    int32_t clients = 0;
    int32_t spectators = 0;
    server_client_t *client = server_static.clients;
    for (int32_t i = 0; i < CLIENTS_MAX; i++, client++) {
        if (client->state == CLIENT_SLOT_FREE) {
            continue;
        }
        if (client->spectator) {
            spectators++;
        } else {
            clients++;
        }
    }

    // if at server limits, refuse connection
    if (clients_max.value > CLIENTS_MAX) {
        console_variable_value_set("maxclients", CLIENTS_MAX);
    }
    if (spectators_max.value > CLIENTS_MAX) {
        console_variable_value_set("maxspectators", CLIENTS_MAX);
    }
    if (spectators_max.value + clients_max.value > CLIENTS_MAX) {
        console_variable_value_set(
            "maxspectators", CLIENTS_MAX - spectators_max.value + clients_max.value
        );
    }
    if ((spectator && spectators >= static_cast<int32_t>(spectators_max.value)) ||
        (!spectator && clients >= static_cast<int32_t>(clients_max.value))) {
        console_printf("%s:full connect\n", network_address_to_string(address));
        network_channel_out_of_band_print(address, "%c\nserver is full\n\n", ANY_TO_CLIENT_PRINT);
        return true;
    }
    return false;
}

/*
==================
server_client_connection_accept

Builds the new connection in the slot.
This is the only place a server_client_t is ever initialized.
==================
*/
static void server_client_connection_accept(
    server_client_t *client_new,
    const server_client_t *temporary,
    network_address_t address,
    int32_t query_port,
    bool spectator
) {
    assert_true(temporary != nullptr);
    assert_true(
        client_new >= server_static.clients && client_new < server_static.clients + CLIENTS_MAX
    );
    *client_new = *temporary;

    network_channel_out_of_band_print(address, "%c", SERVER_TO_CLIENT_CONNECTION);

    int32_t edict_number = (client_new - server_static.clients) + 1;
    assert_true(edict_number >= 1 && edict_number <= CLIENTS_MAX);

    network_channel_setup(&client_new->network_channel, address, query_port);

    client_new->state = CLIENT_SLOT_CONNECTED;

    client_new->datagram.allow_overflow = true;
    client_new->datagram.data = client_new->datagram_buffer;
    client_new->datagram.size_max = sizeof(client_new->datagram_buffer);

    // spectator mode can ONLY be set at join time
    client_new->spectator = spectator ? 1 : 0;

    client_new->edict = edict_from_number(edict_number);

    // parse some info from the info strings
    server_user_info_extract(client_new);

    // JACK: Init the floodprot stuff.
    for (int32_t i = 0; i < 10; i++) {
        client_new->when_said[i] = 0.0;
    }
    client_new->when_said_head = 0;
    client_new->locked_till = 0;

    // call the progs to get default spawn parms for the new client
    progs_program_execute(progs_global_struct->SetNewParms);
    memory_copy(
        client_new->spawn_parameters,
        &progs_global_struct->parm1,
        sizeof(client_new->spawn_parameters)
    );

    if (client_new->spectator) {
        console_printf("Spectator %s connected\n", client_new->name);
    } else {
        console_debug_printf("Client %s connected\n", client_new->name);
    }
    client_new->send_info = true;
}

// The first free client slot, or NULL when there is none.
[[nodiscard]] static server_client_t *server_client_slot_free_find(void) {
    assert_true(CLIENTS_MAX > 0);
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    server_client_t *client = server_static.clients;
    for (int32_t i = 0; i < CLIENTS_MAX; i++, client++) {
        if (client->state == CLIENT_SLOT_FREE) {
            return client;
        }
    }
    return NULL;
}

/*
==================
server_connectionless_direct_connect

A connection request that did not come from the master
==================
*/
static void server_connectionless_direct_connect(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.state <= SERVER_STATE_ACTIVE);
    static int32_t user_identifier;

    int32_t version = server_string_to_integer(command_argument_get(1));
    if (version != PROTOCOL_VERSION) {
        network_channel_out_of_band_print(
            network_from, "%c\nServer is version %4.2f.\n", ANY_TO_CLIENT_PRINT, VERSION
        );
        console_printf("* rejected connect from version %i\n", version);
        return;
    }

    int32_t query_port = server_string_to_integer(command_argument_get(2));

    int32_t challenge = server_string_to_integer(command_argument_get(3));

    // note an extra byte is needed to replace spectator key
    char user_info[1024];
    string_copy_count(user_info, command_argument_get(4), sizeof(user_info) - 2);
    user_info[sizeof(user_info) - 2] = 0;

    // see if the challenge is valid
    if (!server_challenge_validate(challenge)) {
        return;
    }

    bool spectator = false;
    if (!server_connect_password_check(user_info, &spectator)) {
        return;
    }

    network_address_t address = network_from;
    user_identifier++; // so every client gets a unique id

    server_client_t temporary;
    memory_set(&temporary, 0, sizeof(server_client_t));

    temporary.user_identifier = user_identifier;

    server_connect_user_info_copy(&temporary, user_info);

    if (server_connect_duplicate_check(address, query_port)) {
        user_identifier--;
        return;
    }

    if (server_connect_full_check(spectator, address)) {
        return;
    }

    server_client_t *client_new = server_client_slot_free_find();
    if (!client_new) {
        console_printf("WARNING: miscounted available clients\n");
        return;
    }

    server_client_connection_accept(client_new, &temporary, address, query_port, spectator);
}

[[nodiscard]] static int32_t remote_console_validate(void) {
    assert_true(remote_console_password.string != nullptr);
    assert_true(command_argument_count_get() >= 1);
    if (!strlen(remote_console_password.string)) {
        return 0;
    }

    if (strcmp(command_argument_get(1), remote_console_password.string) != 0) {
        return 0;
    }

    return 1;
}

/*
===============
server_connectionless_remote_command

A client issued an rcon command.
Shift down the remaining args
Redirect all printfs
===============
*/
static void server_connectionless_remote_command(void) {
    assert_true(network_message.size_current >= 4);
    assert_true(command_argument_count_get() >= 1);

    char remaining[1024];
    if (!remote_console_validate()) {
        console_printf(
            "Bad rcon from %s:\n%s\n",
            network_address_to_string(network_from),
            network_message.data + 4
        );

        server_redirect_begin(REDIRECT_PACKET);

        console_printf("Bad rcon_password.\n");

    } else {
        console_printf(
            "Rcon from %s:\n%s\n", network_address_to_string(network_from), network_message.data + 4
        );

        server_redirect_begin(REDIRECT_PACKET);

        remaining[0] = 0;

        for (int32_t i = 2; i < loop_bound_check(command_argument_count_get(), ARGUMENTS_MAX);
             i++) {
            string_append(remaining, command_argument_get(i));
            string_append(remaining, " ");
        }

        command_string_execute(remaining);
    }

    server_redirect_end();
}

/*
=================
server_connectionless_packet

A connectionless packet has four leading 0xff
characters to distinguish it from a game channel.
Clients that are in the game can still send
connectionless packets.
=================
*/
static void server_connectionless_packet(void) {
    assert_true(network_message.size_current <= network_message.size_max);
    assert_true(network_message.data != nullptr);

    message_reading_begin();
    // the value of the skipped -1 marker is not needed.
    (void)message_long_read(); // skip the -1 marker

    const char *string = message_string_line_read();

    command_string_tokenize(string);

    char *character = command_argument_get(0);
    assert_true(character != nullptr);

    if (!strcmp(character, "ping") ||
        (character[0] == ANY_TO_ANY_PING && (character[1] == 0 || character[1] == '\n'))) {
        server_connectionless_ping();
        return;
    }
    if (character[0] == ANY_TO_ANY_ACKNOWLEDGE && (character[1] == 0 || character[1] == '\n')) {
        console_printf("A2A_ACK from %s\n", network_address_to_string(network_from));
        return;
    }
    if (!strcmp(character, "status")) {
        server_connectionless_status();
        return;
    }
    if (!strcmp(character, "log")) {
        server_connectionless_log();
        return;
    }
    if (!strcmp(character, "connect")) {
        server_connectionless_direct_connect();
        return;
    }
    if (!strcmp(character, "getchallenge")) {
        server_connectionless_challenge_get();
        return;
    }
    if (!strcmp(character, "rcon")) {
        server_connectionless_remote_command();
        return;
    }
    console_printf(
        "bad connectionless packet from %s:\n%s\n", network_address_to_string(network_from), string
    );
}

/*
==============================================================================

PACKET FILTERING
 

You can add or remove addresses from the filter list with:

addip <ip>
removeip <ip>

The ip address is specified in dot format, and any unspecified digits will match any value, so you can specify an entire class C network with "addip 192.246.40".

Removeip will only remove an address specified exactly the same way.  You cannot addip a subnet, then removeip a single host.

listip
Prints the current list of filters.

writeip
Dumps "addip <ip>" commands to listip.cfg so it can be execed at a later date.  The filter lists are not saved and restored by default, because I beleive it would cause too much confusion.

filterban <0 or 1>

If 1 (the default), then ip addresses matching the current list will be prohibited from entering the game.  This is the default setting.

If 0, then only addresses matching the list will be allowed.  This lets you easily set up a private game, or a game that only allows players from your local network.


==============================================================================
*/

typedef struct {
    uint32_t mask;
    uint32_t compare;
} ip_filter_t;

constexpr int32_t IP_FILTERS_MAX = 1024;

static ip_filter_t ip_filters[IP_FILTERS_MAX];
static int32_t ip_filters_count;

static console_variable_t filter_ban = {"filterban", "1"};

/*
=================
string_to_filter
=================
*/
[[nodiscard]] static bool string_to_filter(char *string, ip_filter_t *filter) {
    assert_true(string != nullptr);
    assert_true(filter != nullptr);

    uint8_t mask[4];
    uint8_t second[4];
    for (int32_t i = 0; i < 4; i++) {
        second[i] = 0;
        mask[i] = 0;
    }

    char number[128];
    for (int32_t i = 0; i < 4; i++) {
        if (*string < '0' || *string > '9') {
            console_printf("Bad filter address: %s\n", string);
            return false;
        }

        int32_t j = 0;
        for (int32_t digit = 0; loop_iteration_check(
                 *string >= '0' && *string <= '9', digit, static_cast<int32_t>(sizeof(number)) - 1
             );
             digit++) {
            number[j++] = *string++;
        }
        number[j] = 0;
        second[i] = static_cast<uint8_t>(server_string_to_integer(number));
        if (second[i] != 0) {
            mask[i] = 255;
        }

        if (!*string) {
            break;
        }
        string++;
    }

    filter->mask = *reinterpret_cast<uint32_t *>(mask);
    filter->compare = *reinterpret_cast<uint32_t *>(second);

    return true;
}

/*
=================
server_add_ip_command
=================
*/
void server_add_ip_command(void) {
    assert_true(ip_filters_count >= 0 && ip_filters_count <= IP_FILTERS_MAX);
    assert_true(command_argument_count_get() >= 1);
    int32_t i;

    for (i = 0; i < loop_bound_check(ip_filters_count, IP_FILTERS_MAX); i++) {
        if (ip_filters[i].compare == 0xffffffff) {
            break; // free spot
        }
    }
    if (i == ip_filters_count) {
        if (ip_filters_count == IP_FILTERS_MAX) {
            console_printf("IP filter list is full\n");
            return;
        }
        ip_filters_count++;
    }

    if (!string_to_filter(command_argument_get(1), &ip_filters[i])) {
        ip_filters[i].compare = 0xffffffff;
    }
}

/*
=================
server_remove_ip_command
=================
*/
void server_remove_ip_command(void) {
    assert_true(ip_filters_count >= 0 && ip_filters_count <= IP_FILTERS_MAX);
    assert_true(command_argument_count_get() >= 1);

    ip_filter_t filter;
    if (!string_to_filter(command_argument_get(1), &filter)) {
        return;
    }
    for (int32_t i = 0; i < loop_bound_check(ip_filters_count, IP_FILTERS_MAX); i++) {
        if (ip_filters[i].mask == filter.mask && ip_filters[i].compare == filter.compare) {
            for (int32_t j = i + 1; j < loop_bound_check(ip_filters_count, IP_FILTERS_MAX); j++) {
                ip_filters[j - 1] = ip_filters[j];
            }
            ip_filters_count--;
            console_printf("Removed.\n");
            return;
        }
    }
    console_printf("Didn't find %s.\n", command_argument_get(1));
}

/*
=================
server_list_ip_command
=================
*/
void server_list_ip_command(void) {
    assert_true(ip_filters_count >= 0 && ip_filters_count <= IP_FILTERS_MAX);
    assert_true(command_argument_count_get() >= 1);

    console_printf("Filter list:\n");
    uint8_t second[4];
    for (int32_t i = 0; i < loop_bound_check(ip_filters_count, IP_FILTERS_MAX); i++) {
        memory_copy(second, &ip_filters[i].compare, sizeof(second));
        console_printf("%3i.%3i.%3i.%3i\n", second[0], second[1], second[2], second[3]);
    }
}

/*
=================
server_write_ip_command
=================
*/
void server_write_ip_command(void) {
    assert_true(ip_filters_count >= 0 && ip_filters_count <= IP_FILTERS_MAX);
    assert_true(strlen(file_game_directory) < OPERATING_SYSTEM_PATH_MAX);

    char name[OPERATING_SYSTEM_PATH_MAX];
    string_format(name, "%s/listip.cfg", file_game_directory);

    console_printf("Writing %s.\n", name);

    FILE *file = fopen(name, "wb");
    if (!file) {
        console_printf("Couldn't open %s\n", name);
        return;
    }

    uint8_t second[4];
    for (int32_t i = 0; i < loop_bound_check(ip_filters_count, IP_FILTERS_MAX); i++) {
        memory_copy(second, &ip_filters[i].compare, sizeof(second));
        file_print(file, "addip %i.%i.%i.%i\n", second[0], second[1], second[2], second[3]);
    }

    file_close(file);
}

/*
=================
server_ban_send
=================
*/
static void server_ban_send(void) {
    assert_true(network_message.size_current >= 0);
    assert_true(network_message.data != nullptr);
    char data[128];

    data[0] = static_cast<char>(0xff);
    data[1] = static_cast<char>(0xff);
    data[2] = static_cast<char>(0xff);
    data[3] = static_cast<char>(0xff);
    data[4] = ANY_TO_CLIENT_PRINT;
    data[5] = 0;
    string_append(data, "\nbanned.\n");

    network_packet_send(static_cast<int32_t>(strlen(data)), data, network_from);
}

/*
=================
server_packet_filter
=================
*/
[[nodiscard]] static bool server_packet_filter(void) {
    assert_true(ip_filters_count >= 0 && ip_filters_count <= IP_FILTERS_MAX);
    assert_true(network_message.data != nullptr);

    uint32_t input = *reinterpret_cast<uint32_t *>(network_from.ip);

    for (int32_t i = 0; i < loop_bound_check(ip_filters_count, IP_FILTERS_MAX); i++) {
        if ((input & ip_filters[i].mask) == ip_filters[i].compare) {
            return static_cast<bool>(filter_ban.value);
        }
    }

    return !static_cast<bool>(filter_ban.value);
}

//============================================================================

/*
=================
server_client_packet_dispatch

Hands a sequenced packet to the connected client it belongs to. Returns false
when the packet is not from a known client.
=================
*/
[[nodiscard]] static bool server_client_packet_dispatch(int32_t query_port) {
    assert_true(query_port >= 0 && query_port <= 0xffff);
    assert_true(network_message.data != nullptr);
    // check for packets from connected clients
    server_client_t *client = server_static.clients;
    for (int32_t i = 0; i < CLIENTS_MAX; i++, client++) {
        if (client->state == CLIENT_SLOT_FREE) {
            continue;
        }
        if (!network_base_address_compare(network_from, client->network_channel.remote_address)) {
            continue;
        }
        if (client->network_channel.query_port != query_port) {
            continue;
        }
        if (client->network_channel.remote_address.port != network_from.port) {
            console_debug_printf("SV_ReadPackets: fixing up a translated port\n");
            client->network_channel.remote_address.port = network_from.port;
        }
        if (network_channel_process(
                &client->network_channel
            )) { // this is a valid, sequenced packet, so process it
            server_static.stats.packets++;
            client->send_message = true; // reply at end of frame
            if (client->state != CLIENT_SLOT_ZOMBIE) {
                server_client_message_execute(client);
            }
        }
        return true;
    }
    return false;
}

/*
=================
server_packets_read
=================
*/
static void server_packets_read(void) {
    assert_true(network_message.data != nullptr);
    assert_true(network_message.size_max >= 0);
    for (int32_t iteration = 0;
         loop_iteration_check(network_packet_get(), iteration, NETWORK_PACKETS_PER_PASS_MAX);
         iteration++) {
        if (server_packet_filter()) {
            server_ban_send(); // tell them we aren't listening...
            continue;
        }

        // check for connectionless packet (0xffffffff) first
        if (*reinterpret_cast<int32_t *>(network_message.data) == -1) {
            server_connectionless_packet();
            continue;
        }

        assert_true(
            network_message.size_current >= 0 &&
            network_message.size_current <= network_message.size_max
        );
        // read the qport out of the message so we can fix up
        // stupid address translating routers
        message_reading_begin();
        // the sequence number is not needed here.
        (void)message_long_read(); // sequence number
        // the sequence number is not needed here.
        (void)message_long_read(); // sequence number
        int32_t query_port = message_short_read() & 0xffff;

        // a packet that is not from a known client is ignored
        (void)server_client_packet_dispatch(query_port);
    }
}

/*
==================
server_timeouts_check

If a packet has not been received from a client in timeout.value
seconds, drop the conneciton.

When a client is normally dropped, the server_client_t goes into a zombie state
for a few seconds to make sure any final reliable message gets resent
if necessary
==================
*/
static void server_timeouts_check(void) {
    assert_true(timeout.string != nullptr);
    assert_true(zombie_time.string != nullptr);

    float drop_time = static_cast<float>(real_time - static_cast<double>(timeout.value));
    int32_t clients_count = 0;

    int32_t i;
    server_client_t *client;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (client->state == CLIENT_SLOT_CONNECTED || client->state == CLIENT_SLOT_SPAWNED) {
            if (!client->spectator) {
                clients_count++;
            }
            if (client->network_channel.received_last < drop_time) {
                server_broadcast_printf(PRINT_HIGH, "%s timed out\n", client->name);
                server_client_drop(client);
                client->state = CLIENT_SLOT_FREE; // don't bother with zombie state
            }
        }
        if (client->state == CLIENT_SLOT_ZOMBIE &&
            real_time - client->connection_started > static_cast<double>(zombie_time.value)) {
            client->state = CLIENT_SLOT_FREE; // can now be reused
        }
    }
    if (server.paused && !clients_count) {
        // nobody left, unpause the server
        server_pause_toggle("Pause released since no players are left.\n");
    }
}

/*
===================
server_console_commands_get

Add them exactly as if they had been typed at the console
===================
*/
static void server_console_commands_get(void) {
    char *command;

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, NETWORK_PACKETS_PER_PASS_MAX);
         iteration++) {
        command = system_console_input();
        if (!command) {
            break;
        }
        command_buffer_text_add(command);
    }
}

/*
===================
server_variables_check

===================
*/
static void server_variables_check(void) {
    assert_true(password.string != nullptr);
    assert_true(spectator_password.string != nullptr);
    static const char *password_last;
    static const char *spectator_password_last;

    if (password.string == password_last && spectator_password.string == spectator_password_last) {
        return;
    }
    password_last = password.string;
    spectator_password_last = spectator_password.string;

    int32_t value = 0;
    if (password_last && password_last[0] && strcmp(password_last, "none") != 0) {
        value |= 1;
    }
    if (spectator_password_last && spectator_password_last[0] &&
        strcmp(spectator_password_last, "none") != 0) {
        value |= 2;
    }

    console_printf("Updated needpass.\n");
    if (!value) {
        info_value_set(server_static.info, "needpass", "", SERVER_INFO_STRING_MAX);
    } else {
        info_value_set(
            server_static.info,
            "needpass",
            string_format_temporary("%i", value),
            SERVER_INFO_STRING_MAX
        );
    }
}

/*
==================
server_frame

==================
*/
void server_frame(float time) {
    assert_true(time >= 0.0F);
    assert_true(server_static.stats.count >= 0 && server_static.stats.count < STAT_FRAMES);
    static double start;
    static double end;

    start = system_double_time();
    server_static.stats.idle += start - end;

    // keep the random time dependent: called only to advance the random sequence.
    (void)server_random_integer();

    // decide the simulation time
    if (!server.paused) {
        real_time += static_cast<double>(time);
        server.time += static_cast<double>(time);
    }

    // check timeouts
    server_timeouts_check();

    // toggle the log buffer if full
    server_log_check();

    // move autonomous things around if enough time has passed
    if (!server.paused) {
        server_physics();
    }

    // get packets
    server_packets_read();

    // check for commands typed to the host
    server_console_commands_get();

    // process console commands
    command_buffer_execute();

    server_variables_check();

    // send messages back to the clients that had packets read this frame
    server_client_messages_send();

    // send a heartbeat to the master if needed
    master_heartbeat();

    assert_true(real_time >= 0.0 && server.time >= 0.0);
    // collect timing statistics
    end = system_double_time();
    server_static.stats.active += end - start;
    if (++server_static.stats.count == STAT_FRAMES) {
        server_static.stats.latched_active = server_static.stats.active;
        server_static.stats.latched_idle = server_static.stats.idle;
        server_static.stats.latched_packets = server_static.stats.packets;
        server_static.stats.active = 0;
        server_static.stats.idle = 0;
        server_static.stats.packets = 0;
        server_static.stats.count = 0;
    }
}

/*
===============
server_local_initialize
===============
*/
static void server_console_variables_register(void) {
    assert_true(!host_initialized);
    assert_true(server_static.log_sequence == 0);
    console_variable_register(&remote_console_password);
    console_variable_register(&password);
    console_variable_register(&spectator_password);

    console_variable_register(&server_tic_min);
    console_variable_register(&server_tic_max);

    console_variable_register(&frag_limit);
    console_variable_register(&time_limit);
    console_variable_register(&team_play);
    console_variable_register(&same_level);
    console_variable_register(&clients_max);
    console_variable_register(&spectators_max);
    console_variable_register(&host_name);
    console_variable_register(&deathmatch);
    console_variable_register(&spawn);
    console_variable_register(&water_visibility);

    console_variable_register(&developer);

    console_variable_register(&timeout);
    console_variable_register(&zombie_time);

    console_variable_register(&server_velocity_max);
    console_variable_register(&server_gravity);
    console_variable_register(&server_stop_speed);
    console_variable_register(&server_speed_max);
    console_variable_register(&server_spectator_speed_max);
    console_variable_register(&server_accelerate);
    console_variable_register(&server_air_accelerate);
    console_variable_register(&server_water_accelerate);
    console_variable_register(&server_friction);
    console_variable_register(&server_water_friction);

    console_variable_register(&server_aim);

    console_variable_register(&filter_ban);

    console_variable_register(&allow_download);
    console_variable_register(&allow_download_skins);
    console_variable_register(&allow_download_models);
    console_variable_register(&allow_download_sounds);
    console_variable_register(&allow_download_maps);

    console_variable_register(&server_high_characters);

    console_variable_register(&server_phs);

    console_variable_register(&pausable);
}

static void server_local_initialize(void) {
    assert_true(!host_initialized);
    assert_true(server_static.log_sequence == 0);

    server_operator_commands_initialize();
    server_user_initialize();

    server_console_variables_register();

    command_add("addip", COMMAND_SERVER_ADD_IP_COMMAND);
    command_add("removeip", COMMAND_SERVER_REMOVE_IP_COMMAND);
    command_add("listip", COMMAND_SERVER_LIST_IP_COMMAND);
    command_add("writeip", COMMAND_SERVER_WRITE_IP_COMMAND);

    for (int32_t i = 0; i < MODELS_MAX; i++) {
        string_format(local_models[i], "*%i", i);
    }

    info_value_set_star(
        server_static.info,
        "*version",
        string_format_temporary("%4.2f", VERSION),
        SERVER_INFO_STRING_MAX
    );

    // init fraglog stuff
    server_static.log_sequence = 1;
    server_static.log_time = real_time;
    server_static.log[0].data = server_static.log_buffer[0];
    server_static.log[0].size_max = sizeof(server_static.log_buffer[0]);
    server_static.log[0].size_current = 0;
    server_static.log[0].allow_overflow = true;
    server_static.log[1].data = server_static.log_buffer[1];
    server_static.log[1].size_max = sizeof(server_static.log_buffer[1]);
    server_static.log[1].size_current = 0;
    server_static.log[1].allow_overflow = true;
    assert_true(server_static.log[0].size_max > 0 && server_static.log[1].size_max > 0);
}

//============================================================================

/*
================
master_heartbeat

Send a message to the master every few minutes to
let it know we are alive, and log information
================
*/
constexpr int32_t HEARTBEAT_SECONDS = 300;

void master_heartbeat(void) {
    assert_true(server_static.heartbeat_sequence >= 0);

    if (real_time - server_static.heartbeat_last < HEARTBEAT_SECONDS) {
        return; // not time to send yet
    }

    server_static.heartbeat_last = real_time;

    int32_t active;
    //
    // count active users
    //
    active = 0;
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        if (server_static.clients[i].state == CLIENT_SLOT_CONNECTED ||
            server_static.clients[i].state == CLIENT_SLOT_SPAWNED) {
            active++;
        }
    }

    server_static.heartbeat_sequence++;
    assert_true(active >= 0 && active <= CLIENTS_MAX);
    char string[2048];
    string_format(
        string, "%c\n%i\n%i\n", SERVER_TO_MASTER_HEARTBEAT, server_static.heartbeat_sequence, active
    );

    // send to group master
    for (int32_t i = 0; i < MASTERS_MAX; i++) {
        if (master_address[i].port) {
            console_printf(
                "Sending heartbeat to %s\n", network_address_to_string(master_address[i])
            );
            network_packet_send(static_cast<int32_t>(strlen(string)), string, master_address[i]);
        }
    }
}

/*
=================
master_shutdown

Informs all masters that this server is going down
=================
*/
void master_shutdown(void) {
    char string[2048];
    string_format(string, "%c\n", SERVER_TO_MASTER_SHUTDOWN);

    // send to group master
    for (int32_t i = 0; i < MASTERS_MAX; i++) {
        if (master_address[i].port) {
            console_printf(
                "Sending heartbeat to %s\n", network_address_to_string(master_address[i])
            );
            network_packet_send(static_cast<int32_t>(strlen(string)), string, master_address[i]);
        }
    }
}

/*
=================
server_user_name_trim

Trims the white space around the user name.
=================
*/
static void server_user_name_trim(char (&name_new)[80], const char *value) {
    assert_true(value != nullptr);
    assert_true(sizeof(name_new) > 1);
    // trim user name
    string_copy_count(name_new, value, sizeof(name_new) - 1);
    name_new[sizeof(name_new) - 1] = 0;

    char *cursor = name_new;
    for (int32_t iteration = 0; loop_iteration_check(
             (*cursor == ' ' || *cursor == '\r' || *cursor == '\n') && *cursor != '\0',
             iteration,
             static_cast<int32_t>(sizeof(name_new))
         );
         iteration++, cursor++) {
    }

    if (cursor != name_new && !*cursor) {
        //white space only
        string_copy(name_new, "unnamed");
        cursor = name_new;
    }

    if (cursor != name_new && *cursor) {
        char *destination = name_new;
        for (int32_t iteration = 0; loop_iteration_check(
                 *cursor != '\0', iteration, static_cast<int32_t>(sizeof(name_new))
             );
             iteration++, *destination++ = *cursor++) {
        }
        *destination = 0;
    }
    // An empty name (the client sent none) has no last character to trim:
    // cursor would start one byte before name_new and read outside it. The
    // known fuzz crash was exactly this (stack-buffer-underflow).
    assert_true(strlen(name_new) < sizeof(name_new));
    if (name_new[0] != 0) {
        cursor = name_new + strlen(name_new) - 1;
        assert_true(cursor >= name_new);
        for (int32_t iteration = 0; loop_iteration_check(
                 cursor != name_new && (*cursor == ' ' || *cursor == '\r' || *cursor == '\n'),
                 iteration,
                 static_cast<int32_t>(sizeof(name_new))
             );
             iteration++, cursor--) {
        }
        cursor[1] = 0;
    }
}

/*
=================
server_user_name_unique

Renames the user when another spawned client already uses the name.
Returns the user's name in the info string.
=================
*/
[[nodiscard]] static char *server_user_name_unique(server_client_t *other_client, char *value) {
    assert_true(other_client != nullptr && value != nullptr);
    assert_true(strlen(other_client->user_info) < sizeof(other_client->user_info));
    int32_t duplicate_count = 1;
    // check to see if another user by the same name exists
    for (int32_t attempt = 0; loop_iteration_check(true, attempt, CLIENTS_MAX + 1); attempt++) {
        int32_t i = 0;
        server_client_t *client = server_static.clients;
        for (; i < CLIENTS_MAX; i++, client++) {
            if (client->state != CLIENT_SLOT_SPAWNED || client == other_client) {
                continue;
            }
            if (!strcasecmp(client->name, value)) {
                break;
            }
        }
        if (i != CLIENTS_MAX) { // dup name
            if (strlen(value) > sizeof(other_client->name) - 1) {
                value[sizeof(other_client->name) - 4] = 0;
            }
            char *cursor = value;

            if (value[0] == '(') {
                if (value[2] == ')') {
                    cursor = value + 3;
                } else if (value[3] == ')') {
                    cursor = value + 4;
                }
            }

            char name_new[80];
            string_format(name_new, "(%d)%-.40s", duplicate_count++, cursor);
            info_value_set(other_client->user_info, "name", name_new, INFO_STRING_MAX);
            value = info_value_get(other_client->user_info, "name");
        } else {
            break;
        }
    }
    return value;
}

/*
=================
server_user_name_change_announce

Kicks a client that changes its name too often. Returns false when the
client was dropped.
=================
*/
[[nodiscard]] static bool
server_user_name_change_announce(server_client_t *other_client, const char *value) {
    assert_true(other_client != nullptr && value != nullptr);
    assert_true(strlen(other_client->name) < sizeof(other_client->name));
    if (strncmp(value, other_client->name, strlen(other_client->name)) != 0) {
        if (!server.paused) {
            if (!static_cast<bool>(other_client->name_time_last) ||
                real_time - static_cast<double>(other_client->name_time_last) > 5) {
                other_client->name_count_last = 0;
                other_client->name_time_last = static_cast<float>(real_time);
            } else if (other_client->name_count_last++ > 4) {
                server_broadcast_printf(
                    PRINT_HIGH, "%s was kicked for name spam\n", other_client->name
                );
                server_client_printf(
                    other_client, PRINT_HIGH, "You were kicked from the game for name spamming\n"
                );
                server_client_drop(other_client);
                return false;
            }
        }

        if (other_client->state >= CLIENT_SLOT_SPAWNED && !other_client->spectator) {
            server_broadcast_printf(
                PRINT_HIGH, "%s changed name to %s\n", other_client->name, value
            );
        }
    }
    return true;
}

// Pull specific info from a newly changed userinfo string
// into a more C freindly form.
void server_user_info_extract(server_client_t *other_client) {
    assert_true(other_client != nullptr);
    assert_true(
        other_client >= server_static.clients && other_client < server_static.clients + CLIENTS_MAX
    );
    assert_true(strlen(other_client->user_info) < sizeof(other_client->user_info));
    // name for C code
    char *value = info_value_get(other_client->user_info, "name");

    char name_new[80];
    server_user_name_trim(name_new, value);

    if (strcmp(value, name_new) != 0) {
        info_value_set(other_client->user_info, "name", name_new, INFO_STRING_MAX);
        value = info_value_get(other_client->user_info, "name");
    }

    if (!value[0] || !strcasecmp(value, "console")) {
        info_value_set(other_client->user_info, "name", "unnamed", INFO_STRING_MAX);
        value = info_value_get(other_client->user_info, "name");
    }

    value = server_user_name_unique(other_client, value);

    if (!server_user_name_change_announce(other_client, value)) {
        return;
    }

    string_copy_count(other_client->name, value, sizeof(other_client->name) - 1);

    // rate command
    value = info_value_get(other_client->user_info, "rate");
    if (strlen(value)) {
        int32_t rate = server_string_to_integer(value);
        if (rate < 500) {
            rate = 500;
        }
        if (rate > 10000) {
            rate = 10000;
        }
        other_client->network_channel.rate = 1.0 / rate;
    }

    // msg command
    value = info_value_get(other_client->user_info, "msg");
    if (strlen(value)) {
        other_client->message_level = server_string_to_integer(value);
    }
}

//============================================================================

/*
====================
server_network_initialize
====================
*/
static void server_network_initialize(void) {
    assert_true(!host_initialized);
    int32_t port = PORT_SERVER;
    int32_t position = argument_find("-port");
    if (position && position < command_line_argument_count) {
        port = server_string_to_integer(command_line_argument_values[position + 1]);
        console_printf("Port: %i\n", port);
    }
    assert_true(port > 0 && port <= 65535);
    network_initialize(port);

    network_channel_initialize();

    // heartbeats will allways be sent to the id master
    server_static.heartbeat_last = -99999; // send immediately
    //	network_string_to_address ("192.246.40.70:27000", &idmaster_adr);
}

/*
====================
server_initialize
====================
*/
static void server_memory_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_base != nullptr);
    argument_initialize(parameters->argument_count, command_line_argument_values);
    argument_add("-game");
    argument_add("qw");

    if (argument_find("-minmemory")) {
        parameters->memory_size = MEMORY_MIN;
    }

    host_parameters = *parameters;

    if (parameters->memory_size < MEMORY_MIN) {
        server_error(
            "Only %4.1f megs of memory reported, can't execute game",
            static_cast<double>(
                static_cast<float>(parameters->memory_size) / static_cast<float>(0x100000)
            )
        );
    }

    memory_initialize(parameters->memory_base, parameters->memory_size);
    command_buffer_initialize();
    command_initialize();

    common_initialize();
}

void server_initialize(quake_parameters_t *parameters) {
    assert_true(parameters != nullptr);
    assert_true(parameters->memory_base != nullptr);
    server_memory_initialize(parameters);

    progs_initialize();
    model_initialize();

    server_network_initialize();

    server_local_initialize();
    system_initialize();
    player_move_initialize();

    // zero bytes: only the name of the hunk level is recorded.
    (void)hunk_name_allocate(0, "-HOST_HUNKLEVEL-");
    host_hunk_level = hunk_low_mark();

    command_buffer_text_insert("exec server.cfg\n");

    host_initialized = true;

    console_printf("Exe: " __TIME__ " " __DATE__ "\n");
    console_printf("%4.1f megabyte heap\n", parameters->memory_size / (1024 * 1024.0));

    console_printf("\nServer Version %4.2f (Build %04d)\n\n", VERSION, build_number_get());

    console_printf("======== QuakeWorld Initialized ========\n");

    // process command line arguments
    command_stuff_commands_command();
    command_buffer_execute();

    // if a map wasn't specified on the command line, spawn start.map
    if (server.state == SERVER_STATE_DEAD) {
        command_string_execute("map start");
    }
    if (server.state == SERVER_STATE_DEAD) {
        server_error("Couldn't spawn a server");
    }
}
