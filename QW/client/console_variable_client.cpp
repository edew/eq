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
// console_variable_client.cpp -- the parts of console_variable.cpp that differ in glqwcl

#include "quake_definitions.h"

void console_variable_info_changed(const char *variable_name, const char *value) {
    assert_true(variable_name != nullptr);
    assert_true(value != nullptr);
    info_value_set(client_static.user_info, variable_name, value, INFO_STRING_MAX);
    if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED) {
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        sized_buffer_print(
            &client_static.network_channel.message,
            string_format_temporary("setinfo \"%s\" \"%s\"\n", variable_name, value)
        );
    }
}
