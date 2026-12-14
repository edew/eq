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

#include "network_loop.h"
#include "network_datagram.h"
#include "network_udp.h"
#include "network_vcr.h"

network_driver_t network_drivers[NETWORK_DRIVERS_MAX] = {
    {"Loopback", false, NETWORK_DRIVER_LOOPBACK},
    {"Datagram", false, NETWORK_DRIVER_DATAGRAM},
};

int32_t network_drivers_count = 2;

network_lan_driver_t network_lan_drivers[NETWORK_DRIVERS_MAX] = {
    {"UDP", false, 0, NETWORK_LAN_UDP},
};

int32_t network_lan_drivers_count = 1;

// Driver dispatch. The VCR playback driver is the loopback driver with the
// recorded operations swapped in: it keeps loopback's Listen and unreliable
// send, exactly as the old table patching did.

[[nodiscard]] int32_t network_lan_initialize(network_lan_kind_t kind) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_initialize();
        default:
            break;
    }
    system_error("NetLan_Init: bad kind %d", static_cast<int32_t>(kind));
}

void network_lan_shutdown(network_lan_kind_t kind) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_LAN_UDP: {
            udp_shutdown();
            return;
        }
        default:
            break;
    }
    system_error("NetLan_Shutdown: bad kind %d", static_cast<int32_t>(kind));
}

void network_lan_listen(network_lan_kind_t kind, bool state) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_LAN_UDP: {
            udp_listen(state);
            return;
        }
        default:
            break;
    }
    system_error("NetLan_Listen: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_socket_open(network_lan_kind_t kind, int32_t port) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(port >= 0);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_socket_open(port);
        default:
            break;
    }
    system_error("NetLan_OpenSocket: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_socket_close(network_lan_kind_t kind, int32_t socket) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_socket_close(socket);
        default:
            break;
    }
    system_error("NetLan_CloseSocket: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t
network_lan_connect(network_lan_kind_t kind, int32_t socket, struct network_address_t *address) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_connect(socket, address);
        default:
            break;
    }
    system_error("NetLan_Connect: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_new_connections_check(network_lan_kind_t kind) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_new_connections_check();
        default:
            break;
    }
    system_error("NetLan_CheckNewConnections: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_read(
    network_lan_kind_t kind,
    int32_t socket,
    uint8_t *buffer,
    int32_t length,
    struct network_address_t *address
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);
    assert_true(buffer != nullptr);

    assert_true(length >= 0);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_read(socket, buffer, length, address);
        default:
            break;
    }
    system_error("NetLan_Read: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_write(
    network_lan_kind_t kind,
    int32_t socket,
    uint8_t *buffer,
    int32_t length,
    struct network_address_t *address
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);
    assert_true(buffer != nullptr);

    assert_true(length >= 0);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_write(socket, buffer, length, address);
        default:
            break;
    }
    system_error("NetLan_Write: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t
network_lan_broadcast(network_lan_kind_t kind, int32_t socket, uint8_t *buffer, int32_t length) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(buffer != nullptr);

    assert_true(length >= 0);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_broadcast(socket, buffer, length);
        default:
            break;
    }
    system_error("NetLan_Broadcast: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] char *
network_lan_address_to_string(network_lan_kind_t kind, struct network_address_t *address) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_address_to_string(address);
        default:
            break;
    }
    system_error("NetLan_AddrToString: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_string_to_address(
    network_lan_kind_t kind, char *string, struct network_address_t *address
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(string != nullptr);
    assert_true(address != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_string_to_address(string, address);
        default:
            break;
    }
    system_error("NetLan_StringToAddr: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_socket_address_get(
    network_lan_kind_t kind, int32_t socket, struct network_address_t *address
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_socket_address_get(socket, address);
        default:
            break;
    }
    system_error("NetLan_GetSocketAddr: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_get_name_from_address(
    network_lan_kind_t kind, struct network_address_t *address, char *name
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);
    assert_true(name != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_get_name_from_address(address, name);
        default:
            break;
    }
    system_error("NetLan_GetNameFromAddr: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_get_address_from_name(
    network_lan_kind_t kind, const char *name, struct network_address_t *address
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(name != nullptr);
    assert_true(address != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_get_address_from_name(name, address);
        default:
            break;
    }
    system_error("NetLan_GetAddrFromName: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_address_compare(
    network_lan_kind_t kind,
    struct network_address_t *address_1,
    struct network_address_t *address_2
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address_1 != nullptr);
    assert_true(address_2 != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_address_compare(address_1, address_2);
        default:
            break;
    }
    system_error("NetLan_AddrCompare: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t
network_lan_socket_port_get(network_lan_kind_t kind, struct network_address_t *address) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_socket_port_get(address);
        default:
            break;
    }
    system_error("NetLan_GetSocketPort: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_lan_socket_port_set(
    network_lan_kind_t kind, struct network_address_t *address, int32_t port
) {
    assert_true(network_lan_drivers_count >= 1);
    assert_true(network_lan_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(address != nullptr);
    assert_true(port >= 0);

    switch (kind) {
        case NETWORK_LAN_UDP:
            return udp_socket_port_set(address, port);
        default:
            break;
    }
    system_error("NetLan_SetSocketPort: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_driver_initialize(network_driver_kind_t kind) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_initialize();
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_initialize();
        case NETWORK_DRIVER_VCR:
            return vcr_initialize();
        default:
            break;
    }
    system_error("NetDriver_Init: bad kind %d", static_cast<int32_t>(kind));
}

void network_driver_listen(network_driver_kind_t kind, bool state) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK: {
            loopback_listen(state);
            return;
        }
        case NETWORK_DRIVER_DATAGRAM: {
            datagram_listen(state);
            return;
        }
        case NETWORK_DRIVER_VCR: {
            loopback_listen(state);
            return;
        }
        default:
            break;
    }
    system_error("NetDriver_Listen: bad kind %d", static_cast<int32_t>(kind));
}

void network_driver_search_for_hosts(network_driver_kind_t kind, bool transmit) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK: {
            loopback_search_for_hosts(transmit);
            return;
        }
        case NETWORK_DRIVER_DATAGRAM: {
            datagram_search_for_hosts(transmit);
            return;
        }
        case NETWORK_DRIVER_VCR: {
            vcr_search_for_hosts(transmit);
            return;
        }
        default:
            break;
    }
    system_error("NetDriver_SearchForHosts: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] network_socket_t *
network_driver_connect(network_driver_kind_t kind, const char *host) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(host != nullptr);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_connect(host);
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_connect(host);
        case NETWORK_DRIVER_VCR:
            return vcr_connect(host);
        default:
            break;
    }
    system_error("NetDriver_Connect: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] network_socket_t *network_driver_new_connections_check(network_driver_kind_t kind) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_new_connections_check();
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_new_connections_check();
        case NETWORK_DRIVER_VCR:
            return vcr_new_connections_check();
        default:
            break;
    }
    system_error("NetDriver_CheckNewConnections: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t
network_driver_message_get(network_driver_kind_t kind, network_socket_t *connection) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(connection != nullptr);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_message_get(connection);
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_message_get(connection);
        case NETWORK_DRIVER_VCR:
            return vcr_message_get(connection);
        default:
            break;
    }
    system_error("NetDriver_QGetMessage: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_driver_message_send(
    network_driver_kind_t kind, network_socket_t *connection, sized_buffer_t *data
) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(connection != nullptr);
    assert_true(data != nullptr);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_message_send(connection, data);
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_message_send(connection, data);
        case NETWORK_DRIVER_VCR:
            return vcr_message_send(connection, data);
        default:
            break;
    }
    system_error("NetDriver_QSendMessage: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] int32_t network_driver_unreliable_message_send(
    network_driver_kind_t kind, network_socket_t *connection, sized_buffer_t *data
) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(connection != nullptr);
    assert_true(data != nullptr);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_unreliable_message_send(connection, data);
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_unreliable_message_send(connection, data);
        case NETWORK_DRIVER_VCR:
            return loopback_unreliable_message_send(connection, data);
        default:
            break;
    }
    system_error("NetDriver_SendUnreliableMessage: bad kind %d", static_cast<int32_t>(kind));
}

[[nodiscard]] bool
network_driver_can_send_message(network_driver_kind_t kind, network_socket_t *connection) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(connection != nullptr);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK:
            return loopback_can_send_message(connection);
        case NETWORK_DRIVER_DATAGRAM:
            return datagram_can_send_message(connection);
        case NETWORK_DRIVER_VCR:
            return vcr_can_send_message(connection);
        default:
            break;
    }
    system_error("NetDriver_CanSendMessage: bad kind %d", static_cast<int32_t>(kind));
}

void network_driver_close(network_driver_kind_t kind, network_socket_t *connection) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);
    assert_true(connection != nullptr);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK: {
            loopback_close(connection);
            return;
        }
        case NETWORK_DRIVER_DATAGRAM: {
            datagram_close(connection);
            return;
        }
        case NETWORK_DRIVER_VCR: {
            vcr_close(connection);
            return;
        }
        default:
            break;
    }
    system_error("NetDriver_Close: bad kind %d", static_cast<int32_t>(kind));
}

void network_driver_shutdown(network_driver_kind_t kind) {
    assert_true(network_drivers_count >= 1);
    assert_true(network_drivers_count <= NETWORK_DRIVERS_MAX);

    switch (kind) {
        case NETWORK_DRIVER_LOOPBACK: {
            loopback_shutdown();
            return;
        }
        case NETWORK_DRIVER_DATAGRAM: {
            datagram_shutdown();
            return;
        }
        case NETWORK_DRIVER_VCR: {
            vcr_shutdown();
            return;
        }
        default:
            break;
    }
    system_error("NetDriver_Shutdown: bad kind %d", static_cast<int32_t>(kind));
}
