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
// network_udp.cpp

#include "quake_definitions.h"

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/param.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <unistd.h>

static int32_t network_accept_socket = -1; // socket for fielding new connections
static int32_t network_control_socket;
static int32_t network_broadcast_socket = 0;
static struct network_address_t broadcast_address;

static uint32_t my_address;

#include "network_udp.h"

//=============================================================================

[[nodiscard]] int32_t udp_initialize(void) {
    struct hostent *local;
    char buffer[MAXHOSTNAMELEN];
    struct network_address_t address;
    char *colon;

    if (argument_find("-noudp")) {
        return -1;
    }

    // determine mouse_y name & address
    // a name that is cut or missing makes gethostbyname fail, which is tested below
    (void)gethostname(buffer, MAXHOSTNAMELEN);
    local = gethostbyname(buffer);
    assert_true(local != nullptr);
    assert_true(local->h_addr_list[0] != nullptr);
    my_address = static_cast<uint32_t>(*reinterpret_cast<int32_t *>(local->h_addr_list[0]));

    // if the quake hostname isn't set, set it to the machine name
    if (string_compare(host_name.string, "UNNAMED") == 0) {
        buffer[15] = 0;
        console_variable_set("hostname", buffer);
    }

    network_control_socket = udp_socket_open(0);
    if (network_control_socket == -1) {
        system_error("UDP_Init: Unable to open control socket\n");
    }

    (reinterpret_cast<struct sockaddr_in *>(&broadcast_address))->sin_family = AF_INET;
    (reinterpret_cast<struct sockaddr_in *>(&broadcast_address))->sin_addr.s_addr =
        INADDR_BROADCAST;
    (reinterpret_cast<struct sockaddr_in *>(&broadcast_address))->sin_port =
        htons(static_cast<uint16_t>(network_host_port));

    // the address stays zero when it is unknown
    (void)udp_socket_address_get(network_control_socket, &address);
    string_copy(my_tcp_ip_address, udp_address_to_string(&address));
    colon = string_find_last_character(my_tcp_ip_address, ':');
    if (colon) {
        *colon = 0;
    }

    console_printf("UDP Initialized\n");
    tcp_ip_available = true;

    assert_true(network_control_socket >= 0);
    return network_control_socket;
}

//=============================================================================

void udp_shutdown(void) {
    assert_true(network_control_socket >= 0);
    assert_true(network_accept_socket >= -1);

    udp_listen(false);
    // a socket that fails to close cannot be recovered
    (void)udp_socket_close(network_control_socket);
}

//=============================================================================

void udp_listen(bool state) {
    assert_true(network_accept_socket >= -1);
    assert_true(network_control_socket >= 0);

    // enable listening
    if (state) {
        if (network_accept_socket != -1) {
            return;
        }
        network_accept_socket = udp_socket_open(network_host_port);
        if (network_accept_socket == -1) {
            system_error("UDP_Listen: Unable to open accept socket\n");
        }
        return;
    }

    // disable listening
    if (network_accept_socket == -1) {
        return;
    }
    // a socket that fails to close cannot be recovered
    (void)udp_socket_close(network_accept_socket);
    network_accept_socket = -1;
}

//=============================================================================

[[nodiscard]] int32_t udp_socket_open(int32_t port) {
    assert_true(port >= 0);

    int32_t new_socket;
    struct sockaddr_in address;
    bool non_blocking = true;

    new_socket = socket(PF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (new_socket == -1) {
        return -1;
    }

    if (ioctl(new_socket, FIONBIO, reinterpret_cast<char *>(&non_blocking)) == -1) {
        // the socket is abandoned after its setup failed; a failed close changes nothing
        (void)close(new_socket);
        return -1;
    }

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(new_socket, reinterpret_cast<struct sockaddr *>(&address), sizeof(address)) == -1) {
        // the socket is abandoned after its setup failed; a failed close changes nothing
        (void)close(new_socket);
        return -1;
    }

    assert_true(new_socket >= 0);
    return new_socket;
}

//=============================================================================

[[nodiscard]] int32_t udp_socket_close(int32_t socket) {
    assert_true(socket >= 0);
    assert_true(network_broadcast_socket >= 0);

    if (socket == network_broadcast_socket) {
        network_broadcast_socket = 0;
    }
    return close(socket);
}

//=============================================================================
/*
============
partial_ip_address

this lets you type only as much of the net address as required, using
the local network components to fill in the rest
============
*/
[[nodiscard]] static int32_t
partial_ip_address(const char *input, struct network_address_t *host_address) {
    assert_true(input != nullptr);
    assert_true(host_address != nullptr);

    char buffer[256];
    char *value;
    int32_t address;
    int32_t number;
    int32_t mask;
    int32_t run_length;
    int32_t port;

    buffer[0] = '.';
    value = buffer;
    assert_true(strlen(input) < sizeof(buffer) - 1);
    string_copy(buffer + 1, input);
    if (buffer[1] == '.') {
        value++;
    }

    address = 0;
    mask = -1;
    for (int32_t parts = 0; loop_iteration_check(*value == '.', parts, sizeof(buffer)); parts++) {
        value++;
        number = 0;
        // the fourth digit of a number is an error, so at most four passes
        for (run_length = 1; run_length <= 4 && *value >= '0' && *value <= '9'; run_length++) {
            number = number * 10 + *value++ - '0';
            if (run_length > 3) {
                return -1;
            }
        }
        if ((*value < '0' || *value > '9') && *value != '.' && *value != ':' && *value != 0) {
            return -1;
        }
        if (number < 0 || number > 255) {
            return -1;
        }
        mask <<= 8;
        address = (address << 8) + number;
    }

    if (*value++ == ':') {
        port = string_to_integer(value);
    } else {
        port = network_host_port;
    }

    host_address->family = AF_INET;
    (reinterpret_cast<struct sockaddr_in *>(host_address))->sin_port =
        htons(static_cast<uint16_t>(static_cast<int16_t>(port)));
    (reinterpret_cast<struct sockaddr_in *>(host_address))->sin_addr.s_addr =
        (my_address & htonl(static_cast<uint32_t>(mask))) | htonl(static_cast<uint32_t>(address));

    return 0;
}

//=============================================================================

[[nodiscard]] int32_t udp_connect(int32_t /* socket */, struct network_address_t * /* addr */) {
    assert_true(network_control_socket >= 0);
    assert_true(network_accept_socket >= -1);

    return 0;
}

//=============================================================================

[[nodiscard]] int32_t udp_new_connections_check(void) {
    assert_true(network_accept_socket >= -1);
    assert_true(network_control_socket >= 0);

    uint32_t available;

    if (network_accept_socket == -1) {
        return -1;
    }

    if (ioctl(network_accept_socket, FIONREAD, &available) == -1) {
        system_error("UDP: ioctlsocket (FIONREAD) failed\n");
    }
    if (available) {
        return network_accept_socket;
    }
    return -1;
}

//=============================================================================

[[nodiscard]] int32_t
udp_read(int32_t socket, uint8_t *buffer, int32_t length, struct network_address_t *address) {
    assert_true(buffer != nullptr);
    assert_true(address != nullptr);

    assert_true(length >= 0);

    socklen_t address_length = sizeof(struct network_address_t);
    int32_t result;

    result = recvfrom(
        socket,
        buffer,
        static_cast<size_t>(length),
        0,
        reinterpret_cast<struct sockaddr *>(address),
        &address_length
    );
    if (result == -1 && (errno == EWOULDBLOCK || errno == ECONNREFUSED)) {
        return 0;
    }
    return result;
}

//=============================================================================

[[nodiscard]] static int32_t udp_socket_broadcast_capable_make(int32_t socket) {
    assert_true(socket >= 0);
    assert_true(socket != network_broadcast_socket);

    int32_t i = 1;

    // make this socket broadcast capable
    if (setsockopt(socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<char *>(&i), sizeof(i)) < 0) {
        return -1;
    }
    network_broadcast_socket = socket;

    return 0;
}

//=============================================================================

[[nodiscard]] int32_t udp_broadcast(int32_t socket, uint8_t *buffer, int32_t length) {
    assert_true(buffer != nullptr);
    assert_true(socket >= 0);

    assert_true(length >= 0);

    int32_t result;

    if (socket != network_broadcast_socket) {
        if (network_broadcast_socket != 0) {
            system_error("Attempted to use multiple broadcasts sockets\n");
        }
        result = udp_socket_broadcast_capable_make(socket);
        if (result == -1) {
            console_printf("Unable to make socket broadcast capable\n");
            return result;
        }
    }

    return udp_write(socket, buffer, length, &broadcast_address);
}

//=============================================================================

[[nodiscard]] int32_t
udp_write(int32_t socket, uint8_t *buffer, int32_t length, struct network_address_t *address) {
    assert_true(buffer != nullptr);
    assert_true(address != nullptr);
    assert_true(socket >= 0);

    assert_true(length >= 0);

    int32_t result;

    result = sendto(
        socket,
        buffer,
        static_cast<size_t>(length),
        0,
        reinterpret_cast<struct sockaddr *>(address),
        sizeof(struct network_address_t)
    );
    if (result == -1 && errno == EWOULDBLOCK) {
        return 0;
    }
    return result;
}

//=============================================================================

[[nodiscard]] char *udp_address_to_string(struct network_address_t *address) {
    assert_true(address != nullptr);

    assert_true(address != nullptr);

    static char buffer[22];
    int32_t host_address;

    host_address = static_cast<int32_t>(
        ntohl((reinterpret_cast<struct sockaddr_in *>(address))->sin_addr.s_addr)
    );
    // text longer than the buffer is cut; the longest address text fits it
    (void)snprintf(
        buffer,
        sizeof(buffer),
        "%d.%d.%d.%d:%d",
        (host_address >> 24) & 0xff,
        (host_address >> 16) & 0xff,
        (host_address >> 8) & 0xff,
        host_address & 0xff,
        ntohs((reinterpret_cast<struct sockaddr_in *>(address))->sin_port)
    );
    return buffer;
}

//=============================================================================

[[nodiscard]] int32_t udp_string_to_address(char *string, struct network_address_t *address) {
    assert_true(string != nullptr);

    assert_true(address != nullptr);

    int32_t octet_1;
    int32_t octet_2;
    int32_t octet_3;
    int32_t octet_4;
    int32_t host_port;
    int32_t ip_address;

    // The result is checked; this reads a text format whose fields the caller validates.
    // NOLINTNEXTLINE(cert-err34-c)
    if (sscanf(string, "%d.%d.%d.%d:%d", &octet_1, &octet_2, &octet_3, &octet_4, &host_port) != 5) {
        return -1;
    }
    ip_address = (octet_1 << 24) | (octet_2 << 16) | (octet_3 << 8) | octet_4;

    address->family = AF_INET;
    (reinterpret_cast<struct sockaddr_in *>(address))->sin_addr.s_addr =
        htonl(static_cast<uint32_t>(ip_address));
    (reinterpret_cast<struct sockaddr_in *>(address))->sin_port =
        htons(static_cast<uint16_t>(host_port));
    return 0;
}

//=============================================================================

[[nodiscard]] int32_t udp_socket_address_get(int32_t socket, struct network_address_t *address) {
    assert_true(socket >= 0);

    assert_true(address != nullptr);

    socklen_t address_length = sizeof(struct network_address_t);
    uint32_t value;

    memory_set(address, 0, sizeof(struct network_address_t));
    // when the name is unknown the address stays zero and is replaced by our own address below
    (void)getsockname(socket, reinterpret_cast<struct sockaddr *>(address), &address_length);
    assert_true(address_length <= sizeof(struct network_address_t));
    value = (reinterpret_cast<struct sockaddr_in *>(address))->sin_addr.s_addr;
    if (value == 0 || value == inet_addr("127.0.0.1")) {
        (reinterpret_cast<struct sockaddr_in *>(address))->sin_addr.s_addr = my_address;
    }

    return 0;
}

//=============================================================================

[[nodiscard]] int32_t udp_get_name_from_address(struct network_address_t *address, char *name) {
    assert_true(address != nullptr);

    assert_true(name != nullptr);

    struct hostent *host_entry;

    host_entry = gethostbyaddr(
        reinterpret_cast<char *>(&(reinterpret_cast<struct sockaddr_in *>(address))->sin_addr),
        sizeof(struct in_addr),
        AF_INET
    );
    if (host_entry) {
        string_copy_limited(name, host_entry->h_name, NETWORK_NAME_LENGTH - 1);
        return 0;
    }

    string_copy(name, udp_address_to_string(address));
    return 0;
}

//=============================================================================

[[nodiscard]] int32_t
udp_get_address_from_name(const char *name, struct network_address_t *address) {
    assert_true(name != nullptr);
    assert_true(address != nullptr);

    struct hostent *host_entry;

    if (name[0] >= '0' && name[0] <= '9') {
        return partial_ip_address(name, address);
    }

    host_entry = gethostbyname(name);
    if (!host_entry) {
        return -1;
    }

    address->family = AF_INET;
    (reinterpret_cast<struct sockaddr_in *>(address))->sin_port =
        htons(static_cast<uint16_t>(network_host_port));
    (reinterpret_cast<struct sockaddr_in *>(address))->sin_addr.s_addr =
        static_cast<in_addr_t>(*reinterpret_cast<int32_t *>(host_entry->h_addr_list[0]));

    return 0;
}

//=============================================================================

[[nodiscard]] int32_t
udp_address_compare(struct network_address_t *address_1, struct network_address_t *address_2) {
    assert_true(address_1 != nullptr);
    assert_true(address_2 != nullptr);

    if (address_1->family != address_2->family) {
        return -1;
    }

    if ((reinterpret_cast<struct sockaddr_in *>(address_1))->sin_addr.s_addr !=
        (reinterpret_cast<struct sockaddr_in *>(address_2))->sin_addr.s_addr) {
        return -1;
    }

    if ((reinterpret_cast<struct sockaddr_in *>(address_1))->sin_port !=
        (reinterpret_cast<struct sockaddr_in *>(address_2))->sin_port) {
        return 1;
    }

    return 0;
}

//=============================================================================

[[nodiscard]] int32_t udp_socket_port_get(struct network_address_t *address) {
    assert_true(address != nullptr);
    assert_true(address->family == AF_INET);

    return ntohs((reinterpret_cast<struct sockaddr_in *>(address))->sin_port);
}

[[nodiscard]] int32_t udp_socket_port_set(struct network_address_t *address, int32_t port) {
    assert_true(address != nullptr);
    assert_true(address->family == AF_INET);

    (reinterpret_cast<struct sockaddr_in *>(address))->sin_port =
        htons(static_cast<uint16_t>(port));
    return 0;
}

//=============================================================================
