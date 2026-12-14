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
// sound_mix.cpp -- portable code to mix sounds for sound_dma.cpp

#include "quake_definitions.h"
#include "loop_bound.h"

constexpr int32_t PAINT_BUFFER_SIZE = 512;
// paint passes over the DMA buffer in one update: each paints at least a sample
constexpr int32_t SOUND_PAINT_PASSES_MAX = 1 << 20;
static sound_sample_pair_t paint_buffer[PAINT_BUFFER_SIZE];
static int32_t sound_scale_table[32][256];
static int32_t *sound_paint_samples, sound_linear_count, sound_volume_scale;
static int16_t *sound_out;

static void sound_linear_blast_stereo_16_write(void);

static void sound_linear_blast_stereo_16_write(void) {
    assert_true(sound_paint_samples != nullptr);
    assert_true(sound_out != nullptr);
    assert_true(sound_linear_count >= 0 && sound_linear_count <= PAINT_BUFFER_SIZE * 2);

    for (int32_t i = 0; i < loop_bound_check(sound_linear_count, PAINT_BUFFER_SIZE * 2); i += 2) {
        int32_t value = (sound_paint_samples[i] * sound_volume_scale) >> 8;
        if (value > 0x7fff) {
            sound_out[i] = 0x7fff;
        } else if (value < static_cast<int16_t>(0x8000)) {
            sound_out[i] = static_cast<int16_t>(0x8000);
        } else {
            sound_out[i] = static_cast<int16_t>(value);
        }

        value = (sound_paint_samples[i + 1] * sound_volume_scale) >> 8;
        if (value > 0x7fff) {
            sound_out[i + 1] = 0x7fff;
        } else if (value < static_cast<int16_t>(0x8000)) {
            sound_out[i + 1] = static_cast<int16_t>(0x8000);
        } else {
            sound_out[i + 1] = static_cast<int16_t>(value);
        }
    }
}

static void sound_stereo_16_transfer(int32_t end_time) {
    assert_true(shared_memory != nullptr);
    assert_true(end_time >= painted_time);
    assert_true(
        shared_memory->samples > 1 && (shared_memory->samples & (shared_memory->samples - 1)) == 0
    );

    sound_volume_scale = static_cast<int32_t>(sound_volume.value * 256);

    sound_paint_samples = reinterpret_cast<int32_t *>(paint_buffer);
    int32_t left_painted_time = painted_time;

    uint32_t *dma_words;
    {
        dma_words = reinterpret_cast<uint32_t *>(shared_memory->buffer);
    }

    for (int32_t iteration = 0;
         loop_iteration_check(left_painted_time < end_time, iteration, SOUND_PAINT_PASSES_MAX);
         iteration++) {
        // handle recirculating buffer issues
        int32_t left_position = left_painted_time & ((shared_memory->samples >> 1) - 1);

        sound_out = reinterpret_cast<int16_t *>(dma_words) + (left_position << 1);

        sound_linear_count = (shared_memory->samples >> 1) - left_position;
        if (left_painted_time + sound_linear_count > end_time) {
            sound_linear_count = end_time - left_painted_time;
        }

        sound_linear_count <<= 1;

        // write a linear blast of samples
        sound_linear_blast_stereo_16_write();

        sound_paint_samples += sound_linear_count;
        left_painted_time += (sound_linear_count >> 1);
    }
}

static void sound_paint_buffer_transfer(int32_t end_time) {
    assert_true(shared_memory != nullptr);
    assert_true(end_time >= painted_time);
    assert_true(shared_memory->channels == 1 || shared_memory->channels == 2);

    if (shared_memory->sample_bits == 16 && shared_memory->channels == 2) {
        sound_stereo_16_transfer(end_time);
        return;
    }

    int32_t *position = reinterpret_cast<int32_t *>(paint_buffer);
    int32_t count = (end_time - painted_time) * shared_memory->channels;
    int32_t out_mask = shared_memory->samples - 1;
    int32_t output_index = painted_time * shared_memory->channels & out_mask;
    int32_t step = 3 - shared_memory->channels;
    int32_t volume_fixed = static_cast<int32_t>(sound_volume.value * 256);

    uint32_t *dma_words;
    {
        dma_words = reinterpret_cast<uint32_t *>(shared_memory->buffer);
    }

    int32_t value;
    if (shared_memory->sample_bits == 16) {
        int16_t *output = reinterpret_cast<int16_t *>(dma_words);
        for (int32_t iteration = 0; loop_iteration_check(count--, iteration, PAINT_BUFFER_SIZE);
             iteration++) {
            value = (*position * volume_fixed) >> 8;
            position += step;
            if (value > 0x7fff) {
                value = 0x7fff;
            } else if (value < static_cast<int16_t>(0x8000)) {
                value = static_cast<int16_t>(0x8000);
            }
            output[output_index] = static_cast<int16_t>(value);
            output_index = (output_index + 1) & out_mask;
        }
    } else if (shared_memory->sample_bits == 8) {
        uint8_t *output = reinterpret_cast<uint8_t *>(dma_words);
        for (int32_t iteration = 0; loop_iteration_check(count--, iteration, PAINT_BUFFER_SIZE);
             iteration++) {
            value = (*position * volume_fixed) >> 8;
            position += step;
            if (value > 0x7fff) {
                value = 0x7fff;
            } else if (value < static_cast<int16_t>(0x8000)) {
                value = static_cast<int16_t>(0x8000);
            }
            output[output_index] = static_cast<uint8_t>((value >> 8) + 128);
            output_index = (output_index + 1) & out_mask;
        }
    }
}

/*
===============================================================================

CHANNEL MIXING

===============================================================================
*/

static void sound_channel_from_8_paint(
    sound_channel_t *channel, sound_effect_cache_t *sound_cache, int32_t count
);
static void sound_channel_from_16_paint(
    sound_channel_t *channel, sound_effect_cache_t *sound_cache, int32_t count
);

// Paints one channel into the paint buffer from painted_time up to end.
static void sound_channel_span_paint(sound_channel_t *channel, int32_t end) {
    assert_true(channel != nullptr);
    assert_true(end > painted_time);
    if (!channel->sound_effect) {
        return;
    }
    if (!channel->left_volume && !channel->right_volume) {
        return;
    }
    sound_effect_cache_t *sound_cache = sound_load(channel->sound_effect);
    if (!sound_cache) {
        return;
    }

    int32_t local_time = painted_time;

    for (int32_t painted = 0;
         loop_iteration_check(local_time < end, painted, SOUND_PAINT_PASSES_MAX);
         painted++) { // paint up to end
        int32_t count;
        if (channel->end < end) {
            count = channel->end - local_time;
        } else {
            count = end - local_time;
        }

        if (count > 0) {
            if (sound_cache->width == 1) {
                sound_channel_from_8_paint(channel, sound_cache, count);
            } else {
                sound_channel_from_16_paint(channel, sound_cache, count);
            }

            local_time += count;
        }

        // if at end of loop, restart
        if (local_time >= channel->end) {
            if (sound_cache->loop_start >= 0) {
                channel->position = sound_cache->loop_start;
                channel->end = local_time + sound_cache->length - channel->position;
            } else { // channel just stopped
                channel->sound_effect = NULL;
                break;
            }
        }
    }
}

void sound_channels_paint(int32_t end_time) {
    assert_true(painted_time >= 0);
    assert_true(channels_total >= 0 && channels_total <= CHANNELS_MAX);
    assert_true(shared_memory != nullptr);

    for (int32_t iteration = 0;
         loop_iteration_check(painted_time < end_time, iteration, SOUND_PAINT_PASSES_MAX);
         iteration++) {
        // if paintbuffer is smaller than DMA buffer
        int32_t end = end_time;
        if (end_time - painted_time > PAINT_BUFFER_SIZE) {
            end = painted_time + PAINT_BUFFER_SIZE;
        }

        // clear the paint buffer
        memory_set(
            paint_buffer,
            0,
            static_cast<int32_t>(
                static_cast<uint32_t>(end - painted_time) * sizeof(sound_sample_pair_t)
            )
        );

        // paint in the channels.
        sound_channel_t *channel = channels;
        for (int32_t i = 0; i < loop_bound_check(channels_total, CHANNELS_MAX); i++, channel++) {
            sound_channel_span_paint(channel, end);
        }

        // transfer out according to DMA format
        sound_paint_buffer_transfer(end);
        painted_time = end;
    }
}

void sound_scale_table_initialize(void) {
    assert_true(painted_time >= 0);
    assert_true(channels_total >= 0 && channels_total <= CHANNELS_MAX);

    for (int32_t i = 0; i < 32; i++) {
        for (int32_t j = 0; j < 256; j++) {
            sound_scale_table[i][j] = (static_cast<int8_t>(j)) * i * 8;
        }
    }
}

static void sound_channel_from_8_paint(
    sound_channel_t *channel, sound_effect_cache_t *sound_cache, int32_t count
) {
    assert_true(channel != nullptr);
    assert_true(sound_cache != nullptr);
    assert_true(count >= 0 && count <= PAINT_BUFFER_SIZE);
    assert_true(channel->position >= 0);
    int32_t data;
    int32_t *left_scale;
    int32_t *right_scale;
    uint8_t *sound_effect;
    int32_t i;

    if (channel->left_volume > 255) {
        channel->left_volume = 255;
    }
    if (channel->right_volume > 255) {
        channel->right_volume = 255;
    }

    left_scale = sound_scale_table[channel->left_volume >> 3];
    right_scale = sound_scale_table[channel->right_volume >> 3];
    sound_effect = reinterpret_cast<uint8_t *>(
        reinterpret_cast<int8_t *>(sound_cache->data) + channel->position
    );

    for (i = 0; i < loop_bound_check(count, PAINT_BUFFER_SIZE); i++) {
        data = sound_effect[i];
        paint_buffer[i].left += left_scale[data];
        paint_buffer[i].right += right_scale[data];
    }

    channel->position += count;
}

static void sound_channel_from_16_paint(
    sound_channel_t *channel, sound_effect_cache_t *sound_cache, int32_t count
) {
    assert_true(channel != nullptr);
    assert_true(sound_cache != nullptr);
    assert_true(count >= 0 && count <= PAINT_BUFFER_SIZE);
    assert_true(channel->position >= 0);
    int32_t data;
    int32_t left;
    int32_t right;
    int32_t left_volume;
    int32_t right_volume;
    int16_t *sound_effect;
    int32_t i;

    left_volume = channel->left_volume;
    right_volume = channel->right_volume;
    sound_effect = reinterpret_cast<int16_t *>(sound_cache->data) + channel->position;

    for (i = 0; i < loop_bound_check(count, PAINT_BUFFER_SIZE); i++) {
        data = sound_effect[i];
        left = (data * left_volume) >> 8;
        right = (data * right_volume) >> 8;
        paint_buffer[i].left += left;
        paint_buffer[i].right += right;
    }

    channel->position += count;
}
