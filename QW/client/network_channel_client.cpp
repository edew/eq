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
// network_channel_client.cpp -- the parts of network_channel.cpp that differ in glqwcl

#include "quake_definitions.h"

bool network_channel_demo_playing(void) {
    return client_static.demo_playback;
}

void network_channel_query_port_write(sized_buffer_t *packet) {
    assert_true(packet != nullptr);
    assert_true(packet->data != nullptr);
    message_short_write(packet, client_static.query_port);
}

void network_channel_query_port_skip(void) {
}

void network_channel_pause_adjust(network_channel_t *channel) {
    assert_true(channel != nullptr);
    (void)channel;
}
