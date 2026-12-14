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

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

static bool server_allow_cheats;

int32_t flood_protection_messages = 4, flood_protection_per_second = 4,
        flood_protection_seconds_dead = 10;
char flood_protection_message[255] = {0};

/*
===============================================================================

OPERATOR CONSOLE ONLY COMMANDS

These commands can only be entered from stdin or by a remote operator datagram
===============================================================================
*/

/*
====================
server_set_master_command

Make a master server current
====================
*/
void server_set_master_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);

    memory_set(&master_address, 0, sizeof(master_address));

    char data[2];
    for (int32_t i = 1; i < loop_bound_check(command_argument_count_get(), ARGUMENTS_MAX); i++) {
        if (!strcmp(command_argument_get(i), "none") ||
            !network_string_to_address(command_argument_get(i), &master_address[i - 1])) {
            console_printf("Setting nomaster mode.\n");
            return;
        }
        if (master_address[i - 1].port == 0) {
            master_address[i - 1].port = static_cast<uint16_t>(endian_big_short(27000));
        }

        console_printf("Master server at %s\n", network_address_to_string(master_address[i - 1]));

        console_printf("Sending a ping.\n");

        data[0] = ANY_TO_ANY_PING;
        data[1] = 0;
        network_packet_send(2, data, master_address[i - 1]);
    }

    server_static.heartbeat_last = -99999;
}

/*
==================
server_quit_command
==================
*/
[[noreturn]] void server_quit_command(void) {
    assert_true(server_log_file == nullptr || server_log_file != server_frag_log_file);
    assert_true(server_static.spawn_count >= 0);
    server_final_message("server shutdown\n");
    console_printf("Shutting down.\n");
    server_shutdown();
    system_quit();
}

/*
============
server_log_file_command
============
*/
void server_log_file_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_log_file == nullptr || server_log_file != server_frag_log_file);

    if (server_log_file) {
        console_printf("File logging off.\n");
        file_close(server_log_file);
        server_log_file = NULL;
        return;
    }

    char name[OPERATING_SYSTEM_PATH_MAX];
    string_format(name, "%s/qconsole.log", file_game_directory);
    assert_true(strlen(name) < sizeof(name));
    console_printf("Logging text to %s.\n", name);
    server_log_file = fopen(name, "w");
    if (!server_log_file) {
        console_printf("failed.\n");
    }
}

/*
============
server_frag_log_file_command
============
*/
void server_frag_log_file_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_frag_log_file == nullptr || server_frag_log_file != server_log_file);

    if (server_frag_log_file) {
        console_printf("Frag file logging off.\n");
        file_close(server_frag_log_file);
        server_frag_log_file = NULL;
        return;
    }

    char name[OPERATING_SYSTEM_PATH_MAX];
    int32_t i;
    // find an unused name
    for (i = 0; i < 1000; i++) {
        string_format(name, "%s/frag_%i.log", file_game_directory, i);
        server_frag_log_file = fopen(name, "r");
        if (!server_frag_log_file) { // can't read it, so create this one
            server_frag_log_file = fopen(name, "w");
            if (!server_frag_log_file) {
                i = 1000; // give error
            }
            break;
        }
        file_close(server_frag_log_file);
    }
    if (i == 1000) {
        console_printf("Can't open any logfiles.\n");
        server_frag_log_file = NULL;
        return;
    }

    console_printf("Logging frags to %s.\n", name);
}

/*
==================
server_player_set

Sets host_client and server_player to the player with idnum command_argument_get(1)
==================
*/
[[nodiscard]] static bool server_player_set(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(1) != nullptr);

    int32_t identifier_number = server_string_to_integer(command_argument_get(1));

    int32_t i;
    server_client_t *client;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (!client->state) {
            continue;
        }
        if (client->user_identifier == identifier_number) {
            host_client = client;
            server_player = host_client->edict;
            assert_true(server_player != nullptr);
            return true;
        }
    }
    console_printf("Userid %i is not on the server\n", identifier_number);
    return false;
}

/*
==================
server_god_command

Sets client to godmode
==================
*/
void server_god_command(void) {
    assert_true(command_argument_count_get() >= 1);
    if (!server_allow_cheats) {
        console_printf("You must run the server with -cheats to enable this command.\n");
        return;
    }

    if (!server_player_set()) {
        return;
    }

    assert_true(server_player != nullptr && host_client != nullptr);
    assert_true(server_player == host_client->edict);
    server_player->v.flags =
        static_cast<float>(static_cast<int32_t>(server_player->v.flags) ^ ENTITY_FLAG_GOD_MODE);
    if (!(static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_GOD_MODE)) {
        server_client_printf(host_client, PRINT_HIGH, "godmode OFF\n");
    } else {
        server_client_printf(host_client, PRINT_HIGH, "godmode ON\n");
    }
}

void server_noclip_command(void) {
    assert_true(command_argument_count_get() >= 1);
    if (!server_allow_cheats) {
        console_printf("You must run the server with -cheats to enable this command.\n");
        return;
    }

    if (!server_player_set()) {
        return;
    }

    assert_true(server_player != nullptr && host_client != nullptr);
    assert_true(server_player == host_client->edict);
    if (!float_is_exactly(server_player->v.movetype, MOVE_TYPE_NOCLIP)) {
        server_player->v.movetype = MOVE_TYPE_NOCLIP;
        server_client_printf(host_client, PRINT_HIGH, "noclip ON\n");
    } else {
        server_player->v.movetype = MOVE_TYPE_WALK;
        server_client_printf(host_client, PRINT_HIGH, "noclip OFF\n");
    }
}

/*
==================
server_give_command
==================
*/
void server_give_command(void) {
    assert_true(command_argument_count_get() >= 1);

    if (!server_allow_cheats) {
        console_printf("You must run the server with -cheats to enable this command.\n");
        return;
    }

    if (!server_player_set()) {
        return;
    }

    assert_true(server_player != nullptr && host_client != nullptr);
    char *item_name = command_argument_get(2);
    assert_true(item_name != nullptr);
    int32_t value = server_string_to_integer(command_argument_get(3));

    switch (item_name[0]) {
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
            server_player->v.items = static_cast<float>(
                static_cast<int32_t>(server_player->v.items) | ITEM_SHOTGUN << (item_name[0] - '2')
            );
            break;

        case 's':
            server_player->v.ammo_shells = static_cast<float>(value);
            break;
        case 'n':
            server_player->v.ammo_nails = static_cast<float>(value);
            break;
        case 'r':
            server_player->v.ammo_rockets = static_cast<float>(value);
            break;
        case 'h':
            server_player->v.health = static_cast<float>(value);
            break;
        case 'c':
            server_player->v.ammo_cells = static_cast<float>(value);
            break;
        default:
            break;
    }
}

/*
======================
server_map_command

handle a 
map <mapname>
command from the console or progs.
======================
*/
void server_map_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.spawn_count >= 0);

    if (command_argument_count_get() != 2) {
        console_printf("map <levelname> : continue game on a new level\n");
        return;
    }
    char level[QUAKE_PATH_MAX];
    assert_true(strlen(command_argument_get(1)) < sizeof(level));
    string_copy(level, command_argument_get(1));

    char expanded[QUAKE_PATH_MAX];
    // check to make sure the level exists
    string_format(expanded, "maps/%s.bsp", level);
    FILE *file = file_open_stdio(expanded).file;
    if (!file) {
        console_printf("Can't find %s\n", expanded);
        return;
    }
    file_close(file);

    server_broadcast_command("changing\n");
    server_messages_to_all_send();

    server_spawn_map(level);

    server_broadcast_command("reconnect\n");
}

/*
==================
server_kick_command

Kick a user off of the server
==================
*/
void server_kick_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_get(1) != nullptr);

    int32_t user_identifier = server_string_to_integer(command_argument_get(1));

    server_client_t *client;
    int32_t i;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (!client->state) {
            continue;
        }
        if (client->user_identifier == user_identifier) {
            server_broadcast_printf(PRINT_HIGH, "%s was kicked\n", client->name);
            // print directly, because the dropped client won't get the
            // server_broadcast_printf message
            server_client_printf(client, PRINT_HIGH, "You were kicked from the game\n");
            server_client_drop(client);
            return;
        }
    }

    console_printf("Couldn't find user number %i\n", user_identifier);
}

static void server_status_client_print_remote(server_client_t *client) {
    assert_true(client != nullptr && client->edict != nullptr);
    assert_true(client->state != 0);
    console_printf("%-16.16s  ", client->name);

    console_printf(
        "%6i %5i", client->user_identifier, static_cast<int32_t>(client->edict->v.frags)
    );
    if (client->spectator) {
        console_printf(" (s)\n");
    } else {
        console_printf("\n");
    }

    char *string = network_base_address_to_string(client->network_channel.remote_address);
    console_printf("  %-16.16s", string);
    if (client->state == CLIENT_SLOT_CONNECTED) {
        console_printf("CONNECTING\n");
        return;
    }
    if (client->state == CLIENT_SLOT_ZOMBIE) {
        console_printf("ZOMBIE\n");
        return;
    }
    console_printf(
        "%4i %4i %5.2f\n",
        static_cast<int32_t>(1000 * client->network_channel.frame_rate),
        server_ping_calculate(client),
        100.0 * client->network_channel.drop_count / client->network_channel.incoming_sequence
    );
}

static void server_status_client_print_local(server_client_t *client) {
    assert_true(client != nullptr && client->edict != nullptr);
    assert_true(client->state != 0);
    console_printf(
        "%5i %6i ", static_cast<int32_t>(client->edict->v.frags), client->user_identifier
    );

    char *string = network_base_address_to_string(client->network_channel.remote_address);
    assert_true(string != nullptr);
    console_printf("%s", string);
    int32_t length = static_cast<int32_t>(16 - strlen(string));
    for (int32_t j = 0; j < loop_bound_check(length, INFO_STRING_MAX); j++) {
        console_printf(" ");
    }

    console_printf("%s", client->name);
    length = static_cast<int32_t>(16 - strlen(client->name));
    for (int32_t j = 0; j < loop_bound_check(length, INFO_STRING_MAX); j++) {
        console_printf(" ");
    }
    if (client->state == CLIENT_SLOT_CONNECTED) {
        console_printf("CONNECTING\n");
        return;
    }
    if (client->state == CLIENT_SLOT_ZOMBIE) {
        console_printf("ZOMBIE\n");
        return;
    }
    console_printf(
        "%4i %4i %3.1f %4i",
        static_cast<int32_t>(1000 * client->network_channel.frame_rate),
        server_ping_calculate(client),
        100.0 * client->network_channel.drop_count / client->network_channel.incoming_sequence,
        client->network_channel.query_port
    );
    if (client->spectator) {
        console_printf(" (s)\n");
    } else {
        console_printf("\n");
    }
}

void server_status_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(
        server_static.stats.latched_active >= 0.0 && server_static.stats.latched_idle >= 0.0
    );
    float cpu_percent =
        (static_cast<float>(server_static.stats.latched_active + server_static.stats.latched_idle));
    if (static_cast<bool>(cpu_percent)) {
        cpu_percent = static_cast<float>(
            100 * server_static.stats.latched_active / static_cast<double>(cpu_percent)
        );
    }
    float average = static_cast<float>(1000 * server_static.stats.latched_active / STAT_FRAMES);
    float pack = static_cast<float>(server_static.stats.latched_packets) / STAT_FRAMES;

    console_printf("net address      : %s\n", network_address_to_string(network_local_address));
    console_printf("cpu utilization  : %3i%%\n", static_cast<int32_t>(cpu_percent));
    console_printf("avg response time: %i ms\n", static_cast<int32_t>(average));
    console_printf(
        "packets/frame    : %5.2f (%d)\n", static_cast<double>(pack), progs_string_count
    );

    // min fps lat drp
    if (server_redirected != REDIRECT_NONE) {
        // most remote clients are 40 columns
        //           0123456789012345678901234567890123456789
        console_printf("name               userid frags\n");
        console_printf("  address          rate ping drop\n");
        console_printf("  ---------------- ---- ---- -----\n");
        for (int32_t i = 0; i < CLIENTS_MAX; i++) {
            if (!server_static.clients[i].state) {
                continue;
            }
            server_status_client_print_remote(&server_static.clients[i]);
        }
    } else {
        console_printf("frags userid address         name            rate ping drop  qport\n");
        console_printf("----- ------ --------------- --------------- ---- ---- ----- -----\n");
        for (int32_t i = 0; i < CLIENTS_MAX; i++) {
            if (!server_static.clients[i].state) {
                continue;
            }
            server_status_client_print_local(&server_static.clients[i]);
        }
    }
    console_printf("\n");
}

/*
==================
server_console_say_command
==================
*/
void server_console_say_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);

    if (command_argument_count_get() < 2) {
        return;
    }

    char text[1024];
    string_copy(text, "console: ");
    char *cursor = command_arguments_get();

    if (*cursor == '"') {
        cursor++;
        cursor[string_length(cursor) - 1] = 0;
    }

    assert_true(cursor != nullptr);
    string_append(text, cursor);

    server_client_t *client;
    int32_t j;
    for (j = 0, client = server_static.clients; j < CLIENTS_MAX; j++, client++) {
        if (client->state != CLIENT_SLOT_SPAWNED) {
            continue;
        }
        server_client_printf(client, PRINT_CHAT, "%s\n", text);
    }
}

/*
==================
server_heartbeat_command
==================
*/
void server_heartbeat_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.spawn_count >= 0);
    server_static.heartbeat_last = -9999;
}

void server_info_change_send(const char *key, const char *value) {
    assert_true(key != nullptr && value != nullptr);
    assert_true(key[0] != 0);
    if (!server.state) {
        return;
    }

    message_byte_write(&server.reliable_datagram, SERVER_TO_CLIENT_SERVER_INFO);
    message_string_write(&server.reliable_datagram, key);
    message_string_write(&server.reliable_datagram, value);
}

/*
===========
server_info_command

  Examine or change the serverinfo string
===========
*/

void server_info_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(strlen(server_static.info) <= SERVER_INFO_STRING_MAX);

    if (command_argument_count_get() == 1) {
        console_printf("Server info settings:\n");
        info_print(server_static.info);
        return;
    }

    if (command_argument_count_get() != 3) {
        console_printf("usage: serverinfo [ <key> <value> ]\n");
        return;
    }

    if (command_argument_get(1)[0] == '*') {
        console_printf("Star variables cannot be changed.\n");
        return;
    }
    info_value_set(
        server_static.info, command_argument_get(1), command_argument_get(2), SERVER_INFO_STRING_MAX
    );

    console_variable_t *variable;
    // if this is a console_variable, change it too
    variable = console_variable_find(command_argument_get(1));
    if (variable) {
        zone_free(variable->string); // free the old value string
        variable->string = string_duplicate(command_argument_get(2));
        console_variable_float_set(variable, string_to_float(variable->string));
    }

    server_info_change_send(command_argument_get(1), command_argument_get(2));
}

/*
===========
server_info_command

  Examine or change the serverinfo string
===========
*/

void server_local_info_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(strlen(local_info) <= LOCAL_INFO_STRING_MAX);
    if (command_argument_count_get() == 1) {
        console_printf("Local info settings:\n");
        info_print(local_info);
        return;
    }

    if (command_argument_count_get() != 3) {
        console_printf("usage: localinfo [ <key> <value> ]\n");
        return;
    }

    if (command_argument_get(1)[0] == '*') {
        console_printf("Star variables cannot be changed.\n");
        return;
    }
    info_value_set(
        local_info, command_argument_get(1), command_argument_get(2), LOCAL_INFO_STRING_MAX
    );
}

/*
===========
server_user_command

Examine a users info strings
===========
*/
void server_user_command(void) {
    assert_true(command_argument_count_get() >= 1);
    if (command_argument_count_get() != 2) {
        console_printf("Usage: info <userid>\n");
        return;
    }

    if (!server_player_set()) {
        return;
    }

    assert_true(host_client != nullptr);
    assert_true(strlen(host_client->user_info) <= INFO_STRING_MAX);
    info_print(host_client->user_info);
}

/*
================
server_game_directory

Sets the fake *gamedir to a different directory.
================
*/
void server_game_directory(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(strlen(server_static.info) <= SERVER_INFO_STRING_MAX);

    if (command_argument_count_get() == 1) {
        console_printf("Current *gamedir: %s\n", info_value_get(server_static.info, "*gamedir"));
        return;
    }

    if (command_argument_count_get() != 2) {
        console_printf("Usage: sv_gamedir <newgamedir>\n");
        return;
    }

    char *directory = command_argument_get(1);
    assert_true(directory != nullptr);

    if (strstr(directory, "..") || strstr(directory, "/") || strstr(directory, "\\") ||
        strstr(directory, ":")) {
        console_printf("*Gamedir should be a single filename, not a path\n");
        return;
    }

    info_value_set_star(server_static.info, "*gamedir", directory, SERVER_INFO_STRING_MAX);
}

/*
================
server_flood_protection_command

Sets the gamedir and path to a different directory.
================
*/

void server_flood_protection_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(flood_protection_messages >= 0 && flood_protection_messages <= 10);

    if (command_argument_count_get() == 1) {
        if (flood_protection_messages) {
            console_printf(
                "Current floodprot settings: \nAfter %d msgs per %d seconds, silence for %d "
                "seconds\n",
                flood_protection_messages,
                flood_protection_per_second,
                flood_protection_seconds_dead
            );
            return;
        }
        console_printf("No floodprots enabled.\n");
    }

    if (command_argument_count_get() != 4) {
        console_printf(
            "Usage: floodprot <# of messages> <per # of seconds> <seconds to silence>\n"
        );
        console_printf("Use floodprotmsg to set a custom message to say to the flooder.\n");
        return;
    }

    int32_t argument_1 = server_string_to_integer(command_argument_get(1));
    int32_t argument_2 = server_string_to_integer(command_argument_get(2));
    int32_t argument_3 = server_string_to_integer(command_argument_get(3));

    if (argument_1 <= 0 || argument_2 <= 0 || argument_3 <= 0) {
        console_printf("All values must be positive numbers\n");
        return;
    }

    if (argument_1 > 10) {
        console_printf("Can only track up to 10 messages.\n");
        return;
    }

    assert_true(argument_1 > 0 && argument_1 <= 10);
    flood_protection_messages = argument_1;
    flood_protection_per_second = argument_2;
    flood_protection_seconds_dead = argument_3;
}

void server_flood_protection_message_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(strlen(flood_protection_message) < sizeof(flood_protection_message));
    if (command_argument_count_get() == 1) {
        console_printf("Current msg: %s\n", flood_protection_message);
        return;
    }
    if (command_argument_count_get() != 2) {
        console_printf("Usage: floodprotmsg \"<message>\"\n");
        return;
    }
    string_format(flood_protection_message, "%s", command_argument_get(1));
}

/*
================
server_game_directory_command

Sets the gamedir and path to a different directory.
================
*/

void server_game_directory_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(strlen(file_game_directory) < OPERATING_SYSTEM_PATH_MAX);

    if (command_argument_count_get() == 1) {
        console_printf("Current gamedir: %s\n", file_game_directory);
        return;
    }

    if (command_argument_count_get() != 2) {
        console_printf("Usage: gamedir <newdir>\n");
        return;
    }

    char *directory = command_argument_get(1);
    assert_true(directory != nullptr);

    if (strstr(directory, "..") || strstr(directory, "/") || strstr(directory, "\\") ||
        strstr(directory, ":")) {
        console_printf("Gamedir should be a single filename, not a path\n");
        return;
    }

    game_directory_set(directory);
    info_value_set_star(server_static.info, "*gamedir", directory, SERVER_INFO_STRING_MAX);
}

/*
================
server_snapshot
================
*/
static void server_snapshot(int32_t user_identifier) {
    assert_true(strlen(game_directory_file) < OPERATING_SYSTEM_PATH_MAX);
    assert_true(server_static.spawn_count >= 0);

    server_client_t *client;
    int32_t i;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (!client->state) {
            continue;
        }
        if (client->user_identifier == user_identifier) {
            break;
        }
    }
    if (i >= CLIENTS_MAX) {
        console_printf("userid not found\n");
        return;
    }

    char pcx_name[80];
    string_format(pcx_name, "%d-00.pcx", user_identifier);

    char check_name[OPERATING_SYSTEM_PATH_MAX];
    string_format(check_name, "%s/snap", game_directory_file);
    system_directory_make(game_directory_file);
    system_directory_make(check_name);

    for (i = 0; i <= 99; i++) {
        pcx_name[strlen(pcx_name) - 6] = static_cast<char>(i / 10 + '0');
        pcx_name[strlen(pcx_name) - 5] = static_cast<char>(i % 10 + '0');
        string_format(check_name, "%s/snap/%s", game_directory_file, pcx_name);
        if (system_file_time(check_name) == -1) {
            break; // file doesn't exist
        }
    }
    if (i == 100) {
        console_printf("Snap: Couldn't create a file, clean some out.\n");
        return;
    }
    assert_true(i >= 0 && i < CLIENTS_MAX);
    string_copy(client->upload_file_name, check_name);

    memory_copy(&client->snap_from, &network_from, sizeof(network_from));
    client->remote_snap = server_redirected != REDIRECT_NONE;

    client_reliable_write_begin(client, SERVER_TO_CLIENT_STUFF_TEXT, 24);
    client_reliable_write_string(client, "cmd snap");
    console_printf("Requesting snap from user %d...\n", user_identifier);
}

/*
================
server_snapshot_command
================
*/
void server_snapshot_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_count_get() == 2);

    if (command_argument_count_get() != 2) {
        console_printf("Usage:  snap <userid>\n");
        return;
    }

    int32_t user_identifier = server_string_to_integer(command_argument_get(1));

    server_snapshot(user_identifier);
}

/*
================
server_snapshot
================
*/
void server_snapshot_all_command(void) {
    assert_true(server_static.spawn_count >= 0);
    assert_true(command_argument_count_get() >= 1);

    server_client_t *client;
    int32_t i;
    for (i = 0, client = server_static.clients; i < CLIENTS_MAX; i++, client++) {
        if (client->state < CLIENT_SLOT_CONNECTED || client->spectator) {
            continue;
        }
        server_snapshot(client->user_identifier);
    }
}

/*
==================
server_operator_commands_initialize
==================
*/
void server_operator_commands_initialize(void) {
    assert_true(strlen(server_static.info) <= SERVER_INFO_STRING_MAX);
    assert_true(client_warn_command.name != nullptr);
    if (argument_find("-cheats")) {
        server_allow_cheats = true;
        info_value_set_star(server_static.info, "*cheats", "ON", SERVER_INFO_STRING_MAX);
    }

    command_add("logfile", COMMAND_SERVER_LOG_FILE_COMMAND);
    command_add("fraglogfile", COMMAND_SERVER_FRAG_LOG_FILE_COMMAND);

    command_add("snap", COMMAND_SERVER_SNAPSHOT_COMMAND);
    command_add("snapall", COMMAND_SERVER_SNAPSHOT_ALL_COMMAND);
    command_add("kick", COMMAND_SERVER_KICK_COMMAND);
    command_add("status", COMMAND_SERVER_STATUS_COMMAND);

    command_add("map", COMMAND_SERVER_MAP_COMMAND);
    command_add("setmaster", COMMAND_SERVER_SET_MASTER_COMMAND);

    command_add("say", COMMAND_SERVER_CONSOLE_SAY_COMMAND);
    command_add("heartbeat", COMMAND_SERVER_HEARTBEAT_COMMAND);
    command_add("quit", COMMAND_SERVER_QUIT_COMMAND);
    command_add("god", COMMAND_SERVER_GOD_COMMAND);
    command_add("give", COMMAND_SERVER_GIVE_COMMAND);
    command_add("noclip", COMMAND_SERVER_NOCLIP_COMMAND);
    command_add("serverinfo", COMMAND_SERVER_INFO_COMMAND);
    command_add("localinfo", COMMAND_SERVER_LOCAL_INFO_COMMAND);
    command_add("user", COMMAND_SERVER_USER_COMMAND);
    command_add("gamedir", COMMAND_SERVER_GAME_DIRECTORY_COMMAND);
    command_add("sv_gamedir", COMMAND_SERVER_GAME_DIRECTORY);
    command_add("floodprot", COMMAND_SERVER_FLOOD_PROTECTION_COMMAND);
    command_add("floodprotmsg", COMMAND_SERVER_FLOOD_PROTECTION_MESSAGE_COMMAND);

    console_variable_float_set(&client_warn_command, 1);
}
