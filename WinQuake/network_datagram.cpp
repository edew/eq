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
// network_datagram.cpp

// This is enables a simple IP banning mechanism

#include <netinet/in.h>
#include <arpa/inet.h>

#include "quake_definitions.h"
#include "network_datagram.h"

// these two macros are to make the code more readable

static int32_t network_lan_driver_level;

/* statistic counters */
static int32_t packets_sent = 0;
static int32_t packets_resent = 0;
static int32_t packets_received = 0;
static int32_t received_duplicate_count = 0;
static int32_t short_packet_count = 0;
static int32_t dropped_datagrams;

static int32_t my_driver_level;

static struct {
    uint32_t length;
    uint32_t sequence;
    uint8_t data[DATAGRAM_MAX];
} packet_buffer;

static uint32_t ban_address = 0x00000000;
static uint32_t ban_mask = 0xffffffff;

// Prints to the local console or to the requesting client.
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
__attribute__((format(printf, 2, 3))) static void ban_print(bool console, const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(console || host_client != nullptr);

    va_list argument_pointer;

    va_start(argument_pointer, format);
    // the text is truncated to fit the buffer
    char text[1024];
    (void)vsnprintf(text, sizeof(text), format, argument_pointer);
    va_end(argument_pointer);
    if (console) {
        console_printf("%s", text);
    } else {
        server_client_printf("%s", text);
    }
}

void network_ban_command(void) {
    bool console = false;

    if (command_source == COMMAND_SOURCE_COMMAND) {
        if (!server.active) {
            command_forward_to_server();
            return;
        }
        console = true;
    } else {
        assert_true(progs_global_variables != nullptr);
        assert_true(host_client != nullptr);
        if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
            return;
        }
    }

    assert_true(command_argument_count_get() >= 1);
    assert_true(
        command_source == COMMAND_SOURCE_COMMAND || command_source == COMMAND_SOURCE_CLIENT
    );
    switch (command_argument_count_get()) {
        case 1:
            if ((reinterpret_cast<struct in_addr *>(&ban_address))->s_addr) {
                char address_string[32];
                string_copy(
                    address_string, inet_ntoa(*reinterpret_cast<struct in_addr *>(&ban_address))
                );
                char mask_string[32];
                string_copy(mask_string, inet_ntoa(*reinterpret_cast<struct in_addr *>(&ban_mask)));
                ban_print(console, "Banning %s [%s]\n", address_string, mask_string);
            } else {
                ban_print(console, "Banning not active\n");
            }
            break;

        case 2:
            if (string_compare_case_insensitive(command_argument_get(1), "off") == 0) {
                ban_address = 0x00000000;
            } else {
                ban_address = inet_addr(command_argument_get(1));
            }
            ban_mask = 0xffffffff;
            break;

        case 3:
            ban_address = inet_addr(command_argument_get(1));
            ban_mask = inet_addr(command_argument_get(2));
            break;

        default:
            ban_print(console, "BAN ip_address [mask]\n");
            break;
    }
}

[[nodiscard]] int32_t datagram_message_send(network_socket_t *connection, sized_buffer_t *data) {
    assert_true(connection->lan_driver >= 0);
    assert_true(connection->lan_driver < network_lan_drivers_count);
    assert_true(data->size_current >= 0);
    assert_true(data->size_current <= NETWORK_MESSAGE_MAX);

    assert_true(connection != nullptr);
    assert_true(data != nullptr);

    memory_copy(connection->send_message, data->data, data->size_current);
    connection->send_message_length = data->size_current;

    uint32_t data_length;
    uint32_t end_of_message;
    if (data->size_current <= DATAGRAM_MAX) {
        data_length = static_cast<uint32_t>(data->size_current);
        end_of_message = NETWORK_FLAG_END_OF_MESSAGE;
    } else {
        data_length = DATAGRAM_MAX;
        end_of_message = 0;
    }
    uint32_t packet_length = NETWORK_HEADER_SIZE + data_length;

    packet_buffer.length = static_cast<uint32_t>(
        endian_big_long(static_cast<int32_t>(packet_length | (NETWORK_FLAG_DATA | end_of_message)))
    );
    packet_buffer.sequence =
        static_cast<uint32_t>(endian_big_long(static_cast<int32_t>(connection->send_sequence++)));
    memory_copy(packet_buffer.data, connection->send_message, static_cast<int32_t>(data_length));

    connection->can_send = false;

    if (network_lan_write(
            network_lan_drivers[connection->lan_driver].kind,
            connection->socket,
            reinterpret_cast<uint8_t *>(&packet_buffer),
            static_cast<int32_t>(packet_length),
            &connection->socket_address
        ) == -1) {
        return -1;
    }

    connection->last_send_time = network_time;
    packets_sent++;
    return 1;
}

[[nodiscard]] static int32_t message_next_send(network_socket_t *connection) {
    assert_true(connection->lan_driver >= 0);
    assert_true(connection->lan_driver < network_lan_drivers_count);
    assert_true(connection->send_message_length >= 0);
    assert_true(connection->send_message_length <= NETWORK_MESSAGE_MAX);

    assert_true(connection != nullptr);

    uint32_t data_length;
    uint32_t end_of_message;

    if (connection->send_message_length <= DATAGRAM_MAX) {
        data_length = static_cast<uint32_t>(connection->send_message_length);
        end_of_message = NETWORK_FLAG_END_OF_MESSAGE;
    } else {
        data_length = DATAGRAM_MAX;
        end_of_message = 0;
    }
    uint32_t packet_length = NETWORK_HEADER_SIZE + data_length;

    packet_buffer.length = static_cast<uint32_t>(
        endian_big_long(static_cast<int32_t>(packet_length | (NETWORK_FLAG_DATA | end_of_message)))
    );
    packet_buffer.sequence =
        static_cast<uint32_t>(endian_big_long(static_cast<int32_t>(connection->send_sequence++)));
    memory_copy(packet_buffer.data, connection->send_message, static_cast<int32_t>(data_length));

    connection->send_next = false;

    if (network_lan_write(
            network_lan_drivers[connection->lan_driver].kind,
            connection->socket,
            reinterpret_cast<uint8_t *>(&packet_buffer),
            static_cast<int32_t>(packet_length),
            &connection->socket_address
        ) == -1) {
        return -1;
    }

    connection->last_send_time = network_time;
    packets_sent++;
    return 1;
}

[[nodiscard]] static int32_t datagram_message_resend(network_socket_t *connection) {
    assert_true(connection->lan_driver >= 0);
    assert_true(connection->lan_driver < network_lan_drivers_count);
    assert_true(connection->send_message_length >= 0);
    assert_true(connection->send_message_length <= NETWORK_MESSAGE_MAX);

    assert_true(connection != nullptr);

    uint32_t data_length;
    uint32_t end_of_message;

    if (connection->send_message_length <= DATAGRAM_MAX) {
        data_length = static_cast<uint32_t>(connection->send_message_length);
        end_of_message = NETWORK_FLAG_END_OF_MESSAGE;
    } else {
        data_length = DATAGRAM_MAX;
        end_of_message = 0;
    }
    uint32_t packet_length = NETWORK_HEADER_SIZE + data_length;

    packet_buffer.length = static_cast<uint32_t>(
        endian_big_long(static_cast<int32_t>(packet_length | (NETWORK_FLAG_DATA | end_of_message)))
    );
    packet_buffer.sequence =
        static_cast<uint32_t>(endian_big_long(static_cast<int32_t>(connection->send_sequence - 1)));
    memory_copy(packet_buffer.data, connection->send_message, static_cast<int32_t>(data_length));

    connection->send_next = false;

    if (network_lan_write(
            network_lan_drivers[connection->lan_driver].kind,
            connection->socket,
            reinterpret_cast<uint8_t *>(&packet_buffer),
            static_cast<int32_t>(packet_length),
            &connection->socket_address
        ) == -1) {
        return -1;
    }

    connection->last_send_time = network_time;
    packets_resent++;
    return 1;
}

[[nodiscard]] bool datagram_can_send_message(network_socket_t *connection) {
    assert_true(connection->lan_driver >= 0);
    assert_true(connection->lan_driver < network_lan_drivers_count);

    assert_true(connection != nullptr);

    if (connection->send_next) {
        // a message that cannot be sent now is sent on a later pass
        (void)message_next_send(connection);
    }

    return connection->can_send;
}

[[nodiscard]] bool datagram_can_send_unreliable_message(network_socket_t * /* connection */) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    return true;
}

[[nodiscard]] int32_t
datagram_unreliable_message_send(network_socket_t *connection, sized_buffer_t *data) {
    assert_true(connection != nullptr);
    assert_true(data != nullptr);

    int32_t packet_length =
        static_cast<int32_t>(NETWORK_HEADER_SIZE + static_cast<uint32_t>(data->size_current));

    packet_buffer.length =
        static_cast<uint32_t>(endian_big_long(packet_length | NETWORK_FLAG_UNRELIABLE));
    packet_buffer.sequence = static_cast<uint32_t>(
        endian_big_long(static_cast<int32_t>(connection->unreliable_send_sequence++))
    );
    memory_copy(packet_buffer.data, data->data, data->size_current);

    if (network_lan_write(
            network_lan_drivers[connection->lan_driver].kind,
            connection->socket,
            reinterpret_cast<uint8_t *>(&packet_buffer),
            packet_length,
            &connection->socket_address
        ) == -1) {
        return -1;
    }

    packets_sent++;
    return 1;
}

// An unreliable datagram: stale ones are dropped, gaps are counted. Returns 2 when a
// message was delivered, 0 when the datagram was stale.
[[nodiscard]] static int32_t
datagram_unreliable_receive(network_socket_t *connection, uint32_t sequence, uint32_t length) {
    assert_true(connection != nullptr);
    assert_true(length <= NETWORK_FLAG_LENGTH_MASK);

    if (sequence < connection->unreliable_receive_sequence) {
        console_debug_printf("Got a stale datagram\n");
        return 0;
    }
    if (sequence != connection->unreliable_receive_sequence) {
        uint32_t count = sequence - connection->unreliable_receive_sequence;
        dropped_datagrams += static_cast<int32_t>(count);
        console_debug_printf("Dropped %u datagram(s)\n", count);
    }
    connection->unreliable_receive_sequence = sequence + 1;

    sized_buffer_clear(&network_message);
    sized_buffer_write(
        &network_message, packet_buffer.data, static_cast<int32_t>(length - NETWORK_HEADER_SIZE)
    );
    return 2;
}

// An acknowledgement of the reliable message in flight: advances the send window.
static void datagram_acknowledge_receive(network_socket_t *connection, uint32_t sequence) {
    assert_true(connection != nullptr);
    assert_true(connection->send_message_length <= NETWORK_MESSAGE_MAX);

    if (sequence != (connection->send_sequence - 1)) {
        console_debug_printf("Stale ACK received\n");
        return;
    }
    if (sequence == connection->acknowledge_sequence) {
        connection->acknowledge_sequence++;
        if (connection->acknowledge_sequence != connection->send_sequence) {
            console_debug_printf("ack sequencing error\n");
        }
    } else {
        console_debug_printf("Duplicate ACK received\n");
        return;
    }
    connection->send_message_length -= DATAGRAM_MAX;
    if (connection->send_message_length > 0) {
        memory_copy(
            connection->send_message,
            connection->send_message + DATAGRAM_MAX,
            connection->send_message_length
        );
        connection->send_next = true;
    } else {
        connection->send_message_length = 0;
        connection->can_send = true;
    }
}

// A reliable data fragment: acknowledges it, and appends it to the message being
// assembled. Returns true when the fragment completed a message.
[[nodiscard]] static bool datagram_data_receive(
    network_socket_t *connection,
    uint32_t sequence,
    uint32_t length,
    uint32_t flags,
    struct network_address_t *read_address
) {
    assert_true(connection != nullptr);
    assert_true(length <= NETWORK_FLAG_LENGTH_MASK);

    packet_buffer.length =
        static_cast<uint32_t>(endian_big_long(NETWORK_HEADER_SIZE | NETWORK_FLAG_ACKNOWLEDGE));
    packet_buffer.sequence = static_cast<uint32_t>(endian_big_long(static_cast<int32_t>(sequence)));
    // a datagram may be lost; reliable messages are retransmitted by the datagram layer
    (void)network_lan_write(
        network_lan_drivers[connection->lan_driver].kind,
        connection->socket,
        reinterpret_cast<uint8_t *>(&packet_buffer),
        NETWORK_HEADER_SIZE,
        read_address
    );

    if (sequence != connection->receive_sequence) {
        received_duplicate_count++;
        return false;
    }
    connection->receive_sequence++;

    length -= NETWORK_HEADER_SIZE;

    if (flags & NETWORK_FLAG_END_OF_MESSAGE) {
        sized_buffer_clear(&network_message);
        sized_buffer_write(
            &network_message, connection->receive_message, connection->receive_message_length
        );
        sized_buffer_write(&network_message, packet_buffer.data, static_cast<int32_t>(length));
        connection->receive_message_length = 0;
        return true;
    }

    memory_copy(
        connection->receive_message + connection->receive_message_length,
        packet_buffer.data,
        static_cast<int32_t>(length)
    );
    connection->receive_message_length += static_cast<int32_t>(length);
    return false;
}

// Handles one datagram, of length bytes, that arrived from the peer of connection.
// delivered is set when it completed a message, which the result then describes:
// 1 for a reliable message and 2 for an unreliable one (0 for a stale one).
[[nodiscard]] static int32_t datagram_packet_handle(
    network_socket_t *connection,
    struct network_address_t *read_address,
    uint32_t length,
    bool &delivered
) {
    assert_true(connection != nullptr);
    assert_true(read_address != nullptr);

    if (length < NETWORK_HEADER_SIZE) {
        short_packet_count++;
        return 0;
    }

    length = static_cast<uint32_t>(endian_big_long(static_cast<int32_t>(packet_buffer.length)));
    uint32_t flags = length & (static_cast<uint32_t>(~NETWORK_FLAG_LENGTH_MASK));
    length &= NETWORK_FLAG_LENGTH_MASK;

    if (flags & NETWORK_FLAG_CONTROL) {
        return 0;
    }

    uint32_t sequence =
        static_cast<uint32_t>(endian_big_long(static_cast<int32_t>(packet_buffer.sequence)));
    packets_received++;

    if (flags & NETWORK_FLAG_UNRELIABLE) {
        delivered = true;
        return datagram_unreliable_receive(connection, sequence, length);
    }

    if (flags & NETWORK_FLAG_ACKNOWLEDGE) {
        datagram_acknowledge_receive(connection, sequence);
        return 0;
    }

    if (flags & NETWORK_FLAG_DATA) {
        if (datagram_data_receive(connection, sequence, length, flags, read_address)) {
            delivered = true;
            return 1;
        }
    }
    return 0;
}

[[nodiscard]] int32_t datagram_message_get(network_socket_t *connection) {
    assert_true(connection != nullptr);

    int32_t result = 0;

    if (!connection->can_send) {
        if ((network_time - connection->last_send_time) > 1.0) {
            // a message that cannot be resent now is resent on a later pass
            (void)datagram_message_resend(connection);
        }
    }

    for (int32_t read_count = 0;
         loop_iteration_check(true, read_count, NETWORK_MESSAGES_PER_CALL_MAX);
         read_count++) {
        assert_true(connection->lan_driver >= 0);
        assert_true(connection->lan_driver < array_count(network_lan_drivers));
        struct network_address_t read_address;
        uint32_t length = static_cast<uint32_t>(network_lan_read(
            network_lan_drivers[connection->lan_driver].kind,
            connection->socket,
            reinterpret_cast<uint8_t *>(&packet_buffer),
            NETWORK_DATAGRAM_SIZE,
            &read_address
        ));

        if (length == 0) {
            break;
        }

        if (length == static_cast<uint32_t>(-1)) {
            console_printf("Read error\n");
            return -1;
        }

        if (network_lan_address_compare(
                network_lan_drivers[connection->lan_driver].kind,
                &read_address,
                &connection->socket_address
            ) != 0) {
            continue;
        }

        bool delivered = false;
        int32_t message_kind = datagram_packet_handle(connection, &read_address, length, delivered);
        if (delivered) {
            result = message_kind;
            break;
        }
    }

    if (connection->send_next) {
        // a message that cannot be sent now is sent on a later pass
        (void)message_next_send(connection);
    }

    return result;
}

static void stats_print(network_socket_t *string) {
    assert_true(network_sockets_count >= 0);

    assert_true(string != nullptr);

    console_printf("canSend = %4u   \n", static_cast<int>(string->can_send));
    console_printf("sendSeq = %4u   ", string->send_sequence);
    console_printf("recvSeq = %4u   \n", string->receive_sequence);
    console_printf("\n");
}

void network_stats_command(void) {
    network_socket_t *string;

    if (command_argument_count_get() == 1) {
        console_printf("unreliable messages sent   = %i\n", unreliable_messages_sent);
        console_printf("unreliable messages recv   = %i\n", unreliable_messages_received);
        console_printf("reliable messages sent     = %i\n", messages_sent);
        console_printf("reliable messages received = %i\n", messages_received);
        console_printf("packetsSent                = %i\n", packets_sent);
        console_printf("packetsReSent              = %i\n", packets_resent);
        console_printf("packetsReceived            = %i\n", packets_received);
        console_printf("receivedDuplicateCount     = %i\n", received_duplicate_count);
        console_printf("shortPacketCount           = %i\n", short_packet_count);
        console_printf("droppedDatagrams           = %i\n", dropped_datagrams);
    } else if (string_compare(command_argument_get(1), "*") == 0) {
        string = network_active_sockets;
        for (int32_t walked = 0;
             loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
             walked++, string = string->next) {
            assert_true(walked < network_sockets_count);
            stats_print(string);
        }
        string = network_free_sockets;
        for (int32_t walked = 0;
             loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
             walked++, string = string->next) {
            assert_true(walked < network_sockets_count);
            stats_print(string);
        }
    } else {
        string = network_active_sockets;
        for (int32_t walked = 0;
             loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
             walked++, string = string->next) {
            assert_true(walked < network_sockets_count);
            if (string_compare_case_insensitive(command_argument_get(1), string->address) == 0) {
                break;
            }
        }
        if (string == NULL) {
            string = network_free_sockets;
            for (int32_t walked = 0;
                 loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
                 walked++, string = string->next) {
                assert_true(walked < network_sockets_count);
                if (string_compare_case_insensitive(command_argument_get(1), string->address) ==
                    0) {
                    break;
                }
            }
        }
        if (string == NULL) {
            return;
        }
        stats_print(string);
    }
}

static bool test_in_progress = false;
static int32_t test_poll_count;
static int32_t test_driver;
static int32_t test_socket;

static poll_procedure_t test_poll_procedure = {NULL, 0.0, POLL_TEST};

// Checks the control header of the datagram of the given length that is in
// network_message, and positions the read cursor after it.
[[nodiscard]] static bool datagram_control_message_check(int32_t length) {
    assert_true(length >= static_cast<int32_t>(sizeof(int32_t)));
    assert_true(length <= network_message.size_max);

    network_message.size_current = length;
    message_reading_begin();
    int32_t control = endian_big_long(*(reinterpret_cast<int32_t *>(network_message.data)));
    // skips the header word of the message
    (void)message_long_read();
    if (control == -1) {
        return false;
    }
    if ((static_cast<uint32_t>(control & (~NETWORK_FLAG_LENGTH_MASK))) != NETWORK_FLAG_CONTROL) {
        return false;
    }
    return (control & NETWORK_FLAG_LENGTH_MASK) == length;
}

void test_poll(void) {
    network_lan_driver_level = test_driver;

    for (int32_t read_count = 0;
         loop_iteration_check(true, read_count, NETWORK_MESSAGES_PER_CALL_MAX);
         read_count++) {
        assert_true(network_lan_driver_level >= 0);
        assert_true(network_lan_driver_level < array_count(network_lan_drivers));
        struct network_address_t client_address;
        int32_t length = network_lan_read(
            network_lan_drivers[network_lan_driver_level].kind,
            test_socket,
            network_message.data,
            network_message.size_max,
            &client_address
        );
        if (static_cast<uint32_t>(length) < sizeof(int32_t)) {
            break;
        }

        if (!datagram_control_message_check(length)) {
            break;
        }

        if (message_byte_read() != CONNECTION_REPLY_PLAYER_INFO) {
            system_error("Unexpected repsonse to Player Info request\n");
        }

        (void)message_byte_read();
        char name[32];
        string_copy(name, message_string_read());
        int32_t colors = message_long_read();
        int32_t frags = message_long_read();
        int32_t connect_time = message_long_read();
        char address[64];
        string_copy(address, message_string_read());

        console_printf(
            "%s\n  frags:%3i  colors:%u %u  time:%u\n  %s\n",
            name,
            frags,
            colors >> 4,
            colors & 0x0f,
            connect_time / 60,
            address
        );
    }

    test_poll_count--;
    if (test_poll_count) {
        poll_procedure_schedule(&test_poll_procedure, 0.1);
    } else {
        // a socket that fails to close cannot be recovered
        (void)network_lan_socket_close(
            network_lan_drivers[network_lan_driver_level].kind, test_socket
        );
        test_in_progress = false;
    }
}

// Resolves host for the test commands: from the host cache or by asking each
// LAN driver. Sets network_lan_driver_level and *sendaddr, and *maxusers when the
// cache knows it. Returns false if no driver can reach host.
[[nodiscard]] static bool
test_host_resolve(const char *host, struct network_address_t *send_address, int32_t *users_max) {
    assert_true(send_address != nullptr);
    assert_true(users_max != nullptr);

    if (host && host_cache_count) {
        assert_true(host_cache_count <= HOST_CACHE_SIZE);
        for (int32_t count = 0; count < host_cache_count; count++) {
            if (string_compare_case_insensitive(host, host_cache[count].name) == 0) {
                if (host_cache[count].driver != my_driver_level) {
                    continue;
                }
                network_lan_driver_level = host_cache[count].lan_driver;
                *users_max = host_cache[count].users_max;
                memory_copy(
                    send_address,
                    &host_cache[count].socket_address,
                    sizeof(struct network_address_t)
                );
                return true;
            }
        }
    }

    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    for (network_lan_driver_level = 0; network_lan_driver_level < network_lan_drivers_count;
         network_lan_driver_level++) {
        if (!network_lan_drivers[network_lan_driver_level].initialized) {
            continue;
        }

        // see if we can resolve the host name
        if (network_lan_get_address_from_name(
                network_lan_drivers[network_lan_driver_level].kind, host, send_address
            ) != -1) {
            return true;
        }
    }
    return false;
}

void test_command(void) {
    int32_t max = SCOREBOARD_MAX;

    if (test_in_progress) {
        return;
    }

    char *host = command_argument_get(1);
    struct network_address_t send_address;
    if (!test_host_resolve(host, &send_address, &max)) {
        return;
    }

    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    test_socket = network_lan_socket_open(network_lan_drivers[network_lan_driver_level].kind, 0);
    if (test_socket == -1) {
        return;
    }

    test_in_progress = true;
    test_poll_count = 20;
    test_driver = network_lan_driver_level;

    assert_true(max <= SCOREBOARD_MAX);
    for (int32_t count = 0; count < max; count++) {
        sized_buffer_clear(&network_message);
        // save space for the header, filled in later
        message_long_write(&network_message, 0);
        message_byte_write(&network_message, CONNECTION_REQUEST_PLAYER_INFO);
        message_byte_write(&network_message, count);
        *(reinterpret_cast<int32_t *>(network_message.data)) = endian_big_long(
            static_cast<int32_t>(
                NETWORK_FLAG_CONTROL | (network_message.size_current & NETWORK_FLAG_LENGTH_MASK)
            )
        );
        // a datagram may be lost; reliable messages are retransmitted by the datagram layer
        (void)network_lan_write(
            network_lan_drivers[network_lan_driver_level].kind,
            test_socket,
            network_message.data,
            network_message.size_current,
            &send_address
        );
    }
    sized_buffer_clear(&network_message);
    poll_procedure_schedule(&test_poll_procedure, 0.1);
}

static bool test_2_in_progress = false;
static int32_t test_2_driver;
static int32_t test_2_socket;

static poll_procedure_t test_2_poll_procedure = {NULL, 0.0, POLL_TEST_2};

// Ends the rule info test.
static void test_2_finish(void) {
    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    // a socket that fails to close cannot be recovered
    (void)network_lan_socket_close(
        network_lan_drivers[network_lan_driver_level].kind, test_2_socket
    );
    test_2_in_progress = false;
}

static void test_2_fail(void) {
    assert_true(test_2_in_progress);
    assert_true(test_2_socket >= 0);

    console_printf("Unexpected repsonse to Rule Info request\n");
    test_2_finish();
}

// Asks the server at client_address for the rule that follows name.
static void test_2_next_rule_request(const char *name, struct network_address_t *client_address) {
    assert_true(name != nullptr);
    assert_true(client_address != nullptr);

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REQUEST_RULE_INFO);
    message_string_write(&network_message, name);
    *(reinterpret_cast<int32_t *>(network_message.data)) = endian_big_long(
        static_cast<int32_t>(
            NETWORK_FLAG_CONTROL | (network_message.size_current & NETWORK_FLAG_LENGTH_MASK)
        )
    );
    // a datagram may be lost; reliable messages are retransmitted by the datagram layer
    (void)network_lan_write(
        network_lan_drivers[network_lan_driver_level].kind,
        test_2_socket,
        network_message.data,
        network_message.size_current,
        client_address
    );
    sized_buffer_clear(&network_message);
}

void test_2_poll(void) {
    network_lan_driver_level = test_2_driver;

    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    struct network_address_t client_address;
    int32_t length = network_lan_read(
        network_lan_drivers[network_lan_driver_level].kind,
        test_2_socket,
        network_message.data,
        network_message.size_max,
        &client_address
    );
    if (static_cast<uint32_t>(length) < sizeof(int32_t)) {
        poll_procedure_schedule(&test_2_poll_procedure, 0.05);
        return;
    }

    if (!datagram_control_message_check(length)) {
        test_2_fail();
        return;
    }

    if (message_byte_read() != CONNECTION_REPLY_RULE_INFO) {
        test_2_fail();
        return;
    }

    char name[256];
    string_copy(name, message_string_read());
    if (name[0] == 0) {
        test_2_finish();
        return;
    }
    char value[256];
    string_copy(value, message_string_read());

    console_printf("%-16.16s  %-16.16s\n", name, value);

    test_2_next_rule_request(name, &client_address);

    poll_procedure_schedule(&test_2_poll_procedure, 0.05);
}

void test_2_command(void) {
    int32_t users_max = 0; // unused here

    if (test_2_in_progress) {
        return;
    }

    char *host = command_argument_get(1);
    struct network_address_t send_address;
    if (!test_host_resolve(host, &send_address, &users_max)) {
        return;
    }

    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    test_2_socket = network_lan_socket_open(network_lan_drivers[network_lan_driver_level].kind, 0);
    if (test_2_socket == -1) {
        return;
    }

    test_2_in_progress = true;
    test_2_driver = network_lan_driver_level;

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REQUEST_RULE_INFO);
    message_string_write(&network_message, "");
    *(reinterpret_cast<int32_t *>(network_message.data)) = endian_big_long(
        static_cast<int32_t>(
            NETWORK_FLAG_CONTROL | (network_message.size_current & NETWORK_FLAG_LENGTH_MASK)
        )
    );
    // a datagram may be lost; reliable messages are retransmitted by the datagram layer
    (void)network_lan_write(
        network_lan_drivers[network_lan_driver_level].kind,
        test_2_socket,
        network_message.data,
        network_message.size_current,
        &send_address
    );
    sized_buffer_clear(&network_message);
    poll_procedure_schedule(&test_2_poll_procedure, 0.05);
}

[[nodiscard]] int32_t datagram_initialize(void) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    my_driver_level = network_driver_level;
    command_add("net_stats", COMMAND_NETWORK_STATS_COMMAND);

    if (argument_find("-nolan")) {
        return -1;
    }

    for (int32_t i = 0; i < network_lan_drivers_count; i++) {
        int32_t connection_socket = network_lan_initialize(network_lan_drivers[i].kind);
        if (connection_socket == -1) {
            continue;
        }
        network_lan_drivers[i].initialized = true;
        network_lan_drivers[i].control_socket = connection_socket;
    }

    command_add("ban", COMMAND_NETWORK_BAN_COMMAND);
    command_add("test", COMMAND_TEST_COMMAND);
    command_add("test2", COMMAND_TEST_2_COMMAND);

    return 0;
}

void datagram_shutdown(void) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    //
    // shutdown the lan drivers
    //
    for (int32_t i = 0; i < network_lan_drivers_count; i++) {
        if (network_lan_drivers[i].initialized) {
            network_lan_shutdown(network_lan_drivers[i].kind);
            network_lan_drivers[i].initialized = false;
        }
    }
}

void datagram_close(network_socket_t *connection) {
    assert_true(connection != nullptr);

    assert_true(connection->lan_driver >= 0);
    assert_true(connection->lan_driver < array_count(network_lan_drivers));
    // a socket that fails to close cannot be recovered
    (void)network_lan_socket_close(
        network_lan_drivers[connection->lan_driver].kind, connection->socket
    );
}

void datagram_listen(bool state) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    for (int32_t i = 0; i < network_lan_drivers_count; i++) {
        if (network_lan_drivers[i].initialized) {
            network_lan_listen(network_lan_drivers[i].kind, state);
        }
    }
}

// Patches the control header of the reply built in network_message, sends it to the
// requester and clears the message.
static void datagram_control_reply_send(int32_t accept_socket, struct network_address_t *address) {
    assert_true(address != nullptr);
    assert_true(network_message.size_current >= static_cast<int32_t>(sizeof(int32_t)));

    *(reinterpret_cast<int32_t *>(network_message.data)) = endian_big_long(
        static_cast<int32_t>(
            NETWORK_FLAG_CONTROL | (network_message.size_current & NETWORK_FLAG_LENGTH_MASK)
        )
    );
    // a datagram may be lost; reliable messages are retransmitted by the datagram layer
    (void)network_lan_write(
        network_lan_drivers[network_lan_driver_level].kind,
        accept_socket,
        network_message.data,
        network_message.size_current,
        address
    );
    sized_buffer_clear(&network_message);
}

static void
datagram_reject_send(int32_t accept_socket, struct network_address_t *address, const char *reason) {
    assert_true(address != nullptr);
    assert_true(reason != nullptr);

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REPLY_REJECT);
    message_string_write(&network_message, reason);
    datagram_control_reply_send(accept_socket, address);
}

static void datagram_server_info_reply(int32_t accept_socket, struct network_address_t *address) {
    assert_true(address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REPLY_SERVER_INFO);
    // the address stays zero when it is unknown, and the peer ignores it
    struct network_address_t new_address;
    (void)network_lan_socket_address_get(
        network_lan_drivers[network_lan_driver_level].kind, accept_socket, &new_address
    );
    message_string_write(
        &network_message,
        network_lan_address_to_string(
            network_lan_drivers[network_lan_driver_level].kind, &new_address
        )
    );
    message_string_write(&network_message, host_name.string);
    message_string_write(&network_message, server.name);
    message_byte_write(&network_message, network_active_connections);
    message_byte_write(&network_message, server_static.clients_max);
    message_byte_write(&network_message, NETWORK_PROTOCOL_VERSION);
    datagram_control_reply_send(accept_socket, address);
}

static void datagram_player_info_reply(int32_t accept_socket, struct network_address_t *address) {
    assert_true(address != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    int32_t player_number = message_byte_read();
    int32_t active_number = -1;
    int32_t client_number = 0;
    server_client_t *client = server_static.clients;
    for (; client_number < server_static.clients_max; client_number++, client++) {
        if (client->active) {
            active_number++;
            if (active_number == player_number) {
                break;
            }
        }
    }
    if (client_number == server_static.clients_max) {
        return;
    }

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REPLY_PLAYER_INFO);
    message_byte_write(&network_message, player_number);
    message_string_write(&network_message, client->name);
    message_long_write(&network_message, client->colors);
    message_long_write(&network_message, static_cast<int32_t>(client->edict->v.frags));
    message_long_write(
        &network_message,
        static_cast<int32_t>(network_time - client->network_connection->connect_time)
    );
    message_string_write(&network_message, client->network_connection->address);
    datagram_control_reply_send(accept_socket, address);
}

static void datagram_rule_info_reply(int32_t accept_socket, struct network_address_t *address) {
    assert_true(address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    // find the search start location
    char *previous_console_variable_name = message_string_read();
    console_variable_t *variable;
    if (*previous_console_variable_name) {
        variable = console_variable_find(previous_console_variable_name);
        if (!variable) {
            return;
        }
        variable = variable->next;
    } else {
        variable = console_variable_variables;
    }

    // search for the next server cvar
    for (int32_t walked = 0;
         loop_iteration_check(variable != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, variable = variable->next) {
        if (variable->server) {
            break;
        }
    }

    // send the response
    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REPLY_RULE_INFO);
    if (variable) {
        message_string_write(&network_message, variable->name);
        message_string_write(&network_message, variable->string);
    }
    datagram_control_reply_send(accept_socket, address);
}

// Replies with the port of the server socket allocated to a connecting client.
static void datagram_accept_send(
    int32_t accept_socket, int32_t reply_socket, struct network_address_t *address
) {
    assert_true(address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REPLY_ACCEPT);
    // the address stays zero when it is unknown, and the peer ignores it
    struct network_address_t new_address;
    (void)network_lan_socket_address_get(
        network_lan_drivers[network_lan_driver_level].kind, reply_socket, &new_address
    );
    message_long_write(
        &network_message,
        network_lan_socket_port_get(
            network_lan_drivers[network_lan_driver_level].kind, &new_address
        )
    );
    datagram_control_reply_send(accept_socket, address);
}

// Looks for an existing connection from the same address. Returns true when the request
// was fully handled (a duplicate request, or a stale connection that was closed).
[[nodiscard]] static bool datagram_existing_connection_handle(
    int32_t accept_socket, struct network_address_t *client_address
) {
    assert_true(client_address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    network_socket_t *string = network_active_sockets;
    for (int32_t walked = 0;
         loop_iteration_check(string != nullptr, walked, LINKED_LIST_LENGTH_MAX);
         walked++, string = string->next) {
        assert_true(walked < network_sockets_count);
        if (string->driver != network_driver_level) {
            continue;
        }
        int32_t result = network_lan_address_compare(
            network_lan_drivers[network_lan_driver_level].kind,
            client_address,
            &string->socket_address
        );
        if (result >= 0) {
            // is this a duplicate connection reqeust?
            if (result == 0 && network_time - string->connect_time < 2.0) {
                // yes, so send a duplicate reply
                datagram_accept_send(accept_socket, string->socket, client_address);
                return true;
            }
            // it's somebody coming back in from a crash/disconnect
            // so close the old qsocket and let their retry get them back in
            network_close(string);
            return true;
        }
    }
    return false;
}

// Handles a connect request that passed the version and ban checks. Returns the new
// connection, or NULL when none could be set up.
[[nodiscard]] static network_socket_t *
datagram_connection_accept(int32_t accept_socket, struct network_address_t *client_address) {
    assert_true(client_address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    // see if this guy is already connected
    if (datagram_existing_connection_handle(accept_socket, client_address)) {
        return NULL;
    }

    // allocate a QSocket
    network_socket_t *connection = network_socket_new();
    if (connection == NULL) {
        // no room; try to let him know
        datagram_reject_send(accept_socket, client_address, "Server is full.\n");
        return NULL;
    }

    // allocate a network socket
    int32_t new_socket =
        network_lan_socket_open(network_lan_drivers[network_lan_driver_level].kind, 0);
    if (new_socket == -1) {
        network_socket_free(connection);
        return NULL;
    }

    // connect to the client
    if (network_lan_connect(
            network_lan_drivers[network_lan_driver_level].kind, new_socket, client_address
        ) == -1) {
        // a socket that fails to close cannot be recovered
        (void)network_lan_socket_close(
            network_lan_drivers[network_lan_driver_level].kind, new_socket
        );
        network_socket_free(connection);
        return NULL;
    }

    // everything is allocated, just fill in the details
    connection->socket = new_socket;
    connection->lan_driver = network_lan_driver_level;
    connection->socket_address = *client_address;
    string_copy(
        connection->address,
        network_lan_address_to_string(
            network_lan_drivers[network_lan_driver_level].kind, client_address
        )
    );

    // send him back the info about the server connection he has been allocated
    datagram_accept_send(accept_socket, new_socket, client_address);
    return connection;
}

// Checks a connection request: the game name, the version and the ban list. Rejects the
// ones that fail. Returns true when the request may be accepted.
[[nodiscard]] static bool
datagram_connect_request_check(int32_t accept_socket, struct network_address_t *client_address) {
    assert_true(client_address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    if (string_compare(message_string_read(), "QUAKE") != 0) {
        return false;
    }

    if (message_byte_read() != NETWORK_PROTOCOL_VERSION) {
        datagram_reject_send(accept_socket, client_address, "Incompatible version.\n");
        return false;
    }

    // check for a ban
    if (client_address->family == AF_INET) {
        uint32_t test_address =
            (reinterpret_cast<struct sockaddr_in *>(client_address))->sin_addr.s_addr;
        if ((test_address & ban_mask) == ban_address) {
            datagram_reject_send(accept_socket, client_address, "You have been banned.\n");
            return false;
        }
    }
    return true;
}

[[nodiscard]] static network_socket_t *datagram_check_new_connections_on_driver(void) {
    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    int32_t accept_socket =
        network_lan_new_connections_check(network_lan_drivers[network_lan_driver_level].kind);
    if (accept_socket == -1) {
        return NULL;
    }

    sized_buffer_clear(&network_message);

    struct network_address_t client_address;
    int32_t length = network_lan_read(
        network_lan_drivers[network_lan_driver_level].kind,
        accept_socket,
        network_message.data,
        network_message.size_max,
        &client_address
    );
    if (static_cast<uint32_t>(length) < sizeof(int32_t)) {
        return NULL;
    }
    if (!datagram_control_message_check(length)) {
        return NULL;
    }

    int32_t command = message_byte_read();
    if (command == CONNECTION_REQUEST_SERVER_INFO) {
        if (string_compare(message_string_read(), "QUAKE") == 0) {
            datagram_server_info_reply(accept_socket, &client_address);
        }
        return NULL;
    }

    if (command == CONNECTION_REQUEST_PLAYER_INFO) {
        datagram_player_info_reply(accept_socket, &client_address);
        return NULL;
    }

    if (command == CONNECTION_REQUEST_RULE_INFO) {
        datagram_rule_info_reply(accept_socket, &client_address);
        return NULL;
    }

    if (command != CONNECTION_REQUEST_CONNECT) {
        return NULL;
    }

    if (!datagram_connect_request_check(accept_socket, &client_address)) {
        return NULL;
    }

    return datagram_connection_accept(accept_socket, &client_address);
}

[[nodiscard]] network_socket_t *datagram_new_connections_check(void) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    network_socket_t *result = NULL;

    for (network_lan_driver_level = 0; network_lan_driver_level < network_lan_drivers_count;
         network_lan_driver_level++) {
        if (network_lan_drivers[network_lan_driver_level].initialized) {
            result = datagram_check_new_connections_on_driver();
            if (result != NULL) {
                break;
            }
        }
    }
    return result;
}

static void datagram_server_info_request_broadcast(void) {
    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REQUEST_SERVER_INFO);
    message_string_write(&network_message, "QUAKE");
    message_byte_write(&network_message, NETWORK_PROTOCOL_VERSION);
    *(reinterpret_cast<int32_t *>(network_message.data)) = endian_big_long(
        static_cast<int32_t>(
            NETWORK_FLAG_CONTROL | (network_message.size_current & NETWORK_FLAG_LENGTH_MASK)
        )
    );
    // a broadcast may be lost; the search is repeated
    (void)network_lan_broadcast(
        network_lan_drivers[network_lan_driver_level].kind,
        network_lan_drivers[network_lan_driver_level].control_socket,
        network_message.data,
        network_message.size_current
    );
    sized_buffer_clear(&network_message);
}

// Renames the host cache entry at index count until its name differs from every other
// entry. A rename restarts the check (i = -1). Each of the HOST_CACHE_SIZE names can be
// changed at most 256 times in its last character before it repeats, so a restart count
// bounds the passes.
static void datagram_host_cache_name_conflicts_resolve(int32_t count) {
    assert_true(count >= 0);
    assert_true(count < host_cache_count);

    int32_t i = 0;
    for (int32_t checks = 0; loop_iteration_check(
             i < host_cache_count, checks, HOST_CACHE_SIZE * HOST_CACHE_SIZE * 256
         );
         checks++, i++) {
        if (i == count) {
            continue;
        }
        if (string_compare_case_insensitive(host_cache[count].name, host_cache[i].name) == 0) {
            i = string_length(host_cache[count].name);
            if (i < 15 && host_cache[count].name[i - 1] > '8') {
                host_cache[count].name[i] = '0';
                host_cache[count].name[i + 1] = 0;
            } else {
                host_cache[count].name[i - 1]++;
            }
            i = -1;
        }
    }
}

// Adds the server that answered from read_address to the host cache, unless it is there.
static void datagram_host_cache_add(struct network_address_t *read_address) {
    assert_true(read_address != nullptr);
    assert_true(host_cache_count < HOST_CACHE_SIZE);

    // a failed lookup leaves the address unset, tested by the caller
    (void)network_lan_get_address_from_name(
        network_lan_drivers[network_lan_driver_level].kind, message_string_read(), read_address
    );
    // search the cache for this server
    int32_t count = 0;
    for (; count < host_cache_count; count++) {
        if (network_lan_address_compare(
                network_lan_drivers[network_lan_driver_level].kind,
                read_address,
                &host_cache[count].socket_address
            ) == 0) {
            break;
        }
    }

    // is it already there?
    if (count < host_cache_count) {
        return;
    }

    // add it
    host_cache_count++;
    assert_true(count < array_count(host_cache));
    string_copy(host_cache[count].name, message_string_read());
    string_copy(host_cache[count].map, message_string_read());
    host_cache[count].users = message_byte_read();
    host_cache[count].users_max = message_byte_read();
    if (message_byte_read() != NETWORK_PROTOCOL_VERSION) {
        string_copy(host_cache[count].name_compact, host_cache[count].name);
        host_cache[count].name_compact[14] = 0;
        string_copy(host_cache[count].name, "*");
        string_concatenate(host_cache[count].name, host_cache[count].name_compact);
    }
    memory_copy(&host_cache[count].socket_address, read_address, sizeof(struct network_address_t));
    host_cache[count].driver = network_driver_level;
    host_cache[count].lan_driver = network_lan_driver_level;
    string_copy(
        host_cache[count].name_compact,
        network_lan_address_to_string(
            network_lan_drivers[network_lan_driver_level].kind, read_address
        )
    );

    // check for a name conflict
    datagram_host_cache_name_conflicts_resolve(count);
}

static void datagram_search_for_hosts_on_driver(bool transmit) {
    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    // the address stays zero when it is unknown, and the peer ignores it
    struct network_address_t my_address_2;
    (void)network_lan_socket_address_get(
        network_lan_drivers[network_lan_driver_level].kind,
        network_lan_drivers[network_lan_driver_level].control_socket,
        &my_address_2
    );
    if (transmit) {
        datagram_server_info_request_broadcast();
    }

    for (int32_t read_count = 0;
         loop_iteration_check(true, read_count, NETWORK_MESSAGES_PER_CALL_MAX);
         read_count++) {
        struct network_address_t read_address;
        int32_t result = network_lan_read(
            network_lan_drivers[network_lan_driver_level].kind,
            network_lan_drivers[network_lan_driver_level].control_socket,
            network_message.data,
            network_message.size_max,
            &read_address
        );
        if (result <= 0) {
            break;
        }
        if (static_cast<uint32_t>(result) < sizeof(int32_t)) {
            continue;
        }
        network_message.size_current = result;

        // don't answer our own query
        if (network_lan_address_compare(
                network_lan_drivers[network_lan_driver_level].kind, &read_address, &my_address_2
            ) >= 0) {
            continue;
        }

        // is the cache full?
        if (host_cache_count == HOST_CACHE_SIZE) {
            continue;
        }

        if (!datagram_control_message_check(result)) {
            continue;
        }

        if (message_byte_read() != CONNECTION_REPLY_SERVER_INFO) {
            continue;
        }

        datagram_host_cache_add(&read_address);
    }
}

void datagram_search_for_hosts(bool transmit) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(host_cache_count >= 0);
    assert_true(host_cache_count <= HOST_CACHE_SIZE);

    for (network_lan_driver_level = 0; network_lan_driver_level < network_lan_drivers_count;
         network_lan_driver_level++) {
        if (host_cache_count == HOST_CACHE_SIZE) {
            break;
        }
        if (network_lan_drivers[network_lan_driver_level].initialized) {
            datagram_search_for_hosts_on_driver(transmit);
        }
    }
}

// Undoes a failed connection attempt: frees connection, if any, closes newsock and
// returns to the menu when the attempt came from it.
[[nodiscard]] static network_socket_t *
datagram_failed_connect(network_socket_t *connection, int32_t new_socket) {
    if (connection != NULL) {
        network_socket_free(connection);
    }
    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    // a socket that fails to close cannot be recovered
    (void)network_lan_socket_close(network_lan_drivers[network_lan_driver_level].kind, new_socket);
    if (menu_return_on_error) {
        key_destination = KEY_DESTINATION_MENU;
        menu_state = menu_return_state;
        menu_return_on_error = false;
    }
    return NULL;
}

static void datagram_connect_request_send(int32_t new_socket, struct network_address_t *address) {
    assert_true(address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    sized_buffer_clear(&network_message);
    // save space for the header, filled in later
    message_long_write(&network_message, 0);
    message_byte_write(&network_message, CONNECTION_REQUEST_CONNECT);
    message_string_write(&network_message, "QUAKE");
    message_byte_write(&network_message, NETWORK_PROTOCOL_VERSION);
    *(reinterpret_cast<int32_t *>(network_message.data)) = endian_big_long(
        static_cast<int32_t>(
            NETWORK_FLAG_CONTROL | (network_message.size_current & NETWORK_FLAG_LENGTH_MASK)
        )
    );
    // a datagram may be lost; reliable messages are retransmitted by the datagram layer
    (void)network_lan_write(
        network_lan_drivers[network_lan_driver_level].kind,
        new_socket,
        network_message.data,
        network_message.size_current,
        address
    );
    sized_buffer_clear(&network_message);
}

// Waits for a valid control reply from send_address. Returns 0 when none arrived in
// time, -1 on a network error, otherwise the length of the reply.
[[nodiscard]] static int32_t datagram_connect_reply_wait(
    int32_t new_socket, struct network_address_t *send_address, double start_time
) {
    assert_true(send_address != nullptr);
    assert_true(network_lan_driver_level >= 0);

    int32_t result = 0;
    for (int32_t pass = 0; loop_iteration_check(true, pass, POLL_PASSES_MAX); pass++) {
        // the do-while condition: ask again while nothing valid came back
        if (pass > 0 && (result != 0 || (network_time_set() - start_time) >= 2.5)) {
            break;
        }
        struct network_address_t read_address;
        result = network_lan_read(
            network_lan_drivers[network_lan_driver_level].kind,
            new_socket,
            network_message.data,
            network_message.size_max,
            &read_address
        );
        // if we got something, validate it
        if (result > 0) {
            // is it from the right place?
            if (network_lan_address_compare(
                    network_lan_drivers[network_lan_driver_level].kind, &read_address, send_address
                ) != 0) {
                result = 0;
                continue;
            }

            if (static_cast<uint32_t>(result) < sizeof(int32_t)) {
                result = 0;
                continue;
            }

            if (!datagram_control_message_check(result)) {
                result = 0;
                continue;
            }
        }
    }
    return result;
}

// Sends the connection request, up to three times, until a valid reply arrives. Returns
// 0 when none came, -1 on a network error, otherwise the length of the reply.
[[nodiscard]] static int32_t datagram_connect_reply_request(
    int32_t new_socket, struct network_address_t *send_address, double start_time
) {
    assert_true(send_address != nullptr);
    assert_true(new_socket >= 0);

    int32_t result = 0;
    for (int32_t repeat_count = 0; repeat_count < 3; repeat_count++) {
        datagram_connect_request_send(new_socket, send_address);
        result = datagram_connect_reply_wait(new_socket, send_address, start_time);
        if (result) {
            break;
        }
        console_printf("still trying...\n");
        screen_update();
        start_time = network_time_set();
    }
    return result;
}

[[nodiscard]] static network_socket_t *datagram_connect_failed_with_reason(
    network_socket_t *connection, int32_t new_socket, const char *reason
) {
    assert_true(connection != nullptr);
    assert_true(reason != nullptr);

    console_printf("%s\n", reason);
    string_copy(menu_return_reason, reason);
    return datagram_failed_connect(connection, new_socket);
}

// Acts on the reply to the connection request, whose length (or failure, 0 or -1) is
// result. Returns the connection when the server accepted it, otherwise NULL.
[[nodiscard]] static network_socket_t *datagram_connect_reply_handle(
    network_socket_t *connection,
    int32_t new_socket,
    struct network_address_t *send_address,
    int32_t result
) {
    assert_true(connection != nullptr);
    assert_true(send_address != nullptr);

    if (result == 0) {
        return datagram_connect_failed_with_reason(connection, new_socket, "No Response");
    }

    if (result == -1) {
        return datagram_connect_failed_with_reason(connection, new_socket, "Network Error");
    }

    int32_t reply = message_byte_read();
    if (reply == CONNECTION_REPLY_REJECT) {
        const char *reason = message_string_read();
        console_printf("%s", reason);
        string_copy_limited(menu_return_reason, reason, 31);
        return datagram_failed_connect(connection, new_socket);
    }

    if (reply == CONNECTION_REPLY_ACCEPT) {
        memory_copy(&connection->socket_address, send_address, sizeof(struct network_address_t));
        // a port that cannot be set keeps the one the socket has
        (void)network_lan_socket_port_set(
            network_lan_drivers[network_lan_driver_level].kind,
            &connection->socket_address,
            message_long_read()
        );
    } else {
        return datagram_connect_failed_with_reason(connection, new_socket, "Bad Response");
    }

    // a failed lookup leaves the name as the address text
    (void)network_lan_get_name_from_address(
        network_lan_drivers[network_lan_driver_level].kind, send_address, connection->address
    );

    console_printf("Connection accepted\n");
    connection->last_message_time = network_time_set();

    // switch the connection to the specified address
    if (network_lan_connect(
            network_lan_drivers[network_lan_driver_level].kind,
            new_socket,
            &connection->socket_address
        ) == -1) {
        return datagram_connect_failed_with_reason(
            connection, new_socket, "Connect to Game failed"
        );
    }

    menu_return_on_error = false;
    return connection;
}

[[nodiscard]] static network_socket_t *datagram_connect_on_driver(const char *host) {
    // see if we can resolve the host name
    struct network_address_t send_address;
    if (network_lan_get_address_from_name(
            network_lan_drivers[network_lan_driver_level].kind, host, &send_address
        ) == -1) {
        return NULL;
    }

    assert_true(network_lan_driver_level >= 0);
    assert_true(network_lan_driver_level < array_count(network_lan_drivers));
    int32_t new_socket =
        network_lan_socket_open(network_lan_drivers[network_lan_driver_level].kind, 0);
    if (new_socket == -1) {
        return NULL;
    }

    network_socket_t *connection = network_socket_new();
    if (connection == NULL) {
        return datagram_failed_connect(connection, new_socket);
    }
    connection->socket = new_socket;
    connection->lan_driver = network_lan_driver_level;

    // connect to the host
    if (network_lan_connect(
            network_lan_drivers[network_lan_driver_level].kind, new_socket, &send_address
        ) == -1) {
        return datagram_failed_connect(connection, new_socket);
    }

    // send the connection request
    console_printf("trying...\n");
    screen_update();
    int32_t result = datagram_connect_reply_request(new_socket, &send_address, network_time);

    return datagram_connect_reply_handle(connection, new_socket, &send_address, result);
}

[[nodiscard]] network_socket_t *datagram_connect(const char *host) {
    assert_true(network_lan_drivers_count >= 0);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(host != nullptr);

    network_socket_t *result = NULL;

    for (network_lan_driver_level = 0; network_lan_driver_level < network_lan_drivers_count;
         network_lan_driver_level++) {
        if (network_lan_drivers[network_lan_driver_level].initialized) {
            result = datagram_connect_on_driver(host);
            if (result != NULL) {
                break;
            }
        }
    }
    return result;
}
