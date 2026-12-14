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
#include "loop_bound.h"

static bool cd_valid = false;
static bool playing = false;
static bool was_playing = false;
static bool initialized = false;
static bool enabled = true;
static bool play_looping = false;
static float cd_volume;
static uint8_t remap[100];
static uint8_t play_track;
static uint8_t track_max;

static int32_t cd_file = -1;
static char cd_device[64] = "/dev/cdrom";

static void cd_audio_eject(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_file != -1);
    if (cd_file == -1 || !enabled) {
        return; // no cd init'd
    }

    if (ioctl(cd_file, CDROMEJECT) == -1) {
        console_debug_printf("ioctl cdromeject failed\n");
    }
}

static void cd_audio_door_close(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_file != -1);
    if (cd_file == -1 || !enabled) {
        return; // no cd init'd
    }

    if (ioctl(cd_file, CDROMCLOSETRAY) == -1) {
        console_debug_printf("ioctl cdromclosetray failed\n");
    }
}

[[nodiscard]] static int32_t cd_audio_disk_info_get(void) {
    assert_true(cd_file != -1);
    assert_true(!cd_valid || track_max >= 1);
    struct cdrom_tochdr table_of_contents_header;

    cd_valid = false;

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

// Maps and range-checks a requested track, then verifies it is an audio track.
// Returns the remapped track number, or 0 when the track cannot be played.
[[nodiscard]] static uint8_t cd_audio_track_audio_resolve(uint8_t track) {
    assert_true(cd_file != -1);
    assert_true(cd_valid);
    if (track >= sizeof(remap)) {
        console_debug_printf("CDAudio: Bad track number %u.\n", track);
        return 0; // a track number past the remap table is not a track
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
    assert_true(!playing || cd_file != -1);

    if (cd_file == -1 || !enabled) {
        return;
    }

    if (!cd_valid) {
        // success is read back through cd_valid on the next line.
        (void)cd_audio_disk_info_get();
        if (!cd_valid) {
            return;
        }
    }

    track = cd_audio_track_audio_resolve(track);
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
    assert_true(!playing || cd_file != -1);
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
    assert_true(!playing || cd_file != -1);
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
    assert_true(!was_playing || cd_file != -1);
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

// "cd reset": re-enables the device and restores the identity track map.
static void cd_command_reset(void) {
    assert_true(track_max <= 99);
    assert_true(!playing || cd_file != -1);
    enabled = true;
    if (playing) {
        cd_audio_stop();
    }
    for (int32_t count = 0; count < 100; count++) {
        remap[count] = static_cast<uint8_t>(count);
    }
    // success is read back through cd_valid on the next line.
    (void)cd_audio_disk_info_get();
}

// "cd remap": prints the non-identity track map, or sets new entries.
static void cd_command_remap(void) {
    assert_true(command_argument_count_get() >= 2);
    assert_true(sizeof(remap) >= 100);
    const int32_t result = command_argument_count_get() - 2;
    if (result <= 0) {
        for (int32_t count = 1; count < 100; count++) {
            if (remap[count] != count) {
                console_printf("  %u -> %u\n", count, remap[count]);
            }
        }
        return;
    }
    for (int32_t count = 1;
         count <= loop_bound_check(result, static_cast<int32_t>(sizeof(remap)) - 1);
         count++) {
        remap[count] = static_cast<uint8_t>(string_to_integer(command_argument_get(count + 1)));
    }
}

// "cd info": prints the track count, play state and volume.
static void cd_command_info(void) {
    assert_true(track_max <= 99);
    assert_true(!playing || cd_file != -1);
    console_printf("%u tracks\n", track_max);
    if (playing) {
        console_printf("Currently %s track %u\n", play_looping ? "looping" : "playing", play_track);
    } else if (was_playing) {
        console_printf("Paused %s track %u\n", play_looping ? "looping" : "playing", play_track);
    }
    console_printf("Volume is %f\n", static_cast<double>(cd_volume));
}

// Commands that need a disc in the drive.  Returns true when handled.
[[nodiscard]] static bool cd_command_disc(const char *command) {
    assert_true(command != nullptr);
    assert_true(cd_valid);
    if (string_compare_case_insensitive(command, "play") == 0) {
        cd_audio_play(static_cast<uint8_t>(string_to_integer(command_argument_get(2))), false);
    } else if (string_compare_case_insensitive(command, "loop") == 0) {
        cd_audio_play(static_cast<uint8_t>(string_to_integer(command_argument_get(2))), true);
    } else if (string_compare_case_insensitive(command, "stop") == 0) {
        cd_audio_stop();
    } else if (string_compare_case_insensitive(command, "pause") == 0) {
        cd_audio_pause();
    } else if (string_compare_case_insensitive(command, "resume") == 0) {
        cd_audio_resume();
    } else if (string_compare_case_insensitive(command, "eject") == 0) {
        if (playing) {
            cd_audio_stop();
        }
        cd_audio_eject();
        cd_valid = false;
    } else if (string_compare_case_insensitive(command, "info") == 0) {
        cd_command_info();
    } else {
        return false;
    }
    return true;
}

void cd_command(void) {
    assert_true(command_argument_count_get() >= 0);
    assert_true(!playing || cd_file != -1);

    if (command_argument_count_get() < 2) {
        return;
    }

    const char *command = command_argument_get(1);

    if (string_compare_case_insensitive(command, "on") == 0) {
        enabled = true;
        return;
    }

    if (string_compare_case_insensitive(command, "off") == 0) {
        if (playing) {
            cd_audio_stop();
        }
        enabled = false;
        return;
    }

    if (string_compare_case_insensitive(command, "reset") == 0) {
        cd_command_reset();
        return;
    }

    if (string_compare_case_insensitive(command, "remap") == 0) {
        cd_command_remap();
        return;
    }

    if (string_compare_case_insensitive(command, "close") == 0) {
        cd_audio_door_close();
        return;
    }

    if (!cd_valid) {
        // success is read back through cd_valid on the next line.
        (void)cd_audio_disk_info_get();
        if (!cd_valid) {
            console_printf("No CD in player.\n");
            return;
        }
    }

    // an unknown command is ignored, as before.
    (void)cd_command_disc(command);
}

void cd_audio_update(void) {
    assert_true(cd_file >= -1);
    assert_true(!playing || cd_file != -1);
    struct cdrom_subchnl sub_channel;
    static time_t check_last;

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

    if (playing && check_last < time(NULL)) {
        check_last = time(NULL) + 2; //two seconds between chks
        sub_channel.cdsc_format = CDROM_MSF;
        if (ioctl(cd_file, CDROMSUBCHNL, &sub_channel) == -1) {
            console_debug_printf("ioctl cdromsubchnl failed\n");
            playing = false;
            return;
        }
        if (sub_channel.cdsc_audiostatus != CDROM_AUDIO_PLAY &&
            sub_channel.cdsc_audiostatus != CDROM_AUDIO_PAUSED) {
            playing = false;
            if (play_looping) {
                cd_audio_play(play_track, true);
            }
        }
    }
}

int32_t cd_audio_initialize(void) {
    assert_true(
        command_line_argument_count >= 0 &&
        command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY
    );
    assert_true(cd_device[sizeof(cd_device) - 1] == 0);

    if (argument_find("-nocdaudio")) {
        return -1;
    }

    int32_t i;
    i = argument_find("-cddev");
    if (i != 0 && i < command_line_argument_count - 1) {
        string_copy_count(cd_device, command_line_argument_values[i + 1], sizeof(cd_device));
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
    assert_true(!playing || cd_file != -1);
    if (!initialized) {
        return;
    }
    cd_audio_stop();
    file_descriptor_close(cd_file);
    cd_file = -1;
}
