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
// client_parse.cpp  -- parse a message received from the server

#include "quake_definitions.h"
#include "loop_bound.h"

static const char *server_connectionless_strings[] = {
    "svc_bad",
    "svc_nop",
    "svc_disconnect",
    "svc_updatestat",
    "svc_version",   // [long] server version
    "svc_setview",   // [short] entity number
    "svc_sound",     // <see code>
    "svc_time",      // [float] server time
    "svc_print",     // [string] null terminated string
    "svc_stufftext", // [string] stuffed into client's console buffer
                     // the string should be \n terminated
    "svc_setangle",  // [vec3] set the view angle to this absolute value

    "svc_serverdata",   // [long] version ...
    "svc_lightstyle",   // [byte] [string]
    "svc_updatename",   // [byte] [string]
    "svc_updatefrags",  // [byte] [short]
    "svc_clientdata",   // <shortbits + data>
    "svc_stopsound",    // <see code>
    "svc_updatecolors", // [byte] [byte]
    "svc_particle",     // [vec3] <variable>
    "svc_damage",       // [byte] impact [byte] blood [vec3] from

    "svc_spawnstatic",
    "OBSOLETE svc_spawnbinary",
    "svc_spawnbaseline",

    "svc_temp_entity", // <variable>
    "svc_setpause",
    "svc_signonnum",
    "svc_centerprint",
    "svc_killedmonster",
    "svc_foundsecret",
    "svc_spawnstaticsound",
    "svc_intermission",
    "svc_finale",

    "svc_cdtrack",
    "svc_sellscreen",

    "svc_smallkick",
    "svc_bigkick",

    "svc_updateping",
    "svc_updateentertime",

    "svc_updatestatlong",
    "svc_muzzleflash",
    "svc_updateuserinfo",
    "svc_download",
    "svc_playerinfo",
    "svc_nails",
    "svc_choke",
    "svc_modellist",
    "svc_soundlist",
    "svc_packetentities",
    "svc_deltapacketentities",
    "svc_maxspeed",
    "svc_entgravity",

    "svc_setinfo",
    "svc_serverinfo",
    "svc_updatepl",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL",
    "NEW PROTOCOL"
};

static int32_t parse_count_model_old;
int32_t parse_count_model;
double parse_count_time;

int32_t client_spike_index, client_player_index, client_flag_index;

//=============================================================================

int32_t packet_latency[NETWORK_TIMINGS];

int32_t client_network_calculate(void) {
    assert_true(client_static.network_channel.outgoing_sequence >= 0);
    assert_true(UPDATE_BACKUP <= NETWORK_TIMINGS);
    int32_t first;
    int32_t i;
    frame_t *frame;
    int32_t lost;

    for (int32_t step = 0; step < UPDATE_BACKUP; step++) {
        i = client_static.network_channel.outgoing_sequence - UPDATE_BACKUP + 1 + step;
        frame = &client_state.frames[i & UPDATE_MASK];
        if (frame->reply_state == frame_t::FRAME_NO_REPLY) {
            packet_latency[i & NETWORK_TIMINGS_MASK] = 9999; // dropped
        } else if (frame->reply_state == frame_t::FRAME_CHOKED) {
            packet_latency[i & NETWORK_TIMINGS_MASK] = 10000; // choked
        } else if (frame->invalid) {
            packet_latency[i & NETWORK_TIMINGS_MASK] = 9998; // invalid delta
        } else {
            packet_latency[i & NETWORK_TIMINGS_MASK] =
                static_cast<int32_t>((frame->received_time - frame->sent_time) * 20);
        }
    }

    lost = 0;
    for (first = 0; first < NETWORK_TIMINGS; first++) {
        i = (client_static.network_channel.outgoing_sequence - first) & NETWORK_TIMINGS_MASK;
        if (packet_latency[i] == 9999) {
            lost++;
        }
    }
    assert_true(lost >= 0 && lost <= NETWORK_TIMINGS);
    const int32_t loss_percentage = lost * 100 / NETWORK_TIMINGS;
    assert_true(loss_percentage >= 0 && loss_percentage <= 100);
    return loss_percentage;
}

//=============================================================================

/*
===============
client_file_download_check

Returns true if the file exists, otherwise it attempts
to start a download from the server.
===============
*/
bool client_file_download_check(char *file_name) {
    assert_true(file_name != nullptr);
    assert_true(client_static.download_number >= 0);
    FILE *file;

    if (strstr(file_name, "..")) {
        console_printf("Refusing to download a path with ..\n");
        return true;
    }

    file = file_open_stdio(file_name).file;
    if (file) { // it exists, no need to download
        file_close(file);
        return true;
    }

    //ZOID - can't download when recording
    if (client_static.demo_recording) {
        console_printf("Unable to download %s in record mode.\n", client_static.download_name);
        return true;
    }
    //ZOID - can't download when playback
    if (client_static.demo_playback) {
        return true;
    }

    string_copy(client_static.download_name, file_name);
    console_printf("Downloading %s...\n", client_static.download_name);

    // download to a temp name, and only rename
    // to the real name when done, so if interrupted
    // a runt file wont be left
    path_extension_strip(client_static.download_name, client_static.download_temporary_name);
    string_append(client_static.download_temporary_name, ".tmp");

    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    message_string_write(
        &client_static.network_channel.message,
        string_format_temporary("download %s", client_static.download_name)
    );

    client_static.download_number++;

    return false;
}

/*
loads every model the server listed; false when one is missing and the client disconnected
*/
[[nodiscard]] static bool models_precache(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(MODELS_MAX > 1);
    for (int32_t i = 1; i < MODELS_MAX; i++) {
        if (!client_state.model_name[i][0]) {
            break;
        }

        client_state.model_precache[i] = model_for_name(client_state.model_name[i], false);

        if (!client_state.model_precache[i]) {
            console_printf(
                "\nThe required model file '%s' could not be found or downloaded.\n\n",
                client_state.model_name[i]
            );
            console_printf(
                "You may need to download or purchase a %s client "
                "pack in order to play on this server.\n\n",
                game_directory_file
            );
            client_disconnect();
            return false;
        }
    }

    return true;
}

/*
=================
model_download_next
=================
*/
static void model_download_next(void) {
    assert_true(client_static.download_number >= 0 && client_static.download_number <= MODELS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    char *string;

    if (client_static.download_number == 0) {
        console_printf("Checking models...\n");
        client_static.download_number = 1;
    }

    client_static.download_type = DOWNLOAD_TYPE_MODEL;
    for (int32_t iteration = 0; loop_iteration_check(
             client_static.download_number < MODELS_MAX &&
                 client_state.model_name[client_static.download_number][0] != 0,
             iteration,
             MODELS_MAX
         );
         iteration++, client_static.download_number++) {
        string = client_state.model_name[client_static.download_number];
        if (string[0] == '*') {
            continue; // inline brush model
        }
        if (!client_file_download_check(string)) {
            return; // started a download
        }
    }

    if (!models_precache()) {
        return;
    }

    // all done
    client_state.world_model = client_state.model_precache[1];
    if (client_state.world_model == nullptr) {
        host_game_end("Server sent no world model");
        return;
    }
    render_map_new();
    hunk_check(); // make sure nothing is hurt

    // done with modellist, request first of static signon messages
    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    //	message_string_write (&client_static.network_channel.message, va("prespawn %i 0 %i", client_state.server_count, client_state.worldmodel->checksum2));
    message_string_write(
        &client_static.network_channel.message,
        string_format_temporary(
            "prespawn %i 0 %i", client_state.server_count, client_state.world_model->check_sum_2
        )
    );
}

/*
=================
sound_download_next
=================
*/
static void sound_download_next(void) {
    assert_true(client_static.download_number >= 0 && client_static.download_number <= SOUNDS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    char *string;
    int32_t i;

    if (client_static.download_number == 0) {
        console_printf("Checking sounds...\n");
        client_static.download_number = 1;
    }

    client_static.download_type = DOWNLOAD_TYPE_SOUND;
    for (int32_t iteration = 0; loop_iteration_check(
             client_static.download_number < SOUNDS_MAX &&
                 client_state.sound_name[client_static.download_number][0] != 0,
             iteration,
             SOUNDS_MAX
         );
         iteration++, client_static.download_number++) {
        string = client_state.sound_name[client_static.download_number];
        if (!client_file_download_check(string_format_temporary("sound/%s", string))) {
            return; // started a download
        }
    }

    for (i = 1; i < SOUNDS_MAX; i++) {
        if (!client_state.sound_name[i][0]) {
            break;
        }
        client_state.sound_precache[i] = sound_effect_precache(client_state.sound_name[i]);
    }

    // done with sounds, request models now
    memory_set(
        static_cast<void *>(client_state.model_precache), 0, sizeof(client_state.model_precache)
    );
    client_player_index = -1;
    client_spike_index = -1;
    client_flag_index = -1;
    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    //	message_string_write (&client_static.network_channel.message, va("modellist %i 0", client_state.server_count));
    message_string_write(
        &client_static.network_channel.message,
        string_format_temporary("modellist %i %i", client_state.server_count, 0)
    );
}

/*
======================
client_request_next_download
======================
*/
static void client_request_next_download(void) {
    assert_true(client_static.download_number >= 0);
    assert_true(client_static.download_type <= DOWNLOAD_TYPE_SINGLE);
    switch (client_static.download_type) {
        case DOWNLOAD_TYPE_SINGLE:
            break;
        case DOWNLOAD_TYPE_SKIN:
            skin_download_next();
            break;
        case DOWNLOAD_TYPE_MODEL:
            model_download_next();
            break;
        case DOWNLOAD_TYPE_SOUND:
            sound_download_next();
            break;
        case DOWNLOAD_TYPE_NONE:
        default:
            console_debug_printf("Unknown download type.\n");
    }
}

/*
opens the download target file; false when it could not be created (the next download is requested)
*/
[[nodiscard]] static bool client_download_file_open(int32_t size) {
    assert_true(client_static.download == nullptr);
    assert_true(size >= 0);
    char name[1024];
    if (strncmp(client_static.download_temporary_name, "skins/", 6) != 0) {
        string_format(name, "%s/%s", file_game_directory, client_static.download_temporary_name);
    } else {
        string_format(name, "qw/%s", client_static.download_temporary_name);
    }

    path_create(name);

    client_static.download = fopen(name, "wb");
    if (!client_static.download) {
        message_read_position += size;
        console_printf("Failed to open %s\n", client_static.download_temporary_name);
        client_request_next_download();
        return false;
    }
    return true;
}

/*
closes the finished download, renames it to its final name and asks for the next file
*/
static void client_download_finish(void) {
    assert_true(client_static.download != nullptr);
    assert_true(client_static.download_percent >= 0);
    char node_old[OPERATING_SYSTEM_PATH_MAX];
    char node_new[OPERATING_SYSTEM_PATH_MAX];

    file_close(client_static.download);

    // rename the temp file to it's final name
    if (strcmp(client_static.download_temporary_name, client_static.download_name) != 0) {
        if (strncmp(client_static.download_temporary_name, "skins/", 6) != 0) {
            string_format(
                node_old, "%s/%s", file_game_directory, client_static.download_temporary_name
            );
            string_format(node_new, "%s/%s", file_game_directory, client_static.download_name);
        } else {
            string_format(node_old, "qw/%s", client_static.download_temporary_name);
            string_format(node_new, "qw/%s", client_static.download_name);
        }
        int32_t result = rename(node_old, node_new);
        if (result) {
            console_printf("failed to rename.\n");
        }
    }

    client_static.download = NULL;
    client_static.download_percent = 0;

    // get another file if needed

    client_request_next_download();
}

/*
=====================
client_download_parse

A download message has been received from the server
=====================
*/
static void client_download_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.download_number >= 0);
    int32_t size;
    int32_t percent;

    // read the data
    size = message_short_read();
    percent = message_byte_read();

    if (client_static.demo_playback) {
        if (size > 0) {
            message_read_position += size;
        }
        return; // not in demo playback
    }

    if (size == -1) {
        console_printf("File not found.\n");
        if (client_static.download) {
            console_printf("cls.download shouldn't have been set\n");
            file_close(client_static.download);
            client_static.download = NULL;
        }
        client_request_next_download();
        return;
    }

    if (!client_static.download && !client_download_file_open(size)) {
        return;
    }

    assert_true(size >= 0 && size <= network_message.size_current - message_read_position);
    file_write(
        network_message.data + message_read_position,
        1,
        static_cast<size_t>(size),
        client_static.download
    );
    message_read_position += size;

    if (percent != 100) {
        // change display routines by zoid
        // request next block
        client_static.download_percent = percent;

        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        sized_buffer_print(&client_static.network_channel.message, "nextdl");
    } else {
        client_download_finish();
    }
}

// the file being uploaded (a remote screenshot): one fixed buffer, and the
// pointer says whether an upload is active
constexpr int32_t UPLOAD_SIZE_MAX = 1 << 20;
static uint8_t upload_buffer[UPLOAD_SIZE_MAX];
static uint8_t *upload_data;
static int32_t upload_position;
static int32_t upload_size;

void client_upload_next(void) {
    assert_true(upload_size >= 0 && upload_size <= UPLOAD_SIZE_MAX);
    assert_true(upload_position >= 0 && upload_position <= upload_size);
    uint8_t buffer[1024];
    int32_t result;
    int32_t percent;
    int32_t size;

    if (!upload_data) {
        return;
    }

    result = upload_size - upload_position;
    if (result > 768) {
        result = 768;
    }
    assert_true(result >= 0 && result <= static_cast<int32_t>(sizeof(buffer)));
    memory_copy(buffer, upload_data + upload_position, static_cast<size_t>(result));
    message_byte_write(&client_static.network_channel.message, CLIENT_COMMAND_UPLOAD);
    message_short_write(&client_static.network_channel.message, result);

    upload_position += result;
    size = upload_size;
    if (!size) {
        size = 1;
    }
    percent = upload_position * 100 / size;
    message_byte_write(&client_static.network_channel.message, percent);
    sized_buffer_write(&client_static.network_channel.message, buffer, result);

    console_debug_printf("UPLOAD: %6d: %d written\n", upload_position - result, result);

    if (upload_position != upload_size) {
        return;
    }

    console_printf("Upload completed\n");

    upload_data = nullptr;
    upload_position = upload_size = 0;
}

void client_upload_start(uint8_t *data, int32_t size) {
    assert_true(upload_data == nullptr || upload_data == upload_buffer);
    assert_true(data != nullptr);
    if (client_static.state < CLIENT_CONNECTION_STATE_ON_SERVER) {
        return; // gotta be connected
    }

    if (size < 0 || size > UPLOAD_SIZE_MAX) {
        console_printf("Upload of %d bytes is too large\n", size);
        return;
    }

    console_debug_printf("Upload starting of %d...\n", size);

    // a new upload overrides the active one
    upload_data = upload_buffer;
    memory_copy(upload_data, data, static_cast<size_t>(size));
    upload_size = size;
    upload_position = 0;

    client_upload_next();
}

bool client_upload_is_active(void) {
    assert_true(upload_data == nullptr || upload_data == upload_buffer);
    assert_true(upload_position >= 0 && upload_position <= upload_size);
    return upload_data != nullptr;
}

void client_upload_stop(void) {
    assert_true(upload_data == nullptr || upload_data == upload_buffer);
    assert_true(upload_position >= 0 && upload_position <= upload_size);
    upload_data = NULL;
}

/*
=====================================================================

  SERVER CONNECTING MESSAGES

=====================================================================
*/

/*
reads the game directory name, saving the config and running the new directory's config when it changes
*/
static void client_server_data_game_directory_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    char *string = message_string_read();

    bool compare_flag = false;
    if (strcasecmp(game_directory_file, string) != 0) {
        // save current config
        host_configuration_write();
        compare_flag = true;
    }

    game_directory_set(string);

    //ZOID--run the autoexec.cfg in the gamedir
    //if it exists
    if (compare_flag) {
        char file_name[OPERATING_SYSTEM_PATH_MAX];
        string_format(file_name, "%s/%s", file_game_directory, "config.cfg");
        FILE *file = fopen(file_name, "r");
        if (file != NULL) {
            file_close(file);
            command_buffer_text_add("cl_warncmd 0\n");
            command_buffer_text_add("exec config.cfg\n");
            command_buffer_text_add("exec frontend.cfg\n");
            command_buffer_text_add("cl_warncmd 1\n");
        }
    }
}

static void client_move_variables_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    // get the movevars
    move_variables.gravity = message_float_read();
    move_variables.stop_speed = message_float_read();
    move_variables.speed_max = message_float_read();
    move_variables.spectator_speed_max = message_float_read();
    move_variables.accelerate = message_float_read();
    move_variables.air_accelerate = message_float_read();
    move_variables.water_accelerate = message_float_read();
    move_variables.friction = message_float_read();
    move_variables.water_friction = message_float_read();
    move_variables.entity_gravity = message_float_read();
}

/*
==================
client_server_data_parse
==================
*/
static void client_server_data_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    console_debug_printf("Serverdata packet received.\n");
    client_state_clear(); // wipe the client_state_t struct

    // parse protocol version number
    // allow 2.2 and 2.29 demos to play
    int32_t protocol_version = message_long_read();
    if (protocol_version != PROTOCOL_VERSION &&
        (!client_static.demo_playback ||
         (protocol_version != 26 && protocol_version != 27 && protocol_version != 28))) {
        host_game_end(
            "Server returned version %i, not %i\nYou probably need to upgrade.\nCheck "
            "http://www.quakeworld.net/",
            protocol_version,
            PROTOCOL_VERSION
        );
        return;
    }

    client_state.server_count = message_long_read();

    client_server_data_game_directory_parse();

    // parse player slot, high bit means spectator
    client_state.player_number = message_byte_read();
    if (client_state.player_number & 128) {
        client_state.spectator = true;
        client_state.player_number &= ~128;
    }

    // get the full level name
    char *string = message_string_read();
    string_copy_count(client_state.level_name, string, sizeof(client_state.level_name) - 1);

    client_move_variables_parse();

    // seperate the printfs so the server message can have a color
    console_printf(
        "\n\n\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36"
        "\36\36\36\36\36\36\36\36\37\n\n"
    );
    console_printf("%c%s\n", 2, string);

    // ask for the sound list next
    memory_set(client_state.sound_name, 0, sizeof(client_state.sound_name));
    message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
    //	message_string_write (&client_static.network_channel.message, va("soundlist %i 0", client_state.server_count));
    message_string_write(
        &client_static.network_channel.message,
        string_format_temporary("soundlist %i %i", client_state.server_count, 0)
    );

    // now waiting for downloads, etc
    client_static.state = CLIENT_CONNECTION_STATE_ON_SERVER;
}

/*
==================
client_sound_list_parse
==================
*/
static void client_sound_list_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t sounds_count;
    char *string;
    int32_t count;

    // precache sounds
    //	memset (client_state.sound_precache, 0, sizeof(client_state.sound_precache));

    sounds_count = message_byte_read();

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MESSAGE_LENGTH_MAX);
         iteration++) {
        string = message_string_read();
        if (!string[0]) {
            break;
        }
        sounds_count++;
        if (sounds_count >= SOUNDS_MAX) {
            host_game_end("Server sent too many sound_precache");
            return;
        }
        if (strlen(string) >= sizeof(client_state.sound_name[0])) {
            host_game_end("Server sent a too long sound name");
            return;
        }
        string_copy(client_state.sound_name[sounds_count], string);
    }

    assert_true(sounds_count >= 0 && sounds_count < SOUNDS_MAX);
    count = message_byte_read();

    if (count) {
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        //		message_string_write (&client_static.network_channel.message, va("soundlist %i %i", client_state.server_count, n));
        message_string_write(
            &client_static.network_channel.message,
            string_format_temporary("soundlist %i %i", client_state.server_count, count)
        );
        return;
    }

    client_static.download_number = 0;
    client_static.download_type = DOWNLOAD_TYPE_SOUND;
    sound_download_next();
}

/*
==================
client_model_list_parse
==================
*/
static void client_model_list_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t models_count;
    char *string;
    int32_t count;

    // precache models and note certain default indexes
    models_count = message_byte_read();

    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MESSAGE_LENGTH_MAX);
         iteration++) {
        string = message_string_read();
        if (!string[0]) {
            break;
        }
        models_count++;
        if (models_count >= MODELS_MAX) {
            host_game_end("Server sent too many model_precache");
            return;
        }
        if (strlen(string) >= sizeof(client_state.model_name[0])) {
            host_game_end("Server sent a too long model name");
            return;
        }
        string_copy(client_state.model_name[models_count], string);

        if (!strcmp(client_state.model_name[models_count], "progs/spike.mdl")) {
            client_spike_index = models_count;
        }
        if (!strcmp(client_state.model_name[models_count], "progs/player.mdl")) {
            client_player_index = models_count;
        }
        if (!strcmp(client_state.model_name[models_count], "progs/flag.mdl")) {
            client_flag_index = models_count;
        }
    }

    assert_true(models_count >= 0 && models_count < MODELS_MAX);
    count = message_byte_read();

    if (count) {
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        //		message_string_write (&client_static.network_channel.message, va("modellist %i %i", client_state.server_count, n));
        message_string_write(
            &client_static.network_channel.message,
            string_format_temporary("modellist %i %i", client_state.server_count, count)
        );
        return;
    }

    client_static.download_number = 0;
    client_static.download_type = DOWNLOAD_TYPE_MODEL;
    model_download_next();
}

/*
==================
client_baseline_parse
==================
*/
static void client_baseline_parse(entity_state_t *entity_state) {
    assert_true(entity_state != nullptr);
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    int32_t i;

    entity_state->model_index = message_byte_read();
    entity_state->frame = message_byte_read();
    entity_state->color_map = message_byte_read();
    entity_state->skin_number = message_byte_read();
    assert_true(
        message_bad_read ||
        (entity_state->model_index >= 0 && entity_state->model_index < MODELS_MAX)
    );
    for (i = 0; i < 3; i++) {
        entity_state->origin[i] = message_coordinate_read();
        entity_state->angles[i] = message_angle_read();
    }
}

/*
=====================
client_static_parse

Static entities are non-interactive world objects
like torches
=====================
*/
static void client_static_parse(void) {
    assert_true(
        client_state.statics_count >= 0 && client_state.statics_count <= STATIC_ENTITIES_MAX
    );
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    client_entity_t *entity;
    int32_t i;
    entity_state_t entity_state;

    client_baseline_parse(&entity_state);

    i = client_state.statics_count;
    assert_true(entity_state.model_index >= 0 && entity_state.model_index < MODELS_MAX);
    if (i >= STATIC_ENTITIES_MAX) {
        host_game_end("Too many static entities");
        return;
    }
    entity = &client_static_entities[i];
    client_state.statics_count++;

    // copy it to the current state
    entity->model = client_state.model_precache[entity_state.model_index];
    entity->frame = entity_state.frame;
    entity->color_map = video.color_map;
    entity->skin_number = entity_state.skin_number;

    vector_copy(entity_state.origin, entity->origin);
    vector_copy(entity_state.angles, entity->angles);

    render_entity_fragments_add(entity);
}

/*
===================
client_static_sound_parse
===================
*/
static void client_static_sound_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    vector_3_t origin;
    int32_t sound_number;
    int32_t volume;
    int32_t attenuation;
    int32_t i;

    for (i = 0; i < 3; i++) {
        origin[i] = message_coordinate_read();
    }
    sound_number = message_byte_read();
    volume = message_byte_read();
    attenuation = message_byte_read();
    assert_true(sound_number >= 0 && sound_number < SOUNDS_MAX);

    sound_static_start(
        client_state.sound_precache[sound_number],
        origin,
        static_cast<float>(volume),
        static_cast<float>(attenuation)
    );
}

/*
=====================================================================

ACTION MESSAGES

=====================================================================
*/

/*
==================
client_start_sound_packet_parse
==================
*/
static void client_start_sound_packet_parse(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    vector_3_t position;
    int32_t channel;
    int32_t entity;
    int32_t sound_number;
    int32_t volume;
    float attenuation;
    int32_t i;

    channel = message_short_read();

    if (channel & SOUND_VOLUME) {
        volume = message_byte_read();
    } else {
        volume = DEFAULT_SOUND_PACKET_VOLUME;
    }

    if (channel & SOUND_ATTENUATION) {
        attenuation = static_cast<float>(message_byte_read() / 64.0);
    } else {
        attenuation = DEFAULT_SOUND_PACKET_ATTENUATION;
    }

    sound_number = message_byte_read();

    for (i = 0; i < 3; i++) {
        position[i] = message_coordinate_read();
    }

    entity = (channel >> 3) & 1023;
    channel &= 7;
    if (sound_number < 0 || sound_number >= SOUNDS_MAX) {
        message_bad_read = true; // a truncated or corrupt packet: parsing stops with an error
        return;
    }

    if (entity > EDICTS_MAX) {
        host_game_end("CL_ParseStartSoundPacket: ent = %i", entity);
        return;
    }

    sound_start(
        entity,
        channel,
        client_state.sound_precache[sound_number],
        position,
        static_cast<float>(volume / 255.0),
        attenuation
    );
}

/*
==================
client_data_parse

Server information pertaining to this client only, sent every frame
==================
*/
static void client_data_parse(void) {
    assert_true(client_static.network_channel.incoming_acknowledged >= 0);
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    int32_t i;
    float latency;
    frame_t *frame;

    // calculate simulated time of message
    parse_count_model_old = parse_count_model;

    i = client_static.network_channel.incoming_acknowledged;
    client_state.parse_count = i;
    i &= UPDATE_MASK;
    parse_count_model = i;
    frame = &client_state.frames[i];
    parse_count_time = client_state.frames[i].sent_time;

    assert_true(i >= 0 && i < UPDATE_BACKUP);
    frame->reply_state = frame_t::FRAME_RECEIVED;
    frame->received_time = real_time;

    // calculate latency
    latency = static_cast<float>(frame->received_time - frame->sent_time);

    if (latency < 0 || static_cast<double>(latency) > 1.0) {
        //		console_printf ("Odd latency: %5.2f\n", latency);
    } else {
        // drift the average latency towards the observed latency
        if (latency < client_static.latency) {
            client_static.latency = latency;
        } else {
            client_static.latency = static_cast<float>(
                static_cast<double>(client_static.latency) + (0.001)
            ); // drift up, so correction are needed
        }
    }
}

/*
=====================
client_translation_new
=====================
*/
void client_translation_new(int32_t slot) {
    assert_true(slot >= 0);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    if (slot > CLIENTS_MAX) {
        system_error("CL_NewTranslation: slot > MAX_CLIENTS");
    }

    render_player_skin_translate(slot);
}

/*
==============
client_user_info_update
==============
*/
static void client_user_info_process(int32_t slot, player_info_t *player) {
    assert_true(player != nullptr);
    assert_true(slot >= 0 && slot < CLIENTS_MAX);
    assert_true(player == &client_state.players[slot]);
    string_copy_count(
        player->name, info_value_get(player->user_info, "name"), sizeof(player->name) - 1
    );
    player->top_color = string_integer_parse(info_value_get(player->user_info, "topcolor"));
    player->bottom_color = string_integer_parse(info_value_get(player->user_info, "bottomcolor"));
    player->spectator = info_value_get(player->user_info, "*spectator")[0] != 0;

    if (client_static.state == CLIENT_CONNECTION_STATE_ACTIVE) {
        skin_find(player);
    }

    status_bar_changed();
    client_translation_new(slot);
}

/*
==============
client_user_info_update
==============
*/
static void client_user_info_update(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t slot;
    player_info_t *player;

    slot = message_byte_read();
    if (slot >= CLIENTS_MAX) {
        host_game_end("CL_ParseServerMessage: svc_updateuserinfo > MAX_SCOREBOARD");
        return;
    }

    assert_true(slot >= 0 && slot < CLIENTS_MAX);
    player = &client_state.players[slot];
    player->user_identifier = message_long_read();
    string_copy_count(player->user_info, message_string_read(), sizeof(player->user_info) - 1);

    client_user_info_process(slot, player);
}

/*
==============
client_info_set
==============
*/
static void client_info_set(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t slot;
    player_info_t *player;
    char key[MESSAGE_LENGTH_MAX];
    char value[MESSAGE_LENGTH_MAX];

    slot = message_byte_read();
    if (slot >= CLIENTS_MAX) {
        host_game_end("CL_ParseServerMessage: svc_setinfo > MAX_SCOREBOARD");
        return;
    }

    assert_true(slot >= 0 && slot < CLIENTS_MAX);
    player = &client_state.players[slot];

    string_copy_count(key, message_string_read(), sizeof(key) - 1);
    key[sizeof(key) - 1] = 0;
    string_copy_count(value, message_string_read(), sizeof(value) - 1);
    key[sizeof(value) - 1] = 0;

    console_debug_printf("SETINFO %s: %s=%s\n", player->name, key, value);

    info_value_set(player->user_info, key, value, INFO_STRING_MAX);

    client_user_info_process(slot, player);
}

/*
==============
client_server_info
==============
*/
static void client_server_info(void) {
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    assert_true(strlen(client_state.server_info) < sizeof(client_state.server_info));
    char key[MESSAGE_LENGTH_MAX];
    char value[MESSAGE_LENGTH_MAX];

    string_copy_count(key, message_string_read(), sizeof(key) - 1);
    key[sizeof(key) - 1] = 0;
    string_copy_count(value, message_string_read(), sizeof(value) - 1);
    key[sizeof(value) - 1] = 0;

    console_debug_printf("SERVERINFO: %s=%s\n", key, value);

    info_value_set(client_state.server_info, key, value, SERVER_INFO_STRING_MAX);
}

/*
=====================
client_stat_set
=====================
*/
static void client_stat_set(int32_t stat, int32_t value) {
    assert_true(!host_error_state.pending);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t j;
    if (stat < 0 || stat >= CLIENT_STATS_MAX) {
        system_error("CL_SetStat: %i is invalid", stat);
    }

    status_bar_changed();

    if (stat == STAT_ITEMS) { // set flash times
        status_bar_changed();
        for (j = 0; j < 32; j++) {
            if ((value & (1 << j)) && !(client_state.stats[stat] & (1 << j))) {
                client_state.item_get_time[j] = static_cast<float>(client_state.time);
            }
        }
    }

    client_state.stats[stat] = value;
}

/*
==============
client_muzzle_flash
==============
*/
static void client_muzzle_flash(void) {
    assert_true(parse_count_model >= 0 && parse_count_model < UPDATE_BACKUP);
    assert_true(
        message_read_position >= 0 && message_read_position <= network_message.size_current
    );
    vector_3_t forward;
    vector_3_t right;
    vector_3_t up;
    dynamic_light_t *dynamic_light;
    int32_t i;
    player_state_t *player_state;

    i = message_short_read();

    if (static_cast<uint32_t>(i - 1) >= CLIENTS_MAX) {
        return;
    }

    // don't draw our own muzzle flash in gl if flashblending
    if (i - 1 == client_state.player_number && static_cast<bool>(gl_flash_blend.value)) {
        return;
    }

    player_state = &client_state.frames[parse_count_model].player_state[i - 1];

    dynamic_light = client_dynamic_light_allocate(i);
    assert_true(dynamic_light != nullptr);
    vector_copy(player_state->origin, dynamic_light->origin);
    angle_vectors(player_state->view_angles, forward, right, up);

    vector_multiply_add(dynamic_light->origin, 18, forward, dynamic_light->origin);
    dynamic_light->radius = static_cast<float>(200 + (random_next() & 31));
    dynamic_light->light_min = 32;
    dynamic_light->die = static_cast<float>(client_state.time + 0.1);
    dynamic_light->color[0] = static_cast<float>(0.2);
    dynamic_light->color[1] = static_cast<float>(0.1);
    dynamic_light->color[2] = static_cast<float>(0.05);
    dynamic_light->color[3] = static_cast<float>(0.7);
}

static void client_network_show(const char *x) {
    assert_true(x != nullptr);
    assert_true(message_read_position >= 0);
    if (client_show_network.integer == 2) {
        console_printf("%3i:%s\n", message_read_position - 1, x);
    }
}

// Shows the name of server command cmd. Like the old SHOWNET macro, the name
// table is only read when client_show_network is 2; a command past the table shows as
// "bad".
static void client_network_command_show(int32_t command) {
    assert_true(command >= -1 && command <= 255);
    assert_true(message_read_position >= 0);
    if (client_show_network.integer == 2) {
        bool known = command >= 0 &&
                     static_cast<size_t>(command) < sizeof(server_connectionless_strings) /
                                                        sizeof(server_connectionless_strings[0]);
        client_network_show(known ? server_connectionless_strings[command] : "bad");
    }
}

typedef enum {
    CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE,
    CLIENT_MESSAGE_COMMAND_RESULT_STOP,
    CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED
} client_message_command_result_t;

[[nodiscard]] static client_message_command_result_t client_message_text_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_TO_CLIENT_NO_OPERATION: {
            //			console_printf ("SERVER_TO_CLIENT_NO_OPERATION\n");
            break;
        }
        case SERVER_TO_CLIENT_DISCONNECT: {
            if (client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
                host_game_end(
                    "Server disconnected\n"
                    "Server version may not be compatible"
                );
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            host_game_end("Server disconnected");
            return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
        }
        case SERVER_TO_CLIENT_PRINT: {
            int32_t i = message_byte_read();
            if (i == PRINT_CHAT) {
                sound_local_play("misc/talk.wav");
                console_or_mask = 128;
            }
            console_printf("%s", message_string_read());
            console_or_mask = 0;
            break;
        }
        case SERVER_TO_CLIENT_CENTER_PRINT: {
            screen_center_print(message_string_read());
            break;
        }
        case SERVER_TO_CLIENT_STUFF_TEXT: {
            char *string = message_string_read();
            console_debug_printf("stufftext: %s\n", string);
            command_buffer_text_add(string);
            break;
        }
        case SERVER_TO_CLIENT_SELL_SCREEN: {
            command_string_execute("help");
            break;
        }
        case SERVER_TO_CLIENT_FINALE: {
            client_state.intermission = 2;
            client_state.completed_time = static_cast<int32_t>(real_time);
            video.recalculate_refresh_definition = true; // go to full screen
            screen_center_print(message_string_read());
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_connection_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_COMMAND_SERVER_DATA: {
            command_buffer_execute(); // make sure any stuffed commands are done
            client_server_data_parse();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            video.recalculate_refresh_definition = true; // leave full screen intermission
            break;
        }
        case SERVER_COMMAND_DOWNLOAD: {
            client_download_parse();
            break;
        }
        case SERVER_TO_CLIENT_SET_PAUSE: {
            client_state.paused = message_byte_read() != 0;
            if (client_state.paused) {
                cd_audio_pause();
            } else {
                cd_audio_resume();
            }
            break;
        }
        case SERVER_TO_CLIENT_CD_TRACK: {
            client_state.cd_track = message_byte_read();
            cd_audio_play(static_cast<uint8_t>(client_state.cd_track), true);
            break;
        }
        case SERVER_COMMAND_SPEED_MAX: {
            move_variables.speed_max = message_float_read();
            break;
        }
        case SERVER_COMMAND_ENTITY_GRAVITY: {
            move_variables.entity_gravity = message_float_read();
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_player_score_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_TO_CLIENT_UPDATE_FRAGS: {
            status_bar_changed();
            int32_t i = message_byte_read();
            if (i >= CLIENTS_MAX) {
                host_game_end("CL_ParseServerMessage: svc_updatefrags > MAX_SCOREBOARD");
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            assert_true(i >= 0);
            client_state.players[i].frags = message_short_read();
            break;
        }
        case SERVER_COMMAND_UPDATE_PING: {
            int32_t i = message_byte_read();
            if (i >= CLIENTS_MAX) {
                host_game_end("CL_ParseServerMessage: svc_updateping > MAX_SCOREBOARD");
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            assert_true(i >= 0);
            client_state.players[i].ping = message_short_read();
            break;
        }
        case SERVER_COMMAND_UPDATE_PACKET_LOSS: {
            int32_t i = message_byte_read();
            if (i >= CLIENTS_MAX) {
                host_game_end("CL_ParseServerMessage: svc_updatepl > MAX_SCOREBOARD");
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            assert_true(i >= 0);
            client_state.players[i].packet_loss = static_cast<uint8_t>(message_byte_read());
            break;
        }
        case SERVER_COMMAND_UPDATE_ENTER_TIME: {
            // time is sent over as seconds ago
            int32_t i = message_byte_read();
            if (i >= CLIENTS_MAX) {
                host_game_end("CL_ParseServerMessage: svc_updateentertime > MAX_SCOREBOARD");
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            assert_true(i >= 0);
            client_state.players[i].enter_time =
                static_cast<float>(real_time - static_cast<double>(message_float_read()));
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_user_info_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_COMMAND_UPDATE_USER_INFO: {
            client_user_info_update();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_COMMAND_SET_INFO: {
            client_info_set();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_TO_CLIENT_SERVER_INFO: {
            client_server_info();
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_statistic_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_TO_CLIENT_UPDATE_STAT: {
            int32_t i = message_byte_read();
            int32_t j = message_byte_read();
            client_stat_set(i, j);
            break;
        }
        case SERVER_COMMAND_UPDATE_STAT_LONG: {
            int32_t i = message_byte_read();
            int32_t j = message_long_read();
            client_stat_set(i, j);
            break;
        }
        case SERVER_TO_CLIENT_KILLED_MONSTER: {
            client_state.stats[STATISTIC_MONSTERS]++;
            break;
        }
        case SERVER_TO_CLIENT_FOUND_SECRET: {
            client_state.stats[STATISTIC_SECRETS]++;
            break;
        }
        case SERVER_TO_CLIENT_INTERMISSION: {
            client_state.intermission = 1;
            client_state.completed_time = static_cast<int32_t>(real_time);
            video.recalculate_refresh_definition = true; // go to full screen
            for (int32_t i = 0; i < 3; i++) {
                client_state.simulated_origin[i] = message_coordinate_read();
            }
            for (int32_t i = 0; i < 3; i++) {
                client_state.simulated_angles[i] = message_angle_read();
            }
            vector_copy(vector_3_origin, client_state.simulated_velocity);
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t client_message_view_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_TO_CLIENT_DAMAGE: {
            view_damage_parse();
            break;
        }
        case SERVER_TO_CLIENT_SET_ANGLE: {
            for (int32_t i = 0; i < 3; i++) {
                client_state.view_angles[i] = message_angle_read();
            }
            //			client_state.view_angles[ANGLE_PITCH] = client_state.view_angles[ANGLE_ROLL] = 0;
            break;
        }
        case SERVER_TO_CLIENT_LIGHT_STYLE: {
            int32_t i = message_byte_read();
            if (i >= LIGHT_STYLES_MAX) {
                system_error("svc_lightstyle > MAX_LIGHTSTYLES");
            }
            if (i < 0) {
                message_bad_read = true; // a truncated message: the loop stops with an error
                break;
            }
            {
                const char *style_map = message_string_read();
                if (strlen(style_map) >= sizeof(client_light_style[i].map)) {
                    message_bad_read = true;
                    break;
                }
                string_copy(client_light_style[i].map, style_map);
            }
            client_light_style[i].length = string_length(client_light_style[i].map);
            break;
        }
        case SERVER_COMMAND_SMALL_KICK: {
            client_state.punch_angle = -2;
            break;
        }
        case SERVER_COMMAND_BIG_KICK: {
            client_state.punch_angle = -4;
            break;
        }
        case SERVER_COMMAND_MUZZLE_FLASH: {
            client_muzzle_flash();
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_entity_spawn_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_TO_CLIENT_SPAWN_BASELINE: {
            int32_t i = message_short_read();
            if (i < 0 || i >= EDICTS_MAX) {
                message_bad_read = true; // the loop stops with an error
                break;
            }
            client_baseline_parse(&client_baselines[i]);
            break;
        }
        case SERVER_TO_CLIENT_SPAWN_STATIC: {
            client_static_parse();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_TO_CLIENT_TEMPORARY_ENTITY: {
            client_temporary_entity_parse();
            break;
        }
        case SERVER_TO_CLIENT_SPAWN_STATIC_SOUND: {
            client_static_sound_parse();
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_entity_update_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_COMMAND_PLAYER_INFO: {
            client_player_info_parse();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_COMMAND_NAILS: {
            client_projectiles_parse();
            break;
        }
        case SERVER_COMMAND_PACKET_ENTITIES: {
            client_packet_entities_parse(false);
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_COMMAND_DELTA_PACKET_ENTITIES: {
            client_packet_entities_parse(true);
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_COMMAND_CHOKE_COUNT: { // some preceding packets were choked
            int32_t i = message_byte_read();
            assert_true(i >= 0 && i <= 255);
            for (int32_t j = 0; j < i; j++) {
                client_state
                    .frames
                        [(client_static.network_channel.incoming_acknowledged - 1 - j) &
                         UPDATE_MASK]
                    .reply_state = frame_t::FRAME_CHOKED;
            }
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t client_message_sound_command(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    switch (command) {
        case SERVER_TO_CLIENT_SOUND: {
            client_start_sound_packet_parse();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_TO_CLIENT_STOP_SOUND: {
            int32_t i = message_short_read();
            assert_true(i >= 0);
            sound_stop(i >> 3, i & 7);
            break;
        }
        case SERVER_COMMAND_MODEL_LIST: {
            client_model_list_parse();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        case SERVER_COMMAND_SOUND_LIST: {
            client_sound_list_parse();
            if (host_error_state.pending) {
                return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
            }
            break;
        }
        default:
            return CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED;
    }
    return CLIENT_MESSAGE_COMMAND_RESULT_CONTINUE;
}

[[nodiscard]] static client_message_command_result_t
client_message_command_execute(int32_t command) {
    assert_true(command >= 0);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    client_message_command_result_t result = client_message_text_command(command);
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_connection_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_player_score_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_user_info_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_statistic_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_view_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_entity_spawn_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_entity_update_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        result = client_message_sound_command(command);
    }
    if (result == CLIENT_MESSAGE_COMMAND_RESULT_UNHANDLED) {
        host_game_end("CL_ParseServerMessage: Illegible server message");
        return CLIENT_MESSAGE_COMMAND_RESULT_STOP;
    }
    return result;
}

/*
=====================
client_server_message_parse
=====================
*/
static int32_t received_frame_count;

void client_server_message_parse(void) {
    assert_true(network_message.data != nullptr);
    assert_true(
        network_message.size_current >= 0 &&
        network_message.size_current <= network_message.size_max
    );
    received_frame_count = host_frame_count;
    client_state.server_message_last = real_time;
    client_projectiles_clear();

    //
    // if recording demos, copy the message out
    //
    if (client_show_network.integer == 1) {
        console_printf("%i ", network_message.size_current);
    } else if (client_show_network.integer == 2) {
        console_printf("------------------\n");
    }

    client_data_parse();

    //
    // parse the message
    //
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MESSAGE_LENGTH_MAX);
         iteration++) {
        if (message_bad_read) {
            host_game_end("CL_ParseServerMessage: Bad server message");
            return;
        }

        int32_t command = message_byte_read();

        if (command == -1) {
            message_read_position++; // so the EOM showner has the right value
            client_network_show("END OF MESSAGE");
            break;
        }

        client_network_command_show(command);

        if (client_message_command_execute(command) == CLIENT_MESSAGE_COMMAND_RESULT_STOP) {
            return;
        }
    }

    client_solid_entities_set();
}
