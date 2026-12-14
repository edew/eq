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

static void client_timedemo_finish(void);

/*
==============================================================================

DEMO CODE

When a demo is playing back, all network_message_send calls are skipped, and
network_message_get calls are read from the demo file.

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
    if (!client_static.demo_playback) {
        return;
    }

    assert_true(client_static.demo_file != nullptr);
    assert_true(client_static.demo_playback);
    // nothing more can be done if closing fails
    (void)fclose(client_static.demo_file);
    client_static.demo_playback = false;
    client_static.demo_file = NULL;
    client_static.state = CLIENT_CONNECTION_STATE_DISCONNECTED;

    if (client_static.timedemo) {
        client_timedemo_finish();
    }

    if (argument_find("-quitafterdemo")) {
        client_static.quit_after_demo = true;
    }
}

/*
====================
client_demo_message_write

Dumps the current net message, prefixed by the length and view angles
====================
*/
static void client_demo_message_write(void) {
    assert_true(client_static.demo_file != nullptr);
    assert_true(network_message.size_current >= 0);

    int32_t length;
    int32_t i;
    float value;

    length = endian_little_long(network_message.size_current);
    // a short write only truncates the recorded demo
    (void)fwrite(&length, 4, 1, client_static.demo_file);
    for (i = 0; i < 3; i++) {
        value = endian_little_float(client_state.view_angles[i]);
        // a short write only truncates the recorded demo
        (void)fwrite(&value, 4, 1, client_static.demo_file);
    }
    // a short write only truncates the recorded demo
    (void)fwrite(
        network_message.data,
        static_cast<size_t>(network_message.size_current),
        1,
        client_static.demo_file
    );
    // a failed flush only truncates the recorded demo
    (void)fflush(client_static.demo_file);
}

// Reads the next message of a demo being played back; returns 0 when none is due.
[[nodiscard]] static int32_t client_demo_message_read(void) {
    assert_true(client_static.demo_playback);
    assert_true(network_message.data != nullptr);
    // decide if it is time to grab the next message
    if (client_static.signon == SIGNONS) // allways grab until fully connected
    {
        if (client_static.timedemo) {
            if (host_frame_count == client_static.timedemo_last_frame) {
                return 0; // allready read this frame's message
            }
            client_static.timedemo_last_frame = host_frame_count;
            // if this is the second frame, grab the real timedemo_start_time
            // so the bogus time on the first frame doesn't count
            if (host_frame_count == client_static.timedemo_start_frame + 1) {
                client_static.timedemo_start_time = static_cast<float>(real_time);
            }
        } else if (/* client_state.time > 0 && */ client_state.time <=
                   client_state.message_time[0]) {
            return 0; // don't need another message yet
        }
    }

    // get the next message
    assert_true(client_static.demo_file != nullptr);
    if (fread(&network_message.size_current, 4, 1, client_static.demo_file) != 1) {
        client_playback_stop();
        return 0;
    }
    vector_copy(client_state.message_view_angles[0], client_state.message_view_angles[1]);
    for (int32_t i = 0; i < 3; i++) {
        float value = 0;
        // a short read leaves the angle zero; the message read below stops the demo
        (void)fread(&value, 4, 1, client_static.demo_file);
        client_state.message_view_angles[0][i] = endian_little_float(value);
    }

    network_message.size_current = endian_little_long(network_message.size_current);
    if (network_message.size_current > MESSAGE_LENGTH_MAX) {
        system_error("Demo message > MAX_MSGLEN");
    }
    assert_true(network_message.size_current >= 0);
    assert_true(network_message.size_current <= network_message.size_max);
    int32_t result = static_cast<int32_t>(fread(
        network_message.data,
        static_cast<size_t>(network_message.size_current),
        1,
        client_static.demo_file
    ));
    if (result != 1) {
        client_playback_stop();
        return 0;
    }

    return 1;
}

/*
====================
client_message_get

Handles recording and playback of demos, on top of network_ code
====================
*/
[[nodiscard]] int32_t client_message_get(void) {
    assert_true(client_static.signon >= 0);
    assert_true(network_message.data != nullptr);

    int32_t result = 0;

    if (client_static.demo_playback) {
        return client_demo_message_read();
    }

    int32_t iteration = 0;
    for (; iteration < NETWORK_MESSAGES_PER_CALL_MAX; iteration++) {
        result = network_message_get(client_static.network_connection);

        if (result != 1 && result != 2) {
            return result;
        }

        // discard nop keepalive message
        if (network_message.size_current == 1 &&
            network_message.data[0] == SERVER_TO_CLIENT_NO_OPERATION) {
            console_printf("<-- server to client keepalive\n");
        } else {
            break;
        }
    }
    // leaving the loop through a break means the peer did not flood us
    assert_true(iteration < NETWORK_MESSAGES_PER_CALL_MAX);

    if (client_static.demo_recording) {
        client_demo_message_write();
    }

    return result;
}

/*
====================
client_stop_command

stop recording a demo
====================
*/
void client_stop_command(void) {
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    assert_true(!client_static.demo_playback || !client_static.demo_recording);

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }

    if (!client_static.demo_recording) {
        console_printf("Not recording a demo.\n");
        return;
    }

    // write a disconnect message to the demo file
    sized_buffer_clear(&network_message);
    message_byte_write(&network_message, SERVER_TO_CLIENT_DISCONNECT);
    client_demo_message_write();

    // finish up
    // nothing more can be done if closing fails
    (void)fclose(client_static.demo_file);
    client_static.demo_file = NULL;
    client_static.demo_recording = false;
    console_printf("Completed demo\n");
}

// Opens the demo file for recording, and writes the forced CD track on its first line.
static void client_demo_recording_open(char *name, int32_t track) {
    assert_true(name != nullptr);
    assert_true(track >= -1);
    //
    // open the demo file
    //
    path_extension_default(name, ".dem");

    console_printf("recording to %s.\n", name);
    client_static.demo_file = fopen(name, "wb");
    if (!client_static.demo_file) {
        console_printf("ERROR: couldn't open.\n");
        return;
    }

    client_static.force_track = track;
    // a short write only truncates the recorded demo
    (void)fprintf(client_static.demo_file, "%i\n", client_static.force_track);

    client_static.demo_recording = true;
}

/*
====================
client_record_command

record <demoname> <map> [cd track]
====================
*/
void client_record_command(void) {
    assert_true(!client_static.demo_recording || client_static.demo_file != nullptr);
    assert_true(client_static.force_track >= -1);

    int32_t character;
    char name[OPERATING_SYSTEM_PATH_MAX];
    int32_t track;

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }

    character = command_argument_count_get();
    if (character != 2 && character != 3 && character != 4) {
        console_printf("record <demoname> [<map> [cd track]]\n");
        return;
    }

    if (strstr(command_argument_get(1), "..")) {
        console_printf("Relative pathnames are not allowed.\n");
        return;
    }

    if (character == 2 && client_static.state == CLIENT_CONNECTION_STATE_CONNECTED) {
        console_printf(
            "Can not record - already connected to server\nClient demo recording must be started "
            "before connecting\n"
        );
        return;
    }

    // write the forced cd track number, or -1
    if (character == 4) {
        track = string_decimal_to_integer(command_argument_get(3));
        console_printf("Forcing CD track to %i\n", client_static.force_track);
    } else {
        track = -1;
    }

    // the text is truncated to fit the buffer
    (void)snprintf(name, sizeof(name), "%s/%s", file_game_directory, command_argument_get(1));

    //
    // start the map up
    //
    if (character > 2) {
        command_string_execute(
            string_format_temporary("map %s", command_argument_get(2)), COMMAND_SOURCE_COMMAND
        );
        if (host_error_state.pending) {
            return;
        }
    }

    client_demo_recording_open(name, track);
}

// Reads the forced CD track number from the first line of a demo.
[[nodiscard]] static int32_t client_demo_track_read(void) {
    assert_true(client_static.demo_file != nullptr);
    assert_true(client_static.demo_playback);
    // the line is an optional '-' and at most ten digits, then a newline
    constexpr int32_t TRACK_LINE_LENGTH_MAX = 12;
    bool negative = false;
    int32_t track = 0;
    int32_t track_line_length = 0;
    for (; track_line_length < TRACK_LINE_LENGTH_MAX; track_line_length++) {
        int32_t character = getc(client_static.demo_file);
        if (character == EOF) {
            system_error("client_demo_play_command: demo ends inside the CD track line");
        }
        if (character == '\n') {
            break;
        }
        if (character == '-') {
            negative = true;
        } else {
            track = track * 10 + (character - '0');
        }
    }
    assert_true(track_line_length < TRACK_LINE_LENGTH_MAX);

    return negative ? -track : track;
}

/*
====================
client_demo_play_command

play [demoname]
====================
*/
void client_demo_play_command(void) {
    char name[256];

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }

    if (command_argument_count_get() != 2) {
        console_printf("play <demoname> : plays a demo\n");
        return;
    }

    //
    // disconnect from server
    //
    client_disconnect();
    if (host_error_state.pending) {
        return;
    }

    //
    // open the demo file
    //
    assert_true(strlen(command_argument_get(1)) < sizeof(name));
    assert_true(!client_static.demo_playback);
    // the returned destination is already known; the length was asserted
    string_copy(name, command_argument_get(1));
    path_extension_default(name, ".dem");

    console_printf("Playing demo from %s.\n", name);
    client_static.demo_file = file_open_stdio(name);
    if (!client_static.demo_file) {
        console_printf("ERROR: couldn't open.\n");
        client_static.demo_number = -1; // stop demo loop
        return;
    }

    client_static.demo_playback = true;
    client_static.state = CLIENT_CONNECTION_STATE_CONNECTED;
    client_static.force_track = client_demo_track_read();
    // ZOID, fscanf is evil
    //	fscanf (client_static.demofile, "%i\n", &client_static.forcetrack);
}

/*
====================
client_timedemo_finish

====================
*/
void client_timedemo_finish(void) {
    assert_true(client_static.timedemo);
    assert_true(host_frame_count >= client_static.timedemo_start_frame);

    int32_t frames;
    float time;

    client_static.timedemo = false;

    // the first frame didn't count
    frames = (host_frame_count - client_static.timedemo_start_frame) - 1;
    time = static_cast<float>(real_time - static_cast<double>(client_static.timedemo_start_time));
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
    assert_true(host_frame_count >= 0);
    assert_true(real_time >= 0.0);

    if (command_source != COMMAND_SOURCE_COMMAND) {
        return;
    }

    if (command_argument_count_get() != 2) {
        console_printf("timedemo <demoname> : gets demo speeds\n");
        return;
    }

    client_demo_play_command();
    if (host_error_state.pending) {
        return;
    }

    // client_static.timedemo_start_time will be grabbed at the second frame of the demo, so
    // all the loading time doesn't get counted

    client_static.timedemo = true;
    client_static.timedemo_start_frame = host_frame_count;
    client_static.timedemo_last_frame = -1; // get a new message this frame
}
