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

// Console command identifiers. command_add takes one; command_dispatch (command.cpp)
// switches on it, so commands are never called through a function pointer.

#ifndef COMMAND_IDENTIFIERS_H
#define COMMAND_IDENTIFIERS_H

typedef enum {
    COMMAND_FORWARD, // no local handler: send the line to the server
    COMMAND_DRAW_TEXTURE_MODE_COMMAND,
    COMMAND_INPUT_UP_DOWN,
    COMMAND_INPUT_UP_UP,
    COMMAND_INPUT_DOWN_DOWN,
    COMMAND_INPUT_DOWN_UP,
    COMMAND_INPUT_LEFT_DOWN,
    COMMAND_INPUT_LEFT_UP,
    COMMAND_INPUT_RIGHT_DOWN,
    COMMAND_INPUT_RIGHT_UP,
    COMMAND_INPUT_FORWARD_DOWN,
    COMMAND_INPUT_FORWARD_UP,
    COMMAND_INPUT_BACK_DOWN,
    COMMAND_INPUT_BACK_UP,
    COMMAND_INPUT_LOOK_UP_DOWN,
    COMMAND_INPUT_LOOK_UP_UP,
    COMMAND_INPUT_LOOK_DOWN_DOWN,
    COMMAND_INPUT_LOOK_DOWN_UP,
    COMMAND_INPUT_STRAFE_DOWN,
    COMMAND_INPUT_STRAFE_UP,
    COMMAND_INPUT_MOVE_LEFT_DOWN,
    COMMAND_INPUT_MOVE_LEFT_UP,
    COMMAND_INPUT_MOVE_RIGHT_DOWN,
    COMMAND_INPUT_MOVE_RIGHT_UP,
    COMMAND_INPUT_SPEED_DOWN,
    COMMAND_INPUT_SPEED_UP,
    COMMAND_INPUT_ATTACK_DOWN,
    COMMAND_INPUT_ATTACK_UP,
    COMMAND_INPUT_USE_DOWN,
    COMMAND_INPUT_USE_UP,
    COMMAND_INPUT_JUMP_DOWN,
    COMMAND_INPUT_JUMP_UP,
    COMMAND_INPUT_IMPULSE_COMMAND,
    COMMAND_INPUT_KEYBOARD_LOOK_DOWN,
    COMMAND_INPUT_KEYBOARD_LOOK_UP,
    COMMAND_INPUT_MOUSE_LOOK_DOWN,
    COMMAND_INPUT_MOUSE_LOOK_UP,
    COMMAND_CD_COMMAND,
    COMMAND_KEY_BIND_COMMAND,
    COMMAND_KEY_UNBIND_COMMAND,
    COMMAND_KEY_UNBIND_ALL_COMMAND,
    COMMAND_STUFF_COMMANDS_COMMAND,
    COMMAND_EXEC_COMMAND,
    COMMAND_ECHO_COMMAND,
    COMMAND_ALIAS_COMMAND,
    COMMAND_WAIT_COMMAND,
    COMMAND_FORWARD_TO_SERVER_COMMAND,
    COMMAND_MENU_TOGGLE_COMMAND,
    COMMAND_MENU_MAIN_COMMAND,
    COMMAND_MENU_OPTIONS_COMMAND,
    COMMAND_MENU_KEYS_COMMAND,
    COMMAND_MENU_VIDEO_COMMAND,
    COMMAND_MENU_HELP_COMMAND,
    COMMAND_MENU_QUIT_COMMAND,
    COMMAND_RENDER_TIME_REFRESH_COMMAND,
    COMMAND_RENDER_ENVIRONMENT_MAP_COMMAND,
    COMMAND_RENDER_POINT_FILE_READ_COMMAND,
    COMMAND_PATH_PRINT_COMMAND,
    COMMAND_CLIENT_VERSION_COMMAND,
    COMMAND_CLIENT_CHANGING_COMMAND,
    COMMAND_CLIENT_DISCONNECT_COMMAND,
    COMMAND_CLIENT_RECORD_COMMAND,
    COMMAND_CLIENT_RECORD_AGAIN_COMMAND,
    COMMAND_CLIENT_STOP_COMMAND,
    COMMAND_CLIENT_DEMO_PLAY_COMMAND,
    COMMAND_CLIENT_TIMEDEMO_COMMAND,
    COMMAND_SKIN_SKINS_COMMAND,
    COMMAND_SKIN_ALL_SKINS_COMMAND,
    COMMAND_CLIENT_QUIT_COMMAND,
    COMMAND_CLIENT_CONNECT_COMMAND,
    COMMAND_CLIENT_RECONNECT_COMMAND,
    COMMAND_CLIENT_REMOTE_CONSOLE_COMMAND,
    COMMAND_CLIENT_PACKET_COMMAND,
    COMMAND_CLIENT_USER_COMMAND,
    COMMAND_CLIENT_USERS_COMMAND,
    COMMAND_CLIENT_INFO_SET_COMMAND,
    COMMAND_CLIENT_FULL_INFO_COMMAND,
    COMMAND_CLIENT_FULL_SERVER_INFO_COMMAND,
    COMMAND_CLIENT_COLOR_COMMAND,
    COMMAND_CLIENT_DOWNLOAD_COMMAND,
    COMMAND_CLIENT_UPLOAD_NEXT,
    COMMAND_CLIENT_UPLOAD_STOP,
    COMMAND_SOUND_PLAY,
    COMMAND_SOUND_PLAY_VOLUME,
    COMMAND_SOUND_ALL_STOP_COMMAND,
    COMMAND_SOUND_LIST_COMMAND,
    COMMAND_SOUND_INFO_COMMAND,
    COMMAND_CONSOLE_TOGGLE_COMMAND,
    COMMAND_CONSOLE_CHAT_TOGGLE_COMMAND,
    COMMAND_CONSOLE_MESSAGE_MODE_COMMAND,
    COMMAND_CONSOLE_MESSAGE_MODE_2_COMMAND,
    COMMAND_CONSOLE_CLEAR_COMMAND,
    COMMAND_CACHE_FLUSH,
    COMMAND_SCREEN_SCREENSHOT_COMMAND,
    COMMAND_SCREEN_REMOTE_SCREENSHOT_COMMAND,
    COMMAND_SCREEN_SIZE_UP_COMMAND,
    COMMAND_SCREEN_SIZE_DOWN_COMMAND,
    COMMAND_STATUS_BAR_SCORES_SHOW,
    COMMAND_STATUS_BAR_SCORES_HIDE,
    COMMAND_STATUS_BAR_TEAM_SCORES_SHOW,
    COMMAND_STATUS_BAR_TEAM_SCORES_HIDE,
    COMMAND_VIEW_COLOR_SHIFT_COMMAND,
    COMMAND_VIEW_BONUS_FLASH_COMMAND,
    COMMAND_VIEW_PITCH_DRIFT_START,
    COMMAND_SERVER_LOG_FILE_COMMAND,
    COMMAND_SERVER_FRAG_LOG_FILE_COMMAND,
    COMMAND_SERVER_SNAPSHOT_COMMAND,
    COMMAND_SERVER_SNAPSHOT_ALL_COMMAND,
    COMMAND_SERVER_KICK_COMMAND,
    COMMAND_SERVER_STATUS_COMMAND,
    COMMAND_SERVER_MAP_COMMAND,
    COMMAND_SERVER_SET_MASTER_COMMAND,
    COMMAND_SERVER_CONSOLE_SAY_COMMAND,
    COMMAND_SERVER_HEARTBEAT_COMMAND,
    COMMAND_SERVER_QUIT_COMMAND,
    COMMAND_SERVER_GOD_COMMAND,
    COMMAND_SERVER_GIVE_COMMAND,
    COMMAND_SERVER_NOCLIP_COMMAND,
    COMMAND_SERVER_INFO_COMMAND,
    COMMAND_SERVER_LOCAL_INFO_COMMAND,
    COMMAND_SERVER_USER_COMMAND,
    COMMAND_SERVER_GAME_DIRECTORY_COMMAND,
    COMMAND_SERVER_GAME_DIRECTORY,
    COMMAND_SERVER_FLOOD_PROTECTION_COMMAND,
    COMMAND_SERVER_FLOOD_PROTECTION_MESSAGE_COMMAND,
    COMMAND_EDICT_PRINT_COMMAND,
    COMMAND_EDICT_PRINT_ALL,
    COMMAND_EDICT_COUNT,
    COMMAND_PROGS_PROFILE_COMMAND,
    COMMAND_SERVER_ADD_IP_COMMAND,
    COMMAND_SERVER_REMOVE_IP_COMMAND,
    COMMAND_SERVER_LIST_IP_COMMAND,
    COMMAND_SERVER_WRITE_IP_COMMAND,
} command_identifier_t;

void draw_texture_mode_command(void);
void input_up_down(void);
void input_up_up(void);
void input_down_down(void);
void input_down_up(void);
void input_left_down(void);
void input_left_up(void);
void input_right_down(void);
void input_right_up(void);
void input_forward_down(void);
void input_forward_up(void);
void input_back_down(void);
void input_back_up(void);
void input_look_up_down(void);
void input_look_up_up(void);
void input_look_down_down(void);
void input_look_down_up(void);
void input_strafe_down(void);
void input_strafe_up(void);
void input_move_left_down(void);
void input_move_left_up(void);
void input_move_right_down(void);
void input_move_right_up(void);
void input_speed_down(void);
void input_speed_up(void);
void input_attack_down(void);
void input_attack_up(void);
void input_use_down(void);
void input_use_up(void);
void input_jump_down(void);
void input_jump_up(void);
void input_impulse_command(void);
void input_keyboard_look_down(void);
void input_keyboard_look_up(void);
void input_mouse_look_down(void);
void input_mouse_look_up(void);
void cd_command(void);
void key_bind_command(void);
void key_unbind_command(void);
void key_unbind_all_command(void);
void command_stuff_commands_command(void);
void command_exec_command(void);
void command_echo_command(void);
void command_alias_command(void);
void command_wait_command(void);
void command_forward_to_server_command(void);
void menu_toggle_command(void);
void menu_main_command(void);
void menu_options_command(void);
void menu_keys_command(void);
void menu_video_command(void);
void menu_help_command(void);
void menu_quit_command(void);
void render_time_refresh_command(void);
void render_environment_map_command(void);
void render_point_file_read_command(void);
void path_print_command(void);
void client_version_command(void);
void client_changing_command(void);
void client_disconnect_command(void);
void client_record_command(void);
void client_record_again_command(void);
void client_stop_command(void);
void client_demo_play_command(void);
void client_timedemo_command(void);
void skin_skins_command(void);
void skin_all_skins_command(void);
void client_quit_command(void);
void client_connect_command(void);
void client_reconnect_command(void);
void client_remote_console_command(void);
void client_packet_command(void);
void client_user_command(void);
void client_users_command(void);
void client_info_set_command(void);
void client_full_info_command(void);
void client_full_server_info_command(void);
void client_color_command(void);
void client_download_command(void);
void client_upload_next(void);
void client_upload_stop(void);
void sound_play(void);
void sound_play_volume(void);
void sound_all_stop_command(void);
void sound_list_command(void);
void sound_info_command(void);
void console_toggle_command(void);
void console_chat_toggle_command(void);
void console_message_mode_command(void);
void console_message_mode_2_command(void);
void console_clear_command(void);
void screen_screenshot_command(void);
void screen_remote_screenshot_command(void);
void screen_size_up_command(void);
void screen_size_down_command(void);
void status_bar_scores_show(void);
void status_bar_scores_hide(void);
void status_bar_team_scores_show(void);
void status_bar_team_scores_hide(void);
void view_color_shift_command(void);
void view_bonus_flash_command(void);
void view_pitch_drift_start(void);
void server_log_file_command(void);
void server_frag_log_file_command(void);
void server_snapshot_command(void);
void server_snapshot_all_command(void);
void server_kick_command(void);
void server_status_command(void);
void server_map_command(void);
void server_set_master_command(void);
void server_console_say_command(void);
void server_heartbeat_command(void);
[[noreturn]] void server_quit_command(void);
void server_god_command(void);
void server_give_command(void);
void server_noclip_command(void);
void server_info_command(void);
void server_local_info_command(void);
void server_user_command(void);
void server_game_directory_command(void);
void server_game_directory(void);
void server_flood_protection_command(void);
void server_flood_protection_message_command(void);
void edict_print_command(void);
void edict_print_all(void);
void edict_count(void);
void progs_profile_command(void);
void server_add_ip_command(void);
void server_remove_ip_command(void);
void server_list_ip_command(void);
void server_write_ip_command(void);

#endif
