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
// command_server.cpp -- the parts of command.cpp that differ in qwsv

#include "quakeworld_server_definitions.h"

void command_forward_to_server(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_count_get() <= ARGUMENTS_MAX);
}

/*
============
command_dispatch_program

Runs the handler of a command that only qwsv registers.
============
*/
[[nodiscard]] static bool command_dispatch_program_server(command_identifier_t identifier) {
    assert_true(static_cast<int32_t>(identifier) >= 0);
    assert_true(command_argument_count_get() >= 1);
    switch (identifier) {
        case COMMAND_SERVER_LOG_FILE_COMMAND:
            server_log_file_command();
            break;
        case COMMAND_SERVER_FRAG_LOG_FILE_COMMAND:
            server_frag_log_file_command();
            break;
        case COMMAND_SERVER_SNAPSHOT_COMMAND:
            server_snapshot_command();
            break;
        case COMMAND_SERVER_SNAPSHOT_ALL_COMMAND:
            server_snapshot_all_command();
            break;
        case COMMAND_SERVER_KICK_COMMAND:
            server_kick_command();
            break;
        case COMMAND_SERVER_STATUS_COMMAND:
            server_status_command();
            break;
        case COMMAND_SERVER_MAP_COMMAND:
            server_map_command();
            break;
        case COMMAND_SERVER_SET_MASTER_COMMAND:
            server_set_master_command();
            break;
        case COMMAND_SERVER_CONSOLE_SAY_COMMAND:
            server_console_say_command();
            break;
        case COMMAND_SERVER_HEARTBEAT_COMMAND:
            server_heartbeat_command();
            break;
        case COMMAND_SERVER_QUIT_COMMAND:
            server_quit_command();
        case COMMAND_SERVER_GOD_COMMAND:
            server_god_command();
            break;
        case COMMAND_SERVER_GIVE_COMMAND:
            server_give_command();
            break;
        case COMMAND_SERVER_NOCLIP_COMMAND:
            server_noclip_command();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool command_dispatch_program_info(command_identifier_t identifier) {
    assert_true(static_cast<int32_t>(identifier) >= 0);
    assert_true(command_argument_count_get() >= 1);
    switch (identifier) {
        case COMMAND_SERVER_INFO_COMMAND:
            server_info_command();
            break;
        case COMMAND_SERVER_LOCAL_INFO_COMMAND:
            server_local_info_command();
            break;
        case COMMAND_SERVER_USER_COMMAND:
            server_user_command();
            break;
        case COMMAND_SERVER_GAME_DIRECTORY_COMMAND:
            server_game_directory_command();
            break;
        case COMMAND_SERVER_GAME_DIRECTORY:
            server_game_directory();
            break;
        default:
            return false;
    }
    return true;
}

[[nodiscard]] static bool command_dispatch_program_flood(command_identifier_t identifier) {
    assert_true(static_cast<int32_t>(identifier) >= 0);
    assert_true(command_argument_count_get() >= 1);
    switch (identifier) {
        case COMMAND_SERVER_FLOOD_PROTECTION_COMMAND:
            server_flood_protection_command();
            break;
        case COMMAND_SERVER_FLOOD_PROTECTION_MESSAGE_COMMAND:
            server_flood_protection_message_command();
            break;
        case COMMAND_EDICT_PRINT_COMMAND:
            edict_print_command();
            break;
        case COMMAND_EDICT_PRINT_ALL:
            edict_print_all();
            break;
        case COMMAND_EDICT_COUNT:
            edict_count();
            break;
        case COMMAND_PROGS_PROFILE_COMMAND:
            progs_profile_command();
            break;
        case COMMAND_SERVER_ADD_IP_COMMAND:
            server_add_ip_command();
            break;
        case COMMAND_SERVER_REMOVE_IP_COMMAND:
            server_remove_ip_command();
            break;
        case COMMAND_SERVER_LIST_IP_COMMAND:
            server_list_ip_command();
            break;
        case COMMAND_SERVER_WRITE_IP_COMMAND:
            server_write_ip_command();
            break;
        default:
            return false;
    }
    return true;
}

void command_dispatch_program(command_identifier_t identifier) {
    assert_true(static_cast<int32_t>(identifier) >= 0);
    assert_true(command_argument_count_get() >= 1);
    if (command_dispatch_program_server(identifier)) {
        return;
    }
    if (command_dispatch_program_info(identifier)) {
        return;
    }
    if (command_dispatch_program_flood(identifier)) {
        return;
    }
    system_error("Cmd_Dispatch: bad command id %d", static_cast<int32_t>(identifier));
}

void command_program_initialize(void) {
    assert_true(server.state == SERVER_STATE_DEAD);
    assert_true(server.edicts_count == 0);
}
