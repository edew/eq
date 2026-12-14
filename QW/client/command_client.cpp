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
// command_client.cpp -- the parts of command.cpp that differ in glqwcl

#include "quake_definitions.h"

/*
===================
command_forward_to_server

adds the current command line as a CLIENT_TO_SERVER_STRING_COMMAND to the client message.
things like godmode, noclip, etc, are commands directed to the server,
so when they are typed in at the console, they will need to be forwarded.
===================
*/
void command_forward_to_server(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(
        client_static.network_channel.message.size_current >= 0 &&
        client_static.network_channel.message.size_current <=
            client_static.network_channel.message.size_max
    );
    assert_true(command_argument_count_get() >= 0);
    if (client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED) {
        console_printf("Can't \"%s\", not connected\n", command_argument_get(0));
        return;
    }

    if (client_static.demo_playback) {
        return; // not really connected
    }

    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    sized_buffer_print(&client_static.network_channel.message, command_argument_get(0));
    if (command_argument_count_get() > 1) {
        sized_buffer_print(&client_static.network_channel.message, " ");
        sized_buffer_print(&client_static.network_channel.message, command_arguments_get());
    }
}

// don't forward the first argument
void command_forward_to_server_command(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(
        client_static.network_channel.message.size_current >= 0 &&
        client_static.network_channel.message.size_current <=
            client_static.network_channel.message.size_max
    );
    if (client_static.state == CLIENT_CONNECTION_STATE_DISCONNECTED) {
        console_printf("Can't \"%s\", not connected\n", command_argument_get(0));
        return;
    }

    if (string_compare_case_insensitive(command_argument_get(1), "snap") == 0) {
        command_buffer_text_insert("snap\n");
        return;
    }

    if (client_static.demo_playback) {
        return; // not really connected
    }

    if (command_argument_count_get() > 1) {
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        sized_buffer_print(&client_static.network_channel.message, command_arguments_get());
    }
}

/*
============
command_dispatch_program

Runs the handler of a command that only glqwcl registers.
============
*/
[[nodiscard]] static bool command_dispatch_input_direction(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_DRAW_TEXTURE_MODE_COMMAND:
            draw_texture_mode_command();
            return true;
        case COMMAND_INPUT_UP_DOWN:
            input_up_down();
            return true;
        case COMMAND_INPUT_UP_UP:
            input_up_up();
            return true;
        case COMMAND_INPUT_DOWN_DOWN:
            input_down_down();
            return true;
        case COMMAND_INPUT_DOWN_UP:
            input_down_up();
            return true;
        case COMMAND_INPUT_LEFT_DOWN:
            input_left_down();
            return true;
        case COMMAND_INPUT_LEFT_UP:
            input_left_up();
            return true;
        case COMMAND_INPUT_RIGHT_DOWN:
            input_right_down();
            return true;
        case COMMAND_INPUT_RIGHT_UP:
            input_right_up();
            return true;
        case COMMAND_INPUT_FORWARD_DOWN:
            input_forward_down();
            return true;
        case COMMAND_INPUT_FORWARD_UP:
            input_forward_up();
            return true;
        case COMMAND_INPUT_BACK_DOWN:
            input_back_down();
            return true;
        case COMMAND_INPUT_BACK_UP:
            input_back_up();
            return true;
        case COMMAND_INPUT_LOOK_UP_DOWN:
            input_look_up_down();
            return true;
        case COMMAND_INPUT_LOOK_UP_UP:
            input_look_up_up();
            return true;
        case COMMAND_INPUT_LOOK_DOWN_DOWN:
            input_look_down_down();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool
command_dispatch_input_look_and_modifier(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_INPUT_LOOK_DOWN_UP:
            input_look_down_up();
            return true;
        case COMMAND_INPUT_STRAFE_DOWN:
            input_strafe_down();
            return true;
        case COMMAND_INPUT_STRAFE_UP:
            input_strafe_up();
            return true;
        case COMMAND_INPUT_MOVE_LEFT_DOWN:
            input_move_left_down();
            return true;
        case COMMAND_INPUT_MOVE_LEFT_UP:
            input_move_left_up();
            return true;
        case COMMAND_INPUT_MOVE_RIGHT_DOWN:
            input_move_right_down();
            return true;
        case COMMAND_INPUT_MOVE_RIGHT_UP:
            input_move_right_up();
            return true;
        case COMMAND_INPUT_SPEED_DOWN:
            input_speed_down();
            return true;
        case COMMAND_INPUT_SPEED_UP:
            input_speed_up();
            return true;
        case COMMAND_INPUT_ATTACK_DOWN:
            input_attack_down();
            return true;
        case COMMAND_INPUT_ATTACK_UP:
            input_attack_up();
            return true;
        case COMMAND_INPUT_USE_DOWN:
            input_use_down();
            return true;
        case COMMAND_INPUT_USE_UP:
            input_use_up();
            return true;
        case COMMAND_INPUT_JUMP_DOWN:
            input_jump_down();
            return true;
        case COMMAND_INPUT_JUMP_UP:
            input_jump_up();
            return true;
        case COMMAND_INPUT_IMPULSE_COMMAND:
            input_impulse_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_input_mode(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_INPUT_KEYBOARD_LOOK_DOWN:
            input_keyboard_look_down();
            return true;
        case COMMAND_INPUT_KEYBOARD_LOOK_UP:
            input_keyboard_look_up();
            return true;
        case COMMAND_INPUT_MOUSE_LOOK_DOWN:
            input_mouse_look_down();
            return true;
        case COMMAND_INPUT_MOUSE_LOOK_UP:
            input_mouse_look_up();
            return true;
        case COMMAND_CD_COMMAND:
            cd_command();
            return true;
        case COMMAND_KEY_BIND_COMMAND:
            key_bind_command();
            return true;
        case COMMAND_KEY_UNBIND_COMMAND:
            key_unbind_command();
            return true;
        case COMMAND_KEY_UNBIND_ALL_COMMAND:
            key_unbind_all_command();
            return true;
        case COMMAND_FORWARD_TO_SERVER_COMMAND:
            command_forward_to_server_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_key_and_menu(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_MENU_TOGGLE_COMMAND:
            menu_toggle_command();
            return true;
        case COMMAND_MENU_MAIN_COMMAND:
            menu_main_command();
            return true;
        case COMMAND_MENU_OPTIONS_COMMAND:
            menu_options_command();
            return true;
        case COMMAND_MENU_KEYS_COMMAND:
            menu_keys_command();
            return true;
        case COMMAND_MENU_VIDEO_COMMAND:
            menu_video_command();
            return true;
        case COMMAND_MENU_HELP_COMMAND:
            menu_help_command();
            return true;
        case COMMAND_MENU_QUIT_COMMAND:
            menu_quit_command();
            return true;
        case COMMAND_RENDER_TIME_REFRESH_COMMAND:
            render_time_refresh_command();
            return true;
        case COMMAND_RENDER_ENVIRONMENT_MAP_COMMAND:
            render_environment_map_command();
            return true;
        case COMMAND_RENDER_POINT_FILE_READ_COMMAND:
            render_point_file_read_command();
            return true;
        case COMMAND_CLIENT_VERSION_COMMAND:
            client_version_command();
            return true;
        case COMMAND_CLIENT_CHANGING_COMMAND:
            client_changing_command();
            return true;
        case COMMAND_CLIENT_DISCONNECT_COMMAND:
            client_disconnect_command();
            return true;
        case COMMAND_CLIENT_RECORD_COMMAND:
            client_record_command();
            return true;
        case COMMAND_CLIENT_RECORD_AGAIN_COMMAND:
            client_record_again_command();
            return true;
        case COMMAND_CLIENT_STOP_COMMAND:
            client_stop_command();
            return true;
        case COMMAND_CLIENT_DEMO_PLAY_COMMAND:
            client_demo_play_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool
command_dispatch_render_and_client_connection(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_CLIENT_TIMEDEMO_COMMAND:
            client_timedemo_command();
            return true;
        case COMMAND_SKIN_SKINS_COMMAND:
            skin_skins_command();
            return true;
        case COMMAND_SKIN_ALL_SKINS_COMMAND:
            skin_all_skins_command();
            return true;
        case COMMAND_CLIENT_QUIT_COMMAND:
            client_quit_command();
            return true;
        case COMMAND_CLIENT_CONNECT_COMMAND:
            client_connect_command();
            return true;
        case COMMAND_CLIENT_RECONNECT_COMMAND:
            client_reconnect_command();
            return true;
        case COMMAND_CLIENT_REMOTE_CONSOLE_COMMAND:
            client_remote_console_command();
            return true;
        case COMMAND_CLIENT_PACKET_COMMAND:
            client_packet_command();
            return true;
        case COMMAND_CLIENT_USER_COMMAND:
            client_user_command();
            return true;
        case COMMAND_CLIENT_USERS_COMMAND:
            client_users_command();
            return true;
        case COMMAND_CLIENT_INFO_SET_COMMAND:
            client_info_set_command();
            return true;
        case COMMAND_CLIENT_FULL_INFO_COMMAND:
            client_full_info_command();
            return true;
        case COMMAND_CLIENT_FULL_SERVER_INFO_COMMAND:
            client_full_server_info_command();
            return true;
        case COMMAND_CLIENT_COLOR_COMMAND:
            client_color_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_client_demo_and_skin(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_CLIENT_DOWNLOAD_COMMAND:
            client_download_command();
            return true;
        case COMMAND_CLIENT_UPLOAD_NEXT:
            client_upload_next();
            return true;
        case COMMAND_CLIENT_UPLOAD_STOP:
            client_upload_stop();
            return true;
        case COMMAND_SOUND_PLAY:
            sound_play();
            return true;
        case COMMAND_SOUND_PLAY_VOLUME:
            sound_play_volume();
            return true;
        case COMMAND_SOUND_ALL_STOP_COMMAND:
            sound_all_stop_command();
            return true;
        case COMMAND_SOUND_LIST_COMMAND:
            sound_list_command();
            return true;
        case COMMAND_SOUND_INFO_COMMAND:
            sound_info_command();
            return true;
        case COMMAND_CONSOLE_TOGGLE_COMMAND:
            console_toggle_command();
            return true;
        case COMMAND_CONSOLE_CHAT_TOGGLE_COMMAND:
            console_chat_toggle_command();
            return true;
        case COMMAND_CONSOLE_MESSAGE_MODE_COMMAND:
            console_message_mode_command();
            return true;
        case COMMAND_CONSOLE_MESSAGE_MODE_2_COMMAND:
            console_message_mode_2_command();
            return true;
        case COMMAND_CONSOLE_CLEAR_COMMAND:
            console_clear_command();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_client_server_query(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        case COMMAND_SCREEN_SCREENSHOT_COMMAND:
            screen_screenshot_command();
            return true;
        case COMMAND_SCREEN_REMOTE_SCREENSHOT_COMMAND:
            screen_remote_screenshot_command();
            return true;
        case COMMAND_SCREEN_SIZE_UP_COMMAND:
            screen_size_up_command();
            return true;
        case COMMAND_SCREEN_SIZE_DOWN_COMMAND:
            screen_size_down_command();
            return true;
        case COMMAND_STATUS_BAR_SCORES_SHOW:
            status_bar_scores_show();
            return true;
        case COMMAND_STATUS_BAR_SCORES_HIDE:
            status_bar_scores_hide();
            return true;
        case COMMAND_STATUS_BAR_TEAM_SCORES_SHOW:
            status_bar_team_scores_show();
            return true;
        case COMMAND_STATUS_BAR_TEAM_SCORES_HIDE:
            status_bar_team_scores_hide();
            return true;
        case COMMAND_VIEW_COLOR_SHIFT_COMMAND:
            view_color_shift_command();
            return true;
        case COMMAND_VIEW_BONUS_FLASH_COMMAND:
            view_bonus_flash_command();
            return true;
        case COMMAND_VIEW_PITCH_DRIFT_START:
            view_pitch_drift_start();
            return true;
        default:
            return false;
    }
}

[[nodiscard]] static bool command_dispatch_sound_and_console(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        default:
            return false;
    }
}

[[nodiscard]] static bool
command_dispatch_screen_status_bar_and_view(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    switch (identifier) {
        default:
            return false;
    }
}

void command_dispatch_program(command_identifier_t identifier) {
    assert_true(command_argument_count_get() >= 0 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    bool handled = false;
    if (!handled) {
        handled = command_dispatch_input_direction(identifier);
    }
    if (!handled) {
        handled = command_dispatch_input_look_and_modifier(identifier);
    }
    if (!handled) {
        handled = command_dispatch_input_mode(identifier);
    }
    if (!handled) {
        handled = command_dispatch_key_and_menu(identifier);
    }
    if (!handled) {
        handled = command_dispatch_render_and_client_connection(identifier);
    }
    if (!handled) {
        handled = command_dispatch_client_demo_and_skin(identifier);
    }
    if (!handled) {
        handled = command_dispatch_client_server_query(identifier);
    }
    if (!handled) {
        handled = command_dispatch_sound_and_console(identifier);
    }
    if (!handled) {
        handled = command_dispatch_screen_status_bar_and_view(identifier);
    }
    if (!handled) {
        system_error("Cmd_Dispatch: bad command id %d", static_cast<int32_t>(identifier));
    }
}

void command_program_initialize(void) {
    assert_true(command_exists("stuffcmds"));
    assert_true(!host_initialized);
    command_add("cmd", COMMAND_FORWARD_TO_SERVER_COMMAND);
}
