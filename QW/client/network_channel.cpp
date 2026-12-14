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

#include "quakeworld_shared_definitions.h"
#include "simulator_link.h"
#include <time.h>
#include <unistd.h>

constexpr int32_t PACKET_HEADER = 8;

/*

packet header
-------------
31	sequence
1	does this message contain a reliable payload
31	acknowledge sequence
1	acknowledge receipt of even/odd message
16  qport

The remote connection never knows if it missed a reliable message, the
local side detects that it has been dropped by seeing a sequence acknowledge
higher thatn the last reliable sequence, but without the correct evon/odd
bit for the reliable set.

If the sender notices that a reliable message has been dropped, it will be
retransmitted.  It will not be retransmitted again until a message after
the retransmit has been acknowledged and the reliable still failed to get there.

if the sequence number is -1, the packet should be handled without a netcon

The reliable message can be added to at any time by doing
message_*_write (&channel->message, <data>).

If the message buffer is overflowed, either by a single message, or by
multiple frames worth piling up while the last reliable transmit goes
unacknowledged, the network_channel signals a fatal error.

Reliable messages are allways placed first in a packet, then the unreliable
message is included if there is sufficient room.

To the receiver, there is no distinction between the reliable and unreliable
parts of the message, they are just processed out as a single larger message.

Illogical packet sequence numbers cause the packet to be dropped, but do
not kill the connection.  This, combined with the tight window of valid
reliable acknowledgement numbers provides protection against malicious
address spoofing.

The qport field is a workaround for bad address translating routers that
sometimes remap the client's source port on a packet during gameplay.

If the base part of the net address matches and the qport matches, then the
channel matches even if the IP port differs.  The IP port should be updated
to the new value before sending out any replies.


*/

int32_t network_drop;
static console_variable_t show_packets = {"showpackets", "0"};
static console_variable_t show_drop = {"showdrop", "0"};
static console_variable_t network_query_port = {"qport", "0"};

/*
===============
network_channel_initialize

===============
*/
void network_channel_initialize(void) {
    int32_t port;

    // pick a port value that should be nice and random
    port = (static_cast<int32_t>(static_cast<__uid_t>(getpid()) + getuid() * 1000) * time(NULL)) &
           0xffff;
    if (simulator_active) { // deterministic, and distinct per simulated host
        port = (simulator_local_address.ip[3] << 8 | simulator_local_address.port) & 0xffff;
    }

    console_variable_register(&show_packets);
    console_variable_register(&show_drop);
    console_variable_register(&network_query_port);
    console_variable_value_set("qport", static_cast<float>(port));
    assert_true(network_query_port.string != nullptr); // registered, so it has a value string
}

/*
===============
network_channel_out_of_band

Sends an out-of-band datagram
================
*/
void network_channel_out_of_band(network_address_t address, int32_t length, uint8_t *data) {
    assert_true(length >= 0);
    assert_true(length <= MESSAGE_LENGTH_MAX); // send_buffer holds the header and one message
    assert_true(data != nullptr || length == 0);
    sized_buffer_t send;
    uint8_t send_buffer[MESSAGE_LENGTH_MAX + PACKET_HEADER];

    // write the packet header
    send.data = send_buffer;
    send.size_max = sizeof(send_buffer);
    send.size_current = 0;

    message_long_write(&send, -1); // -1 sequence means out of band
    sized_buffer_write(&send, data, length);

    // send the datagram
    //zoid, no input in demo playback mode
    if (!network_channel_demo_playing()) {
        network_packet_send(send.size_current, send.data, address);
    }
}

/*
===============
network_channel_out_of_band_print

Sends a text message in an out-of-band datagram
================
*/
__attribute__((format(printf, 2, 3))) void
// NOLINTNEXTLINE(cert-dcl50-cpp): a printf-style API: the format attribute checks every call, and C varargs are how libc's v* functions are reached
network_channel_out_of_band_print(network_address_t address, const char *format, ...) {
    assert_true(format != nullptr);
    va_list argument_pointer;
    static char string[8192]; // ??? why static?

    va_start(argument_pointer, format);
    string_format_arguments_truncate(string, sizeof(string), format, argument_pointer);
    va_end(argument_pointer);

    network_channel_out_of_band(
        address, static_cast<int32_t>(strlen(string)), reinterpret_cast<uint8_t *>(string)
    );
}

/*
==============
network_channel_setup

called to open a channel to a remote system
==============
*/
void network_channel_setup(
    network_channel_t *channel, network_address_t address, int32_t query_port
) {
    assert_true(channel != nullptr);
    assert_true(real_time >= 0.0);
    memory_set(channel, 0, sizeof(*channel));

    channel->remote_address = address;
    channel->received_last = static_cast<float>(real_time);

    channel->message.data = channel->message_buffer;
    channel->message.allow_overflow = true;
    channel->message.size_max = sizeof(channel->message_buffer);

    channel->query_port = query_port;

    channel->rate = 1.0 / 2500;
}

/*
===============
network_channel_can_send_packet

Returns true if the bandwidth choke isn't active
================
*/
constexpr int32_t BACKUP_MAX = 200;

bool network_channel_can_send_packet(network_channel_t *channel) {
    assert_true(channel != nullptr);
    assert_true(real_time >= 0.0);
    return channel->clear_time < real_time + BACKUP_MAX * channel->rate;
}

/*
===============
network_channel_can_send_reliable

Returns true if the bandwidth choke isn't 
================
*/
bool network_channel_can_send_reliable(network_channel_t *channel) {
    assert_true(channel != nullptr);
    assert_true(channel->reliable_length >= 0 && channel->reliable_length <= MESSAGE_LENGTH_MAX);
    if (channel->reliable_length) {
        return false; // waiting for ack
    }
    return network_channel_can_send_packet(channel);
}

/*
decides whether the reliable message goes out with this packet, moving the pending
message into the reliable buffer when that buffer is empty
*/
[[nodiscard]] static bool network_channel_reliable_prepare(network_channel_t *channel) {
    assert_true(channel != nullptr);
    assert_true(
        channel->message.size_current >= 0 && channel->message.size_current <= MESSAGE_LENGTH_MAX
    );
    // if the remote side dropped the last reliable message, resend it
    bool send_reliable = false;

    if (channel->incoming_acknowledged > channel->reliable_sequence_last &&
        channel->incoming_reliable_acknowledged != channel->reliable_sequence) {
        send_reliable = true;
    }

    // if the reliable transmit buffer is empty, copy the current message out
    if (!channel->reliable_length && channel->message.size_current) {
        memory_copy(
            channel->reliable_buffer,
            channel->message_buffer,
            static_cast<size_t>(channel->message.size_current)
        );
        channel->reliable_length = channel->message.size_current;
        channel->message.size_current = 0;
        channel->reliable_sequence ^= 1;
        send_reliable = true;
    }

    assert_true(channel->reliable_length >= 0 && channel->reliable_length <= MESSAGE_LENGTH_MAX);
    return send_reliable;
}

/*
writes the sequence words and the query port that start every outgoing packet
*/
static void network_channel_packet_header_write(
    network_channel_t *channel, sized_buffer_t *send, bool send_reliable
) {
    assert_true(channel != nullptr);
    assert_true(send != nullptr && send->size_current == 0);
    uint32_t word_1 = static_cast<uint32_t>(
        channel->outgoing_sequence | (static_cast<int32_t>(send_reliable) << 31)
    );
    uint32_t word_2 = static_cast<uint32_t>(
        channel->incoming_sequence | (channel->incoming_reliable_sequence << 31)
    );

    channel->outgoing_sequence++;

    message_long_write(send, static_cast<int32_t>(word_1));
    message_long_write(send, static_cast<int32_t>(word_2));

    // send the qport if we are a client
    network_channel_query_port_write(send);
}

/*
prints the outgoing packet header when show_packets is on
*/
static void
network_channel_transmit_log(const network_channel_t *channel, bool send_reliable, int32_t size) {
    assert_true(channel != nullptr);
    assert_true(size >= 0 && size <= MESSAGE_LENGTH_MAX + PACKET_HEADER);
    if (static_cast<bool>(show_packets.value)) {
        console_printf(
            "--> s=%i(%i) a=%i(%i) %i\n",
            channel->outgoing_sequence,
            static_cast<int32_t>(send_reliable),
            channel->incoming_sequence,
            channel->incoming_reliable_sequence,
            size
        );
    }
}

/*
===============
network_channel_transmit

tries to send an unreliable message to a connection, and handles the
transmition / retransmition of the reliable messages.

A 0 length will still generate a packet and deal with the reliable messages.
================
*/
void network_channel_transmit(network_channel_t *channel, int32_t length, uint8_t *data) {
    assert_true(channel != nullptr);
    assert_true(length >= 0 && length <= MESSAGE_LENGTH_MAX);
    assert_true(data != nullptr || length == 0);
    assert_true(channel->reliable_length >= 0 && channel->reliable_length <= MESSAGE_LENGTH_MAX);
    sized_buffer_t send;
    uint8_t send_buffer[MESSAGE_LENGTH_MAX + PACKET_HEADER];

    // check for message overflow
    if (channel->message.overflowed) {
        channel->fatal_error = true;
        console_printf(
            "%s:Outgoing message overflow\n", network_address_to_string(channel->remote_address)
        );
        return;
    }

    bool send_reliable = network_channel_reliable_prepare(channel);

    assert_true(channel->message.size_current >= 0);
    assert_true(channel->message.size_current <= MESSAGE_LENGTH_MAX);

    // write the packet header
    send.data = send_buffer;
    send.size_max = sizeof(send_buffer);
    send.size_current = 0;

    network_channel_packet_header_write(channel, &send, send_reliable);

    // copy the reliable message to the packet first
    if (send_reliable) {
        sized_buffer_write(&send, channel->reliable_buffer, channel->reliable_length);
        channel->reliable_sequence_last = channel->outgoing_sequence;
    }

    // add the unreliable part if space is available
    if (send.size_max - send.size_current >= length) {
        sized_buffer_write(&send, data, length);
    }

    // send the datagram
    int32_t i = channel->outgoing_sequence & (LATENT_MAX - 1);
    assert_true(i >= 0 && i < LATENT_MAX);
    channel->outgoing_size[i] = send.size_current;
    channel->outgoing_time[i] = real_time;

    //zoid, no input in demo playback mode
    if (!network_channel_demo_playing()) {
        network_packet_send(send.size_current, send.data, channel->remote_address);
    }

    if (channel->clear_time < real_time) {
        channel->clear_time = real_time + send.size_current * channel->rate;
    } else {
        channel->clear_time += send.size_current * channel->rate;
    }
    network_channel_pause_adjust(channel);

    network_channel_transmit_log(channel, send_reliable, send.size_current);
}

/*
records how many packets were dropped before this one
*/
static void network_channel_drops_count(network_channel_t *channel, uint32_t sequence) {
    assert_true(channel != nullptr);
    assert_true(sequence > static_cast<uint32_t>(channel->incoming_sequence));
    //
    // dropped packets don't keep the message from being used
    //
    network_drop =
        static_cast<int32_t>(sequence - (static_cast<uint32_t>(channel->incoming_sequence + 1)));
    if (network_drop > 0) {
        channel->drop_count += 1;

        if (static_cast<bool>(show_drop.value)) {
            console_printf(
                "%s:Dropped %i packets at %i\n",
                network_address_to_string(channel->remote_address),
                sequence - (static_cast<uint32_t>(channel->incoming_sequence + 1)),
                sequence
            );
        }
    }
}

/*
updates the latency, rate and packet counters once a packet is accepted
*/
static void
network_channel_statistics_update(network_channel_t *channel, uint32_t sequence_acknowledge) {
    assert_true(channel != nullptr);
    assert_true(real_time >= 0.0);
    //
    // the message can now be read from the current message pointer
    // update statistics counters
    //
    channel->frame_latency = static_cast<float>(
        static_cast<double>(channel->frame_latency) * AVERAGE_OLD +
        (static_cast<uint32_t>(channel->outgoing_sequence) - sequence_acknowledge) *
            (1.0 - AVERAGE_OLD)
    );
    channel->frame_rate = static_cast<float>(
        static_cast<double>(channel->frame_rate) * AVERAGE_OLD +
        (real_time - static_cast<double>(channel->received_last)) * (1.0 - AVERAGE_OLD)
    );
    channel->good_count += 1;

    channel->received_last = static_cast<float>(real_time);
}

/*
prints the incoming packet header when show_packets is on
*/
static void network_channel_receive_log(
    uint32_t sequence,
    uint32_t reliable_message,
    uint32_t sequence_acknowledge,
    uint32_t reliable_acknowledge
) {
    assert_true(reliable_message <= 1);
    assert_true(reliable_acknowledge <= 1);
    if (static_cast<bool>(show_packets.value)) {
        console_printf(
            "<-- s=%i(%i) a=%i(%i) %i\n",
            sequence,
            reliable_message,
            sequence_acknowledge,
            reliable_acknowledge,
            network_message.size_current
        );
    }
}

/*
clears the acknowledged reliable message and advances the incoming sequence numbers
*/
static void network_channel_acknowledge_apply(
    network_channel_t *channel,
    uint32_t sequence,
    uint32_t sequence_acknowledge,
    uint32_t reliable_acknowledge,
    uint32_t reliable_message
) {
    assert_true(channel != nullptr);
    assert_true(reliable_acknowledge <= 1 && reliable_message <= 1);
    //
    // if the current outgoing reliable message has been acknowledged
    // clear the buffer to make way for the next
    //
    if (reliable_acknowledge == static_cast<uint32_t>(channel->reliable_sequence)) {
        channel->reliable_length = 0; // it has been received
    }

    //
    // if this message contains a reliable message, bump incoming_reliable_sequence
    //
    channel->incoming_sequence = static_cast<int32_t>(sequence);
    channel->incoming_acknowledged = static_cast<int32_t>(sequence_acknowledge);
    channel->incoming_reliable_acknowledged = static_cast<int32_t>(reliable_acknowledge);
    if (reliable_message) {
        channel->incoming_reliable_sequence ^= 1;
    }
}

/*
=================
network_channel_process

called when the current network_message is from remote_address
modifies network_message so that it points to the packet payload
=================
*/
bool network_channel_process(network_channel_t *channel) {
    assert_true(channel != nullptr);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );

    // demo packets have no source
    if (!network_address_compare(network_from, channel->remote_address) &&
        !network_channel_demo_playing()) {
        return false;
    }

    // get sequence numbers
    message_reading_begin();
    uint32_t sequence = static_cast<uint32_t>(message_long_read());
    uint32_t sequence_acknowledge = static_cast<uint32_t>(message_long_read());

    network_channel_query_port_skip(); // server_packets_read matched the qport already

    const uint32_t reliable_message = sequence >> 31;
    const uint32_t reliable_acknowledge = sequence_acknowledge >> 31;

    sequence &= ~(1 << 31);
    sequence_acknowledge &= ~(1 << 31);

    network_channel_receive_log(
        sequence, reliable_message, sequence_acknowledge, reliable_acknowledge
    );

    //
    // discard stale or duplicated packets
    //
    if (sequence <= static_cast<uint32_t>(channel->incoming_sequence)) {
        if (static_cast<bool>(show_drop.value)) {
            console_printf(
                "%s:Out of order packet %i at %i\n",
                network_address_to_string(channel->remote_address),
                sequence,
                channel->incoming_sequence
            );
        }
        return false;
    }

    network_channel_drops_count(channel, sequence);

    network_channel_acknowledge_apply(
        channel, sequence, sequence_acknowledge, reliable_acknowledge, reliable_message
    );

    network_channel_statistics_update(channel, sequence_acknowledge);

    assert_true(channel->reliable_length >= 0 && channel->reliable_length <= MESSAGE_LENGTH_MAX);
    return true;
}
