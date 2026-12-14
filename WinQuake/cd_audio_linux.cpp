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
// Quake is a trademark of Id Software, Inc., (c) 1996 Id Software, Inc. All
// rights reserved.

#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <sys/types.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <errno.h>

#include <linux/cdrom.h>

#include "quake_definitions.h"

static bool cd_valid = false;
static bool playing = false;
static bool was_playing = false;
static bool initialized = false;
static bool enabled = true;
static bool play_looping = false;
static float cd_volume;
// a compact disc holds at most 99 tracks, and track numbers start at 1
constexpr int32_t CD_TRACKS_MAX = 100;
static uint8_t remap[CD_TRACKS_MAX];
static uint8_t play_track;
static uint8_t track_max;

static int32_t cd_file = -1;
static char cd_device[64] = "/dev/cdrom";

static void cd_audio_eject(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    if (cd_file == -1 || !enabled) {
        return; // no cd init'd
    }

    if (ioctl(cd_file, CDROMEJECT) == -1) {
        console_debug_printf("ioctl cdromeject failed\n");
    }
}

static void cd_audio_door_close(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    if (cd_file == -1 || !enabled) {
        return; // no cd init'd
    }

    if (ioctl(cd_file, CDROMCLOSETRAY) == -1) {
        console_debug_printf("ioctl cdromclosetray failed\n");
    }
}

[[nodiscard]] static int32_t cd_audio_disk_info_get(void) {
    assert_true(cd_file >= 0);
    assert_true(cd_device[0] != 0);

    cd_valid = false;

    struct cdrom_tochdr table_of_contents_header;
    if (ioctl(cd_file, CDROMREADTOCHDR, &table_of_contents_header) == -1) {
        console_debug_printf("ioctl cdromreadtochdr failed\n");
        return -1;
    }

    if (table_of_contents_header.cdth_trk0 < 1) {
        console_debug_printf("CDAudio: no music tracks\n");
        return -1;
    }

    cd_valid = true;
    track_max = table_of_contents_header.cdth_trk1;

    return 0;
}

// Checks that track can be played: the disc is readable, the remapped track number is in
// range and the track is audio. Returns the remapped track, or 0 when it cannot be played.
[[nodiscard]] static uint8_t cd_audio_track_playable(uint8_t track) {
    assert_true(cd_file >= 0);
    assert_true(enabled);

    if (!cd_valid) {
        // cd_valid records whether the disc information could be read
        (void)cd_audio_disk_info_get();
        if (!cd_valid) {
            return 0;
        }
    }

    if (track >= array_count(remap)) {
        console_debug_printf("CDAudio: Bad track number %u.\n", track);
        return 0;
    }
    track = remap[track];

    if (track < 1 || track > track_max) {
        console_debug_printf("CDAudio: Bad track number %u.\n", track);
        return 0;
    }

    // don't try to play a non-audio track
    struct cdrom_tocentry entry;
    entry.cdte_track = track;
    entry.cdte_format = CDROM_MSF;
    if (ioctl(cd_file, CDROMREADTOCENTRY, &entry) == -1) {
        console_debug_printf("ioctl cdromreadtocentry failed\n");
        return 0;
    }
    if (entry.cdte_ctrl == CDROM_DATA_TRACK) {
        console_printf("CDAudio: track %i is not audio\n", track);
        return 0;
    }
    return track;
}

void cd_audio_play(uint8_t track, bool looping) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);

    if (cd_file == -1 || !enabled) {
        return;
    }

    track = cd_audio_track_playable(track);
    if (track == 0) {
        return;
    }

    if (playing) {
        if (play_track == track) {
            return;
        }
        cd_audio_stop();
    }

    struct cdrom_ti track_info;
    track_info.cdti_trk0 = track;
    track_info.cdti_trk1 = track;
    track_info.cdti_ind0 = 1;
    track_info.cdti_ind1 = 99;

    if (ioctl(cd_file, CDROMPLAYTRKIND, &track_info) == -1) {
        console_debug_printf("ioctl cdromplaytrkind failed\n");
        return;
    }

    if (ioctl(cd_file, CDROMRESUME) == -1) {
        console_debug_printf("ioctl cdromresume failed\n");
    }

    play_looping = looping;
    play_track = track;
    playing = true;

    if (static_cast<double>(cd_volume) == 0.0) {
        cd_audio_pause();
    }
}

void cd_audio_stop(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    if (cd_file == -1 || !enabled) {
        return;
    }

    if (!playing) {
        return;
    }

    if (ioctl(cd_file, CDROMSTOP) == -1) {
        console_debug_printf("ioctl cdromstop failed (%d)\n", errno);
    }

    was_playing = false;
    playing = false;
}

void cd_audio_pause(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    if (cd_file == -1 || !enabled) {
        return;
    }

    if (!playing) {
        return;
    }

    if (ioctl(cd_file, CDROMPAUSE) == -1) {
        console_debug_printf("ioctl cdrompause failed\n");
    }

    was_playing = playing;
    playing = false;
}

void cd_audio_resume(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    if (cd_file == -1 || !enabled) {
        return;
    }

    if (!cd_valid) {
        return;
    }

    if (!was_playing) {
        return;
    }

    if (ioctl(cd_file, CDROMRESUME) == -1) {
        console_debug_printf("ioctl cdromresume failed\n");
    }
    playing = true;
}

// Handles the cd commands that do not need a disc: on, off, reset, remap and close.
// Returns true when command was one of them.
[[nodiscard]] static bool cd_command_setup(const char *command) {
    assert_true(command != nullptr);
    assert_true(cd_file >= -1);

    if (string_compare_case_insensitive(command, "on") == 0) {
        enabled = true;
        return true;
    }

    if (string_compare_case_insensitive(command, "off") == 0) {
        if (playing) {
            cd_audio_stop();
        }
        enabled = false;
        return true;
    }

    if (string_compare_case_insensitive(command, "reset") == 0) {
        enabled = true;
        if (playing) {
            cd_audio_stop();
        }
        for (int32_t count = 0; count < 100; count++) {
            remap[count] = static_cast<uint8_t>(count);
        }
        // cd_valid records whether the disc information could be read
        (void)cd_audio_disk_info_get();
        return true;
    }

    if (string_compare_case_insensitive(command, "remap") == 0) {
        int32_t result = command_argument_count_get() - 2;
        if (result <= 0) {
            for (int32_t count = 1; count < 100; count++) {
                if (remap[count] != count) {
                    console_printf("  %u -> %u\n", count, remap[count]);
                }
            }
            return true;
        }
        assert_true(result <= CD_TRACKS_MAX);
        assert_true(result < array_count(remap));
        for (int32_t count = 1; count <= result; count++) {
            remap[count] = static_cast<uint8_t>(string_to_integer(command_argument_get(count + 1)));
        }
        return true;
    }

    if (string_compare_case_insensitive(command, "close") == 0) {
        cd_audio_door_close();
        return true;
    }

    return false;
}

// Prints the number of tracks, what is playing and the volume.
static void cd_audio_info_print(void) {
    assert_true(cd_file >= -1);
    assert_true(cd_valid);

    console_printf("%u tracks\n", track_max);
    if (playing) {
        console_printf("Currently %s track %u\n", play_looping ? "looping" : "playing", play_track);
    } else if (was_playing) {
        console_printf("Paused %s track %u\n", play_looping ? "looping" : "playing", play_track);
    }
    console_printf("Volume is %f\n", static_cast<double>(cd_volume));
}

// Handles the cd commands that need a disc: play, loop, stop, pause, resume, eject and info.
static void cd_command_playback(const char *command) {
    assert_true(command != nullptr);
    assert_true(cd_file >= -1);

    if (!cd_valid) {
        // cd_valid records whether the disc information could be read
        (void)cd_audio_disk_info_get();
        if (!cd_valid) {
            console_printf("No CD in player.\n");
            return;
        }
    }

    if (string_compare_case_insensitive(command, "play") == 0) {
        cd_audio_play(static_cast<uint8_t>(string_to_integer(command_argument_get(2))), false);
        return;
    }

    if (string_compare_case_insensitive(command, "loop") == 0) {
        cd_audio_play(static_cast<uint8_t>(string_to_integer(command_argument_get(2))), true);
        return;
    }

    if (string_compare_case_insensitive(command, "stop") == 0) {
        cd_audio_stop();
        return;
    }

    if (string_compare_case_insensitive(command, "pause") == 0) {
        cd_audio_pause();
        return;
    }

    if (string_compare_case_insensitive(command, "resume") == 0) {
        cd_audio_resume();
        return;
    }

    if (string_compare_case_insensitive(command, "eject") == 0) {
        if (playing) {
            cd_audio_stop();
        }
        cd_audio_eject();
        cd_valid = false;
        return;
    }

    if (string_compare_case_insensitive(command, "info") == 0) {
        cd_audio_info_print();
        return;
    }
}

void cd_command(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);

    if (command_argument_count_get() < 2) {
        return;
    }

    char *command = command_argument_get(1);

    if (cd_command_setup(command)) {
        return;
    }

    cd_command_playback(command);
}

void cd_audio_update(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    static time_t last_check;

    if (!enabled) {
        return;
    }

    if (!float_is_exactly(background_music_volume.value, cd_volume)) {
        if (static_cast<bool>(cd_volume)) {
            console_variable_value_set("bgmvolume", 0.0);
            cd_volume = background_music_volume.value;
            cd_audio_pause();
        } else {
            console_variable_value_set("bgmvolume", 1.0);
            cd_volume = background_music_volume.value;
            cd_audio_resume();
        }
    }

    if (playing && last_check < time(NULL)) {
        last_check = time(NULL) + 2; //two seconds between chks
        struct cdrom_subchnl subchannel;
        subchannel.cdsc_format = CDROM_MSF;
        if (ioctl(cd_file, CDROMSUBCHNL, &subchannel) == -1) {
            console_debug_printf("ioctl cdromsubchnl failed\n");
            playing = false;
            return;
        }
        if (subchannel.cdsc_audiostatus != CDROM_AUDIO_PLAY &&
            subchannel.cdsc_audiostatus != CDROM_AUDIO_PAUSED) {
            playing = false;
            if (play_looping) {
                cd_audio_play(play_track, true);
            }
        }
    }
}

[[nodiscard]] int32_t cd_audio_initialize(void) {
    if (client_static.state == CLIENT_CONNECTION_STATE_DEDICATED) {
        return -1;
    }

    if (argument_find("-nocdaudio")) {
        return -1;
    }

    int32_t i;
    i = argument_find("-cddev");
    if (i != 0 && i < command_line_argument_count - 1) {
        assert_true((i + 1) >= 0);
        assert_true((i + 1) < array_count(command_line_argument_values));
        // the result is the destination pointer
        (void)strncpy(cd_device, command_line_argument_values[i + 1], sizeof(cd_device));
        cd_device[sizeof(cd_device) - 1] = 0;
    }

    cd_file = open(cd_device, O_RDONLY);
    if (cd_file == -1) {
        console_printf("CDAudio_Init: open of \"%s\" failed (%i)\n", cd_device, errno);
        cd_file = -1;
        return -1;
    }

    for (i = 0; i < 100; i++) {
        remap[i] = static_cast<uint8_t>(i);
    }
    initialized = true;
    enabled = true;

    if (cd_audio_disk_info_get()) {
        console_printf("CDAudio_Init: No CD in player.\n");
        cd_valid = false;
    }

    command_add("cd", COMMAND_CD_COMMAND);

    console_printf("CD Audio Initialized\n");

    return 0;
}

void cd_audio_shutdown(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_valid);
    if (!initialized) {
        return;
    }
    cd_audio_stop();
    // the disc drive is released at exit; a failed close changes nothing
    (void)close(cd_file);
    cd_file = -1;
}
