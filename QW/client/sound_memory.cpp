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
#include "loop_bound.h"

[[nodiscard]] uint8_t *sound_allocate(int32_t size);

static void sound_samples_convert(
    sound_effect_cache_t *sound_cache,
    int32_t in_rate,
    int32_t in_width,
    const uint8_t *data,
    int32_t out_count,
    float step_scale
) {
    assert_true(sound_cache != nullptr && data != nullptr);
    assert_true(out_count >= 0 && shared_memory != nullptr);
    if (in_rate == shared_memory->speed && in_width == 1 && sound_cache->width == 1) {
        // fast special case
        for (int32_t i = 0; i < loop_bound_check(out_count, IMAGE_PIXELS_MAX); i++) {
            (reinterpret_cast<int8_t *>(sound_cache->data))[i] =
                static_cast<int8_t>((static_cast<uint8_t>(data[i]) - 128));
        }
    } else {
        // general case
        int32_t sample_fraction = 0;
        const int32_t fraction_step = static_cast<int32_t>(step_scale * 256);
        for (int32_t i = 0; i < loop_bound_check(out_count, IMAGE_PIXELS_MAX); i++) {
            const int32_t source_sample = sample_fraction >> 8;
            sample_fraction += fraction_step;
            int32_t sample;
            if (in_width == 2) {
                sample =
                    endian_little_short((reinterpret_cast<const int16_t *>(data))[source_sample]);
            } else {
                sample = (static_cast<uint8_t>(data[source_sample]) - 128) << 8;
            }
            if (sound_cache->width == 2) {
                (reinterpret_cast<int16_t *>(sound_cache->data))[i] = static_cast<int16_t>(sample);
            } else {
                (reinterpret_cast<int8_t *>(sound_cache->data))[i] =
                    static_cast<int8_t>(sample >> 8);
            }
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
    assert_true(data != nullptr);
    assert_true(in_width == 1 || in_width == 2);
    assert_true(in_rate > 0 && shared_memory != nullptr && shared_memory->speed > 0);

    sound_effect_cache_t *sound_cache =
        static_cast<sound_effect_cache_t *>(cache_check(&sound_effect->cache));
    if (!sound_cache) {
        return;
    }

    const float step_scale =
        static_cast<float>(in_rate) /
        static_cast<float>(shared_memory->speed); // this is usually 0.5, 1, or 2

    const int32_t out_count =
        static_cast<int32_t>(static_cast<float>(sound_cache->length) / step_scale);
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

    // resample / decimate to the current source rate
    sound_samples_convert(sound_cache, in_rate, in_width, data, out_count, step_scale);
}

//=============================================================================

/*
==============
sound_load
==============
*/
sound_effect_cache_t *sound_load(sound_effect_t *sound_effect) {
    assert_true(sound_effect != nullptr);
    assert_true(shared_memory != nullptr && shared_memory->speed > 0);

    // see if still in memory
    sound_effect_cache_t *sound_cache =
        static_cast<sound_effect_cache_t *>(cache_check(&sound_effect->cache));
    if (sound_cache) {
        return sound_cache;
    }

    // load it in
    char name_buffer[256];
    string_copy(name_buffer, "sound/");
    string_append(name_buffer, sound_effect->name);

    uint8_t stack_buffer[1 * 1024]; // avoid dirtying the cache heap
    uint8_t *data = file_stack_load(name_buffer, stack_buffer, sizeof(stack_buffer));

    if (!data) {
        console_printf("Couldn't load %s\n", name_buffer);
        return NULL;
    }

    wave_info_t info = wave_info_get(sound_effect->name, data, file_size);
    if (info.channels != 1) {
        console_printf("%s is a stereo sample\n", sound_effect->name);
        return NULL;
    }

    const float step_scale =
        static_cast<float>(info.rate) / static_cast<float>(shared_memory->speed);
    int32_t length = static_cast<int32_t>(static_cast<float>(info.samples) / step_scale);

    length = length * info.width * info.channels;

    sound_cache = static_cast<sound_effect_cache_t *>(cache_allocate(
        &sound_effect->cache,
        static_cast<int32_t>(static_cast<uint32_t>(length) + sizeof(sound_effect_cache_t)),
        sound_effect->name
    ));
    if (!sound_cache) {
        return NULL;
    }

    sound_cache->length = info.samples;
    sound_cache->loop_start = info.loop_start;
    sound_cache->speed = info.rate;
    sound_cache->width = info.width;
    sound_cache->stereo = info.channels;

    sound_effect_resample(
        sound_effect, sound_cache->speed, sound_cache->width, data + info.data_offset
    );

    assert_true(sound_cache->width == 1 || sound_cache->width == 2);
    return sound_cache;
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
    assert_true(data_pointer + 2 <= interchange_file_format_end);
    int16_t value = 0;
    value = *data_pointer;
    value = static_cast<int16_t>(value + (*(data_pointer + 1) << 8));
    data_pointer += 2;
    return value;
}

[[nodiscard]] static int32_t endian_little_long_get(void) {
    assert_true(data_pointer != nullptr);
    assert_true(data_pointer + 4 <= interchange_file_format_end);
    int32_t value = 0;
    value = *data_pointer;
    value = value + (*(data_pointer + 1) << 8);
    value = value + (*(data_pointer + 2) << 16);
    value = value + (*(data_pointer + 3) << 24);
    data_pointer += 4;
    return value;
}

static void next_chunk_find(const char *name) {
    assert_true(name != nullptr);
    assert_true(chunk_last != nullptr && interchange_file_format_end != nullptr);
    for (int32_t iteration = 0; loop_iteration_check(1, iteration, FILE_LENGTH_MAX); iteration++) {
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
        if (!string_compare_limit(reinterpret_cast<const char *>(data_pointer), name, 4)) {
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

// Read the "fmt " chunk: channels, rate and width. Returns false (after
// printing why) when the chunk is missing or not Microsoft PCM.
[[nodiscard]] static bool wave_format_chunk_read(wave_info_t *info) {
    assert_true(info != nullptr);
    assert_true(interchange_file_format_data != nullptr);
    chunk_find("fmt ");
    if (!data_pointer) {
        console_printf("Missing fmt chunk\n");
        return false;
    }
    data_pointer += 8;
    const int32_t format = endian_little_short_get();
    if (format != 1) {
        console_printf("Microsoft PCM format only\n");
        return false;
    }

    info->channels = endian_little_short_get();
    info->rate = endian_little_long_get();
    data_pointer += 4 + 2;
    info->width = endian_little_short_get() / 8;
    assert_true(info->width == 1 || info->width == 2);
    return true;
}

// Read the optional "cue " chunk: the loop start and, from a following
// "LIST" chunk, the loop length.
static void wave_cue_chunk_read(wave_info_t *info) {
    assert_true(info != nullptr);
    assert_true(interchange_file_format_data != nullptr);
    // get cue chunk
    chunk_find("cue ");
    if (data_pointer) {
        data_pointer += 32;
        info->loop_start = endian_little_long_get();
        //		console_printf("loopstart=%d\n", sfx->loopstart);

        // if the next chunk is a LIST chunk, look for a cue length marker
        next_chunk_find("LIST");
        if (data_pointer) {
            if (!strncmp(
                    reinterpret_cast<char *>(data_pointer) + 28, "mark", 4
                )) { // this is not a proper parse, but it works with cooledit...
                data_pointer += 24;
                const int32_t loop_samples = endian_little_long_get(); // samples in loop
                info->samples = info->loop_start + loop_samples;
                //				console_printf("looped length: %i\n", i);
            }
        }
    } else {
        info->loop_start = -1;
    }
}

/*
============
wave_info_get
============
*/
wave_info_t wave_info_get(char *name, uint8_t *wave, int32_t wave_length) {
    assert_true(name != nullptr);
    assert_true(wave_length >= 0);
    wave_info_t info;
    memory_set(&info, 0, sizeof(info));

    if (!wave) {
        return info;
    }

    interchange_file_format_data = wave;
    interchange_file_format_end = wave + wave_length;

    // find "RIFF" chunk
    chunk_find("RIFF");
    if (!data_pointer ||
        string_compare_limit(reinterpret_cast<const char *>(data_pointer) + 8, "WAVE", 4)) {
        console_printf("Missing RIFF/WAVE chunks\n");
        return info;
    }

    // get "fmt " chunk
    interchange_file_format_data = data_pointer + 12;
    // DumpChunks ();

    if (!wave_format_chunk_read(&info)) {
        return info;
    }

    wave_cue_chunk_read(&info);

    // find data chunk
    chunk_find("data");
    if (!data_pointer) {
        console_printf("Missing data chunk\n");
        return info;
    }

    data_pointer += 4;
    assert_true(info.width > 0);
    const int32_t samples = endian_little_long_get() / info.width;

    if (info.samples) {
        if (samples < info.samples) {
            system_error("Sound %s has a bad loop length", name);
        }
    } else {
        info.samples = samples;
    }

    info.data_offset = data_pointer - wave;

    assert_true(info.data_offset >= 0 && info.data_offset <= wave_length);
    return info;
}
