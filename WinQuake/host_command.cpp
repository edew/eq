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

#include "quake_definitions.h"

int32_t current_skill;

// the command module holds this many arguments of a command line
constexpr int32_t COMMAND_ARGUMENTS_COUNT_MAX = 80;

/*
==================
host_quit_command
==================
*/

void host_quit_command(void) {
    assert_true(client_static.state >= CLIENT_CONNECTION_STATE_DEDICATED);
    assert_true(key_destination >= KEY_DESTINATION_GAME);
    if (key_destination != KEY_DESTINATION_CONSOLE &&
        client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        menu_quit_command();
        return;
    }
    client_disconnect();
    if (host_error_state.pending) {
        return;
    }
    host_server_shutdown(false);
    if (host_error_state.pending) {
        return;
    }

    system_quit();
}

// Prints to the local console or to the requesting client.
__attribute__((format(printf, 2, 3))) static void
// A printf-style function: -Wformat checks its format against the arguments, and a parameter pack would need a template in a header.
// NOLINTNEXTLINE(cert-dcl50-cpp)
host_status_print(bool console, const char *format, ...) {
    assert_true(format != nullptr);
    assert_true(console || host_client != nullptr);

    char text[1024];
    va_list argument_pointer;

    va_start(argument_pointer, format);
    // text longer than the buffer is cut
    (void)vsnprintf(text, sizeof(text), format, argument_pointer);
    va_end(argument_pointer);
    assert_true(string_length(text) < array_count(text));
    if (console) {
        console_printf("%s", text);
    } else {
        server_client_printf("%s", text);
    }
}

static void host_status_client_print(bool console, int32_t slot, server_client_t *client) {
    assert_true(client != nullptr);
    assert_true(slot >= 0 && slot < SCOREBOARD_MAX);
    int32_t hours = 0;
    int32_t seconds = static_cast<int32_t>(network_time - client->network_connection->connect_time);
    int32_t minutes = seconds / 60;
    if (minutes) {
        seconds -= (minutes * 60);
        hours = minutes / 60;
        if (hours) {
            minutes -= (hours * 60);
        }
    }
    host_status_print(
        console,
        "#%-2u %-16.16s  %3i  %2i:%02i:%02i\n",
        slot + 1,
        client->name,
        static_cast<int32_t>(client->edict->v.frags),
        hours,
        minutes,
        seconds
    );
    host_status_print(console, "   %s\n", client->network_connection->address);
}

/*
==================
host_status_command
==================
*/
void host_status_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    bool console = false;

    if (command_source == COMMAND_SOURCE_COMMAND) {
        if (!server.active) {
            command_forward_to_server();
            return;
        }
        console = true;
    }

    assert_true(console || command_source == COMMAND_SOURCE_CLIENT);
    host_status_print(console, "host:    %s\n", console_variable_string("hostname"));
    host_status_print(console, "version: %4.2f\n", VERSION);
    if (tcp_ip_available) {
        host_status_print(console, "tcp/ip:  %s\n", my_tcp_ip_address);
    }
    if (ipx_available) {
        host_status_print(console, "ipx:     %s\n", my_ipx_address);
    }
    host_status_print(console, "map:     %s\n", server.name);
    host_status_print(
        console,
        "players: %i active (%i max)\n\n",
        network_active_connections,
        server_static.clients_max
    );
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    server_client_t *client = server_static.clients;
    for (int32_t j = 0; j < server_static.clients_max; j++, client++) {
        if (!client->active) {
            continue;
        }
        host_status_client_print(console, j, client);
    }
}

/*
==================
host_god_command

Sets client to godmode
==================
*/
void host_god_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
        return;
    }

    assert_true(server_player != nullptr);
    server_player->v.flags =
        static_cast<float>(static_cast<int32_t>(server_player->v.flags) ^ ENTITY_FLAG_GOD_MODE);
    if (!(static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_GOD_MODE)) {
        server_client_printf("godmode OFF\n");
    } else {
        server_client_printf("godmode ON\n");
    }
}

void host_no_target_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
        return;
    }

    assert_true(server_player != nullptr);
    server_player->v.flags =
        static_cast<float>(static_cast<int32_t>(server_player->v.flags) ^ ENTITY_FLAG_NO_TARGET);
    if (!(static_cast<int32_t>(server_player->v.flags) & ENTITY_FLAG_NO_TARGET)) {
        server_client_printf("notarget OFF\n");
    } else {
        server_client_printf("notarget ON\n");
    }
}

bool noclip_angle_hack;

void host_noclip_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
        return;
    }

    assert_true(server_player != nullptr);
    if (!float_is_exactly(server_player->v.movetype, MOVE_TYPE_NOCLIP)) {
        noclip_angle_hack = true;
        server_player->v.movetype = MOVE_TYPE_NOCLIP;
        server_client_printf("noclip ON\n");
    } else {
        noclip_angle_hack = false;
        server_player->v.movetype = MOVE_TYPE_WALK;
        server_client_printf("noclip OFF\n");
    }
}

/*
==================
host_fly_command

Sets client to flymode
==================
*/
void host_fly_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
        return;
    }

    assert_true(server_player != nullptr);
    if (!float_is_exactly(server_player->v.movetype, MOVE_TYPE_FLY)) {
        server_player->v.movetype = MOVE_TYPE_FLY;
        server_client_printf("flymode ON\n");
    } else {
        server_player->v.movetype = MOVE_TYPE_WALK;
        server_client_printf("flymode OFF\n");
    }
}

/*
==================
host_ping_command

==================
*/
void host_ping_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    int32_t j;
    float total;
    server_client_t *client;

    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    assert_true(host_client != nullptr);
    server_client_printf("Client ping times:\n");
    for (i = 0, client = server_static.clients; i < server_static.clients_max; i++, client++) {
        if (!client->active) {
            continue;
        }
        total = 0;
        for (j = 0; j < PING_TIMES_COUNT; j++) {
            total += client->ping_times[j];
        }
        total /= PING_TIMES_COUNT;
        server_client_printf("%4i %s\n", static_cast<int32_t>(total * 1000), client->name);
    }
}

/*
===============================================================================

SERVER TRANSITIONS

===============================================================================
*/

/*
======================
host_map_command

handle a 
map <servername>
command from the console.  Active clients are kicked off.
======================
*/
void host_map_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_count_get() <= COMMAND_ARGUMENTS_COUNT_MAX);
    int32_t i;
    char name[QUAKE_PATH_MAX];

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }

    client_static.demo_number = -1; // stop demo loop in case this fails

    client_disconnect();
    if (host_error_state.pending) {
        return;
    }
    host_server_shutdown(false);
    if (host_error_state.pending) {
        return;
    }

    key_destination = KEY_DESTINATION_GAME; // remove console or menu
    screen_loading_plaque_begin();

    client_static.map_string[0] = 0;
    assert_true(command_argument_count_get() <= COMMAND_ARGUMENTS_COUNT_MAX);
    // the result is the destination pointer
    for (i = 0; i < command_argument_count_get(); i++) {
        string_concatenate(client_static.map_string, command_argument_get(i));
        string_concatenate(client_static.map_string, " ");
    }
    string_concatenate(client_static.map_string, "\n");

    server_static.server_flags = 0; // haven't completed an episode yet
    string_copy(name, command_argument_get(1));
    server_spawn_map(name);
    if (host_error_state.pending) {
        return;
    }
    if (!server.active) {
        return;
    }

    if (client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        string_copy(client_static.spawn_parameters, "");

        assert_true(command_argument_count_get() <= COMMAND_ARGUMENTS_COUNT_MAX);
        for (i = 2; i < command_argument_count_get(); i++) {
            string_concatenate(client_static.spawn_parameters, command_argument_get(i));
            string_concatenate(client_static.spawn_parameters, " ");
        }

        command_string_execute("connect local", COMMAND_SOURCE_COMMAND);
    }
}

/*
==================
host_level_change_command

Goes to a new map, taking all clients along
==================
*/
void host_level_change_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    char level[QUAKE_PATH_MAX];

    if (command_argument_count_get() != 2) {
        console_printf("changelevel <levelname> : continue game on a new level\n");
        return;
    }
    if (!server.active || client_static.demo_playback) {
        console_printf("Only the server may changelevel\n");
        return;
    }
    server_spawn_parameters_save();
    if (host_error_state.pending) {
        return;
    }
    string_copy(level, command_argument_get(1));
    server_spawn_map(level);
}

/*
==================
host_restart_command

Restarts the current server for a dead player
==================
*/
void host_restart_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    char map_name[QUAKE_PATH_MAX];

    if (client_static.demo_playback || !server.active) {
        return;
    }

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }
    string_copy(map_name, server.name); // must copy out, because it gets cleared
                                        // in server_spawn_map
    server_spawn_map(map_name);
}

/*
==================
host_reconnect_command

This command causes the client to wait for the signon messages again.
This is sent just before a server changes levels
==================
*/
void host_reconnect_command(void) {
    assert_true(!host_error_state.pending);
    assert_true(client_static.signon >= 0);
    screen_loading_plaque_begin();
    client_static.signon = 0; // need new connection messages
}

/*
=====================
host_connect_command

User command to connect to server
=====================
*/
void host_connect_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    char name[QUAKE_PATH_MAX];

    client_static.demo_number = -1; // stop demo loop in case this fails
    if (client_static.demo_playback) {
        client_playback_stop();
        client_disconnect();
        if (host_error_state.pending) {
            return;
        }
    }
    string_copy(name, command_argument_get(1));
    client_connection_establish(name);
    if (host_error_state.pending) {
        return;
    }
    host_reconnect_command();
}

/*
===============================================================================

LOAD / SAVE GAME

===============================================================================
*/

constexpr int32_t SAVE_GAME_VERSION = 5;

/*
===============
host_save_game_comment

Writes a SAVE_GAME_COMMENT_LENGTH character comment describing the current 
===============
*/
static void host_save_game_comment(char *text) {
    assert_true(text != nullptr);

    int32_t i;
    char kills[20];

    for (i = 0; i < SAVE_GAME_COMMENT_LENGTH; i++) {
        text[i] = ' ';
    }
    // the result is the destination pointer
    (void)memcpy(text, client_state.level_name, strlen(client_state.level_name));
    assert_true(STATISTIC_MONSTERS >= 0);
    assert_true(STATISTIC_MONSTERS < array_count(client_state.stats));
    assert_true(STATISTIC_TOTAL_MONSTERS >= 0);
    assert_true(STATISTIC_TOTAL_MONSTERS < array_count(client_state.stats));
    // text longer than the buffer is cut
    (void)snprintf(
        kills,
        sizeof(kills),
        "kills:%3i/%3i",
        client_state.stats[STATISTIC_MONSTERS],
        client_state.stats[STATISTIC_TOTAL_MONSTERS]
    );
    // the result is the destination pointer
    (void)memcpy(text + 22, kills, strlen(kills));
    // convert space to _ to make stdio happy
    for (i = 0; i < SAVE_GAME_COMMENT_LENGTH; i++) {
        if (text[i] == ' ') {
            text[i] = '_';
        }
    }
    text[SAVE_GAME_COMMENT_LENGTH] = '\0';
    // the comment has no spaces left, and holds no end of string before its end
    assert_true(string_length(text) == SAVE_GAME_COMMENT_LENGTH);
    assert_true(strchr(text, ' ') == nullptr);
}

// Reports why the game cannot be saved and returns false, or returns true.
[[nodiscard]] static bool host_save_game_allowed(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    if (!server.active) {
        console_printf("Not playing a local game.\n");
        return false;
    }

    if (client_state.intermission) {
        console_printf("Can't save in intermission.\n");
        return false;
    }

    if (server_static.clients_max != 1) {
        console_printf("Can't save multiplayer games.\n");
        return false;
    }

    if (command_argument_count_get() != 2) {
        console_printf("save <savename> : save a game\n");
        return false;
    }

    if (strstr(command_argument_get(1), "..")) {
        console_printf("Relative pathnames are not allowed.\n");
        return false;
    }

    for (int32_t i = 0; i < server_static.clients_max; i++) {
        if (server_static.clients[i].active && (server_static.clients[i].edict->v.health <= 0)) {
            console_printf("Can't savegame with a dead player\n");
            return false;
        }
    }
    return true;
}

// Writes the whole save file; returns false if any write failed.
[[nodiscard]] static bool host_save_game_write(FILE *file) {
    assert_true(file != nullptr);
    assert_true(server.edicts_count <= EDICTS_MAX);
    char comment[SAVE_GAME_COMMENT_LENGTH + 1];
    // a failed write is remembered and reported at the end: the save is lost
    bool write_ok = true;
    write_ok = write_ok && fprintf(file, "%i\n", SAVE_GAME_VERSION) >= 0;
    host_save_game_comment(comment);
    write_ok = write_ok && fprintf(file, "%s\n", comment) >= 0;
    for (int32_t i = 0; i < SPAWN_PARAMETERS_COUNT; i++) {
        write_ok = write_ok &&
                   fprintf(
                       file, "%f\n", static_cast<double>(server_static.clients->spawn_parameters[i])
                   ) >= 0;
    }
    write_ok = write_ok && fprintf(file, "%d\n", current_skill) >= 0;
    write_ok = write_ok && fprintf(file, "%s\n", server.name) >= 0;
    write_ok = write_ok && fprintf(file, "%f\n", server.time) >= 0;

    // write the light styles

    for (int32_t i = 0; i < LIGHT_STYLES_MAX; i++) {
        if (server.light_styles[i]) {
            write_ok = write_ok && fprintf(file, "%s\n", server.light_styles[i]) >= 0;
        } else {
            write_ok = write_ok && fprintf(file, "m\n") >= 0;
        }
    }

    edict_globals_write(file);
    for (int32_t i = 0; i < server.edicts_count; i++) {
        edict_write(file, edict_from_number(i));
        write_ok = write_ok && fflush(file) == 0;
    }
    write_ok = fclose(file) == 0 && write_ok;
    return write_ok;
}

/*
===============
host_save_game_command
===============
*/
void host_save_game_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }
    if (!host_save_game_allowed()) {
        return;
    }

    char name[256];
    // text longer than the buffer is cut
    (void)snprintf(name, sizeof(name), "%s/%s", file_game_directory, command_argument_get(1));
    path_extension_default(name, ".sav");

    console_printf("Saving game to %s...\n", name);
    FILE *file = fopen(name, "w");
    if (!file) {
        console_printf("ERROR: couldn't open.\n");
        return;
    }

    if (!host_save_game_write(file)) {
        console_printf("ERROR: couldn't write.\n");
        return;
    }
    console_printf("done.\n");
}

// Reads the header of a save file.  On failure prints why, closes the file
// and returns false.
[[nodiscard]] static bool host_game_load_header(
    FILE *file, char *map_name, float *save_time, float *skill_value, float *spawn_parameters
) {
    assert_true(file != nullptr);
    assert_true(map_name != nullptr && save_time != nullptr && skill_value != nullptr);
    assert_true(spawn_parameters != nullptr);
    char string[32768];
    int32_t version;
    // every value of the header must be read, or the file is cut short
    // The result is checked; this reads a text format whose fields the caller validates.
    // NOLINTNEXTLINE(cert-err34-c)
    if (fscanf(file, "%i\n", &version) != 1) {
        (void)fclose(file); // the file is only read
        console_printf("Savegame is damaged\n");
        return false;
    }
    if (version != SAVE_GAME_VERSION) {
        (void)fclose(file); // the file is only read
        console_printf("Savegame is version %i, not %i\n", version, SAVE_GAME_VERSION);
        return false;
    }
    bool header_ok = fscanf(file, "%s\n", string) == 1;
    for (int32_t i = 0; i < SPAWN_PARAMETERS_COUNT; i++) {
        // The result is checked; this reads a text format whose fields the caller validates.
        // NOLINTNEXTLINE(cert-err34-c)
        header_ok = header_ok && fscanf(file, "%f\n", &spawn_parameters[i]) == 1;
    }
    // this silliness is so we can load 1.06 save files, which have float skill values
    // The result is checked; this reads a text format whose fields the caller validates.
    // NOLINTNEXTLINE(cert-err34-c)
    header_ok = header_ok && fscanf(file, "%f\n", skill_value) == 1;
    header_ok = header_ok && fscanf(file, "%s\n", map_name) == 1;
    // The result is checked; this reads a text format whose fields the caller validates.
    // NOLINTNEXTLINE(cert-err34-c)
    header_ok = header_ok && fscanf(file, "%f\n", save_time) == 1;
    if (!header_ok) {
        (void)fclose(file); // the file is only read
        console_printf("Savegame is damaged\n");
        return false;
    }
    assert_true(string_length(map_name) < QUAKE_PATH_MAX);
    return true;
}

// Loads the light styles; closes the file and ends the game if it is damaged.
[[nodiscard]] static bool host_game_load_light_styles(FILE *file) {
    assert_true(file != nullptr);
    assert_true(server.active);
    char string[32768];
    for (int32_t i = 0; i < LIGHT_STYLES_MAX; i++) {
        if (fscanf(file, "%s\n", string) != 1) {
            (void)fclose(file); // the file is only read
            host_game_end("Savegame is damaged");
            return false;
        }
        server.light_styles[i] =
            static_cast<char *>(hunk_allocate(static_cast<int32_t>(strlen(string) + 1)));
        string_copy(server.light_styles[i], string);
    }
    return true;
}

// Reads one brace-closed block of the save file into text.
static void host_game_load_block_read(FILE *file, char *text, uint32_t text_size) {
    assert_true(file != nullptr);
    assert_true(text != nullptr && text_size > 1);
    uint32_t i = 0;
    bool closing_brace_seen = false;
    for (; i < text_size - 1; i++) {
        int32_t result = fgetc(file);
        if (result == EOF || !result) {
            break;
        }
        text[i] = static_cast<char>(result);
        if (result == '}') {
            closing_brace_seen = true;
            break;
        }
    }
    if (closing_brace_seen) {
        i++;
    }
    if (i == text_size - 1) {
        system_error("Loadgame buffer overflow");
    }
    text[i] = 0;
}

// Loads the globals and then the edicts of the save file.  Returns false if
// an error is pending.  *entity_count is the number of edicts read.
[[nodiscard]] static bool host_game_load_edicts(FILE *file, int32_t *entity_count) {
    assert_true(file != nullptr);
    assert_true(entity_count != nullptr);
    char string[32768];
    int32_t entity_number = -1; // -1 is the globals
    // the globals, then at most EDICTS_MAX edicts, then the end of the file
    for (int32_t block = 0; loop_iteration_check(true, block, EDICTS_MAX + 2); block++) {
        if (feof(file)) {
            break;
        }
        host_game_load_block_read(file, string, sizeof(string));
        const char *start = token_parse(string);
        if (!token_buffer[0]) {
            break; // end of file
        }
        if (strcmp(token_buffer, "{") != 0) {
            system_error("First token isn't a brace");
        }

        if (entity_number == -1) { // parse the global vars
            edict_globals_parse(start);
            if (host_error_state.pending) {
                return false;
            }
        } else { // parse an edict

            edict_t *edict = edict_from_number(entity_number);
            assert_true(entity_number >= 0);
            assert_true(entity_number < EDICTS_MAX);
            // the result is the destination pointer
            (void)memset(&edict->v, 0, static_cast<size_t>(progs->entity_fields * 4));
            edict->free = false;
            // the rest of the text is found by the caller from its own cursor
            (void)edict_parse(start, edict);
            if (host_error_state.pending) {
                return false;
            }

            // link it into the bsp tree
            if (!edict->free) {
                server_link_edict(edict, false);
            }
        }

        entity_number++;
    }
    *entity_count = entity_number;
    return true;
}

// Starts the map of a save file, paused until all clients connect.  Returns
// false if the map did not start.
[[nodiscard]] static bool host_game_load_map(const char *map_name) {
    assert_true(map_name != nullptr);
    assert_true(!host_error_state.pending);
    client_disconnect_command();
    if (host_error_state.pending) {
        return false;
    }

    server_spawn_map(map_name);
    if (host_error_state.pending) {
        return false;
    }
    if (!server.active) {
        console_printf("Couldn't load map\n");
        return false;
    }
    server.paused = true; // pause until all clients connect
    server.load_game = true;
    return true;
}

// Opens the save file the command names, or prints why not.
[[nodiscard]] static FILE *host_game_load_file_open(void) {
    assert_true(command_argument_count_get() == 2);
    assert_true(!host_error_state.pending);
    char name[OPERATING_SYSTEM_PATH_MAX];
    // text longer than the buffer is cut
    (void)snprintf(name, sizeof(name), "%s/%s", file_game_directory, command_argument_get(1));
    path_extension_default(name, ".sav");

    // we can't call screen_loading_plaque_begin, because too much stack space has
    // been used.  The menu calls it before stuffing loadgame command
    //	screen_loading_plaque_begin ();

    console_printf("Loading game from %s...\n", name);
    FILE *file = fopen(name, "r");
    if (!file) {
        console_printf("ERROR: couldn't open.\n");
        return nullptr;
    }
    return file;
}

// Gives the client the spawn parameters of the save and connects it.
static void host_game_load_clients_connect(const float *spawn_parameters) {
    assert_true(spawn_parameters != nullptr);
    assert_true(server.active);
    for (int32_t i = 0; i < SPAWN_PARAMETERS_COUNT; i++) {
        server_static.clients->spawn_parameters[i] = spawn_parameters[i];
    }

    if (client_static.state != CLIENT_CONNECTION_STATE_DEDICATED) {
        client_connection_establish("local");
        if (host_error_state.pending) {
            return;
        }
        host_reconnect_command();
    }
}

/*
===============
host_game_load_command
===============
*/
void host_game_load_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }

    if (command_argument_count_get() != 2) {
        console_printf("load <savename> : load a game\n");
        return;
    }

    client_static.demo_number = -1; // stop demo loop in case this fails

    FILE *file = host_game_load_file_open();
    if (!file) {
        return;
    }

    char map_name[QUAKE_PATH_MAX];
    float time = 0.0F;
    float time_float = 0.0F;
    float spawn_parameters[SPAWN_PARAMETERS_COUNT];
    if (!host_game_load_header(file, map_name, &time, &time_float, spawn_parameters)) {
        return;
    }
    current_skill = static_cast<int32_t>(static_cast<double>(time_float) + 0.1);
    console_variable_value_set("skill", static_cast<float>(current_skill));

    if (!host_game_load_map(map_name)) {
        return;
    }

    // load the light styles
    if (!host_game_load_light_styles(file)) {
        return;
    }

    // load the edicts out of the savegame file
    int32_t entity_count = 0;
    if (!host_game_load_edicts(file, &entity_count)) {
        return;
    }

    server.edicts_count = entity_count;
    server.time = static_cast<double>(time);
    assert_true(server.edicts_count <= EDICTS_MAX);

    (void)fclose(file); // the file is only read

    host_game_load_clients_connect(spawn_parameters);
}

//============================================================================

/*
======================
host_name_command
======================
*/
void host_name_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    char *new_name;

    if (command_argument_count_get() == 1) {
        console_printf("\"name\" is \"%s\"\n", client_name.string);
        return;
    }
    if (command_argument_count_get() == 2) {
        new_name = command_argument_get(1);
    } else {
        new_name = command_arguments_get();
    }
    assert_true(new_name != nullptr);
    new_name[15] = 0;

    if (command_source == COMMAND_SOURCE_COMMAND) {
        if (string_compare(client_name.string, new_name) == 0) {
            return;
        }
        console_variable_set("_cl_name", new_name);
        if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
            command_forward_to_server();
        }
        return;
    }

    if (host_client->name[0] && strcmp(host_client->name, "unconnected") != 0) {
        if (string_compare(host_client->name, new_name) != 0) {
            console_printf("%s renamed to %s\n", host_client->name, new_name);
        }
    }
    string_copy(host_client->name, new_name);
    host_client->edict->v.netname = host_client->name - progs_strings;

    // send notification to all clients

    message_byte_write(&server.reliable_datagram, SERVER_TO_CLIENT_UPDATE_NAME);
    message_byte_write(&server.reliable_datagram, host_client - server_static.clients);
    message_string_write(&server.reliable_datagram, host_client->name);
    assert_true(host_client->name[sizeof(host_client->name) - 1] == 0);
}

void host_version_command(void) {
    assert_true(VERSION > 0);
    assert_true(!host_error_state.pending);
    console_printf("Version %4.2f\n", VERSION);
    console_printf("Exe: " __TIME__ " " __DATE__ "\n");
}

// Sends text to every spawned client, only the team of the speaker if asked.
static void host_say_deliver(const char *text, bool team_only, server_client_t *speaker) {
    assert_true(text != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    server_client_t *client = server_static.clients;
    for (int32_t j = 0; j < server_static.clients_max; j++, client++) {
        if (!client || !client->active || !client->spawned) {
            continue;
        }
        if (static_cast<bool>(team_play.value) && team_only &&
            !float_is_exactly(client->edict->v.team, speaker->edict->v.team)) {
            continue;
        }
        host_client = client;
        server_client_printf("%s", text);
    }
    host_client = speaker;
}

static void host_say(bool team_only) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    char text[64];
    bool from_server = false;

    if (command_source == COMMAND_SOURCE_COMMAND) {
        if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
            from_server = true;
            team_only = false;
        } else {
            command_forward_to_server();
            return;
        }
    }

    if (command_argument_count_get() < 2) {
        return;
    }

    server_client_t *save = host_client;

    char *cursor = command_arguments_get();
    // remove quotes if present
    if (*cursor == '"') {
        cursor++;
        cursor[string_length(cursor) - 1] = 0;
    }

    // turn on color set 1
    // text longer than the buffer is cut
    if (!from_server) {
        (void)snprintf(text, sizeof(text), "%c%s: ", 1, save->name);
    } else {
        (void)snprintf(text, sizeof(text), "%c<%s> ", 1, host_name.string);
    }

    int32_t j = static_cast<int32_t>(
        sizeof(text) - 2 - static_cast<uint32_t>(string_length(text))
    ); // -2 for /n and null terminator
    if (string_length(cursor) > j) {
        cursor[j] = 0;
    }

    string_concatenate(text, cursor);
    string_concatenate(text, "\n");

    host_say_deliver(text, team_only, save);

    system_printf("%s", &text[1]);
}

void host_say_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    host_say(false);
}

void host_say_team_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    host_say(true);
}

void host_tell_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    server_client_t *client;
    server_client_t *save;
    int32_t j;
    char *cursor;
    char text[64];

    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    if (command_argument_count_get() < 3) {
        return;
    }

    string_copy(text, host_client->name);
    string_concatenate(text, ": ");

    cursor = command_arguments_get();

    // remove quotes if present
    if (*cursor == '"') {
        cursor++;
        cursor[string_length(cursor) - 1] = 0;
    }

    // check length & truncate if necessary
    j = static_cast<int32_t>(
        sizeof(text) - 2 - static_cast<uint32_t>(string_length(text))
    ); // -2 for /n and null terminator
    if (string_length(cursor) > j) {
        cursor[j] = 0;
    }

    string_concatenate(text, cursor);
    string_concatenate(text, "\n");

    save = host_client;
    assert_true(save != nullptr);
    for (j = 0, client = server_static.clients; j < server_static.clients_max; j++, client++) {
        if (!client->active || !client->spawned) {
            continue;
        }
        if (string_compare_case_insensitive(client->name, command_argument_get(1))) {
            continue;
        }
        host_client = client;
        server_client_printf("%s", text);
        break;
    }
    host_client = save;
}

/*
==================
host_color_command
==================
*/
void host_color_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    int32_t top;
    int32_t bottom;
    int32_t color;

    if (command_argument_count_get() == 1) {
        console_printf(
            "\"color\" is \"%i %i\"\n",
            (static_cast<int32_t>(client_color.value)) >> 4,
            (static_cast<int32_t>(client_color.value)) & 0x0f
        );
        console_printf("color <0-13> [0-13]\n");
        return;
    }

    if (command_argument_count_get() == 2) {
        top = bottom = string_decimal_to_integer(command_argument_get(1));
    } else {
        top = string_decimal_to_integer(command_argument_get(1));
        bottom = string_decimal_to_integer(command_argument_get(2));
    }

    top &= 15;
    if (top > 13) {
        top = 13;
    }
    bottom &= 15;
    if (bottom > 13) {
        bottom = 13;
    }

    color = top * 16 + bottom;
    assert_true(color >= 0);
    assert_true(color <= 13 * 16 + 13);

    if (command_source == COMMAND_SOURCE_COMMAND) {
        console_variable_value_set("_cl_color", static_cast<float>(color));
        if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
            command_forward_to_server();
        }
        return;
    }

    host_client->colors = color;
    host_client->edict->v.team = static_cast<float>(bottom + 1);

    // send notification to all clients
    message_byte_write(&server.reliable_datagram, SERVER_TO_CLIENT_UPDATE_COLORS);
    message_byte_write(&server.reliable_datagram, host_client - server_static.clients);
    message_byte_write(&server.reliable_datagram, host_client->colors);
}

/*
==================
host_kill_command
==================
*/
void host_kill_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    assert_true(server_player != nullptr);
    if (server_player->v.health <= 0) {
        server_client_printf("Can't suicide -- allready dead!\n");
        return;
    }

    progs_global_variables->time = static_cast<float>(server.time);
    progs_global_variables->self = edict_to_progs(server_player);
    progs_program_execute(progs_global_variables->ClientKill);
}

/*
==================
host_pause_command
==================
*/
void host_pause_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }
    if (!static_cast<bool>(pausable.value)) {
        server_client_printf("Pause not allowed.\n");
    } else {
        server.paused ^= 1;

        if (server.paused) {
            server_broadcast_printf(
                "%s paused the game\n", progs_string_get(server_player->v.netname)
            );
        } else {
            server_broadcast_printf(
                "%s unpaused the game\n", progs_string_get(server_player->v.netname)
            );
        }

        // send notification to all clients
        message_byte_write(&server.reliable_datagram, SERVER_TO_CLIENT_SET_PAUSE);
        message_byte_write(&server.reliable_datagram, static_cast<int32_t>(server.paused));
        assert_true(static_cast<int>(server.paused) == 0 || static_cast<int>(server.paused) == 1);
    }
}

//===========================================================================

/*
==================
host_spawn_prepare_command
==================
*/
void host_spawn_prepare_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        console_printf("prespawn is not valid from the console\n");
        return;
    }

    if (host_client->spawned) {
        console_printf("prespawn not valid -- allready spawned\n");
        return;
    }

    sized_buffer_write(&host_client->message, server.signon.data, server.signon.size_current);
    message_byte_write(&host_client->message, SERVER_TO_CLIENT_SIGNON_NUMBER);
    message_byte_write(&host_client->message, 2);
    host_client->send_signon = true;
    assert_true(host_client->message.size_current <= host_client->message.size_max);
}

// Runs the entrance script of a client that is not from a loaded game.
// Returns false if an error is pending.
[[nodiscard]] static bool host_spawn_client_enter(void) {
    assert_true(host_client != nullptr);
    assert_true(server_player != nullptr);
    // set up the edict
    edict_t *edict = host_client->edict;

    // the result is the destination pointer
    (void)memset(&edict->v, 0, static_cast<size_t>(progs->entity_fields * 4));
    edict->v.colormap = static_cast<float>(edict_to_number(edict));
    edict->v.team = static_cast<float>((host_client->colors & 15) + 1);
    edict->v.netname = host_client->name - progs_strings;

    // copy spawn parms out of the server_client_t

    for (int32_t i = 0; i < SPAWN_PARAMETERS_COUNT; i++) {
        // parm1 to parm16 are consecutive floats in the progs.dat globals layout.
        // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
        (&progs_global_variables->parm1)[i] = host_client->spawn_parameters[i];
    }

    // call the spawn function

    progs_global_variables->time = static_cast<float>(server.time);
    progs_global_variables->self = edict_to_progs(server_player);
    progs_program_execute(progs_global_variables->ClientConnect);
    if (host_error_state.pending) {
        return false;
    }

    if ((system_float_time() - host_client->network_connection->connect_time) <= server.time) {
        system_printf("%s entered the game\n", host_client->name);
    }

    progs_program_execute(progs_global_variables->PutClientInServer);
    return !host_error_state.pending;
}

// Sends the host client the statistics that the level starts with.
static void host_spawn_statistics_send(void) {
    assert_true(host_client != nullptr);
    assert_true(progs_global_variables != nullptr);
    message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_STAT);
    message_byte_write(&host_client->message, STATISTIC_TOTAL_SECRETS);
    message_long_write(
        &host_client->message, static_cast<int32_t>(progs_global_variables->total_secrets)
    );

    message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_STAT);
    message_byte_write(&host_client->message, STATISTIC_TOTAL_MONSTERS);
    message_long_write(
        &host_client->message, static_cast<int32_t>(progs_global_variables->total_monsters)
    );

    message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_STAT);
    message_byte_write(&host_client->message, STATISTIC_SECRETS);
    message_long_write(
        &host_client->message, static_cast<int32_t>(progs_global_variables->found_secrets)
    );

    message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_STAT);
    message_byte_write(&host_client->message, STATISTIC_MONSTERS);
    message_long_write(
        &host_client->message, static_cast<int32_t>(progs_global_variables->killed_monsters)
    );
}

// Sends the host client every client's name, frags and colors.
static void host_spawn_clients_send(void) {
    assert_true(host_client != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    server_client_t *client = server_static.clients;
    for (int32_t i = 0; i < server_static.clients_max; i++, client++) {
        message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_NAME);
        message_byte_write(&host_client->message, i);
        message_string_write(&host_client->message, client->name);
        message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_FRAGS);
        message_byte_write(&host_client->message, i);
        message_short_write(&host_client->message, client->frags_old);
        message_byte_write(&host_client->message, SERVER_TO_CLIENT_UPDATE_COLORS);
        message_byte_write(&host_client->message, i);
        message_byte_write(&host_client->message, client->colors);
    }
}

static void host_spawn_light_styles_send(void) {
    assert_true(host_client != nullptr);
    assert_true(server.active);
    // send all current light styles
    for (int32_t i = 0; i < LIGHT_STYLES_MAX; i++) {
        message_byte_write(&host_client->message, SERVER_TO_CLIENT_LIGHT_STYLE);
        message_byte_write(&host_client->message, static_cast<char>(i));
        message_string_write(&host_client->message, server.light_styles[i]);
    }
}

/*
==================
host_spawn_command
==================
*/
void host_spawn_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);

    if (command_source == COMMAND_SOURCE_COMMAND) {
        console_printf("spawn is not valid from the console\n");
        return;
    }

    if (host_client->spawned) {
        console_printf("Spawn not valid -- allready spawned\n");
        return;
    }

    // run the entrance script
    if (server.load_game) { // loaded games are fully inited allready
        // if this is the last client to be connected, unpause
        server.paused = false;
    } else if (!host_spawn_client_enter()) {
        return;
    }

    // send all current names, colors, and frag counts
    sized_buffer_clear(&host_client->message);

    // send time of update
    message_byte_write(&host_client->message, SERVER_TO_CLIENT_TIME);
    message_float_write(&host_client->message, static_cast<float>(server.time));

    host_spawn_clients_send();

    host_spawn_light_styles_send();

    //
    // send some stats
    //
    host_spawn_statistics_send();

    //
    // send a fixangle
    // Never send a roll angle, because savegames can catch the server
    // in a state where it is expecting the client to correct the angle
    // and it won't happen if the game was just loaded, so you wind up
    // with a permanent head tilt
    edict_t *edict = edict_from_number(1 + (host_client - server_static.clients));
    message_byte_write(&host_client->message, SERVER_TO_CLIENT_SET_ANGLE);
    for (int32_t i = 0; i < 2; i++) {
        message_angle_write(&host_client->message, edict->v.angles[i]);
    }
    message_angle_write(&host_client->message, 0);

    server_client_data_to_message_write(server_player, &host_client->message);

    message_byte_write(&host_client->message, SERVER_TO_CLIENT_SIGNON_NUMBER);
    message_byte_write(&host_client->message, 3);
    host_client->send_signon = true;
    assert_true(host_client->message.size_current <= host_client->message.size_max);
}

/*
==================
host_begin_command
==================
*/
void host_begin_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);
    if (command_source == COMMAND_SOURCE_COMMAND) {
        console_printf("begin is not valid from the console\n");
        return;
    }

    host_client->spawned = true;
    assert_true(host_client->active);
}

//===========================================================================

// Finds the client the kick command names, as the index into the clients.
// Returns clients_max if there is none.  *by_number says it was named "#n".
[[nodiscard]] static int32_t host_kick_target_find(bool *by_number) {
    assert_true(by_number != nullptr);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    int32_t i;
    if (command_argument_count_get() > 2 && string_compare(command_argument_get(1), "#") == 0) {
        i = static_cast<int32_t>(string_to_float(command_argument_get(2)) - 1);
        if (i < 0 || i >= server_static.clients_max) {
            return server_static.clients_max;
        }
        if (!server_static.clients[i].active) {
            return server_static.clients_max;
        }
        host_client = &server_static.clients[i];
        *by_number = true;
    } else {
        for (i = 0, host_client = server_static.clients; i < server_static.clients_max;
             i++, host_client++) {
            if (!host_client->active) {
                continue;
            }
            if (string_compare_case_insensitive(host_client->name, command_argument_get(1)) == 0) {
                break;
            }
        }
    }
    return i;
}

// The reason text after the name or number in the kick command.
[[nodiscard]] static const char *host_kick_message_get(bool by_number) {
    assert_true(command_argument_count_get() > 2);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    const char *message = token_parse(command_arguments_get());
    if (by_number) {
        message++; // skip the #
        // skip white space
        for (int32_t skipped = 0; loop_iteration_check(*message == ' ', skipped, TEXT_LENGTH_MAX);
             skipped++, message++) {
        }
        message += string_length(command_argument_get(2)); // skip the number
    }
    for (int32_t skipped = 0; loop_iteration_check(*message == ' ', skipped, TEXT_LENGTH_MAX);
         skipped++, message++) {
    }
    return message;
}

/*
==================
host_kick_command

Kicks a user off of the server
==================
*/
void host_kick_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    const char *kicker_name;
    const char *message = NULL;
    bool by_number = false;

    if (command_source == COMMAND_SOURCE_COMMAND) {
        if (!server.active) {
            command_forward_to_server();
            return;
        }
    } else if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
        return;
    }

    server_client_t *save = host_client;

    int32_t i = host_kick_target_find(&by_number);
    if (i >= server_static.clients_max && host_client == save) {
        return;
    }

    if (i < server_static.clients_max) {
        if (command_source == COMMAND_SOURCE_COMMAND) {
            if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
                kicker_name = "Console";
            } else {
                kicker_name = client_name.string;
            }
        } else {
            kicker_name = save->name;
        }

        // can't kick yourself!
        if (host_client == save) {
            return;
        }

        if (command_argument_count_get() > 2) {
            message = host_kick_message_get(by_number);
        }
        if (message) {
            server_client_printf("Kicked by %s: %s\n", kicker_name, message);
        } else {
            server_client_printf("Kicked by %s\n", kicker_name);
        }
        server_client_drop(false);
        if (host_error_state.pending) {
            return;
        }
    }

    host_client = save;
}

/*
===============================================================================

DEBUGGING TOOLS

===============================================================================
*/

static void host_give_items_add(int32_t items) {
    assert_true(server_player != nullptr);
    assert_true(items != 0);
    server_player->v.items =
        static_cast<float>(static_cast<int32_t>(server_player->v.items) | items);
}

// Gives the weapon the digit names.
static void host_give_weapon(const char *name) {
    assert_true(name != nullptr);
    assert_true(name[0] >= '0' && name[0] <= '9');
    // MED 01/04/97 added hipnotic give stuff
    if (hipnotic) {
        if (name[0] == '6') {
            if (name[1] == 'a') {
                host_give_items_add(HIPNOTIC_ITEM_PROXIMITY_GUN);
            } else {
                host_give_items_add(ITEM_GRENADE_LAUNCHER);
            }
        } else if (name[0] == '9') {
            host_give_items_add(HIPNOTIC_ITEM_LASER_CANNON);
        } else if (name[0] == '0') {
            host_give_items_add(HIPNOTIC_ITEM_MJOLNIR);
        } else if (name[0] >= '2') {
            host_give_items_add(ITEM_SHOTGUN << (name[0] - '2'));
        }
    } else {
        if (name[0] >= '2') {
            host_give_items_add(ITEM_SHOTGUN << (name[0] - '2'));
        }
    }
}

// Rogue keeps a second field per ammo type: it is set always, and the plain
// ammo too if the current weapon is on the side of the lightning gun it is for.
static void host_give_rogue_ammo(
    const char *field_name, int32_t value, bool above_lightning, float *plain_ammo
) {
    assert_true(field_name != nullptr);
    assert_true(plain_ammo != nullptr);
    progs_value_t *value_2 = edict_field_value_get(server_player, field_name);
    if (value_2) {
        value_2->float_value = static_cast<float>(value);
        if ((server_player->v.weapon > ITEM_LIGHTNING) == above_lightning) {
            *plain_ammo = static_cast<float>(value);
        }
    }
}

// Sets the ammo the letter names.
static void host_give_ammo(char kind, int32_t value_1) {
    assert_true(server_player != nullptr);
    assert_true(kind != 0);
    switch (kind) {
        case 's':
            if (rogue) {
                progs_value_t *value_2 = edict_field_value_get(server_player, "ammo_shells1");
                if (value_2) {
                    value_2->float_value = static_cast<float>(value_1);
                }
            }

            server_player->v.ammo_shells = static_cast<float>(value_1);
            break;
        case 'n':
            if (rogue) {
                host_give_rogue_ammo("ammo_nails1", value_1, false, &server_player->v.ammo_nails);
            } else {
                server_player->v.ammo_nails = static_cast<float>(value_1);
            }
            break;
        case 'l':
            if (rogue) {
                host_give_rogue_ammo(
                    "ammo_lava_nails", value_1, true, &server_player->v.ammo_nails
                );
            }
            break;
        case 'r':
            if (rogue) {
                host_give_rogue_ammo(
                    "ammo_rockets1", value_1, false, &server_player->v.ammo_rockets
                );
            } else {
                server_player->v.ammo_rockets = static_cast<float>(value_1);
            }
            break;
        case 'm':
            if (rogue) {
                host_give_rogue_ammo(
                    "ammo_multi_rockets", value_1, true, &server_player->v.ammo_rockets
                );
            }
            break;
        case 'c':
            if (rogue) {
                host_give_rogue_ammo("ammo_cells1", value_1, false, &server_player->v.ammo_cells);
            } else {
                server_player->v.ammo_cells = static_cast<float>(value_1);
            }
            break;
        case 'p':
            if (rogue) {
                host_give_rogue_ammo("ammo_plasma", value_1, true, &server_player->v.ammo_cells);
            }
            break;
        default:
            break;
    }
}

/*
==================
host_give_command
==================
*/
void host_give_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_source == COMMAND_SOURCE_COMMAND || host_client != nullptr);

    if (command_source == COMMAND_SOURCE_COMMAND) {
        command_forward_to_server();
        return;
    }

    if (static_cast<bool>(progs_global_variables->deathmatch) && !host_client->privileged) {
        return;
    }

    char *name = command_argument_get(1);
    int32_t value_1 = string_decimal_to_integer(command_argument_get(2));
    assert_true(name != nullptr);
    assert_true(server_player != nullptr);

    if (name[0] >= '0' && name[0] <= '9') {
        host_give_weapon(name);
    } else if (name[0] == 'h') {
        server_player->v.health = static_cast<float>(value_1);
    } else {
        host_give_ammo(name[0], value_1);
    }
}

[[nodiscard]] static edict_t *view_thing_find(void) {
    int32_t i;
    edict_t *edict;

    assert_true(server.edicts_count >= 0);
    assert_true(server.edicts_count <= EDICTS_MAX);
    for (i = 0; i < server.edicts_count; i++) {
        edict = edict_from_number(i);
        if (!strcmp(progs_string_get(edict->v.classname), "viewthing")) {
            return edict;
        }
    }
    console_printf("No viewthing on map\n");
    assert_true(i == server.edicts_count);
    return NULL;
}

/*
==================
host_view_model_command
==================
*/
void host_view_model_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.edicts_count <= EDICTS_MAX);

    edict_t *edict;
    model_t *model;

    edict = view_thing_find();
    if (!edict) {
        return;
    }

    model = model_for_name(command_argument_get(1), false);
    if (!model) {
        console_printf("Can't load %s\n", command_argument_get(1));
        return;
    }

    assert_true(static_cast<int32_t>(edict->v.modelindex) >= 0);
    assert_true(
        static_cast<int32_t>(edict->v.modelindex) < array_count(client_state.model_precache)
    );
    edict->v.frame = 0;
    client_state.model_precache[static_cast<int32_t>(edict->v.modelindex)] = model;
}

/*
==================
host_view_frame_command
==================
*/
void host_view_frame_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.edicts_count <= EDICTS_MAX);

    edict_t *edict;
    int32_t frame;
    model_t *model;

    edict = view_thing_find();
    if (!edict) {
        return;
    }
    assert_true((static_cast<int32_t>(edict->v.modelindex)) >= 0);
    assert_true(
        (static_cast<int32_t>(edict->v.modelindex)) < array_count(client_state.model_precache)
    );
    model = client_state.model_precache[static_cast<int32_t>(edict->v.modelindex)];
    assert_true(model != nullptr);

    frame = string_decimal_to_integer(command_argument_get(1));
    if (frame >= model->frames_count) {
        frame = model->frames_count - 1;
    }

    edict->v.frame = static_cast<float>(frame);
}

static void frame_name_print(model_t *model, int32_t frame) {
    assert_true(model != nullptr);
    assert_true(frame >= 0);

    alias_header_t *header;
    alias_frame_description_memory_t *frame_description;

    header = static_cast<alias_header_t *>(model_extra_data(model));
    if (!header) {
        return;
    }
    frame_description = &header->frames[frame];

    console_printf("frame %i: %s\n", frame, frame_description->name);
}

/*
==================
host_view_next_command
==================
*/
void host_view_next_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.edicts_count <= EDICTS_MAX);

    edict_t *edict;
    model_t *model;

    edict = view_thing_find();
    if (!edict) {
        return;
    }
    assert_true((static_cast<int32_t>(edict->v.modelindex)) >= 0);
    assert_true(
        (static_cast<int32_t>(edict->v.modelindex)) < array_count(client_state.model_precache)
    );
    model = client_state.model_precache[static_cast<int32_t>(edict->v.modelindex)];

    edict->v.frame = edict->v.frame + 1;
    if (edict->v.frame >= static_cast<float>(model->frames_count)) {
        edict->v.frame = static_cast<float>(model->frames_count - 1);
    }

    frame_name_print(model, static_cast<int32_t>(edict->v.frame));
}

/*
==================
host_view_previous_command
==================
*/
void host_view_previous_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(server.edicts_count <= EDICTS_MAX);

    edict_t *edict;
    model_t *model;

    edict = view_thing_find();
    if (!edict) {
        return;
    }

    assert_true((static_cast<int32_t>(edict->v.modelindex)) >= 0);
    assert_true(
        (static_cast<int32_t>(edict->v.modelindex)) < array_count(client_state.model_precache)
    );
    model = client_state.model_precache[static_cast<int32_t>(edict->v.modelindex)];

    edict->v.frame = edict->v.frame - 1;
    if (edict->v.frame < 0) {
        edict->v.frame = 0;
    }

    frame_name_print(model, static_cast<int32_t>(edict->v.frame));
}

/*
===============================================================================

DEMO LOOP CONTROL

===============================================================================
*/

/*
==================
host_demos_start_command
==================
*/
void host_demos_start_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(command_argument_count_get() <= COMMAND_ARGUMENTS_COUNT_MAX);
    int32_t i;
    int32_t character;

    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        if (!server.active) {
            command_buffer_text_add("map start\n");
        }
        return;
    }

    character = command_argument_count_get() - 1;
    if (character > DEMOS_MAX) {
        console_printf("Max %i demos in demoloop\n", DEMOS_MAX);
        character = DEMOS_MAX;
    }
    console_printf("%i demo(s) in loop\n", character);

    assert_true(character <= DEMOS_MAX);
    // the result is the destination pointer
    for (i = 1; i < character + 1; i++) {
        assert_true((i - 1) >= 0);
        assert_true((i - 1) < array_count(client_static.demos));
        (void)strncpy(
            client_static.demos[i - 1], command_argument_get(i), sizeof(client_static.demos[0]) - 1
        );
    }

    if (!server.active && client_static.demo_number != -1 && !client_static.demo_playback) {
        client_static.demo_number = 0;
        client_demo_next();
    } else {
        client_static.demo_number = -1;
    }
}

/*
==================
host_demos_command

Return to looping demos
==================
*/
void host_demos_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return;
    }
    if (client_static.demo_number == -1) {
        client_static.demo_number = 1;
    }
    client_disconnect_command();
    if (host_error_state.pending) {
        return;
    }
    client_demo_next();
}

/*
==================
host_demo_stop_command

Return to looping demos
==================
*/
void host_demo_stop_command(void) {
    assert_true(command_argument_count_get() >= 1);
    assert_true(!host_error_state.pending);
    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return;
    }
    if (!client_static.demo_playback) {
        return;
    }
    client_playback_stop();
    client_disconnect();
}

//=============================================================================

/*
==================
host_commands_initialize
==================
*/
void host_commands_initialize(void) {
    assert_true(!host_initialized);
    assert_true(command_text.data != nullptr);
    command_add("status", COMMAND_HOST_STATUS_COMMAND);
    command_add("quit", COMMAND_HOST_QUIT_COMMAND);
    command_add("god", COMMAND_HOST_GOD_COMMAND);
    command_add("notarget", COMMAND_HOST_NO_TARGET_COMMAND);
    command_add("fly", COMMAND_HOST_FLY_COMMAND);
    command_add("map", COMMAND_HOST_MAP_COMMAND);
    command_add("restart", COMMAND_HOST_RESTART_COMMAND);
    command_add("changelevel", COMMAND_HOST_LEVEL_CHANGE_COMMAND);
    command_add("connect", COMMAND_HOST_CONNECT_COMMAND);
    command_add("reconnect", COMMAND_HOST_RECONNECT_COMMAND);
    command_add("name", COMMAND_HOST_NAME_COMMAND);
    command_add("noclip", COMMAND_HOST_NOCLIP_COMMAND);
    command_add("version", COMMAND_HOST_VERSION_COMMAND);
    command_add("say", COMMAND_HOST_SAY_COMMAND);
    command_add("say_team", COMMAND_HOST_SAY_TEAM_COMMAND);
    command_add("tell", COMMAND_HOST_TELL_COMMAND);
    command_add("color", COMMAND_HOST_COLOR_COMMAND);
    command_add("kill", COMMAND_HOST_KILL_COMMAND);
    command_add("pause", COMMAND_HOST_PAUSE_COMMAND);
    command_add("spawn", COMMAND_HOST_SPAWN_COMMAND);
    command_add("begin", COMMAND_HOST_BEGIN_COMMAND);
    command_add("prespawn", COMMAND_HOST_SPAWN_PREPARE_COMMAND);
    command_add("kick", COMMAND_HOST_KICK_COMMAND);
    command_add("ping", COMMAND_HOST_PING_COMMAND);
    command_add("load", COMMAND_HOST_GAME_LOAD_COMMAND);
    command_add("save", COMMAND_HOST_SAVE_GAME_COMMAND);
    command_add("give", COMMAND_HOST_GIVE_COMMAND);

    command_add("startdemos", COMMAND_HOST_DEMOS_START_COMMAND);
    command_add("demos", COMMAND_HOST_DEMOS_COMMAND);
    command_add("stopdemo", COMMAND_HOST_DEMO_STOP_COMMAND);

    command_add("viewmodel", COMMAND_HOST_VIEW_MODEL_COMMAND);
    command_add("viewframe", COMMAND_HOST_VIEW_FRAME_COMMAND);
    command_add("viewnext", COMMAND_HOST_VIEW_NEXT_COMMAND);
    command_add("viewprev", COMMAND_HOST_VIEW_PREVIOUS_COMMAND);

    command_add("mcache", COMMAND_MODEL_PRINT);
    assert_true(command_exists("mcache"));
    assert_true(command_exists("status"));
}
