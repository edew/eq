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
// network_loop.cpp

#include "quake_definitions.h"
#include "network_loop.h"

static bool local_connect_pending = false;
static network_socket_t *loopback_client = NULL;
static network_socket_t *loopback_server = NULL;

[[nodiscard]] int32_t loopback_initialize(void) {
    assert_true(
        static_cast<int32_t>(client_static.state) <=
        static_cast<int32_t>(CLIENT_CONNECTION_STATE_CONNECTED)
    );
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return -1;
    }
    return 0;
}

void loopback_shutdown(void) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
}

void loopback_listen(bool /* state */) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
}

void loopback_search_for_hosts(bool /* xmit */) {
    assert_true(host_cache_count >= 0);
    assert_true(network_driver_level >= 0);

    if (!server.active) {
        return;
    }

    host_cache_count = 1;
    if (string_compare(host_name.string, "UNNAMED") == 0) {
        string_copy(host_cache[0].name, "local");
    } else {
        string_copy(host_cache[0].name, host_name.string);
    }
    string_copy(host_cache[0].map, server.name);
    host_cache[0].users = network_active_connections;
    host_cache[0].users_max = server_static.clients_max;
    host_cache[0].driver = network_driver_level;
    string_copy(host_cache[0].name_compact, "local");
}

[[nodiscard]] network_socket_t *loopback_connect(const char *host) {
    assert_true(network_driver_level >= 0);
    assert_true(network_driver_level < network_drivers_count);

    assert_true(host != nullptr);

    if (string_compare(host, "local") != 0) {
        return NULL;
    }

    local_connect_pending = true;

    if (!loopback_client) {
        loopback_client = network_socket_new();
        if (loopback_client == NULL) {
            console_printf("Loop_Connect: no qsocket available\n");
            return NULL;
        }
        string_copy(loopback_client->address, "localhost");
    }
    loopback_client->receive_message_length = 0;
    loopback_client->send_message_length = 0;
    loopback_client->can_send = true;

    if (!loopback_server) {
        loopback_server = network_socket_new();
        if (loopback_server == NULL) {
            console_printf("Loop_Connect: no qsocket available\n");
            return NULL;
        }
        string_copy(loopback_server->address, "LOCAL");
    }
    loopback_server->receive_message_length = 0;
    loopback_server->send_message_length = 0;
    loopback_server->can_send = true;

    loopback_client->driver_data = loopback_server;
    loopback_server->driver_data = loopback_client;

    return loopback_client;
}

[[nodiscard]] network_socket_t *loopback_new_connections_check(void) {
    assert_true(!local_connect_pending || loopback_client != nullptr);
    assert_true(!local_connect_pending || loopback_server != nullptr);

    if (!local_connect_pending) {
        return NULL;
    }

    local_connect_pending = false;
    loopback_server->send_message_length = 0;
    loopback_server->receive_message_length = 0;
    loopback_server->can_send = true;
    loopback_client->send_message_length = 0;
    loopback_client->receive_message_length = 0;
    loopback_client->can_send = true;
    return loopback_server;
}

[[nodiscard]] static int32_t integer_align(int32_t value) {
    assert_true(value >= 0);
    assert_true(value <= NETWORK_MESSAGE_MAX + 4);

    return static_cast<int32_t>(
        (static_cast<uint32_t>(value) + (sizeof(int32_t) - 1)) & (~(sizeof(int32_t) - 1))
    );
}

[[nodiscard]] int32_t loopback_message_get(network_socket_t *connection) {
    assert_true(connection != nullptr);
    assert_true(connection->receive_message_length >= 0);
    assert_true(connection->receive_message_length <= NETWORK_MESSAGE_MAX);

    if (connection->receive_message_length == 0) {
        return 0;
    }

    int32_t result = connection->receive_message[0];
    int32_t length = connection->receive_message[1] + (connection->receive_message[2] << 8);
    // alignment byte skipped here
    sized_buffer_clear(&network_message);
    sized_buffer_write(&network_message, &connection->receive_message[4], length);

    length = integer_align(length + 4);
    connection->receive_message_length -= length;

    if (connection->receive_message_length) {
        memory_copy(
            connection->receive_message,
            &connection->receive_message[length],
            connection->receive_message_length
        );
    }

    if (connection->driver_data && result == 1) {
        (static_cast<network_socket_t *>(connection->driver_data))->can_send = true;
    }

    return result;
}

[[nodiscard]] int32_t loopback_message_send(network_socket_t *connection, sized_buffer_t *data) {
    assert_true(connection != nullptr);
    assert_true(data->size_current >= 0);
    assert_true(data->size_current <= data->size_max);

    assert_true(data != nullptr);

    if (!connection->driver_data) {
        return -1;
    }

    int32_t *buffer_length =
        &(static_cast<network_socket_t *>(connection->driver_data))->receive_message_length;

    if ((*buffer_length + data->size_current + 4) > NETWORK_MESSAGE_MAX) {
        system_error("Loop_SendMessage: overflow\n");
    }

    uint8_t *buffer = (static_cast<network_socket_t *>(connection->driver_data))->receive_message +
                      *buffer_length;

    // message type
    *buffer++ = 1;

    // length
    *buffer++ = data->size_current & 0xff;
    *buffer++ = static_cast<uint8_t>(data->size_current >> 8);

    // align
    buffer++;

    // message
    memory_copy(buffer, data->data, data->size_current);
    *buffer_length = integer_align(*buffer_length + data->size_current + 4);

    connection->can_send = false;
    return 1;
}

[[nodiscard]] int32_t
loopback_unreliable_message_send(network_socket_t *connection, sized_buffer_t *data) {
    assert_true(connection != nullptr);
    assert_true(data->size_current >= 0);
    assert_true(data->size_current <= data->size_max);

    assert_true(data != nullptr);

    if (!connection->driver_data) {
        return -1;
    }

    int32_t *buffer_length =
        &(static_cast<network_socket_t *>(connection->driver_data))->receive_message_length;

    if ((static_cast<uint32_t>(*buffer_length + data->size_current) + sizeof(uint8_t) +
         sizeof(int16_t)) > NETWORK_MESSAGE_MAX) {
        return 0;
    }

    uint8_t *buffer = (static_cast<network_socket_t *>(connection->driver_data))->receive_message +
                      *buffer_length;

    // message type
    *buffer++ = 2;

    // length
    *buffer++ = data->size_current & 0xff;
    *buffer++ = static_cast<uint8_t>(data->size_current >> 8);

    // align
    buffer++;

    // message
    memory_copy(buffer, data->data, data->size_current);
    *buffer_length = integer_align(*buffer_length + data->size_current + 4);
    return 1;
}

[[nodiscard]] bool loopback_can_send_message(network_socket_t *connection) {
    assert_true(connection != nullptr);
    assert_true(connection->receive_message_length >= 0);

    if (!connection->driver_data) {
        return false;
    }
    return connection->can_send;
}

[[nodiscard]] bool loopback_can_send_unreliable_message(network_socket_t * /* connection */) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    return true;
}

void loopback_close(network_socket_t *connection) {
    assert_true(connection != nullptr);
    assert_true(connection->receive_message_length <= NETWORK_MESSAGE_MAX);

    if (connection->driver_data) {
        (static_cast<network_socket_t *>(connection->driver_data))->driver_data = NULL;
    }
    connection->receive_message_length = 0;
    connection->send_message_length = 0;
    connection->can_send = true;
    if (connection == loopback_client) {
        loopback_client = NULL;
    } else {
        loopback_server = NULL;
    }
}
