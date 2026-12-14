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
// net_main.c

#include "quakeworld_shared_definitions.h"
#include "loop_bound.h"
#include "simulator_link.h"

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <errno.h>

network_address_t network_local_address;

network_address_t network_from;
sized_buffer_t network_message;
int32_t network_socket; // non blocking, for receives

constexpr int32_t UDP_PACKET_MAX = 8192;
static uint8_t network_message_buffer[UDP_PACKET_MAX];

//=============================================================================

static void
network_address_to_socket_address(network_address_t *first, struct sockaddr_in *socket_address) {
    assert_true(first != nullptr);
    assert_true(socket_address != nullptr);
    memory_set(socket_address, 0, sizeof(*socket_address));
    socket_address->sin_family = AF_INET;

    *reinterpret_cast<int32_t *>(&socket_address->sin_addr) =
        *reinterpret_cast<int32_t *>(&first->ip);
    socket_address->sin_port = first->port;
}

static void
socket_address_to_network_address(struct sockaddr_in *socket_address, network_address_t *first) {
    assert_true(socket_address != nullptr);
    assert_true(first != nullptr);
    *reinterpret_cast<int32_t *>(&first->ip) =
        *reinterpret_cast<int32_t *>(&socket_address->sin_addr);
    first->port = socket_address->sin_port;
}

bool network_base_address_compare(network_address_t first, network_address_t second) {
    return first.ip[0] == second.ip[0] && first.ip[1] == second.ip[1] &&
           first.ip[2] == second.ip[2] && first.ip[3] == second.ip[3];
}

bool network_address_compare(network_address_t first, network_address_t second) {
    return first.ip[0] == second.ip[0] && first.ip[1] == second.ip[1] &&
           first.ip[2] == second.ip[2] && first.ip[3] == second.ip[3] && first.port == second.port;
}

char *network_address_to_string(network_address_t first) {
    static char string[64];

    string_format(
        string,
        "%i.%i.%i.%i:%i",
        first.ip[0],
        first.ip[1],
        first.ip[2],
        first.ip[3],
        ntohs(first.port)
    );

    assert_true(strlen(string) >= sizeof("0.0.0.0:0") - 1);
    return string;
}

char *network_base_address_to_string(network_address_t first) {
    static char string[64];

    string_format(string, "%i.%i.%i.%i", first.ip[0], first.ip[1], first.ip[2], first.ip[3]);

    assert_true(strlen(string) >= sizeof("0.0.0.0") - 1);
    return string;
}

/*
=============
network_string_to_address

idnewt
idnewt:28000
192.246.40.70
192.246.40.70:28000
=============
*/
bool network_string_to_address(const char *string, network_address_t *first) {
    assert_true(string != nullptr);
    assert_true(first != nullptr);
    struct hostent *host;
    struct sockaddr_in sadr;
    char *colon;
    char copy[128];

    memory_set(&sadr, 0, sizeof(sadr));
    sadr.sin_family = AF_INET;

    sadr.sin_port = 0;

    string_copy(copy, string);
    // strip off a trailing :port if present
    colon = copy;
    for (int32_t iteration = 0; loop_iteration_check(*colon, iteration, TEXT_LENGTH_MAX);
         iteration++, colon++) {
        if (*colon == ':') {
            *colon = 0;
            sadr.sin_port = htons(static_cast<uint16_t>(string_integer_parse(colon + 1)));
        }
    }

    if (copy[0] >= '0' && copy[0] <= '9') {
        *reinterpret_cast<int32_t *>(&sadr.sin_addr) = static_cast<int32_t>(inet_addr(copy));
    } else {
        host = gethostbyname(copy);
        if (host == nullptr) {
            return false;
        }
        *reinterpret_cast<int32_t *>(&sadr.sin_addr) =
            *reinterpret_cast<int32_t *>(host->h_addr_list[0]);
    }

    socket_address_to_network_address(&sadr, first);

    return true;
}

// Returns true if we can't bind the address locally--in other words,
// the IP is NOT one of our interfaces.
bool network_client_is_legal(network_address_t * /* adr */) {
    return true;
}

//=============================================================================

bool network_packet_get(void) {
    assert_true(network_message.data != nullptr);
    assert_true(network_message.size_max > 0);
    int32_t result;
    struct sockaddr_in from;
    socklen_t from_length;

    if (simulator_active) {
        simulator_address_t socket_from;

        result = simulator_packet_next(
            &socket_from, network_message_buffer, sizeof(network_message_buffer)
        );
        if (result < 0) {
            return false;
        }
        assert_true(result <= UDP_PACKET_MAX);
        network_message.size_current = result;
        memory_copy(network_from.ip, socket_from.ip, 4);
        network_from.port = htons(socket_from.port);
        network_from.pad = 0;
        return true;
    }

    from_length = sizeof(from);
    result = recvfrom(
        network_socket,
        network_message_buffer,
        sizeof(network_message_buffer),
        0,
        reinterpret_cast<struct sockaddr *>(&from),
        &from_length
    );
    if (result == -1) {
        if (errno == EWOULDBLOCK) {
            return false;
        }
        if (errno == ECONNREFUSED) {
            return false;
        }
        system_printf("NET_GetPacket: %s\n", strerror(errno));
        return false;
    }

    assert_true(result >= 0 && result <= UDP_PACKET_MAX);
    network_message.size_current = result;
    socket_address_to_network_address(&from, &network_from);

    return result != 0;
}

//=============================================================================

void network_packet_send(int32_t length, void *data, network_address_t to) {
    assert_true(length >= 0 && length <= UDP_PACKET_MAX);
    assert_true(data != nullptr || length == 0);
    int32_t result;
    struct sockaddr_in address;

    if (simulator_active) {
        simulator_address_t socket_to;

        memory_copy(socket_to.ip, to.ip, 4);
        socket_to.port = ntohs(to.port);
        socket_to.pad = 0;
        simulator_packet_send(&socket_to, data, length);
        return;
    }

    network_address_to_socket_address(&to, &address);

    result = sendto(
        network_socket,
        data,
        static_cast<size_t>(length),
        0,
        reinterpret_cast<struct sockaddr *>(&address),
        sizeof(address)
    );
    if (result == -1) {
        if (errno == EWOULDBLOCK) {
            return;
        }
        if (errno == ECONNREFUSED) {
            return;
        }
        system_printf("NET_SendPacket: %s\n", strerror(errno));
    }
}

//=============================================================================

[[nodiscard]] static int32_t udp_socket_open(int32_t port) {
    assert_true(port == PORT_ANY || (port >= 0 && port <= 0xffff));
    assert_true(!simulator_active); // the simulator has no sockets
    int32_t socket_new;
    struct sockaddr_in address;
    bool nonblocking = true;
    int32_t i;

    socket_new = socket(PF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_new == -1) {
        system_error("UDP_OpenSocket: socket: %s", strerror(errno));
    }
    if (ioctl(socket_new, FIONBIO, reinterpret_cast<char *>(&nonblocking)) == -1) {
        system_error("UDP_OpenSocket: ioctl FIONBIO: %s", strerror(errno));
    }
    address.sin_family = AF_INET;
    //ZOID -- check for interface binding option
    i = argument_find("-ip");
    if (i != 0 && i < command_line_argument_count) {
        address.sin_addr.s_addr = inet_addr(command_line_argument_values[i + 1]);
        console_printf("Binding to IP Interface Address of %s\n", inet_ntoa(address.sin_addr));
    } else {
        address.sin_addr.s_addr = INADDR_ANY;
    }
    if (port == PORT_ANY) {
        address.sin_port = 0;
    } else {
        address.sin_port = htons(static_cast<uint16_t>(static_cast<int16_t>(port)));
    }
    if (bind(socket_new, reinterpret_cast<struct sockaddr *>(&address), sizeof(address)) == -1) {
        system_error("UDP_OpenSocket: bind: %s", strerror(errno));
    }

    assert_true(socket_new >= 0);
    return socket_new;
}

static void network_local_address_get(void) {
    assert_true(network_socket >= 0);
    assert_true(!simulator_active);
    char buff[MAXHOSTNAMELEN];
    struct sockaddr_in address;
    socklen_t name_length;

    if (gethostname(buff, MAXHOSTNAMELEN) != 0) {
        buff[0] = 0; // no host name: the local address stays zeroed below
    }
    buff[MAXHOSTNAMELEN - 1] = 0;

    // an address that does not resolve leaves the zeroed local address.
    (void)network_string_to_address(buff, &network_local_address);

    name_length = sizeof(address);
    if (getsockname(network_socket, reinterpret_cast<struct sockaddr *>(&address), &name_length) ==
        -1) {
        system_error("NET_Init: getsockname: %s", strerror(errno));
    }
    network_local_address.port = address.sin_port;

    console_printf("IP address %s\n", network_address_to_string(network_local_address));
}

/*
====================
network_initialize
====================
*/
void network_initialize(int32_t port) {
    assert_true(port == PORT_ANY || (port >= 0 && port <= 0xffff));
    assert_true(network_message.data == nullptr || network_message.data == network_message_buffer);
    if (simulator_active) {
        // no socket: packets go through the simulator
        network_message.size_max = sizeof(network_message_buffer);
        network_message.data = network_message_buffer;
        memory_copy(network_local_address.ip, simulator_local_address.ip, 4);
        network_local_address.port = htons(simulator_local_address.port);
        console_printf("IP address %s\n", network_address_to_string(network_local_address));
        console_printf("Simulated network initialized\n");
        return;
    }

    //
    // open the single socket to be used for all communications
    //
    network_socket = udp_socket_open(port);

    //
    // init the message buffer
    //
    network_message.size_max = sizeof(network_message_buffer);
    network_message.data = network_message_buffer;

    //
    // determine my name & address
    //
    network_local_address_get();

    console_printf("UDP Initialized\n");
}

/*
====================
network_shutdown
====================
*/
void network_shutdown(void) {
    assert_true(network_socket >= 0);
    file_descriptor_close(network_socket);
}
