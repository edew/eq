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
// network_datagram.h

#ifndef NETWORK_DATAGRAM_H
#define NETWORK_DATAGRAM_H

[[nodiscard]] int32_t datagram_initialize(void);
void datagram_listen(bool state);
void datagram_search_for_hosts(bool transmit);
[[nodiscard]] network_socket_t *datagram_connect(const char *host);
[[nodiscard]] network_socket_t *datagram_new_connections_check(void);
[[nodiscard]] int32_t datagram_message_get(network_socket_t *connection);
[[nodiscard]] int32_t datagram_message_send(network_socket_t *connection, sized_buffer_t *data);
[[nodiscard]] int32_t
datagram_unreliable_message_send(network_socket_t *connection, sized_buffer_t *data);
[[nodiscard]] bool datagram_can_send_message(network_socket_t *connection);
[[nodiscard]] bool datagram_can_send_unreliable_message(network_socket_t *connection);
void datagram_close(network_socket_t *connection);
void datagram_shutdown(void);

#endif
