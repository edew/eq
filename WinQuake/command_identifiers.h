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
    COMMAND_KEY_BIND_COMMAND,
    COMMAND_KEY_UNBIND_COMMAND,
    COMMAND_KEY_UNBIND_ALL_COMMAND,
    COMMAND_CLIENT_ENTITIES_PRINT_COMMAND,
    COMMAND_CLIENT_DISCONNECT_COMMAND,
    COMMAND_CLIENT_RECORD_COMMAND,
    COMMAND_CLIENT_STOP_COMMAND,
    COMMAND_CLIENT_DEMO_PLAY_COMMAND,
    COMMAND_CLIENT_TIMEDEMO_COMMAND,
    COMMAND_CD_COMMAND,
    COMMAND_RENDER_TIME_REFRESH_COMMAND,
    COMMAND_RENDER_ENVIRONMENT_MAP_COMMAND,
    COMMAND_RENDER_POINT_FILE_READ_COMMAND,
    COMMAND_STUFF_COMMANDS_COMMAND,
    COMMAND_EXEC_COMMAND,
    COMMAND_ECHO_COMMAND,
    COMMAND_ALIAS_COMMAND,
    COMMAND_FORWARD_TO_SERVER,
    COMMAND_WAIT_COMMAND,
    COMMAND_VIEW_COLOR_SHIFT_COMMAND,
    COMMAND_VIEW_BONUS_FLASH_COMMAND,
    COMMAND_VIEW_PITCH_DRIFT_START,
    COMMAND_CONSOLE_TOGGLE_COMMAND,
    COMMAND_CONSOLE_MESSAGE_MODE_COMMAND,
    COMMAND_CONSOLE_MESSAGE_MODE_2_COMMAND,
    COMMAND_CONSOLE_CLEAR_COMMAND,
    COMMAND_NETWORK_STATS_COMMAND,
    COMMAND_NETWORK_BAN_COMMAND,
    COMMAND_TEST_COMMAND,
    COMMAND_TEST_2_COMMAND,
    COMMAND_DRAW_TEXTURE_MODE_COMMAND,
    COMMAND_SCREEN_SCREENSHOT_COMMAND,
    COMMAND_SCREEN_SIZE_UP_COMMAND,
    COMMAND_SCREEN_SIZE_DOWN_COMMAND,
    COMMAND_HOST_STATUS_COMMAND,
    COMMAND_HOST_QUIT_COMMAND,
    COMMAND_HOST_GOD_COMMAND,
    COMMAND_HOST_NO_TARGET_COMMAND,
    COMMAND_HOST_FLY_COMMAND,
    COMMAND_HOST_MAP_COMMAND,
    COMMAND_HOST_RESTART_COMMAND,
    COMMAND_HOST_LEVEL_CHANGE_COMMAND,
    COMMAND_HOST_CONNECT_COMMAND,
    COMMAND_HOST_RECONNECT_COMMAND,
    COMMAND_HOST_NAME_COMMAND,
    COMMAND_HOST_NOCLIP_COMMAND,
    COMMAND_HOST_VERSION_COMMAND,
    COMMAND_HOST_SAY_COMMAND,
    COMMAND_HOST_SAY_TEAM_COMMAND,
    COMMAND_HOST_TELL_COMMAND,
    COMMAND_HOST_COLOR_COMMAND,
    COMMAND_HOST_KILL_COMMAND,
    COMMAND_HOST_PAUSE_COMMAND,
    COMMAND_HOST_SPAWN_COMMAND,
    COMMAND_HOST_BEGIN_COMMAND,
    COMMAND_HOST_SPAWN_PREPARE_COMMAND,
    COMMAND_HOST_KICK_COMMAND,
    COMMAND_HOST_PING_COMMAND,
    COMMAND_HOST_GAME_LOAD_COMMAND,
    COMMAND_HOST_SAVE_GAME_COMMAND,
    COMMAND_HOST_GIVE_COMMAND,
    COMMAND_HOST_DEMOS_START_COMMAND,
    COMMAND_HOST_DEMOS_COMMAND,
    COMMAND_HOST_DEMO_STOP_COMMAND,
    COMMAND_HOST_VIEW_MODEL_COMMAND,
    COMMAND_HOST_VIEW_FRAME_COMMAND,
    COMMAND_HOST_VIEW_NEXT_COMMAND,
    COMMAND_HOST_VIEW_PREVIOUS_COMMAND,
    COMMAND_MODEL_PRINT,
    COMMAND_STATUS_BAR_SCORES_SHOW,
    COMMAND_STATUS_BAR_SCORES_HIDE,
    COMMAND_SOUND_PLAY,
    COMMAND_SOUND_PLAY_VOLUME,
    COMMAND_SOUND_ALL_STOP_COMMAND,
    COMMAND_SOUND_LIST_COMMAND,
    COMMAND_SOUND_INFO_COMMAND,
    COMMAND_EDICT_PRINT_COMMAND,
    COMMAND_EDICT_PRINT_ALL,
    COMMAND_EDICT_COUNT,
    COMMAND_PROGS_PROFILE_COMMAND,
    COMMAND_PATH_PRINT_COMMAND,
    COMMAND_MENU_TOGGLE_COMMAND,
    COMMAND_MENU_MAIN_COMMAND,
    COMMAND_MENU_SINGLE_PLAYER_COMMAND,
    COMMAND_MENU_LOAD_COMMAND,
    COMMAND_MENU_SAVE_COMMAND,
    COMMAND_MENU_MULTI_PLAYER_COMMAND,
    COMMAND_MENU_SETUP_COMMAND,
    COMMAND_MENU_OPTIONS_COMMAND,
    COMMAND_MENU_KEYS_COMMAND,
    COMMAND_MENU_VIDEO_COMMAND,
    COMMAND_MENU_HELP_COMMAND,
    COMMAND_MENU_QUIT_COMMAND,
    COMMAND_NETWORK_SLIST_COMMAND,
    COMMAND_NETWORK_LISTEN_COMMAND,
    COMMAND_HOST_MAX_PLAYERS_COMMAND,
    COMMAND_NETWORK_PORT_COMMAND,
    COMMAND_CACHE_FLUSH,
} command_identifier_t;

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
void key_bind_command(void);
void key_unbind_command(void);
void key_unbind_all_command(void);
void client_entities_print_command(void);
void client_disconnect_command(void);
void client_record_command(void);
void client_stop_command(void);
void client_demo_play_command(void);
void client_timedemo_command(void);
void cd_command(void);
void render_time_refresh_command(void);
void render_environment_map_command(void);
void render_point_file_read_command(void);
void command_stuff_commands_command(void);
void command_exec_command(void);
void command_echo_command(void);
void command_alias_command(void);
void command_forward_to_server(void);
void command_wait_command(void);
void view_color_shift_command(void);
void view_bonus_flash_command(void);
void view_pitch_drift_start(void);
void console_toggle_command(void);
void console_message_mode_command(void);
void console_message_mode_2_command(void);
void console_clear_command(void);
void network_stats_command(void);
void network_ban_command(void);
void test_command(void);
void test_2_command(void);
void draw_texture_mode_command(void);
void screen_screenshot_command(void);
void screen_size_up_command(void);
void screen_size_down_command(void);
void host_status_command(void);
void host_quit_command(void);
void host_god_command(void);
void host_no_target_command(void);
void host_fly_command(void);
void host_map_command(void);
void host_restart_command(void);
void host_level_change_command(void);
void host_connect_command(void);
void host_reconnect_command(void);
void host_name_command(void);
void host_noclip_command(void);
void host_version_command(void);
void host_say_command(void);
void host_say_team_command(void);
void host_tell_command(void);
void host_color_command(void);
void host_kill_command(void);
void host_pause_command(void);
void host_spawn_command(void);
void host_begin_command(void);
void host_spawn_prepare_command(void);
void host_kick_command(void);
void host_ping_command(void);
void host_game_load_command(void);
void host_save_game_command(void);
void host_give_command(void);
void host_demos_start_command(void);
void host_demos_command(void);
void host_demo_stop_command(void);
void host_view_model_command(void);
void host_view_frame_command(void);
void host_view_next_command(void);
void host_view_previous_command(void);
void model_print(void);
void status_bar_scores_show(void);
void status_bar_scores_hide(void);
void sound_play(void);
void sound_play_volume(void);
void sound_all_stop_command(void);
void sound_list_command(void);
void sound_info_command(void);
void edict_print_command(void);
void edict_print_all(void);
void edict_count(void);
void progs_profile_command(void);
void path_print_command(void);
void menu_toggle_command(void);
void menu_main_command(void);
void menu_single_player_command(void);
void menu_load_command(void);
void menu_save_command(void);
void menu_multi_player_command(void);
void menu_setup_command(void);
void menu_options_command(void);
void menu_keys_command(void);
void menu_video_command(void);
void menu_help_command(void);
void menu_quit_command(void);
void network_listen_command(void);
void host_max_players_command(void);
void network_port_command(void);

#endif
