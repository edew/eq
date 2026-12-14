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
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/wait.h>
#include <linux/soundcard.h>
#include <stdio.h>
#include "quake_definitions.h"

static int32_t audio_file_descriptor;
static int32_t sound_driver_initialized;

static int32_t try_rates[] = {11025, 22051, 44100, 8000};

// Gives up the sound device; a failed close changes nothing.
static void sound_device_abandon(void) {
    assert_true(audio_file_descriptor >= 0);
    assert_true(sound_driver_initialized == 0);
    (void)close(audio_file_descriptor);
}

// Opens /dev/dsp, confirms it can mmap, and gets the size of the dma buffer.
[[nodiscard]] static bool sound_device_open(struct audio_buf_info *info) {
    assert_true(info != nullptr);
    assert_true(sound_driver_initialized == 0);
    int32_t caps;

    audio_file_descriptor = open("/dev/dsp", O_RDWR);
    if (audio_file_descriptor < 0) {
        perror("/dev/dsp");
        console_printf("Could not open /dev/dsp\n");
        return false;
    }

    int32_t result = ioctl(audio_file_descriptor, SNDCTL_DSP_RESET, 0);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not reset /dev/dsp\n");
        sound_device_abandon();
        return false;
    }

    if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETCAPS, &caps) == -1) {
        perror("/dev/dsp");
        console_printf("Sound driver too old\n");
        sound_device_abandon();
        return false;
    }

    if (!(caps & DSP_CAP_TRIGGER) || !(caps & DSP_CAP_MMAP)) {
        console_printf("Sorry but your soundcard can't do this\n");
        sound_device_abandon();
        return false;
    }

    if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETOSPACE, info) == -1) {
        perror("GETOSPACE");
        console_printf("Um, can't do GETOSPACE?\n");
        sound_device_abandon();
        return false;
    }
    return true;
}

// Sets the sample bits and the speed from the environment, the command line or the device.
// Returns false when the device supports no sample rate.
[[nodiscard]] static bool sound_sample_format_choose(void) {
    assert_true(shared_memory != nullptr);
    assert_true(audio_file_descriptor >= 0);
    int32_t format = 0;
    int32_t i;

    char *string = getenv("QUAKE_SOUND_SAMPLEBITS");
    if (string) {
        shared_memory->sample_bits = string_decimal_to_integer(string);
    } else {
        i = argument_find("-sndbits");
        if (i != 0) {
            assert_true((i + 1) >= 0);
            assert_true((i + 1) < array_count(command_line_argument_values));
            shared_memory->sample_bits =
                string_decimal_to_integer(command_line_argument_values[i + 1]);
        }
    }
    if (shared_memory->sample_bits != 16 && shared_memory->sample_bits != 8) {
        // on failure the format set stays empty and the sample size stays as requested
        (void)ioctl(audio_file_descriptor, SNDCTL_DSP_GETFMTS, &format);
        if (format & AFMT_S16_LE) {
            shared_memory->sample_bits = 16;
        } else if (format & AFMT_U8) {
            shared_memory->sample_bits = 8;
        }
    }

    string = getenv("QUAKE_SOUND_SPEED");
    if (string) {
        shared_memory->speed = string_decimal_to_integer(string);
    } else if (argument_find("-sndspeed") != 0) {
        i = argument_find("-sndspeed");
        shared_memory->speed = string_decimal_to_integer(command_line_argument_values[i + 1]);
    } else {
        for (i = 0; static_cast<uint32_t>(i) < sizeof(try_rates) / 4; i++) {
            if (!ioctl(audio_file_descriptor, SNDCTL_DSP_SPEED, &try_rates[i])) {
                break;
            }
        }
        if (i >= array_count(try_rates)) {
            console_printf("No sample rate of /dev/dsp is supported\n");
            sound_device_abandon();
            return false;
        }
        shared_memory->speed = try_rates[i];
    }
    return true;
}

static void sound_channels_choose(void) {
    assert_true(shared_memory != nullptr);
    assert_true(audio_file_descriptor >= 0);
    char *string = getenv("QUAKE_SOUND_CHANNELS");
    if (string) {
        shared_memory->channels = string_decimal_to_integer(string);
    } else if (argument_find("-sndmono") != 0) {
        shared_memory->channels = 1;
    } else {
        // "-sndstereo" and the default agree
        shared_memory->channels = 2;
    }
}

// Sets stereo, speed and sample format of the device. Returns false when it refuses.
[[nodiscard]] static bool sound_device_configure(void) {
    assert_true(shared_memory != nullptr);
    assert_true(audio_file_descriptor >= 0);
    int32_t temporary = 0;
    if (shared_memory->channels == 2) {
        temporary = 1;
    }
    int32_t result = ioctl(audio_file_descriptor, SNDCTL_DSP_STEREO, &temporary);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not set /dev/dsp to stereo=%d", shared_memory->channels);
        sound_device_abandon();
        return false;
    }
    if (temporary) {
        shared_memory->channels = 2;
    } else {
        shared_memory->channels = 1;
    }

    result = ioctl(audio_file_descriptor, SNDCTL_DSP_SPEED, &shared_memory->speed);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not set /dev/dsp speed to %d", shared_memory->speed);
        sound_device_abandon();
        return false;
    }

    if (shared_memory->sample_bits == 16) {
        result = AFMT_S16_LE;
        result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETFMT, &result);
        if (result < 0) {
            perror("/dev/dsp");
            console_printf("Could not support 16-bit data.  Try 8-bit.\n");
            sound_device_abandon();
            return false;
        }
    } else if (shared_memory->sample_bits == 8) {
        result = AFMT_U8;
        result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETFMT, &result);
        if (result < 0) {
            perror("/dev/dsp");
            console_printf("Could not support 8-bit data.\n");
            sound_device_abandon();
            return false;
        }
    } else {
        perror("/dev/dsp");
        console_printf("%d-bit sound not supported.", shared_memory->sample_bits);
        sound_device_abandon();
        return false;
    }
    return true;
}

// Toggles the trigger to start the device. Returns false when it refuses.
[[nodiscard]] static bool sound_device_trigger(void) {
    assert_true(shared_memory != nullptr);
    assert_true(audio_file_descriptor >= 0);
    int32_t temporary = 0;
    int32_t result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETTRIGGER, &temporary);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not toggle.\n");
        sound_device_abandon();
        return false;
    }
    temporary = PCM_ENABLE_OUTPUT;
    result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETTRIGGER, &temporary);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not toggle.\n");
        sound_device_abandon();
        return false;
    }
    return true;
}

[[nodiscard]] bool sound_dma_initialize(void) {
    struct audio_buf_info info;

    sound_driver_initialized = 0;

    // open /dev/dsp, confirm capability to mmap, and get size of dma buffer
    if (!sound_device_open(&info)) {
        return false;
    }

    shared_memory = &sound_dma_state;
    shared_memory->split_buffer = false;

    // set sample bits & speed
    if (!sound_sample_format_choose()) {
        return false;
    }

    sound_channels_choose();

    shared_memory->samples = info.fragstotal * info.fragsize / (shared_memory->sample_bits / 8);
    shared_memory->submission_chunk = 1;

    // memory map the dma buffer

    shared_memory->buffer = static_cast<uint8_t *>(mmap(
        NULL,
        static_cast<size_t>(info.fragstotal * info.fragsize),
        PROT_WRITE,
        MAP_FILE | MAP_SHARED,
        audio_file_descriptor,
        0
    ));
    if (!shared_memory->buffer || static_cast<void *>(shared_memory->buffer) == MAP_FAILED) {
        perror("/dev/dsp");
        console_printf("Could not mmap /dev/dsp\n");
        sound_device_abandon();
        return false;
    }

    if (!sound_device_configure()) {
        return false;
    }

    // toggle the trigger & start her up
    if (!sound_device_trigger()) {
        return false;
    }

    shared_memory->sample_position = 0;

    sound_driver_initialized = 1;
    return true;
}

[[nodiscard]] int32_t sound_dma_position_get(void) {
    assert_true(sound_driver_initialized == 0 || sound_driver_initialized == 1);
    assert_true(sound_driver_initialized == 0 || shared_memory != nullptr);
    struct count_info count;

    if (!sound_driver_initialized) {
        return 0;
    }

    if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETOPTR, &count) == -1) {
        perror("/dev/dsp");
        console_printf("Uh, sound dead.\n");
        (void)close(
            audio_file_descriptor
        ); // the device is abandoned; a failed close changes nothing
        sound_driver_initialized = 0;
        return 0;
    }
    //	shm->samplepos = (count.bytes / (shm->samplebits / 8)) & (shm->samples-1);
    //	fprintf(stderr, "%d    \r", count.ptr);
    shared_memory->sample_position = count.ptr / (shared_memory->sample_bits / 8);

    return shared_memory->sample_position;
}

void sound_dma_shutdown(void) {
    assert_true(sound_driver_initialized == 0 || sound_driver_initialized == 1);
    assert_true(sound_driver_initialized == 0 || shared_memory != nullptr);
    assert_true(sound_driver_initialized == 0 || audio_file_descriptor >= 0);
    if (sound_driver_initialized) {
        (void)close(
            audio_file_descriptor
        ); // the device is abandoned; a failed close changes nothing
        sound_driver_initialized = 0;
    }
}

/*
==============
sound_dma_submit

Send sound to device if buffer isn't really the dma buffer
===============
*/
void sound_dma_submit(void) {
    assert_true(sound_driver_initialized == 0 || sound_driver_initialized == 1);
    assert_true(sound_driver_initialized == 0 || shared_memory != nullptr);
}
