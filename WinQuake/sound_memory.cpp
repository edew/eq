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
// sound_memory.cpp: sound caching

#include "quake_definitions.h"

[[nodiscard]] uint8_t *sound_allocate(int32_t size);

// The general resampling case: steps through the source with a fixed point
// fraction and converts to the cache entry's sample width.
static void sound_samples_convert(
    sound_effect_cache_t *sound_cache,
    int32_t in_width,
    uint8_t *data,
    float step_scale,
    int32_t out_count
) {
    assert_true(sound_cache != nullptr);
    assert_true(data != nullptr);
    assert_true(out_count >= 0);
    assert_true(out_count <= MEMORY_BLOCK_SIZE_MAX);

    int32_t sample_fraction = 0;
    int32_t fraction_step = static_cast<int32_t>(step_scale * 256);
    for (int32_t i = 0; i < out_count; i++) {
        int32_t source_sample = sample_fraction >> 8;
        sample_fraction += fraction_step;
        int32_t sample;
        if (in_width == 2) {
            sample = endian_little_short((reinterpret_cast<int16_t *>(data))[source_sample]);
        } else {
            sample = (data[source_sample] - 128) << 8;
        }
        if (sound_cache->width == 2) {
            (reinterpret_cast<int16_t *>(sound_cache->data))[i] = static_cast<int16_t>(sample);
        } else {
            (reinterpret_cast<signed char *>(sound_cache->data))[i] =
                static_cast<signed char>(sample >> 8);
        }
    }
}

/*
================
sound_effect_resample
================
*/
static void sound_effect_resample(
    sound_effect_t *sound_effect, int32_t in_rate, int32_t in_width, uint8_t *data
) {
    assert_true(sound_effect != nullptr);
    assert_true(in_width >= 0);
    assert_true(data != nullptr);

    sound_effect_cache_t *sound_cache =
        static_cast<sound_effect_cache_t *>(cache_check(&sound_effect->cache));
    if (!sound_cache) {
        return;
    }

    float step_scale = static_cast<float>(in_rate) /
                       static_cast<float>(shared_memory->speed); // this is usually 0.5, 1, or 2

    int32_t out_count = static_cast<int32_t>(static_cast<float>(sound_cache->length) / step_scale);
    sound_cache->length = out_count;
    if (sound_cache->loop_start != -1) {
        sound_cache->loop_start =
            static_cast<int32_t>(static_cast<float>(sound_cache->loop_start) / step_scale);
    }

    sound_cache->speed = shared_memory->speed;
    if (static_cast<bool>(load_as_8_bit.value)) {
        sound_cache->width = 1;
    } else {
        sound_cache->width = in_width;
    }
    sound_cache->stereo = 0;

    assert_true(out_count >= 0);
    assert_true(out_count <= MEMORY_BLOCK_SIZE_MAX);

    // resample / decimate to the current source rate

    if (in_rate == shared_memory->speed && in_width == 1 && sound_cache->width == 1) {
        // fast special case
        for (int32_t i = 0; i < out_count; i++) {
            (reinterpret_cast<signed char *>(sound_cache->data))[i] =
                static_cast<int8_t>((data[i] - 128));
        }
    } else {
        // general case
        sound_samples_convert(sound_cache, in_width, data, step_scale, out_count);
    }
}

//=============================================================================

// Allocates the cache entry for a decoded wave and fills it with the
// resampled sound data.
[[nodiscard]] static sound_effect_cache_t *
sound_cache_create(sound_effect_t *string, wave_info_t info, uint8_t *data) {
    assert_true(string != nullptr);
    assert_true(data != nullptr);

    assert_true(info.rate > 0);
    float step_scale = static_cast<float>(info.rate) / static_cast<float>(shared_memory->speed);
    int32_t length = static_cast<int32_t>(static_cast<float>(info.samples) / step_scale);

    length = length * info.width * info.channels;

    sound_effect_cache_t *sound_cache = static_cast<sound_effect_cache_t *>(cache_allocate(
        &string->cache,
        static_cast<int32_t>(static_cast<uint32_t>(length) + sizeof(sound_effect_cache_t)),
        string->name
    ));
    if (!sound_cache) {
        return NULL;
    }

    sound_cache->length = info.samples;
    sound_cache->loop_start = info.loop_start;
    sound_cache->speed = info.rate;
    sound_cache->width = info.width;
    sound_cache->stereo = info.channels;

    sound_effect_resample(string, sound_cache->speed, sound_cache->width, data + info.data_offset);

    return sound_cache;
}

/*
==============
sound_load
==============
*/
[[nodiscard]] sound_effect_cache_t *sound_load(sound_effect_t *string) {
    assert_true(shared_memory != nullptr);
    assert_true(shared_memory->speed > 0);
    assert_true(string != nullptr);

    char name_buffer[256];
    uint8_t stack_buffer[1 * 1024]; // avoid dirtying the cache heap

    // see if still in memory
    sound_effect_cache_t *sound_cache =
        static_cast<sound_effect_cache_t *>(cache_check(&string->cache));
    if (sound_cache) {
        return sound_cache;
    }

    //console_printf ("sound_load: %x\n", (int)stackbuf);
    // load it in
    string_copy(name_buffer, "sound/");
    string_concatenate(name_buffer, string->name);

    //	console_printf ("loading %s\n",namebuffer);

    uint8_t *data = file_stack_load(name_buffer, stack_buffer, sizeof(stack_buffer));

    if (!data) {
        console_printf("Couldn't load %s\n", name_buffer);
        return NULL;
    }

    wave_info_t info = wave_info_get(string->name, data, file_size);
    if (info.channels != 1) {
        console_printf("%s is a stereo sample\n", string->name);
        return NULL;
    }

    return sound_cache_create(string, info, data);
}

/*
===============================================================================

WAV loading

===============================================================================
*/

static uint8_t *data_pointer;
static uint8_t *interchange_file_format_end;
static uint8_t *chunk_last;
static uint8_t *interchange_file_format_data;
static int32_t interchange_file_format_chunk_length;

[[nodiscard]] static int16_t endian_little_short_get(void) {
    assert_true(data_pointer != nullptr);
    assert_true(interchange_file_format_data != nullptr);
    int16_t value = 0;
    value = *data_pointer;
    value = static_cast<int16_t>(value + (*(data_pointer + 1) << 8));
    data_pointer += 2;
    return value;
}

[[nodiscard]] static int32_t endian_little_long_get(void) {
    assert_true(data_pointer != nullptr);
    assert_true(interchange_file_format_data != nullptr);
    int32_t value = 0;
    value = *data_pointer;
    value = value + (*(data_pointer + 1) << 8);
    value = value + (*(data_pointer + 2) << 16);
    value = value + (*(data_pointer + 3) << 24);
    data_pointer += 4;
    return value;
}

// a chunk takes at least its eight byte header
[[nodiscard]] static int32_t chunks_count_max(void) {
    assert_true(interchange_file_format_data != nullptr);
    assert_true(interchange_file_format_end >= interchange_file_format_data);
    return static_cast<int32_t>(interchange_file_format_end - interchange_file_format_data) / 8 + 1;
}

static void next_chunk_find(const char *name) {
    assert_true(name != nullptr);

    for (int32_t chunk = 0; loop_iteration_check(true, chunk, FILE_LENGTH_MAX); chunk++) {
        assert_true(chunk < chunks_count_max());
        data_pointer = chunk_last;

        if (data_pointer >= interchange_file_format_end) { // didn't find the chunk
            data_pointer = NULL;
            return;
        }

        data_pointer += 4;
        interchange_file_format_chunk_length = endian_little_long_get();
        if (interchange_file_format_chunk_length < 0) {
            data_pointer = NULL;
            return;
        }
        //		if (interchange_file_format_chunk_length > 1024*1024)
        //			system_error ("next_chunk_find: %i length is past the 1 meg sanity limit", interchange_file_format_chunk_length);
        data_pointer -= 8;
        chunk_last = data_pointer + 8 + ((interchange_file_format_chunk_length + 1) & ~1);
        if (!string_compare_limited(reinterpret_cast<char *>(data_pointer), name, 4)) {
            return;
        }
    }
}

static void chunk_find(const char *name) {
    assert_true(name != nullptr);
    assert_true(interchange_file_format_data != nullptr);
    chunk_last = interchange_file_format_data;
    next_chunk_find(name);
}

[[maybe_unused]] static void chunks_dump(void) {
    assert_true(interchange_file_format_data != nullptr);
    char string[5];

    string[4] = 0;
    data_pointer = interchange_file_format_data;
    for (int32_t chunk = 0; loop_iteration_check(true, chunk, FILE_LENGTH_MAX); chunk++) {
        assert_true(chunk < chunks_count_max());
        (void)memcpy(string, data_pointer, 4); // the result is the destination pointer
        data_pointer += 4;
        interchange_file_format_chunk_length = endian_little_long_get();
        console_printf(
            "0x%x : %s (%d)\n",
            static_cast<int32_t>(reinterpret_cast<intptr_t>(data_pointer - 4)),
            string,
            interchange_file_format_chunk_length
        );
        data_pointer += (interchange_file_format_chunk_length + 1) & ~1;
        if (data_pointer >= interchange_file_format_end) {
            break;
        }
    }
}

// Reads the optional cue chunk (and a following LIST chunk) for the loop
// start and the looped length.
static void wave_cue_parse(wave_info_t *info) {
    assert_true(info != nullptr);
    assert_true(interchange_file_format_data != nullptr);

    chunk_find("cue ");
    if (data_pointer) {
        data_pointer += 32;
        info->loop_start = endian_little_long_get();

        // if the next chunk is a LIST chunk, look for a cue length marker
        next_chunk_find("LIST");
        if (data_pointer) {
            if (!strncmp(
                    reinterpret_cast<char *>(data_pointer) + 28, "mark", 4
                )) { // this is not a proper parse, but it works with cooledit...
                data_pointer += 24;
                int32_t loop_samples = endian_little_long_get(); // samples in loop
                info->samples = info->loop_start + loop_samples;
            }
        }
    } else {
        info->loop_start = -1;
    }
}

// Reads the "fmt " chunk: only Microsoft PCM is accepted.  Returns false,
// after printing why, when the chunk is missing or is another format.
[[nodiscard]] static bool wave_format_parse(wave_info_t *info) {
    assert_true(info != nullptr);
    assert_true(data_pointer != nullptr);

    // get "fmt " chunk
    interchange_file_format_data = data_pointer + 12;

    chunk_find("fmt ");
    if (!data_pointer) {
        console_printf("Missing fmt chunk\n");
        return false;
    }
    data_pointer += 8;
    int32_t format = endian_little_short_get();
    if (format != 1) {
        console_printf("Microsoft PCM format only\n");
        return false;
    }

    info->channels = endian_little_short_get();
    info->rate = endian_little_long_get();
    data_pointer += 4 + 2;
    info->width = endian_little_short_get() / 8;
    return true;
}

/*
============
wave_info_get
============
*/
[[nodiscard]] wave_info_t wave_info_get(char *name, uint8_t *wave, int32_t wave_length) {
    assert_true(name != nullptr);
    assert_true(wave_length >= 0);

    wave_info_t info;

    (void)memset(&info, 0, sizeof(info)); // the result is the destination pointer

    if (!wave) {
        return info;
    }

    interchange_file_format_data = wave;
    interchange_file_format_end = wave + wave_length;

    // find "RIFF" chunk
    chunk_find("RIFF");
    if (!data_pointer ||
        string_compare_limited(reinterpret_cast<char *>(data_pointer) + 8, "WAVE", 4)) {
        console_printf("Missing RIFF/WAVE chunks\n");
        return info;
    }

    if (!wave_format_parse(&info)) {
        return info;
    }

    wave_cue_parse(&info);

    // find data chunk
    chunk_find("data");
    if (!data_pointer) {
        console_printf("Missing data chunk\n");
        return info;
    }

    data_pointer += 4;
    assert_true(info.width > 0);
    int32_t samples = endian_little_long_get() / info.width;

    if (info.samples) {
        if (samples < info.samples) {
            system_error("Sound %s has a bad loop length", name);
        }
    } else {
        info.samples = samples;
    }

    info.data_offset = data_pointer - wave;

    return info;
}
