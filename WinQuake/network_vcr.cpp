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
// network_vcr.cpp

#include "quake_definitions.h"
#include "network_vcr.h"

// This is the playback portion of the VCR.  It reads the file produced
// by the recorder and plays it back to the host.  The recording contains
// everything necessary (events, timestamps, and data) to duplicate the game
// from the viewpoint of everything above the network layer.

static struct {
    double time;
    int32_t opcode;
    int32_t session;
} next;

[[nodiscard]] int32_t vcr_initialize(void) {
    assert_true(vcr_file >= 0);
    assert_true(network_drivers_count >= 1);

    system_file_read_exact(vcr_file, &next, sizeof(next));
    return 0;
}

static void vcr_next_read(void) {
    assert_true(vcr_file >= 0);
    assert_true(next.opcode >= 0);

    if (system_file_read(vcr_file, &next, sizeof(next)) == 0) {
        next.opcode = 255;
        system_error("=== END OF PLAYBACK===\n");
    }
    if (next.opcode < 1 || next.opcode > VCR_MESSAGE_MAX) {
        system_error("VCR_ReadNext: bad op");
    }
}

void vcr_listen(bool /* state */) {
    assert_true(vcr_file >= 0);
    assert_true(network_drivers_count >= 1);
}

void vcr_shutdown(void) {
    assert_true(vcr_file >= 0);
    assert_true(network_drivers_count >= 1);
}

[[nodiscard]] int32_t vcr_message_get(network_socket_t *connection) {
    assert_true(vcr_file >= 0);
    assert_true(network_message.size_max > 0);

    assert_true(connection != nullptr);

    if (!float_is_exactly(host_time, next.time) || next.opcode != VCR_OPERATION_GET_MESSAGE ||
        next.session != *reinterpret_cast<int32_t *>(&connection->driver_data)) {
        system_error("VCR missmatch");
    }

    int32_t result;
    system_file_read_exact(vcr_file, &result, sizeof(int32_t));
    if (result != 1) {
        vcr_next_read();
        return result;
    }

    system_file_read_exact(vcr_file, &network_message.size_current, sizeof(int32_t));
    assert_true(network_message.size_current >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    system_file_read_exact(vcr_file, network_message.data, network_message.size_current);

    vcr_next_read();

    return 1;
}

[[nodiscard]] int32_t vcr_message_send(network_socket_t *connection, sized_buffer_t * /* data */) {
    assert_true(vcr_file >= 0);

    assert_true(connection != nullptr);

    if (!float_is_exactly(host_time, next.time) || next.opcode != VCR_OPERATION_SEND_MESSAGE ||
        next.session != *reinterpret_cast<int32_t *>(&connection->driver_data)) {
        system_error("VCR missmatch");
    }

    int32_t result;
    system_file_read_exact(vcr_file, &result, sizeof(int32_t));

    vcr_next_read();

    return result;
}

[[nodiscard]] bool vcr_can_send_message(network_socket_t *connection) {
    assert_true(vcr_file >= 0);

    assert_true(connection != nullptr);

    if (!float_is_exactly(host_time, next.time) || next.opcode != VCR_OPERATION_CAN_SEND_MESSAGE ||
        next.session != *reinterpret_cast<int32_t *>(&connection->driver_data)) {
        system_error("VCR missmatch");
    }

    bool result;
    system_file_read_exact(vcr_file, &result, sizeof(int32_t));

    vcr_next_read();

    return result;
}

void vcr_close(network_socket_t * /* connection */) {
    assert_true(vcr_file >= 0);
    assert_true(network_drivers_count >= 1);
}

void vcr_search_for_hosts(bool /* xmit */) {
    assert_true(vcr_file >= 0);
    assert_true(host_cache_count >= 0);
}

[[nodiscard]] network_socket_t *vcr_connect(const char * /* host */) {
    assert_true(vcr_file >= 0);
    assert_true(network_drivers_count >= 1);

    return NULL;
}

[[nodiscard]] network_socket_t *vcr_new_connections_check(void) {
    assert_true(vcr_file >= 0);
    assert_true(next.opcode >= 1);

    if (!float_is_exactly(host_time, next.time) || next.opcode != VCR_OPERATION_CONNECT) {
        system_error("VCR missmatch");
    }

    if (!next.session) {
        vcr_next_read();
        return NULL;
    }

    network_socket_t *connection = network_socket_new();
    assert_true(connection != nullptr);
    *reinterpret_cast<int32_t *>(&connection->driver_data) = next.session;

    system_file_read_exact(vcr_file, connection->address, NETWORK_NAME_LENGTH);
    vcr_next_read();

    return connection;
}
