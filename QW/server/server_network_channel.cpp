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
// server_network_channel.cpp, user reliable data stream writes

#include "quakeworld_server_definitions.h"

// check to see if client block will fit, if not, rotate buffers
void client_reliable_check_block(server_client_t *client, int32_t size_max) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    assert_true(size_max >= 0 && size_max < MESSAGE_LENGTH_MAX);
    if (client->back_buffer_count || client->network_channel.message.size_current >
                                         client->network_channel.message.size_max - size_max - 1) {
        // we would probably overflow the buffer, save it for next
        if (!client->back_buffer_count) {
            memory_set(&client->back_buffer, 0, sizeof(client->back_buffer));
            client->back_buffer.allow_overflow = true;
            client->back_buffer.data = client->back_buffer_data[0];
            client->back_buffer.size_max = sizeof(client->back_buffer_data[0]);
            client->back_buffer_size[0] = 0;
            client->back_buffer_count++;
        }

        if (client->back_buffer.size_current > client->back_buffer.size_max - size_max - 1) {
            if (client->back_buffer_count == BACK_BUFFERS_MAX) {
                console_printf("WARNING: MAX_BACK_BUFFERS for %s\n", client->name);
                client->back_buffer.size_current = 0; // don't overflow without allowoverflow set
                client->network_channel.message.overflowed = true; // this will drop the client
                return;
            }
            memory_set(&client->back_buffer, 0, sizeof(client->back_buffer));
            client->back_buffer.allow_overflow = true;
            client->back_buffer.data = client->back_buffer_data[client->back_buffer_count];
            client->back_buffer.size_max =
                sizeof(client->back_buffer_data[client->back_buffer_count]);
            client->back_buffer_size[client->back_buffer_count] = 0;
            client->back_buffer_count++;
        }
    }
}

// begin a client block, estimated maximum size
void client_reliable_write_begin(server_client_t *client, int32_t character, int32_t size_max) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    assert_true(size_max >= 0 && size_max < MESSAGE_LENGTH_MAX);
    client_reliable_check_block(client, size_max);
    client_reliable_write_byte(client, character);
}

void client_reliable_write_finish(server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        client->back_buffer_size[client->back_buffer_count - 1] = client->back_buffer.size_current;

        if (client->back_buffer.overflowed) {
            console_printf(
                "WARNING: backbuf [%d] reliable overflow for %s\n",
                client->back_buffer_count,
                client->name
            );
            client->network_channel.message.overflowed = true; // this will drop the client
        }
    }
}

void client_reliable_write_angle(server_client_t *client, float factor) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_angle_write(&client->back_buffer, factor);
        client_reliable_write_finish(client);
    } else {
        message_angle_write(&client->network_channel.message, factor);
    }
}

void client_reliable_write_angle_16(server_client_t *client, float factor) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_angle_16_write(&client->back_buffer, factor);
        client_reliable_write_finish(client);
    } else {
        message_angle_16_write(&client->network_channel.message, factor);
    }
}

void client_reliable_write_byte(server_client_t *client, int32_t character) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_byte_write(&client->back_buffer, character);
        client_reliable_write_finish(client);
    } else {
        message_byte_write(&client->network_channel.message, character);
    }
}

void client_reliable_write_char(server_client_t *client, int32_t character) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_char_write(&client->back_buffer, character);
        client_reliable_write_finish(client);
    } else {
        message_char_write(&client->network_channel.message, character);
    }
}

void client_reliable_write_float(server_client_t *client, float factor) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_float_write(&client->back_buffer, factor);
        client_reliable_write_finish(client);
    } else {
        message_float_write(&client->network_channel.message, factor);
    }
}

void client_reliable_write_coordinate(server_client_t *client, float factor) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_coordinate_write(&client->back_buffer, factor);
        client_reliable_write_finish(client);
    } else {
        message_coordinate_write(&client->network_channel.message, factor);
    }
}

void client_reliable_write_long(server_client_t *client, int32_t character) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_long_write(&client->back_buffer, character);
        client_reliable_write_finish(client);
    } else {
        message_long_write(&client->network_channel.message, character);
    }
}

void client_reliable_write_short(server_client_t *client, int32_t character) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    if (client->back_buffer_count) {
        message_short_write(&client->back_buffer, character);
        client_reliable_write_finish(client);
    } else {
        message_short_write(&client->network_channel.message, character);
    }
}

void client_reliable_write_string(server_client_t *client, const char *string) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    assert_true(client->network_channel.message.size_current >= 0);
    if (client->back_buffer_count) {
        message_string_write(&client->back_buffer, string);
        client_reliable_write_finish(client);
    } else {
        message_string_write(&client->network_channel.message, string);
    }
}

void client_reliable_write_sized_buffer(server_client_t *client, void *data, int32_t length) {
    assert_true(client != nullptr);
    assert_true(client->back_buffer_count >= 0 && client->back_buffer_count <= BACK_BUFFERS_MAX);
    assert_true(length >= 0 && length <= MESSAGE_LENGTH_MAX);
    if (client->back_buffer_count) {
        sized_buffer_write(&client->back_buffer, data, length);
        client_reliable_write_finish(client);
    } else {
        sized_buffer_write(&client->network_channel.message, data, length);
    }
}
