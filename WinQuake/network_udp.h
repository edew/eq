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
// network_udp.h

#ifndef NETWORK_UDP_H
#define NETWORK_UDP_H

[[nodiscard]] int32_t udp_initialize(void);
void udp_shutdown(void);
void udp_listen(bool state);
[[nodiscard]] int32_t udp_socket_open(int32_t port);
[[nodiscard]] int32_t udp_socket_close(int32_t socket);
[[nodiscard]] int32_t udp_connect(int32_t socket, struct network_address_t *address);
[[nodiscard]] int32_t udp_new_connections_check(void);
[[nodiscard]] int32_t
udp_read(int32_t socket, uint8_t *buffer, int32_t length, struct network_address_t *address);
[[nodiscard]] int32_t
udp_write(int32_t socket, uint8_t *buffer, int32_t length, struct network_address_t *address);
[[nodiscard]] int32_t udp_broadcast(int32_t socket, uint8_t *buffer, int32_t length);
[[nodiscard]] char *udp_address_to_string(struct network_address_t *address);
[[nodiscard]] int32_t udp_string_to_address(char *string, struct network_address_t *address);
[[nodiscard]] int32_t udp_socket_address_get(int32_t socket, struct network_address_t *address);
[[nodiscard]] int32_t udp_get_name_from_address(struct network_address_t *address, char *name);
[[nodiscard]] int32_t
udp_get_address_from_name(const char *name, struct network_address_t *address);
[[nodiscard]] int32_t
udp_address_compare(struct network_address_t *address_1, struct network_address_t *address_2);
[[nodiscard]] int32_t udp_socket_port_get(struct network_address_t *address);
[[nodiscard]] int32_t udp_socket_port_set(struct network_address_t *address, int32_t port);

#endif
