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
#ifndef NETWORK_H
#define NETWORK_H

// network.h -- quake's interface to the networking layer

constexpr int32_t PORT_ANY = -1;

// packets taken off the socket in one pass of a frame; the socket buffer
// holds far fewer, so reaching this means the pump is not draining
constexpr int32_t NETWORK_PACKETS_PER_PASS_MAX = 65536;

typedef struct {
    uint8_t ip[4];
    uint16_t port;
    uint16_t pad;
} network_address_t;

extern network_address_t network_local_address;
extern network_address_t network_from; // address of who sent the packet
extern sized_buffer_t network_message;

extern console_variable_t host_name;

extern int32_t network_socket;

void network_initialize(int32_t port);
void network_shutdown(void);
[[nodiscard]] bool network_packet_get(void);
void network_packet_send(int32_t length, void *data, network_address_t to);

[[nodiscard]] bool network_address_compare(network_address_t first, network_address_t second);
[[nodiscard]] bool network_base_address_compare(network_address_t first, network_address_t second);
[[nodiscard]] char *network_address_to_string(network_address_t first);
[[nodiscard]] char *network_base_address_to_string(network_address_t first);
[[nodiscard]] bool network_string_to_address(const char *string, network_address_t *first);
[[nodiscard]] bool network_client_is_legal(network_address_t *address);

//============================================================================

constexpr double AVERAGE_OLD = 0.99; // total = oldtotal*AVERAGE_OLD + new*(1-AVERAGE_OLD)

constexpr int32_t LATENT_MAX = 32;

typedef struct {
    bool fatal_error;

    float received_last; // for timeouts

    // the statistics are cleared at each client begin, because
    // the server connecting process gives a bogus picture of the data
    float frame_latency; // rolling average
    float frame_rate;

    int32_t drop_count; // dropped packets, cleared each level
    int32_t good_count; // cleared each level

    network_address_t remote_address;
    int32_t query_port;

    // bandwidth estimator
    double clear_time; // if realtime > nc->cleartime, free to go
    double rate;       // seconds / byte

    // sequencing variables
    int32_t incoming_sequence;
    int32_t incoming_acknowledged;
    int32_t incoming_reliable_acknowledged; // single bit

    int32_t incoming_reliable_sequence; // single bit, maintained local

    int32_t outgoing_sequence;
    int32_t reliable_sequence;      // single bit
    int32_t reliable_sequence_last; // sequence number of last send

    // reliable staging and holding areas
    sized_buffer_t message; // writing buffer to send to server
    uint8_t message_buffer[MESSAGE_LENGTH_MAX];

    int32_t reliable_length;
    uint8_t reliable_buffer[MESSAGE_LENGTH_MAX]; // unacked reliable message

    // time and size data to calculate bandwidth
    int32_t outgoing_size[LATENT_MAX];
    double outgoing_time[LATENT_MAX];
} network_channel_t;

extern int32_t network_drop; // packets dropped before this one

void network_channel_initialize(void);
void network_channel_transmit(network_channel_t *channel, int32_t length, uint8_t *data);
void network_channel_out_of_band(network_address_t address, int32_t length, uint8_t *data);
__attribute__((format(printf, 2, 3))) void
network_channel_out_of_band_print(network_address_t address, const char *format, ...);
[[nodiscard]] bool network_channel_process(network_channel_t *channel);
void network_channel_setup(
    network_channel_t *channel, network_address_t address, int32_t query_port
);

[[nodiscard]] bool network_channel_can_send_packet(network_channel_t *channel);
[[nodiscard]] bool network_channel_can_send_reliable(network_channel_t *channel);

// Where glqwcl and qwsv differ, network_channel.cpp calls these.
// network_channel_client.cpp defines them for glqwcl and
// network_channel_server.cpp for qwsv; the Makefile links one into each program.

// True while glqwcl plays a demo: no packets are sent and received ones have
// no source address. Always false in qwsv.
[[nodiscard]] bool network_channel_demo_playing(void);
// glqwcl puts its query port after the sequence numbers of every packet.
void network_channel_query_port_write(sized_buffer_t *packet);
// qwsv skips it: server_packets_read already matched the query port.
void network_channel_query_port_skip(void);
// qwsv does not let a paused server's send clock run ahead.
void network_channel_pause_adjust(network_channel_t *channel);

#endif // NETWORK_H
