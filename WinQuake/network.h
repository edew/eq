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
// network.h -- quake's interface to the networking layer

#ifndef NETWORK_H
#define NETWORK_H

struct network_address_t {
    int16_t family;
    uint8_t data[14];
};

constexpr int32_t NETWORK_NAME_LENGTH = 64;

constexpr int32_t NETWORK_MESSAGE_MAX = 8192;
constexpr size_t NETWORK_HEADER_SIZE = (2 * sizeof(uint32_t));
constexpr int32_t NETWORK_DATAGRAM_SIZE = (DATAGRAM_MAX + NETWORK_HEADER_SIZE);

// network header flags
constexpr int32_t NETWORK_FLAG_LENGTH_MASK = 0x0000ffff;
constexpr int32_t NETWORK_FLAG_DATA = 0x00010000;
constexpr int32_t NETWORK_FLAG_ACKNOWLEDGE = 0x00020000;
constexpr int32_t NETWORK_FLAG_NEGATIVE_ACKNOWLEDGE = 0x00040000;
constexpr int32_t NETWORK_FLAG_END_OF_MESSAGE = 0x00080000;
constexpr int32_t NETWORK_FLAG_UNRELIABLE = 0x00100000;
constexpr uint32_t NETWORK_FLAG_CONTROL = 0x80000000;

constexpr int32_t NETWORK_PROTOCOL_VERSION = 3;

// This is the network info/connection protocol.  It is used to find Quake
// servers, get info about them, and connect to them.  Once connected, the
// Quake game protocol (documented elsewhere) is used.
//
//
// General notes:
//	game_name is currently always "QUAKE", but is there so this same protocol
//		can be used for future games as well; can you say Quake2?
//
// CONNECTION_REQUEST_CONNECT
//		string	game_name				"QUAKE"
//		byte	net_protocol_version	NETWORK_PROTOCOL_VERSION
//
// CONNECTION_REQUEST_SERVER_INFO
//		string	game_name				"QUAKE"
//		byte	net_protocol_version	NETWORK_PROTOCOL_VERSION
//
// CONNECTION_REQUEST_PLAYER_INFO
//		byte	player_number
//
// CONNECTION_REQUEST_RULE_INFO
//		string	rule
//
//
//
// CONNECTION_REPLY_ACCEPT
//		long	port
//
// CONNECTION_REPLY_REJECT
//		string	reason
//
// CONNECTION_REPLY_SERVER_INFO
//		string	server_address
//		string	host_name
//		string	level_name
//		byte	current_players
//		byte	max_players
//		byte	protocol_version	NETWORK_PROTOCOL_VERSION
//
// CONNECTION_REPLY_PLAYER_INFO
//		byte	player_number
//		string	name
//		long	colors
//		long	frags
//		long	connect_time
//		string	address
//
// CONNECTION_REPLY_RULE_INFO
//		string	rule
//		string	value

//	note:
//		There are two address forms used above.  The short form is just a
//		port number.  The address that goes along with the port is defined as
//		"whatever address you receive this reponse from".  This lets us use
//		the host OS to solve the problem of multiple host addresses (possibly
//		with no routing between them); the host will use the right address
//		when we reply to the inbound connection request.  The long from is
//		a full address and port in a string.  It is used for returning the
//		address of a server that is not running locally.

constexpr int32_t CONNECTION_REQUEST_CONNECT = 0x01;
constexpr int32_t CONNECTION_REQUEST_SERVER_INFO = 0x02;
constexpr int32_t CONNECTION_REQUEST_PLAYER_INFO = 0x03;
constexpr int32_t CONNECTION_REQUEST_RULE_INFO = 0x04;

constexpr int32_t CONNECTION_REPLY_ACCEPT = 0x81;
constexpr int32_t CONNECTION_REPLY_REJECT = 0x82;
constexpr int32_t CONNECTION_REPLY_SERVER_INFO = 0x83;
constexpr int32_t CONNECTION_REPLY_PLAYER_INFO = 0x84;
constexpr int32_t CONNECTION_REPLY_RULE_INFO = 0x85;

typedef struct network_socket_t {
    struct network_socket_t *next;
    double connect_time;
    double last_message_time;
    double last_send_time;

    bool disconnected;
    bool can_send;
    bool send_next;

    int32_t driver;
    int32_t lan_driver;
    int32_t socket;
    void *driver_data;

    uint32_t acknowledge_sequence;
    uint32_t send_sequence;
    uint32_t unreliable_send_sequence;
    int32_t send_message_length;
    uint8_t send_message[NETWORK_MESSAGE_MAX];

    uint32_t receive_sequence;
    uint32_t unreliable_receive_sequence;
    int32_t receive_message_length;
    uint8_t receive_message[NETWORK_MESSAGE_MAX];

    struct network_address_t socket_address;
    char address[NETWORK_NAME_LENGTH];

} network_socket_t;

extern network_socket_t *network_active_sockets;
extern network_socket_t *network_free_sockets;
extern int32_t network_sockets_count;

// Drivers are identified by kind; the network_lan_* and network_driver_* functions
// (network_bsd.cpp) switch on it.
typedef enum {
    NETWORK_LAN_UDP,
} network_lan_kind_t;

typedef struct network_lan_driver_t {
    const char *name;
    bool initialized;
    int32_t control_socket = 0;
    network_lan_kind_t kind;
} network_lan_driver_t;

constexpr int32_t NETWORK_DRIVERS_MAX = 8;
extern int32_t network_lan_drivers_count;
extern network_lan_driver_t network_lan_drivers[NETWORK_DRIVERS_MAX];

[[nodiscard]] int32_t network_lan_initialize(network_lan_kind_t kind);
void network_lan_shutdown(network_lan_kind_t kind);
void network_lan_listen(network_lan_kind_t kind, bool state);
[[nodiscard]] int32_t network_lan_socket_open(network_lan_kind_t kind, int32_t port);
[[nodiscard]] int32_t network_lan_socket_close(network_lan_kind_t kind, int32_t socket);
[[nodiscard]] int32_t
network_lan_connect(network_lan_kind_t kind, int32_t socket, struct network_address_t *address);
[[nodiscard]] int32_t network_lan_new_connections_check(network_lan_kind_t kind);
[[nodiscard]] int32_t network_lan_read(
    network_lan_kind_t kind,
    int32_t socket,
    uint8_t *buffer,
    int32_t length,
    struct network_address_t *address
);
[[nodiscard]] int32_t network_lan_write(
    network_lan_kind_t kind,
    int32_t socket,
    uint8_t *buffer,
    int32_t length,
    struct network_address_t *address
);
[[nodiscard]] int32_t
network_lan_broadcast(network_lan_kind_t kind, int32_t socket, uint8_t *buffer, int32_t length);
[[nodiscard]] char *
network_lan_address_to_string(network_lan_kind_t kind, struct network_address_t *address);
[[nodiscard]] int32_t network_lan_string_to_address(
    network_lan_kind_t kind, char *string, struct network_address_t *address
);
[[nodiscard]] int32_t network_lan_socket_address_get(
    network_lan_kind_t kind, int32_t socket, struct network_address_t *address
);
[[nodiscard]] int32_t network_lan_get_name_from_address(
    network_lan_kind_t kind, struct network_address_t *address, char *name
);
[[nodiscard]] int32_t network_lan_get_address_from_name(
    network_lan_kind_t kind, const char *name, struct network_address_t *address
);
[[nodiscard]] int32_t network_lan_address_compare(
    network_lan_kind_t kind,
    struct network_address_t *address_1,
    struct network_address_t *address_2
);
[[nodiscard]] int32_t
network_lan_socket_port_get(network_lan_kind_t kind, struct network_address_t *address);
[[nodiscard]] int32_t network_lan_socket_port_set(
    network_lan_kind_t kind, struct network_address_t *address, int32_t port
);

typedef enum {
    NETWORK_DRIVER_LOOPBACK,
    NETWORK_DRIVER_DATAGRAM,
    NETWORK_DRIVER_VCR, // -playback replaces driver 0 (loopback) with this
} network_driver_kind_t;

typedef struct network_driver_t {
    const char *name;
    bool initialized;
    network_driver_kind_t kind;
    int32_t control_socket = 0;
} network_driver_t;

extern int32_t network_drivers_count;
extern network_driver_t network_drivers[NETWORK_DRIVERS_MAX];

[[nodiscard]] int32_t network_driver_initialize(network_driver_kind_t kind);
void network_driver_listen(network_driver_kind_t kind, bool state);
void network_driver_search_for_hosts(network_driver_kind_t kind, bool transmit);
[[nodiscard]] network_socket_t *
network_driver_connect(network_driver_kind_t kind, const char *host);
[[nodiscard]] network_socket_t *network_driver_new_connections_check(network_driver_kind_t kind);
[[nodiscard]] int32_t
network_driver_message_get(network_driver_kind_t kind, network_socket_t *connection);
[[nodiscard]] int32_t network_driver_message_send(
    network_driver_kind_t kind, network_socket_t *connection, sized_buffer_t *data
);
[[nodiscard]] int32_t network_driver_unreliable_message_send(
    network_driver_kind_t kind, network_socket_t *connection, sized_buffer_t *data
);
[[nodiscard]] bool
network_driver_can_send_message(network_driver_kind_t kind, network_socket_t *connection);
void network_driver_close(network_driver_kind_t kind, network_socket_t *connection);
void network_driver_shutdown(network_driver_kind_t kind);

extern int32_t default_network_host_port;
extern int32_t network_host_port;

extern int32_t network_driver_level;
extern console_variable_t host_name;
extern char player_name[];
extern int32_t player_color;

extern int32_t messages_sent;
extern int32_t messages_received;
extern int32_t unreliable_messages_sent;
extern int32_t unreliable_messages_received;

[[nodiscard]] network_socket_t *network_socket_new(void);
void network_socket_free(network_socket_t * /*connection*/);
[[nodiscard]] double network_time_set(void);

constexpr int32_t HOST_CACHE_SIZE = 8;

typedef struct {
    char name[16];
    char map[16];
    char name_compact[32];
    int32_t users;
    int32_t users_max;
    int32_t driver;
    int32_t lan_driver;
    struct network_address_t socket_address;
} host_cache_entry_t;

extern int32_t host_cache_count;
extern host_cache_entry_t host_cache[HOST_CACHE_SIZE];

//============================================================================
//
// public network functions
//
//============================================================================

extern double network_time;
extern sized_buffer_t network_message;
extern int32_t network_active_connections;

void network_initialize(void);
void network_shutdown(void);

[[nodiscard]] struct network_socket_t *network_new_connections_check(void);
// returns a new connection number if there is one pending, else -1

[[nodiscard]] struct network_socket_t *network_connect(const char *host);
// called by client to connect to a host.  Returns -1 if not able to

[[nodiscard]] bool network_can_send_message(network_socket_t *connection);
// Returns true or false if the given qsocket can currently accept a
// message to be transmitted.

[[nodiscard]] int32_t network_message_get(struct network_socket_t *connection);
// returns data in network_message sizebuf
// returns 0 if no data is waiting
// returns 1 if a message was received
// returns 2 if an unreliable message was received
// returns -1 if the connection died

[[nodiscard]] int32_t
network_message_send(struct network_socket_t *connection, sized_buffer_t *data);
[[nodiscard]] int32_t
network_unreliable_message_send(struct network_socket_t *connection, sized_buffer_t *data);
// returns 0 if the message connot be delivered reliably, but the connection
//		is still considered valid
// returns 1 if the message was sent properly
// returns -1 if the connection died

[[nodiscard]] int32_t network_send_to_all(sized_buffer_t *data, int32_t block_time);
// This is a reliable *blocking* send to all attached clients.

void network_close(struct network_socket_t *connection);
// if a dead connection is returned by a get or send function, this function
// should be called when it is convenient

// Server calls when a client is kicked off for a game related misbehavior
// like an illegal protocal conversation.  Client calls when disconnecting
// from a server.
// A network_socket_t number will not be reused until this function is called for it

void network_poll(void);

// Which procedure a poll_procedure_t runs when it comes due; network_poll_procedure_run
// switches on it.
typedef enum {
    POLL_SLIST_SEND,
    POLL_SLIST_POLL,
    POLL_TEST,
    POLL_TEST_2,
} poll_kind_t;

// Each poll procedure is a static object, and is on the list at most once.
constexpr uint32_t POLL_PROCEDURES_MAX = POLL_TEST_2 + 1;

typedef struct poll_procedure_t {
    struct poll_procedure_t *next;
    double next_time;
    poll_kind_t kind;
} poll_procedure_t;

void test_poll(void);
void test_2_poll(void);

void poll_procedure_schedule(poll_procedure_t *poll_procedure, double time_offset);

extern bool serial_available;
extern bool ipx_available;
extern bool tcp_ip_available;
extern char my_ipx_address[NETWORK_NAME_LENGTH];
extern char my_tcp_ip_address[NETWORK_NAME_LENGTH];
void serial_port_configuration_get(
    int32_t port_number, int32_t *port, int32_t *interrupt_request, int32_t *baud, bool *use_modem
);
void serial_port_configuration_set(
    int32_t port_number, int32_t port, int32_t interrupt_request, int32_t baud, bool use_modem
);
void modem_configuration_get(
    int32_t port_number, char *dial_type, char *clear, char *initialize, char *hang_up
);
void modem_configuration_set(
    int32_t port_number,
    const char *dial_type,
    const char *clear,
    const char *initialize,
    const char *hang_up
);

extern bool slist_in_progress;
extern bool slist_silent;
extern bool slist_local;

void network_slist_command(void);

extern int32_t vcr_file;
extern bool recording;

#endif
