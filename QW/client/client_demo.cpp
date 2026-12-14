/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the included (GNU.txt) GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include "quake_definitions.h"
#include "loop_bound.h"

static void client_timedemo_finish(void);

/*
==============================================================================

DEMO CODE

When a demo is playing back, all network_packet_send calls are skipped, and
network_packet_get calls are read from the demo file.

Whenever client_state.time gets past the last received message, another message is
read from the demo file.
==============================================================================
*/

/*
==============
client_playback_stop

Called when a demo file runs out, or the user starts a game
==============
*/
void client_playback_stop(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(!client_static.demo_playback || client_static.demo_file != nullptr);
    if (!client_static.demo_playback) {
        return;
    }

    file_close(client_static.demo_file);
    client_static.demo_file = NULL;
    client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;
    client_static.demo_playback = false;

    if (client_static.timedemo) {
        client_timedemo_finish();
    }
}

constexpr int32_t DEMO_COMMAND = 0;
constexpr int32_t DEMO_READ = 1;
constexpr int32_t DEMO_SET = 2;

/*
====================
client_demo_command_write

Writes the current user cmd
====================
*/
void client_demo_command_write(user_command_t *previous_command) {
    assert_true(previous_command != nullptr);
    assert_true(client_static.demo_file != nullptr);
    int32_t i;
    float float_value;
    uint8_t byte_value;
    user_command_t command;

    //console_printf("write: %ld bytes, %4.4f\n", msg->cursize, realtime);

    float_value = endian_little_float(static_cast<float>(real_time));
    file_write(&float_value, sizeof(float_value), 1, client_static.demo_file);

    byte_value = DEMO_COMMAND;
    file_write(&byte_value, sizeof(byte_value), 1, client_static.demo_file);

    // correct for byte order, bytes don't matter
    command = *previous_command;

    for (i = 0; i < 3; i++) {
        command.angles[i] = endian_little_float(command.angles[i]);
    }
    command.forward_move = endian_little_short(command.forward_move);
    command.side_move = endian_little_short(command.side_move);
    command.up_move = endian_little_short(command.up_move);

    file_write(&command, sizeof(command), 1, client_static.demo_file);

    for (i = 0; i < 3; i++) {
        float_value = endian_little_float(client_state.view_angles[i]);
        file_write(&float_value, 4, 1, client_static.demo_file);
    }

    file_flush(client_static.demo_file);
}

/*
====================
client_demo_message_write

Dumps the current net message, prefixed by the length and view angles
====================
*/
static void client_demo_message_write(sized_buffer_t *message) {
    assert_true(message != nullptr);
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    assert_true(message->size_current >= 0 && message->size_current <= message->size_max);
    int32_t length;
    float float_value;
    uint8_t byte_value;

    //console_printf("write: %ld bytes, %4.4f\n", msg->cursize, realtime);

    if (!client_static.demo_recording) {
        return;
    }

    float_value = endian_little_float(static_cast<float>(real_time));
    file_write(&float_value, sizeof(float_value), 1, client_static.demo_file);

    byte_value = DEMO_READ;
    file_write(&byte_value, sizeof(byte_value), 1, client_static.demo_file);

    length = endian_little_long(message->size_current);
    file_write(&length, 4, 1, client_static.demo_file);
    file_write(
        message->data, static_cast<size_t>(message->size_current), 1, client_static.demo_file
    );

    file_flush(client_static.demo_file);
}

/*
====================
client_demo_message_get

  FIXME...
====================
*/
static void client_demo_rewind(float demo_time) {
    assert_true(client_static.demo_file != nullptr);
    assert_true(client_static.demo_playback);
    // rewind back to time
    file_seek(
        client_static.demo_file,
        static_cast<int32_t>(
            static_cast<uint32_t>(ftell(client_static.demo_file)) - sizeof(demo_time)
        ),
        SEEK_SET
    );
}

// true when the demo message stamped demo_time is due now; otherwise rewinds to it
[[nodiscard]] static bool client_demo_time_reached(float demo_time) {
    assert_true(client_static.demo_playback);
    assert_true(client_static.demo_file != nullptr);
    // decide if it is time to grab the next message
    if (client_static.timedemo) {
        if (client_static.timedemo_last_frame < 0) {
            client_static.timedemo_last_frame = demo_time;
        } else if (demo_time > client_static.timedemo_last_frame) {
            client_static.timedemo_last_frame = demo_time;
            client_demo_rewind(demo_time);
            return false; // allready read this frame's message
        }
        if (!static_cast<bool>(client_static.timedemo_start_time) &&
            client_static.state == CLIENT_CONNECTION_STATE_ACTIVE) {
            client_static.timedemo_start_time = static_cast<float>(system_double_time());
            client_static.timedemo_start_frame = host_frame_count;
        }
        real_time = static_cast<double>(demo_time); // warp
    } else if (!client_state.paused &&
               client_static.state >=
                   CLIENT_CONNECTION_STATE_ON_SERVER) { // allways grab until fully connected
        if (real_time + 1.0 < static_cast<double>(demo_time)) {
            // too far back
            real_time = static_cast<double>(demo_time) - 1.0;
            client_demo_rewind(demo_time);
            return false;
        }
        if (real_time < static_cast<double>(demo_time)) {
            client_demo_rewind(demo_time);
            return false; // don't need another message yet
        }
    } else {
        real_time = static_cast<double>(demo_time); // we're warping
    }
    return true;
}

// user sent input
[[nodiscard]] static bool client_demo_command_read(float demo_time) {
    assert_true(client_static.demo_file != nullptr);
    assert_true(client_static.network_channel.outgoing_sequence >= 0);
    int32_t i = client_static.network_channel.outgoing_sequence & UPDATE_MASK;
    user_command_t *command = &client_state.frames[i].command;
    int32_t result =
        static_cast<int32_t>(fread(command, sizeof(*command), 1, client_static.demo_file));
    if (result != 1) {
        client_playback_stop();
        return false;
    }
    // byte order stuff
    for (int32_t j = 0; j < 3; j++) {
        command->angles[j] = endian_little_float(command->angles[j]);
    }
    command->forward_move = endian_little_short(command->forward_move);
    command->side_move = endian_little_short(command->side_move);
    command->up_move = endian_little_short(command->up_move);
    client_state.frames[i].sent_time = static_cast<double>(demo_time);
    client_state.frames[i].reply_state = frame_t::FRAME_NO_REPLY; // we haven't gotten a reply yet
    client_static.network_channel.outgoing_sequence++;
    for (i = 0; i < 3; i++) {
        float factor;
        if (!file_read(&factor, 4, 1, client_static.demo_file)) {
            client_playback_stop();
            return false;
        }
        client_state.view_angles[i] = endian_little_float(factor);
    }
    return true;
}

// get the next message
[[nodiscard]] static bool client_demo_packet_read(void) {
    assert_true(client_static.demo_file != nullptr);
    assert_true(network_message.data != nullptr);
    if (!file_read(&network_message.size_current, 4, 1, client_static.demo_file)) {
        client_playback_stop();
        return false;
    }
    network_message.size_current = endian_little_long(network_message.size_current);
    if (network_message.size_current > MESSAGE_LENGTH_MAX) {
        system_error("Demo message > MAX_MSGLEN");
    }
    assert_true(network_message.size_current >= 0);
    int32_t result = static_cast<int32_t>(fread(
        network_message.data,
        static_cast<size_t>(network_message.size_current),
        1,
        client_static.demo_file
    ));
    if (result != 1) {
        client_playback_stop();
        return false;
    }
    return true;
}

[[nodiscard]] static bool client_demo_sequence_read(void) {
    assert_true(client_static.demo_file != nullptr);
    assert_true(client_static.demo_playback);
    int32_t value;
    if (!file_read(&value, 4, 1, client_static.demo_file)) {
        client_playback_stop();
        return false;
    }
    client_static.network_channel.outgoing_sequence = endian_little_long(value);
    if (!file_read(&value, 4, 1, client_static.demo_file)) {
        client_playback_stop();
        return false;
    }
    client_static.network_channel.incoming_sequence = endian_little_long(value);
    return true;
}

[[nodiscard]] static bool client_demo_message_get(void) {
    assert_true(client_static.demo_playback);
    assert_true(client_static.demo_file != nullptr);
    float demo_time;

    // read the time from the packet
    if (!file_read(&demo_time, sizeof(demo_time), 1, client_static.demo_file)) {
        client_playback_stop(); // a truncated demo ends here
        return false;
    }
    demo_time = endian_little_float(demo_time);

    if (!client_demo_time_reached(demo_time)) {
        return false;
    }

    if (client_static.state < CLIENT_CONNECTION_STATE_DEMO_START) {
        host_error_raise("CL_GetDemoMessage: cls.state != ca_active");
    }

    // get the msg type
    uint8_t byte_value;
    if (!file_read(&byte_value, sizeof(byte_value), 1, client_static.demo_file)) {
        client_playback_stop();
        return false;
    }

    switch (byte_value) {
        case DEMO_COMMAND:
            return client_demo_command_read(demo_time);
        case DEMO_READ:
            return client_demo_packet_read();
        case DEMO_SET:
            return client_demo_sequence_read();
        default:
            console_printf("Corrupted demo.\n");
            client_playback_stop();
            return false;
    }
}

/*
====================
client_message_get

Handles recording and playback of demos, on top of network code
====================
*/
bool client_message_get(void) {
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    assert_true(!client_static.demo_playback || client_static.demo_file != nullptr);
    if (client_static.demo_playback) {
        return client_demo_message_get();
    }

    if (!network_packet_get()) {
        return false;
    }

    client_demo_message_write(&network_message);

    return true;
}

/*
====================
client_stop_command

stop recording a demo
====================
*/
void client_stop_command(void) {
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    if (!client_static.demo_recording) {
        console_printf("Not recording a demo.\n");
        return;
    }

    // write a disconnect message to the demo file
    sized_buffer_clear(&network_message);
    message_long_write(&network_message, -1); // -1 sequence means out of band
    message_byte_write(&network_message, SERVER_TO_CLIENT_DISCONNECT);
    message_string_write(&network_message, "EndOfDemo");
    client_demo_message_write(&network_message);

    // finish up
    file_close(client_static.demo_file);
    client_static.demo_file = NULL;
    client_static.demo_recording = false;
    console_printf("Completed demo\n");
}

/*
====================
client_demo_message_write

Dumps the current net message, prefixed by the length and view angles
====================
*/
static void client_record_demo_message_write(sized_buffer_t *message, int32_t sequence) {
    assert_true(message != nullptr);
    assert_true(sequence >= 1);
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    int32_t length;
    int32_t i;
    float float_value;
    uint8_t byte_value;

    //console_printf("write: %ld bytes, %4.4f\n", msg->cursize, realtime);

    if (!client_static.demo_recording) {
        return;
    }

    float_value = endian_little_float(static_cast<float>(real_time));
    file_write(&float_value, sizeof(float_value), 1, client_static.demo_file);

    byte_value = DEMO_READ;
    file_write(&byte_value, sizeof(byte_value), 1, client_static.demo_file);

    length = endian_little_long(message->size_current + 8);
    file_write(&length, 4, 1, client_static.demo_file);

    i = endian_little_long(sequence);
    file_write(&i, 4, 1, client_static.demo_file);
    file_write(&i, 4, 1, client_static.demo_file);

    file_write(
        message->data, static_cast<size_t>(message->size_current), 1, client_static.demo_file
    );

    file_flush(client_static.demo_file);
}

static void client_set_demo_message_write(void) {
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    assert_true(client_static.network_channel.outgoing_sequence >= 0);
    int32_t length;
    float float_value;
    uint8_t byte_value;

    //console_printf("write: %ld bytes, %4.4f\n", msg->cursize, realtime);

    if (!client_static.demo_recording) {
        return;
    }

    float_value = endian_little_float(static_cast<float>(real_time));
    file_write(&float_value, sizeof(float_value), 1, client_static.demo_file);

    byte_value = DEMO_SET;
    file_write(&byte_value, sizeof(byte_value), 1, client_static.demo_file);

    length = endian_little_long(client_static.network_channel.outgoing_sequence);
    file_write(&length, 4, 1, client_static.demo_file);
    length = endian_little_long(client_static.network_channel.incoming_sequence);
    file_write(&length, 4, 1, client_static.demo_file);

    file_flush(client_static.demo_file);
}

// send the serverdata
static void client_record_server_data_write(sized_buffer_t *buffer, int32_t *sequence) {
    assert_true(buffer != nullptr && sequence != nullptr);
    assert_true(*sequence >= 1);
    message_byte_write(buffer, SERVER_COMMAND_SERVER_DATA);
    message_long_write(buffer, PROTOCOL_VERSION);
    message_long_write(buffer, client_state.server_count);
    message_string_write(buffer, game_directory_file);

    if (client_state.spectator) {
        message_byte_write(buffer, client_state.player_number | 128);
    } else {
        message_byte_write(buffer, client_state.player_number);
    }

    // send full levelname
    message_string_write(buffer, client_state.level_name);

    // send the movevars
    message_float_write(buffer, move_variables.gravity);
    message_float_write(buffer, move_variables.stop_speed);
    message_float_write(buffer, move_variables.speed_max);
    message_float_write(buffer, move_variables.spectator_speed_max);
    message_float_write(buffer, move_variables.accelerate);
    message_float_write(buffer, move_variables.air_accelerate);
    message_float_write(buffer, move_variables.water_accelerate);
    message_float_write(buffer, move_variables.friction);
    message_float_write(buffer, move_variables.water_friction);
    message_float_write(buffer, move_variables.entity_gravity);

    // send music
    message_byte_write(buffer, SERVER_TO_CLIENT_CD_TRACK);
    message_byte_write(buffer, 0); // none in demos

    // send server info string
    message_byte_write(buffer, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(
        buffer, string_format_temporary("fullserverinfo \"%s\"\n", client_state.server_info)
    );

    // flush packet
    client_record_demo_message_write(buffer, (*sequence)++);
    sized_buffer_clear(buffer);
}

// writes a sound or model list in chunks, as the server would send it
static void client_record_name_list_write(
    sized_buffer_t *buffer,
    int32_t *sequence,
    int32_t list_command,
    const char *names,
    int32_t count_max
) {
    assert_true(buffer != nullptr && sequence != nullptr && names != nullptr);
    static_assert(MODELS_MAX == SOUNDS_MAX);
    assert_true(count_max == MODELS_MAX);
    message_byte_write(buffer, list_command);
    message_byte_write(buffer, 0);

    int32_t count = 0;
    const char *string = names + (count + 1) * QUAKE_PATH_MAX;
    for (; loop_iteration_check(*string != 0, count, MODELS_MAX - 1);
         count++, string = names + (count + 1) * QUAKE_PATH_MAX) {
        message_string_write(buffer, string);
        if (buffer->size_current > MESSAGE_LENGTH_MAX / 2) {
            message_byte_write(buffer, 0);
            message_byte_write(buffer, count);
            client_record_demo_message_write(buffer, (*sequence)++);
            sized_buffer_clear(buffer);
            message_byte_write(buffer, list_command);
            message_byte_write(buffer, count + 1);
        }
    }
    if (buffer->size_current) {
        message_byte_write(buffer, 0);
        message_byte_write(buffer, 0);
        client_record_demo_message_write(buffer, (*sequence)++);
        sized_buffer_clear(buffer);
    }
}

static void client_record_statics_write(sized_buffer_t *buffer, int32_t *sequence) {
    assert_true(buffer != nullptr && sequence != nullptr);
    assert_true(
        client_state.statics_count >= 0 && client_state.statics_count <= STATIC_ENTITIES_MAX
    );
    for (int32_t i = 0; i < loop_bound_check(client_state.statics_count, STATIC_ENTITIES_MAX);
         i++) {
        client_entity_t *entity = client_static_entities + i;

        message_byte_write(buffer, SERVER_TO_CLIENT_SPAWN_STATIC);

        int32_t model_index = 1;
        for (; model_index < MODELS_MAX; model_index++) {
            if (entity->model == client_state.model_precache[model_index]) {
                break;
            }
        }
        if (model_index == MODELS_MAX) {
            message_byte_write(buffer, 0);
        } else {
            message_byte_write(buffer, model_index);
        }

        message_byte_write(buffer, entity->frame);
        message_byte_write(buffer, 0);
        message_byte_write(buffer, entity->skin_number);
        for (int32_t j = 0; j < 3; j++) {
            message_coordinate_write(buffer, entity->origin[j]);
            message_angle_write(buffer, entity->angles[j]);
        }

        if (buffer->size_current > MESSAGE_LENGTH_MAX / 2) {
            client_record_demo_message_write(buffer, (*sequence)++);
            sized_buffer_clear(buffer);
        }
    }
}

// static sounds are skipped in demos, life is hard
static void client_record_baselines_write(sized_buffer_t *buffer, int32_t *sequence) {
    assert_true(buffer != nullptr && sequence != nullptr);
    assert_true(EDICTS_MAX > 0 && buffer->size_current <= buffer->size_max);
    entity_state_t blank_entity_state;
    memory_set(&blank_entity_state, 0, sizeof(blank_entity_state));
    for (int32_t i = 0; i < EDICTS_MAX; i++) {
        entity_state_t *entity_state = client_baselines + i;

        // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison,cert-exp42-c,cert-flp37-c): the whole entity state is compared with the zeroed blank state, as the original did
        if (memcmp(entity_state, &blank_entity_state, sizeof(blank_entity_state)) != 0) {
            message_byte_write(buffer, SERVER_TO_CLIENT_SPAWN_BASELINE);
            message_short_write(buffer, i);

            message_byte_write(buffer, entity_state->model_index);
            message_byte_write(buffer, entity_state->frame);
            message_byte_write(buffer, entity_state->color_map);
            message_byte_write(buffer, entity_state->skin_number);
            for (int32_t j = 0; j < 3; j++) {
                message_coordinate_write(buffer, entity_state->origin[j]);
                message_angle_write(buffer, entity_state->angles[j]);
            }

            if (buffer->size_current > MESSAGE_LENGTH_MAX / 2) {
                client_record_demo_message_write(buffer, (*sequence)++);
                sized_buffer_clear(buffer);
            }
        }
    }

    message_byte_write(buffer, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(
        buffer, string_format_temporary("cmd spawn %i 0\n", client_state.server_count)
    );

    if (buffer->size_current) {
        client_record_demo_message_write(buffer, (*sequence)++);
        sized_buffer_clear(buffer);
    }
}

static void client_record_players_write(sized_buffer_t *buffer, int32_t *sequence) {
    assert_true(buffer != nullptr && sequence != nullptr);
    assert_true(buffer->size_current >= 0 && buffer->size_current <= buffer->size_max);
    // send current status of all other players

    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        player_info_t *player = client_state.players + i;

        message_byte_write(buffer, SERVER_TO_CLIENT_UPDATE_FRAGS);
        message_byte_write(buffer, i);
        message_short_write(buffer, player->frags);

        message_byte_write(buffer, SERVER_COMMAND_UPDATE_PING);
        message_byte_write(buffer, i);
        message_short_write(buffer, player->ping);

        message_byte_write(buffer, SERVER_COMMAND_UPDATE_PACKET_LOSS);
        message_byte_write(buffer, i);
        message_byte_write(buffer, player->packet_loss);

        message_byte_write(buffer, SERVER_COMMAND_UPDATE_ENTER_TIME);
        message_byte_write(buffer, i);
        message_float_write(buffer, player->enter_time);

        message_byte_write(buffer, SERVER_COMMAND_UPDATE_USER_INFO);
        message_byte_write(buffer, i);
        message_long_write(buffer, player->user_identifier);
        message_string_write(buffer, player->user_info);

        if (buffer->size_current > MESSAGE_LENGTH_MAX / 2) {
            client_record_demo_message_write(buffer, (*sequence)++);
            sized_buffer_clear(buffer);
        }
    }
}

static void client_record_status_write(sized_buffer_t *buffer, int32_t *sequence) {
    assert_true(buffer != nullptr && sequence != nullptr);
    assert_true(LIGHT_STYLES_MAX > 0 && CLIENT_STATS_MAX > 0);
    // send all current light styles
    for (int32_t i = 0; i < LIGHT_STYLES_MAX; i++) {
        message_byte_write(buffer, SERVER_TO_CLIENT_LIGHT_STYLE);
        message_byte_write(buffer, static_cast<char>(i));
        message_string_write(buffer, client_light_style[i].map);
    }

    for (int32_t i = 0; i < CLIENT_STATS_MAX; i++) {
        message_byte_write(buffer, SERVER_COMMAND_UPDATE_STAT_LONG);
        message_byte_write(buffer, i);
        message_long_write(buffer, client_state.stats[i]);
        if (buffer->size_current > MESSAGE_LENGTH_MAX / 2) {
            client_record_demo_message_write(buffer, (*sequence)++);
            sized_buffer_clear(buffer);
        }
    }
}

// opens the demo file named by the second argument and starts recording into it
[[nodiscard]] static bool client_demo_file_open(void) {
    assert_true(command_argument_count_get() >= 2);
    assert_true(!client_static.demo_recording);
    char name[OPERATING_SYSTEM_PATH_MAX];
    string_format(name, "%s/%s", file_game_directory, command_argument_get(1));

    //
    // open the demo file
    //
    path_extension_default(name, sizeof(name), ".qwd");

    client_static.demo_file = fopen(name, "wb");
    if (!client_static.demo_file) {
        console_printf("ERROR: couldn't open.\n");
        return false;
    }

    console_printf("recording to %s.\n", name);
    client_static.demo_recording = true;
    return true;
}

/*
====================
client_record_command

record <demoname> <server>
====================
*/
void client_record_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    int32_t character;
    sized_buffer_t buffer;
    char buffer_data[MESSAGE_LENGTH_MAX];
    int32_t sequence = 1;

    character = command_argument_count_get();
    if (character != 2) {
        console_printf("record <demoname>\n");
        return;
    }

    if (client_static.state != CLIENT_CONNECTION_STATE_ACTIVE) {
        console_printf("You must be connected to record.\n");
        return;
    }

    if (client_static.demo_recording) {
        client_stop_command();
    }

    if (!client_demo_file_open()) {
        return;
    }

    // serverdata
    // send the info about the new client to all connected clients
    memory_set(&buffer, 0, sizeof(buffer));
    buffer.data = reinterpret_cast<uint8_t *>(buffer_data);
    buffer.size_max = sizeof(buffer_data);

    client_record_server_data_write(&buffer, &sequence);
    client_record_name_list_write(
        &buffer, &sequence, SERVER_COMMAND_SOUND_LIST, client_state.sound_name[0], SOUNDS_MAX
    );
    client_record_name_list_write(
        &buffer, &sequence, SERVER_COMMAND_MODEL_LIST, client_state.model_name[0], MODELS_MAX
    );
    client_record_statics_write(&buffer, &sequence);
    client_record_baselines_write(&buffer, &sequence);

    client_record_players_write(&buffer, &sequence);
    client_record_status_write(&buffer, &sequence);

    // get the client to check and download skins
    // when that is completed, a begin command will be issued
    message_byte_write(&buffer, SERVER_TO_CLIENT_STUFF_TEXT);
    message_string_write(&buffer, string_format_temporary("skins\n"));

    client_record_demo_message_write(&buffer, sequence++);

    client_set_demo_message_write();

    // done
}

/*
====================
client_record_again_command

record <demoname>
====================
*/
void client_record_again_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    int32_t character;
    char name[OPERATING_SYSTEM_PATH_MAX];

    character = command_argument_count_get();
    if (character != 2) {
        console_printf("rerecord <demoname>\n");
        return;
    }

    if (!*client_static.server_name) {
        console_printf("No server to reconnect to...\n");
        return;
    }

    if (client_static.demo_recording) {
        client_stop_command();
    }

    string_format(name, "%s/%s", file_game_directory, command_argument_get(1));

    //
    // open the demo file
    //
    path_extension_default(name, sizeof(name), ".qwd");

    client_static.demo_file = fopen(name, "wb");
    if (!client_static.demo_file) {
        console_printf("ERROR: couldn't open.\n");
        return;
    }

    console_printf("recording to %s.\n", name);
    client_static.demo_recording = true;

    client_disconnect();
    client_server_connect_begin();
}

/*
====================
client_demo_play_command

play [demoname]
====================
*/
void client_demo_play_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    char name[256];

    if (command_argument_count_get() != 2) {
        console_printf("play <demoname> : plays a demo\n");
        return;
    }

    //
    // disconnect from server
    //
    client_disconnect();

    //
    // open the demo file
    //
    string_copy(name, command_argument_get(1));
    path_extension_default(name, sizeof(name), ".qwd");

    console_printf("Playing demo from %s.\n", name);
    client_static.demo_file = file_open_stdio(name).file;
    if (!client_static.demo_file) {
        console_printf("ERROR: couldn't open.\n");
        client_static.demo_number = -1; // stop demo loop
        return;
    }

    client_static.demo_playback = true;
    client_static.state = CLIENT_CONNECTION_STATE_DEMO_START;
    network_channel_setup(&client_static.network_channel, network_from, 0);
    real_time = 0;
}

/*
====================
client_timedemo_finish

====================
*/
static void client_timedemo_finish(void) {
    assert_true(host_frame_count >= 0);
    assert_true(client_static.timedemo_start_frame >= 0);
    int32_t frames;
    float time;

    client_static.timedemo = false;

    // the first frame didn't count
    frames = (host_frame_count - client_static.timedemo_start_frame) - 1;
    time = static_cast<float>(
        system_double_time() - static_cast<double>(client_static.timedemo_start_time)
    );
    if (!static_cast<bool>(time)) {
        time = 1;
    }
    console_printf(
        "%i frames %5.1f seconds %5.1f fps\n",
        frames,
        static_cast<double>(time),
        static_cast<double>(static_cast<float>(frames) / time)
    );
}

/*
====================
client_timedemo_command

timedemo [demoname]
====================
*/
void client_timedemo_command(void) {
    assert_true(command_argument_count_get() >= 1 && command_argument_count_get() <= ARGUMENTS_MAX);
    assert_true(client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE);
    if (command_argument_count_get() != 2) {
        console_printf("timedemo <demoname> : gets demo speeds\n");
        return;
    }

    client_demo_play_command();

    if (client_static.state != CLIENT_CONNECTION_STATE_DEMO_START) {
        return;
    }

    // client_static.timedemo_start_time will be grabbed at the second frame of the demo, so
    // all the loading time doesn't get counted

    client_static.timedemo = true;
    client_static.timedemo_start_time = 0;
    client_static.timedemo_start_frame = host_frame_count;
    client_static.timedemo_last_frame = -1; // get a new message this frame
}
