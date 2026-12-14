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
// network_main.cpp

#include "quake_definitions.h"
#include "network_vcr.h"

network_socket_t *network_active_sockets = NULL;
network_socket_t *network_free_sockets = NULL;
int32_t network_sockets_count = 0;

bool serial_available = false;
bool ipx_available = false;
bool tcp_ip_available = false;

int32_t network_host_port;
int32_t default_network_host_port = 26000;

char my_ipx_address[NETWORK_NAME_LENGTH];
char my_tcp_ip_address[NETWORK_NAME_LENGTH];

// No serial/modem driver exists on Linux (serial_available is never set), so
// these configuration hooks only record nothing and report defaults.
void serial_port_configuration_get(
    int32_t port_number, int32_t *port, int32_t *interrupt_request, int32_t *baud, bool *use_modem
) {
    assert_true(port != nullptr);
    assert_true(interrupt_request != nullptr);
    assert_true(baud != nullptr);
    assert_true(use_modem != nullptr);

    if (port_number != 0) {
        system_error("%s: bad port %d", __func__, port_number);
    }
    *port = 0;
    *interrupt_request = 0;
    *baud = 0;
    *use_modem = false;
}

void serial_port_configuration_set(
    int32_t port_number, int32_t port, int32_t interrupt_request, int32_t baud, bool use_modem
) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    if (port_number != 0) {
        system_error("%s: bad port %d", __func__, port_number);
    }
    (void)port;
    (void)interrupt_request;
    (void)baud;
    (void)use_modem;
}

void modem_configuration_get(
    int32_t port_number, char *dial_type, char *clear, char *initialize, char *hang_up
) {
    assert_true(dial_type != nullptr);
    assert_true(clear != nullptr);
    assert_true(initialize != nullptr);
    assert_true(hang_up != nullptr);

    if (port_number != 0) {
        system_error("%s: bad port %d", __func__, port_number);
    }
    *dial_type = 'T';
    clear[0] = 0;
    initialize[0] = 0;
    hang_up[0] = 0;
}

void modem_configuration_set(
    int32_t port_number,
    const char *dial_type,
    const char *clear,
    const char *initialize,
    const char *hang_up
) {
    assert_true(dial_type != nullptr);
    assert_true(clear != nullptr);
    assert_true(initialize != nullptr);
    assert_true(hang_up != nullptr);

    if (port_number != 0) {
        system_error("%s: bad port %d", __func__, port_number);
    }
    (void)dial_type;
    (void)clear;
    (void)initialize;
    (void)hang_up;
}

static bool listening = false;

bool slist_in_progress = false;
bool slist_silent = false;
bool slist_local = true;
static double slist_start_time;
static int32_t slist_last_shown;

static void slist_send(void);
static void slist_poll(void);
static poll_procedure_t slist_send_procedure = {NULL, 0.0, POLL_SLIST_SEND};
static poll_procedure_t slist_poll_procedure = {NULL, 0.0, POLL_SLIST_POLL};

sized_buffer_t network_message;
int32_t network_active_connections = 0;

int32_t messages_sent = 0;
int32_t messages_received = 0;
int32_t unreliable_messages_sent = 0;
int32_t unreliable_messages_received = 0;

static console_variable_t network_message_timeout = {"net_messagetimeout", "300"};
console_variable_t host_name = {"hostname", "UNNAMED"};

static bool configuration_restored = false;
static console_variable_t configuration_serial_port = {"_config_com_port", "0x3f8", true};
static console_variable_t configuration_serial_interrupt_request = {"_config_com_irq", "4", true};
static console_variable_t configuration_serial_baud = {"_config_com_baud", "57600", true};
static console_variable_t configuration_serial_modem = {"_config_com_modem", "1", true};
static console_variable_t configuration_modem_dial_type = {"_config_modem_dialtype", "T", true};
static console_variable_t configuration_modem_clear = {"_config_modem_clear", "ATZ", true};
static console_variable_t configuration_modem_initialize = {"_config_modem_init", "", true};
static console_variable_t configuration_modem_hang_up = {"_config_modem_hangup", "AT H", true};

int32_t vcr_file = -1;
bool recording = false;

// these two macros are to make the code more readable

int32_t network_driver_level;

double network_time;

[[nodiscard]] double network_time_set(void) {
    assert_true(network_active_connections >= 0);

    assert_true(network_time >= 0.0);

    network_time = system_float_time();
    return network_time;
}

/*
===================
network_socket_new

Called by drivers when a new communications endpoint is required
The sequence and buffer fields will be filled in properly
===================
*/
[[nodiscard]] network_socket_t *network_socket_new(void) {
    assert_true(network_active_connections >= 0);
    assert_true(network_active_connections <= SCOREBOARD_MAX);

    network_socket_t *connection;

    if (network_free_sockets == NULL) {
        return NULL;
    }

    if (network_active_connections >= server_static.clients_max) {
        return NULL;
    }

    // get one from free list
    connection = network_free_sockets;
    network_free_sockets = connection->next;

    // add it to active list
    connection->next = network_active_sockets;
    network_active_sockets = connection;

    connection->disconnected = false;
    connection->connect_time = network_time;
    string_copy(connection->address, "UNSET ADDRESS");
    connection->driver = network_driver_level;
    connection->socket = 0;
    connection->driver_data = NULL;
    connection->can_send = true;
    connection->send_next = false;
    connection->last_message_time = network_time;
    connection->acknowledge_sequence = 0;
    connection->send_sequence = 0;
    connection->unreliable_send_sequence = 0;
    connection->send_message_length = 0;
    connection->receive_sequence = 0;
    connection->unreliable_receive_sequence = 0;
    connection->receive_message_length = 0;

    return connection;
}

void network_socket_free(network_socket_t *connection) {
    assert_true(connection != nullptr);

    network_socket_t *string;

    // remove it from active list
    if (connection == network_active_sockets) {
        network_active_sockets = network_active_sockets->next;
    } else {
        string = network_active_sockets;
        for (int32_t walked = 0;
             loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
             walked++, string = string->next) {
            assert_true(walked < network_sockets_count);
            if (string->next == connection) {
                string->next = connection->next;
                break;
            }
        }
        if (!string) {
            system_error("NET_FreeQSocket: not active\n");
        }
    }

    // add it to free list
    connection->next = network_free_sockets;
    network_free_sockets = connection;
    connection->disconnected = true;
}

void network_listen_command(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    if (command_argument_count_get() != 2) {
        console_printf("\"listen\" is \"%u\"\n", listening ? 1 : 0);
        return;
    }

    listening = string_to_integer(command_argument_get(1)) != 0;

    for (network_driver_level = 0; network_driver_level < network_drivers_count;
         network_driver_level++) {
        if (!network_drivers[network_driver_level].initialized) {
            continue;
        }
        network_driver_listen(network_drivers[network_driver_level].kind, listening);
    }
}

void host_max_players_command(void) {
    assert_true(server_static.clients_max_limit >= 1);
    assert_true(server_static.clients_max_limit <= SCOREBOARD_MAX);

    int32_t count;

    if (command_argument_count_get() != 2) {
        console_printf("\"maxplayers\" is \"%u\"\n", server_static.clients_max);
        return;
    }

    if (server.active) {
        console_printf("maxplayers can not be changed while a server is running.\n");
        return;
    }

    count = string_to_integer(command_argument_get(1));
    if (count < 1) {
        count = 1;
    }
    if (count > server_static.clients_max_limit) {
        count = server_static.clients_max_limit;
        console_printf("\"maxplayers\" set to \"%u\"\n", count);
    }

    if ((count == 1) && listening) {
        command_buffer_text_add("listen 0\n");
    }

    if ((count > 1) && (!listening)) {
        command_buffer_text_add("listen 1\n");
    }

    server_static.clients_max = count;
    if (count == 1) {
        console_variable_set("deathmatch", "0");
    } else {
        console_variable_set("deathmatch", "1");
    }
}

void network_port_command(void) {
    assert_true(network_host_port >= 0);
    assert_true(default_network_host_port >= 0);

    int32_t count;

    if (command_argument_count_get() != 2) {
        console_printf("\"port\" is \"%u\"\n", network_host_port);
        return;
    }

    count = string_to_integer(command_argument_get(1));
    if (count < 1 || count > 65534) {
        console_printf("Bad value, must be between 1 and 65534\n");
        return;
    }

    default_network_host_port = count;
    network_host_port = count;

    if (listening) {
        // force a change to the new port
        command_buffer_text_add("listen 0\n");
        command_buffer_text_add("listen 1\n");
    }
}

static void slist_header_print(void) {
    assert_true(slist_last_shown <= HOST_CACHE_SIZE);
    assert_true(slist_last_shown >= 0);

    console_printf("Server          Map             Users\n");
    console_printf("--------------- --------------- -----\n");
    slist_last_shown = 0;
}

static void slist_print(void) {
    assert_true(host_cache_count >= 0);
    assert_true(host_cache_count <= HOST_CACHE_SIZE);
    assert_true(slist_last_shown >= 0);

    int32_t count;

    for (count = slist_last_shown; count < host_cache_count; count++) {
        if (host_cache[count].users_max) {
            console_printf(
                "%-15.15s %-15.15s %2u/%2u\n",
                host_cache[count].name,
                host_cache[count].map,
                host_cache[count].users,
                host_cache[count].users_max
            );
        } else {
            console_printf("%-15.15s %-15.15s\n", host_cache[count].name, host_cache[count].map);
        }
    }
    slist_last_shown = count;
}

static void slist_trailer_print(void) {
    assert_true(host_cache_count >= 0);
    assert_true(host_cache_count <= HOST_CACHE_SIZE);

    if (host_cache_count) {
        console_printf("== end list ==\n\n");
    } else {
        console_printf("No Quake servers found.\n\n");
    }
}

void network_slist_command(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(host_cache_count >= 0);

    if (slist_in_progress) {
        return;
    }

    if (!slist_silent) {
        console_printf("Looking for Quake servers...\n");
        slist_header_print();
    }

    slist_in_progress = true;
    slist_start_time = system_float_time();

    poll_procedure_schedule(&slist_send_procedure, 0.0);
    poll_procedure_schedule(&slist_poll_procedure, 0.1);

    host_cache_count = 0;
}

static void slist_send(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(slist_last_shown >= 0);

    for (network_driver_level = 0; network_driver_level < network_drivers_count;
         network_driver_level++) {
        if (!slist_local && network_driver_level == 0) {
            continue;
        }
        if (!network_drivers[network_driver_level].initialized) {
            continue;
        }
        network_driver_search_for_hosts(network_drivers[network_driver_level].kind, true);
    }

    if ((system_float_time() - slist_start_time) < 0.5) {
        poll_procedure_schedule(&slist_send_procedure, 0.75);
    }
}

static void slist_poll(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(slist_in_progress);
    assert_true(host_cache_count >= 0);
    assert_true(host_cache_count <= HOST_CACHE_SIZE);

    for (network_driver_level = 0; network_driver_level < network_drivers_count;
         network_driver_level++) {
        if (!slist_local && network_driver_level == 0) {
            continue;
        }
        if (!network_drivers[network_driver_level].initialized) {
            continue;
        }
        network_driver_search_for_hosts(network_drivers[network_driver_level].kind, false);
    }

    if (!slist_silent) {
        slist_print();
    }

    if ((system_float_time() - slist_start_time) < 1.5) {
        poll_procedure_schedule(&slist_poll_procedure, 0.1);
        return;
    }

    if (!slist_silent) {
        slist_trailer_print();
    }
    slist_in_progress = false;
    slist_silent = false;
    slist_local = true;
}

/*
===================
network_connect
===================
*/

int32_t host_cache_count = 0;
host_cache_entry_t host_cache[HOST_CACHE_SIZE];

// Tries each initialized driver below numdrivers in turn; prints the server
// list if none connects to host.
[[nodiscard]] static network_socket_t *
network_drivers_connect(const char *host, int32_t drivers_count) {
    assert_true(drivers_count <= network_drivers_count);

    assert_true(drivers_count >= 0);

    network_socket_t *result;

    for (network_driver_level = 0; network_driver_level < drivers_count; network_driver_level++) {
        if (!network_drivers[network_driver_level].initialized) {
            continue;
        }
        result = network_driver_connect(network_drivers[network_driver_level].kind, host);
        if (result) {
            return result;
        }
    }

    if (host) {
        console_printf("\n");
        slist_header_print();
        slist_print();
        slist_trailer_print();
    }

    return NULL;
}

[[nodiscard]] network_socket_t *network_connect(const char *host) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(host_cache_count >= 0);
    assert_true(host_cache_count <= HOST_CACHE_SIZE);

    int32_t count;
    int32_t drivers_count = network_drivers_count;

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    if (host && *host == 0) {
        host = NULL;
    }

    if (host) {
        if (string_compare_case_insensitive(host, "local") == 0) {
            return network_drivers_connect(host, 1);
        }

        if (host_cache_count) {
            for (count = 0; count < host_cache_count; count++) {
                if (string_compare_case_insensitive(host, host_cache[count].name) == 0) {
                    host = host_cache[count].name_compact;
                    break;
                }
            }
            if (count < host_cache_count) {
                return network_drivers_connect(host, drivers_count);
            }
        }
    }

    slist_silent = host != nullptr;
    network_slist_command();

    for (int32_t pass = 0; loop_iteration_check(slist_in_progress, pass, POLL_PASSES_MAX); pass++) {
        network_poll();
    }

    if (host == NULL) {
        if (host_cache_count != 1) {
            return NULL;
        }
        host = host_cache[0].name_compact;
        console_printf("Connecting to...\n%s @ %s\n\n", host_cache[0].name, host);
    }

    if (host_cache_count) {
        for (count = 0; count < host_cache_count; count++) {
            if (string_compare_case_insensitive(host, host_cache[count].name) == 0) {
                host = host_cache[count].name_compact;
                break;
            }
        }
    }

    return network_drivers_connect(host, drivers_count);
}

/*
===================
network_new_connections_check
===================
*/

static struct {
    double time;
    int32_t opcode;
    int32_t session;
} vcr_connect_record;

[[nodiscard]] network_socket_t *network_new_connections_check(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    network_socket_t *result;

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    for (network_driver_level = 0; network_driver_level < network_drivers_count;
         network_driver_level++) {
        if (!network_drivers[network_driver_level].initialized) {
            continue;
        }
        if (network_driver_level && !listening) {
            continue;
        }
        result = network_driver_new_connections_check(network_drivers[network_driver_level].kind);
        if (result) {
            if (recording) {
                vcr_connect_record.time = host_time;
                vcr_connect_record.opcode = VCR_OPERATION_CONNECT;
                vcr_connect_record.session = reinterpret_cast<int32_t>(result);
                system_file_write_exact(vcr_file, &vcr_connect_record, sizeof(vcr_connect_record));
                system_file_write_exact(vcr_file, result->address, NETWORK_NAME_LENGTH);
            }
            return result;
        }
    }

    if (recording) {
        vcr_connect_record.time = host_time;
        vcr_connect_record.opcode = VCR_OPERATION_CONNECT;
        vcr_connect_record.session = 0;
        system_file_write_exact(vcr_file, &vcr_connect_record, sizeof(vcr_connect_record));
    }

    return NULL;
}

/*
===================
network_close
===================
*/
void network_close(network_socket_t *connection) {
    if (!connection) {
        return;
    }

    if (connection->disconnected) {
        return;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    // call the network_driver_close function
    assert_true(connection->driver >= 0);
    assert_true(connection->driver < array_count(network_drivers));
    network_driver_close(network_drivers[connection->driver].kind, connection);

    network_socket_free(connection);
}

/*
=================
network_message_get

If there is a complete message, return it in network_message

returns 0 if no data is waiting
returns 1 if a message was received
returns -1 if connection is invalid
=================
*/

static struct {
    double time;
    int32_t opcode;
    int32_t session;
    int32_t result;
    int32_t length;
} vcr_get_message_record;

extern void stats_print(network_socket_t *string);

[[nodiscard]] int32_t network_message_get(network_socket_t *connection) {
    int32_t result;

    if (!connection) {
        return -1;
    }

    if (connection->disconnected) {
        console_printf("NET_GetMessage: disconnected socket\n");
        return -1;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    assert_true(connection->driver >= 0);
    assert_true(connection->driver < array_count(network_drivers));
    result = network_driver_message_get(network_drivers[connection->driver].kind, connection);

    // see if this connection has timed out
    if (result == 0 && connection->driver) {
        if (network_time - connection->last_message_time >
            static_cast<double>(network_message_timeout.value)) {
            network_close(connection);
            return -1;
        }
    }

    if (result > 0) {
        if (connection->driver) {
            connection->last_message_time = network_time;
            if (result == 1) {
                messages_received++;
            } else if (result == 2) {
                unreliable_messages_received++;
            }
        }

        if (recording) {
            vcr_get_message_record.time = host_time;
            vcr_get_message_record.opcode = VCR_OPERATION_GET_MESSAGE;
            vcr_get_message_record.session = reinterpret_cast<int32_t>(connection);
            vcr_get_message_record.result = result;
            vcr_get_message_record.length = network_message.size_current;
            system_file_write_exact(vcr_file, &vcr_get_message_record, 24);
            system_file_write_exact(vcr_file, network_message.data, network_message.size_current);
        }
    } else {
        if (recording) {
            vcr_get_message_record.time = host_time;
            vcr_get_message_record.opcode = VCR_OPERATION_GET_MESSAGE;
            vcr_get_message_record.session = reinterpret_cast<int32_t>(connection);
            vcr_get_message_record.result = result;
            system_file_write_exact(vcr_file, &vcr_get_message_record, 20);
        }
    }

    return result;
}

/*
==================
network_message_send

Try to send a complete length+message unit over the reliable stream.
returns 0 if the message cannot be delivered reliably, but the connection
		is still considered valid
returns 1 if the message was sent properly
returns -1 if the connection died
==================
*/
static struct {
    double time;
    int32_t opcode;
    int32_t session;
    int32_t r;
} vcr_send_message_record;

[[nodiscard]] int32_t network_message_send(network_socket_t *connection, sized_buffer_t *data) {
    assert_true(data != nullptr);
    assert_true(data->size_current >= 0);

    int32_t result;

    if (!connection) {
        return -1;
    }

    if (connection->disconnected) {
        console_printf("NET_SendMessage: disconnected socket\n");
        return -1;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();
    assert_true(connection->driver >= 0);
    assert_true(connection->driver < array_count(network_drivers));
    result =
        network_driver_message_send(network_drivers[connection->driver].kind, connection, data);
    if (result == 1 && connection->driver) {
        messages_sent++;
    }

    if (recording) {
        vcr_send_message_record.time = host_time;
        vcr_send_message_record.opcode = VCR_OPERATION_SEND_MESSAGE;
        vcr_send_message_record.session = reinterpret_cast<int32_t>(connection);
        vcr_send_message_record.r = result;
        system_file_write_exact(vcr_file, &vcr_send_message_record, 20);
    }

    return result;
}

[[nodiscard]] int32_t
network_unreliable_message_send(network_socket_t *connection, sized_buffer_t *data) {
    assert_true(data != nullptr);

    int32_t result;

    if (!connection) {
        return -1;
    }

    if (connection->disconnected) {
        console_printf("NET_SendMessage: disconnected socket\n");
        return -1;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();
    assert_true(connection->driver >= 0);
    assert_true(connection->driver < array_count(network_drivers));
    result = network_driver_unreliable_message_send(
        network_drivers[connection->driver].kind, connection, data
    );
    if (result == 1 && connection->driver) {
        unreliable_messages_sent++;
    }

    if (recording) {
        vcr_send_message_record.time = host_time;
        vcr_send_message_record.opcode = VCR_OPERATION_SEND_MESSAGE;
        vcr_send_message_record.session = reinterpret_cast<int32_t>(connection);
        vcr_send_message_record.r = result;
        system_file_write_exact(vcr_file, &vcr_send_message_record, 20);
    }

    return result;
}

/*
==================
network_can_send_message

Returns true or false if the given qsocket can currently accept a
message to be transmitted.
==================
*/
[[nodiscard]] bool network_can_send_message(network_socket_t *connection) {
    int32_t result;

    if (!connection) {
        return false;
    }

    if (connection->disconnected) {
        return false;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    assert_true(connection->driver >= 0);
    assert_true(connection->driver < array_count(network_drivers));
    result = static_cast<int32_t>(
        network_driver_can_send_message(network_drivers[connection->driver].kind, connection)
    );

    if (recording) {
        vcr_send_message_record.time = host_time;
        vcr_send_message_record.opcode = VCR_OPERATION_CAN_SEND_MESSAGE;
        vcr_send_message_record.session = reinterpret_cast<int32_t>(connection);
        vcr_send_message_record.r = result;
        system_file_write_exact(vcr_file, &vcr_send_message_record, 20);
    }

    return result != 0;
}

// First pass of a broadcast: sends at once to every client whose connection
// needs no polling and marks which of the others still have to be served.
// Returns how many connections must be polled.
[[nodiscard]] static int32_t
network_broadcast_prepare(sized_buffer_t *data, bool *state_1, bool *state_2) {
    assert_true(data != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    int32_t count = 0;
    host_client = server_static.clients;
    for (int32_t i = 0; i < server_static.clients_max; i++, host_client++) {
        if (!host_client->network_connection) {
            // nothing to send to; the polling passes must not look at a slot
            // that no pass wrote
            state_1[i] = true;
            state_2[i] = true;
            continue;
        }
        if (host_client->active) {
            if (host_client->network_connection->driver == 0) {
                // a dead connection is noticed, and the client dropped, when it is next read
                (void)network_message_send(host_client->network_connection, data);
                state_1[i] = true;
                state_2[i] = true;
                continue;
            }
            count++;
            state_1[i] = false;
            state_2[i] = false;
        } else {
            state_1[i] = true;
            state_2[i] = true;
        }
    }
    return count;
}

// One polling pass of a broadcast: sends to each connection that is ready
// and drains the others.  Returns how many are still unfinished.
[[nodiscard]] static int32_t
network_broadcast_poll(sized_buffer_t *data, bool *state_1, bool *state_2) {
    assert_true(data != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    int32_t count = 0;
    host_client = server_static.clients;
    for (int32_t i = 0; i < server_static.clients_max; i++, host_client++) {
        if (!state_1[i]) {
            if (network_can_send_message(host_client->network_connection)) {
                state_1[i] = true;
                // a dead connection is noticed, and the client dropped, when it is next read
                (void)network_message_send(host_client->network_connection, data);
            } else {
                // the message is read only to drain the connection
                (void)network_message_get(host_client->network_connection);
            }
            count++;
            continue;
        }

        if (!state_2[i]) {
            if (network_can_send_message(host_client->network_connection)) {
                state_2[i] = true;
            } else {
                // the message is read only to drain the connection
                (void)network_message_get(host_client->network_connection);
            }
            count++;
            continue;
        }
    }
    return count;
}

[[nodiscard]] int32_t network_send_to_all(sized_buffer_t *data, int32_t block_time) {
    assert_true(data != nullptr);
    assert_true(block_time >= 0);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    bool state_1[SCOREBOARD_MAX] = {};
    bool state_2[SCOREBOARD_MAX] = {};

    int32_t count = network_broadcast_prepare(data, state_1, state_2);

    double start = system_float_time();
    for (int32_t pass = 0; loop_iteration_check(count != 0, pass, POLL_PASSES_MAX); pass++) {
        count = network_broadcast_poll(data, state_1, state_2);
        if ((system_float_time() - start) > block_time) {
            break;
        }
    }
    return count;
}

//=============================================================================

/*
====================
network_initialize
====================
*/

// Reads the -port / -udpport / -ipxport argument into the default host port.
static void network_port_parse(void) {
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= array_count(command_line_argument_values));

    int32_t i = argument_find("-port");
    if (!i) {
        i = argument_find("-udpport");
    }
    if (!i) {
        i = argument_find("-ipxport");
    }

    if (i) {
        if (i < command_line_argument_count - 1) {
            assert_true((i + 1) >= 0);
            assert_true((i + 1) < array_count(command_line_argument_values));
            default_network_host_port = string_to_integer(command_line_argument_values[i + 1]);
        } else {
            system_error("NET_Init: you must specify a number after -port");
        }
    }
}

// Carves the free socket list out of the hunk.
static void network_sockets_allocate(void) {
    assert_true(network_sockets_count >= 0);
    assert_true(network_sockets_count <= SCOREBOARD_MAX + 1);

    for (int32_t i = 0; i < network_sockets_count; i++) {
        network_socket_t *socket = static_cast<network_socket_t *>(
            hunk_name_allocate(sizeof(network_socket_t), "qsocket")
        );
        socket->next = network_free_sockets;
        network_free_sockets = socket;
        socket->disconnected = true;
    }
}

// Starts every driver and puts the working ones into listen mode if asked.
static void network_drivers_start(void) {
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(network_drivers_count >= 0);

    for (network_driver_level = 0; network_driver_level < network_drivers_count;
         network_driver_level++) {
        int32_t control_socket =
            network_driver_initialize(network_drivers[network_driver_level].kind);
        if (control_socket == -1) {
            continue;
        }
        network_drivers[network_driver_level].initialized = true;
        network_drivers[network_driver_level].control_socket = control_socket;
        if (listening) {
            network_driver_listen(network_drivers[network_driver_level].kind, true);
        }
    }
}

void network_initialize(void) {
    assert_true(network_drivers_count >= 0);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    if (argument_find("-playback")) {
        network_drivers_count = 1;
        network_drivers[0].kind = NETWORK_DRIVER_VCR;
    }

    if (argument_find("-record")) {
        recording = true;
    }

    network_port_parse();
    network_host_port = default_network_host_port;

    if (argument_find("-listen") || client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        listening = true;
    }
    network_sockets_count = server_static.clients_max_limit;
    if (client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        network_sockets_count++;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    network_sockets_allocate();

    // allocate space for network message buffer
    sized_buffer_allocate(&network_message, NETWORK_MESSAGE_MAX);

    console_variable_register(&network_message_timeout);
    console_variable_register(&host_name);
    console_variable_register(&configuration_serial_port);
    console_variable_register(&configuration_serial_interrupt_request);
    console_variable_register(&configuration_serial_baud);
    console_variable_register(&configuration_serial_modem);
    console_variable_register(&configuration_modem_dial_type);
    console_variable_register(&configuration_modem_clear);
    console_variable_register(&configuration_modem_initialize);
    console_variable_register(&configuration_modem_hang_up);

    command_add("slist", COMMAND_NETWORK_SLIST_COMMAND);
    command_add("listen", COMMAND_NETWORK_LISTEN_COMMAND);
    command_add("maxplayers", COMMAND_HOST_MAX_PLAYERS_COMMAND);
    command_add("port", COMMAND_NETWORK_PORT_COMMAND);

    // initialize all the drivers
    network_drivers_start();

    if (*my_ipx_address) {
        console_debug_printf("IPX address %s\n", my_ipx_address);
    }
    if (*my_tcp_ip_address) {
        console_debug_printf("TCP/IP address %s\n", my_tcp_ip_address);
    }
}

/*
====================
network_shutdown
====================
*/

void network_shutdown(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(network_sockets_count >= 0);

    network_socket_t *connection;

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    connection = network_active_sockets;
    for (int32_t walked = 0;
         loop_iteration_check(connection != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, connection = connection->next) {
        assert_true(walked < network_sockets_count);
        network_close(connection);
    }

    //
    // shutdown the drivers
    //
    for (network_driver_level = 0; network_driver_level < network_drivers_count;
         network_driver_level++) {
        if (network_drivers[network_driver_level].initialized) {
            network_driver_shutdown(network_drivers[network_driver_level].kind);
            network_drivers[network_driver_level].initialized = false;
        }
    }

    if (vcr_file != -1) {
        console_printf("Closing vcrfile.\n");
        system_file_close(vcr_file);
    }
}

static poll_procedure_t *poll_procedure_list = NULL;

static void network_poll_procedure_run(poll_kind_t kind) {
    assert_true(static_cast<int32_t>(kind) >= static_cast<int32_t>(POLL_SLIST_SEND));
    assert_true(static_cast<int32_t>(kind) < static_cast<int32_t>(POLL_PROCEDURES_MAX));

    switch (kind) {
        case POLL_SLIST_SEND:
            slist_send();
            break;
        case POLL_SLIST_POLL:
            slist_poll();
            break;
        case POLL_TEST:
            test_poll();
            break;
        case POLL_TEST_2:
            test_2_poll();
            break;
        default:
            system_error("NET_RunPollProcedure: bad kind %d", static_cast<int32_t>(kind));
    }
}

void network_poll(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_time >= 0.0);

    poll_procedure_t *poll_procedure;
    bool use_modem;

    if (!configuration_restored) {
        if (serial_available) {
            use_modem = static_cast<double>(configuration_serial_modem.value) == 1.0;
            serial_port_configuration_set(
                0,
                static_cast<int32_t>(configuration_serial_port.value),
                static_cast<int32_t>(configuration_serial_interrupt_request.value),
                static_cast<int32_t>(configuration_serial_baud.value),
                use_modem
            );
            modem_configuration_set(
                0,
                configuration_modem_dial_type.string,
                configuration_modem_clear.string,
                configuration_modem_initialize.string,
                configuration_modem_hang_up.string
            );
        }
        configuration_restored = true;
    }

    // network_time holds the time; the returned copy is not needed
    (void)network_time_set();

    poll_procedure = poll_procedure_list;
    for (int32_t walked = 0;
         loop_iteration_check(poll_procedure != nullptr, walked, POLL_PROCEDURES_MAX);
         walked++, poll_procedure = poll_procedure->next) {
        if (poll_procedure->next_time > network_time) {
            break;
        }
        poll_procedure_list = poll_procedure->next;
        network_poll_procedure_run(poll_procedure->kind);
    }
}

void poll_procedure_schedule(poll_procedure_t *procedure, double time_offset) {
    assert_true(time_offset >= 0.0);

    assert_true(procedure != nullptr);

    poll_procedure_t *poll_procedure;
    poll_procedure_t *previous;

    procedure->next_time = system_float_time() + time_offset;
    poll_procedure = poll_procedure_list;
    previous = NULL;
    for (int32_t walked = 0;
         loop_iteration_check(poll_procedure != nullptr, walked, POLL_PROCEDURES_MAX);
         walked++, poll_procedure = poll_procedure->next) {
        if (poll_procedure->next_time >= procedure->next_time) {
            break;
        }
        previous = poll_procedure;
    }

    if (previous == NULL) {
        procedure->next = poll_procedure_list;
        poll_procedure_list = procedure;
        return;
    }

    procedure->next = poll_procedure;
    previous->next = procedure;
}
