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

[[nodiscard]] static bool sound_dma_device_open(struct audio_buf_info *info) {
    assert_true(info != nullptr);
    assert_true(sound_driver_initialized == 0);
    int32_t caps;

    // open /dev/dsp, confirm capability to mmap, and get size of dma buffer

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
        file_descriptor_close(audio_file_descriptor);
        return false;
    }

    if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETCAPS, &caps) == -1) {
        perror("/dev/dsp");
        console_printf("Sound driver too old\n");
        file_descriptor_close(audio_file_descriptor);
        return false;
    }

    if (!(caps & DSP_CAP_TRIGGER) || !(caps & DSP_CAP_MMAP)) {
        console_printf("Sorry but your soundcard can't do this\n");
        file_descriptor_close(audio_file_descriptor);
        return false;
    }

    if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETOSPACE, info) == -1) {
        perror("GETOSPACE");
        console_printf("Um, can't do GETOSPACE?\n");
        file_descriptor_close(audio_file_descriptor);
        return false;
    }
    return true;
}

// Pick the sample bits, speed and channel count from the environment, the
// command line, or what the sound card accepts.
[[nodiscard]] static bool sound_dma_parameters_choose(void) {
    assert_true(shared_memory != nullptr);
    assert_true(audio_file_descriptor >= 0);

    // set sample bits & speed

    char *string = getenv("QUAKE_SOUND_SAMPLEBITS");
    int32_t i;
    if (string) {
        shared_memory->sample_bits = string_integer_parse(string);
    } else {
        i = argument_find("-sndbits");
        if (i != 0) {
            shared_memory->sample_bits = string_integer_parse(command_line_argument_values[i + 1]);
        }
    }
    if (shared_memory->sample_bits != 16 && shared_memory->sample_bits != 8) {
        int32_t format;
        if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETFMTS, &format) == -1) {
            perror("/dev/dsp");
            console_printf("Could not read the sound formats\n");
            file_descriptor_close(audio_file_descriptor);
            return false;
        }
        if (format & AFMT_S16_LE) {
            shared_memory->sample_bits = 16;
        } else if (format & AFMT_U8) {
            shared_memory->sample_bits = 8;
        }
    }

    string = getenv("QUAKE_SOUND_SPEED");
    if (string) {
        shared_memory->speed = string_integer_parse(string);
    } else {
        i = argument_find("-sndspeed");
        if (i != 0) {
            shared_memory->speed = string_integer_parse(command_line_argument_values[i + 1]);
        } else {
            for (i = 0; static_cast<uint32_t>(i) < sizeof(try_rates) / 4; i++) {
                if (!ioctl(audio_file_descriptor, SNDCTL_DSP_SPEED, &try_rates[i])) {
                    break;
                }
            }
            shared_memory->speed = try_rates[i];
        }
    }

    string = getenv("QUAKE_SOUND_CHANNELS");
    if (string) {
        shared_memory->channels = string_integer_parse(string);
    } else if (argument_find("-sndmono") != 0) {
        shared_memory->channels = 1;
    } else {
        shared_memory->channels = 2; // -sndstereo, and the default
    }
    return true;
}

// Set the sample format, then toggle the trigger off and on to start playback.
[[nodiscard]] static bool sound_dma_format_and_trigger_set(void) {
    assert_true(shared_memory != nullptr);
    assert_true(audio_file_descriptor >= 0);

    if (shared_memory->sample_bits == 16) {
        int32_t result = AFMT_S16_LE;
        result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETFMT, &result);
        if (result < 0) {
            perror("/dev/dsp");
            console_printf("Could not support 16-bit data.  Try 8-bit.\n");
            file_descriptor_close(audio_file_descriptor);
            return false;
        }
    } else if (shared_memory->sample_bits == 8) {
        int32_t result = AFMT_U8;
        result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETFMT, &result);
        if (result < 0) {
            perror("/dev/dsp");
            console_printf("Could not support 8-bit data.\n");
            file_descriptor_close(audio_file_descriptor);
            return false;
        }
    } else {
        perror("/dev/dsp");
        console_printf("%d-bit sound not supported.", shared_memory->sample_bits);
        file_descriptor_close(audio_file_descriptor);
        return false;
    }

    // toggle the trigger & start her up

    int32_t temporary = 0;
    int32_t result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETTRIGGER, &temporary);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not toggle.\n");
        file_descriptor_close(audio_file_descriptor);
        return false;
    }
    temporary = PCM_ENABLE_OUTPUT;
    result = ioctl(audio_file_descriptor, SNDCTL_DSP_SETTRIGGER, &temporary);
    if (result < 0) {
        perror("/dev/dsp");
        console_printf("Could not toggle.\n");
        file_descriptor_close(audio_file_descriptor);
        return false;
    }
    return true;
}

// Put the opened device into the chosen stereo, speed and format, then start it.
[[nodiscard]] static bool sound_dma_device_configure(void) {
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
        file_descriptor_close(audio_file_descriptor);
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
        file_descriptor_close(audio_file_descriptor);
        return false;
    }

    return sound_dma_format_and_trigger_set();
}

bool sound_dma_initialize(void) {
    assert_true(
        command_line_argument_count >= 0 &&
        command_line_argument_count <= COMMAND_LINE_ARGUMENT_VALUES_CAPACITY
    );
    assert_true(sound_driver_initialized == 0 || sound_driver_initialized == 1);
    sound_driver_initialized = 0;

    struct audio_buf_info info;
    if (!sound_dma_device_open(&info)) {
        return false;
    }

    shared_memory = &sound_dma_state;
    shared_memory->split_buffer = false;

    if (!sound_dma_parameters_choose()) {
        return false;
    }

    const int32_t bytes_per_sample = shared_memory->sample_bits / 8;
    assert_true(bytes_per_sample > 0);
    shared_memory->samples = info.fragstotal * info.fragsize / bytes_per_sample;
    shared_memory->submission_chunk = 1;

    // memory map the dma buffer: startup only, the sound card owns the memory

    shared_memory->buffer = static_cast<uint8_t *>(mmap(
        NULL,
        static_cast<size_t>(info.fragstotal * info.fragsize),
        PROT_WRITE,
        MAP_FILE | MAP_SHARED,
        audio_file_descriptor,
        0
    ));
    if (!shared_memory->buffer) {
        perror("/dev/dsp");
        console_printf("Could not mmap /dev/dsp\n");
        file_descriptor_close(audio_file_descriptor);
        return false;
    }

    if (!sound_dma_device_configure()) {
        return false;
    }

    shared_memory->sample_position = 0;

    assert_true(shared_memory->samples > 0 && shared_memory->buffer != nullptr);
    assert_true(shared_memory->channels == 1 || shared_memory->channels == 2);
    sound_driver_initialized = 1;
    return true;
}

int32_t sound_dma_position_get(void) {
    assert_true(sound_driver_initialized == 0 || sound_driver_initialized == 1);
    assert_true(sound_driver_initialized == 0 || audio_file_descriptor >= 0);
    struct count_info count;

    if (!sound_driver_initialized) {
        return 0;
    }

    if (ioctl(audio_file_descriptor, SNDCTL_DSP_GETOPTR, &count) == -1) {
        perror("/dev/dsp");
        console_printf("Uh, sound dead.\n");
        file_descriptor_close(audio_file_descriptor);
        sound_driver_initialized = 0;
        return 0;
    }
    //	shm->samplepos = (count.bytes / (shm->samplebits / 8)) & (shm->samples-1);
    //	fprintf(stderr, "%d    \r", count.ptr);
    assert_true(shared_memory->sample_bits == 8 || shared_memory->sample_bits == 16);
    shared_memory->sample_position = count.ptr / (shared_memory->sample_bits / 8);

    assert_true(shared_memory->sample_position >= 0);
    return shared_memory->sample_position;
}

void sound_dma_shutdown(void) {
    assert_true(sound_driver_initialized == 0 || sound_driver_initialized == 1);
    assert_true(sound_driver_initialized == 0 || audio_file_descriptor >= 0);
    if (sound_driver_initialized) {
        file_descriptor_close(audio_file_descriptor);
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
