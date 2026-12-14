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
// sound_mix.cpp -- portable code to mix sounds for sound_dma.c

#include "quake_definitions.h"

constexpr int32_t PAINT_BUFFER_SIZE = 512;
// Passes one painting call may make: a pass paints at least one sample and a
// call paints a few seconds of sound at most (2^24 samples are 87 seconds at
// 192 kHz).
constexpr int32_t SOUND_PASSES_MAX = 1 << 24;
static sound_sample_pair_t paint_buffer[PAINT_BUFFER_SIZE];
static int32_t sound_scale_table[32][256];
static int32_t *sound_paint_samples, sound_linear_count, sound_volume_scale;
static int16_t *sound_out;

static void sound_linear_blast_stereo_16_write(void);

void sound_linear_blast_stereo_16_write(void) {
    assert_true(sound_paint_samples != nullptr);
    assert_true(sound_out != nullptr);
    assert_true(sound_linear_count >= 0);
    assert_true(sound_linear_count <= 2 * PAINT_BUFFER_SIZE);

    for (int32_t i = 0; i < sound_linear_count; i += 2) {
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
    assert_true(shared_memory->buffer != nullptr);

    sound_volume_scale = static_cast<int32_t>(sound_volume.value * 256);

    sound_paint_samples = reinterpret_cast<int32_t *>(paint_buffer);
    int32_t painted_time_local = painted_time;

    uint32_t *paint_words;
    {
        paint_words = reinterpret_cast<uint32_t *>(shared_memory->buffer);
    }

    // a pass writes at least one sample pair
    const int32_t passes_max =
        end_time > painted_time_local ? (end_time - painted_time_local) + 1 : 1;
    for (int32_t pass = 0;
         loop_iteration_check(painted_time_local < end_time, pass, SOUND_PASSES_MAX);
         pass++) {
        assert_true(pass < passes_max);
        // handle recirculating buffer issues
        int32_t position_local = painted_time_local & ((shared_memory->samples >> 1) - 1);

        sound_out = reinterpret_cast<int16_t *>(paint_words) + (position_local << 1);

        sound_linear_count = (shared_memory->samples >> 1) - position_local;
        if (painted_time_local + sound_linear_count > end_time) {
            sound_linear_count = end_time - painted_time_local;
        }

        sound_linear_count <<= 1;

        // write a linear blast of samples
        sound_linear_blast_stereo_16_write();

        sound_paint_samples += sound_linear_count;
        painted_time_local += (sound_linear_count >> 1);
    }
}

static void sound_paint_buffer_transfer(int32_t end_time) {
    assert_true(shared_memory != nullptr);
    assert_true(end_time - painted_time <= PAINT_BUFFER_SIZE);

    if (shared_memory->sample_bits == 16 && shared_memory->channels == 2) {
        sound_stereo_16_transfer(end_time);
        return;
    }

    int32_t *value_1 = reinterpret_cast<int32_t *>(paint_buffer);
    int32_t count = (end_time - painted_time) * shared_memory->channels;
    int32_t out_mask = shared_memory->samples - 1;
    int32_t out_index = painted_time * shared_memory->channels & out_mask;
    int32_t step = 3 - shared_memory->channels;
    int32_t sound_volume_2 = static_cast<int32_t>(sound_volume.value * 256);

    uint32_t *paint_words;
    {
        paint_words = reinterpret_cast<uint32_t *>(shared_memory->buffer);
    }

    int32_t value_2;
    if (shared_memory->sample_bits == 16) {
        int16_t *output = reinterpret_cast<int16_t *>(paint_words);
        for (; count > 0; count--) {
            value_2 = (*value_1 * sound_volume_2) >> 8;
            value_1 += step;
            if (value_2 > 0x7fff) {
                value_2 = 0x7fff;
            } else if (value_2 < static_cast<int16_t>(0x8000)) {
                value_2 = static_cast<int16_t>(0x8000);
            }
            output[out_index] = static_cast<int16_t>(value_2);
            out_index = (out_index + 1) & out_mask;
        }
    } else if (shared_memory->sample_bits == 8) {
        uint8_t *output = reinterpret_cast<uint8_t *>(paint_words);
        for (; count > 0; count--) {
            value_2 = (*value_1 * sound_volume_2) >> 8;
            value_1 += step;
            if (value_2 > 0x7fff) {
                value_2 = 0x7fff;
            } else if (value_2 < static_cast<int16_t>(0x8000)) {
                value_2 = static_cast<int16_t>(0x8000);
            }
            output[out_index] = static_cast<uint8_t>((value_2 >> 8) + 128);
            out_index = (out_index + 1) & out_mask;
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

// Paints the sound of a channel into the paint buffer up to end, restarting a looping
// sound and stopping one that ended.
static void sound_channel_paint(sound_channel_t *channel, int32_t end) {
    assert_true(channel != nullptr);
    assert_true(end > painted_time);

    sound_effect_cache_t *sound_cache = sound_load(channel->sound_effect);
    if (!sound_cache) {
        return;
    }

    int32_t time_local = painted_time;

    // paint up to end. Every second pass paints at least one sample: a
    // pass that paints none restarts the loop or stops the sound.
    const int32_t channel_passes_max = (end - time_local) * 2 + 2;
    for (int32_t channel_pass = 0;
         loop_iteration_check(time_local < end, channel_pass, SOUND_PASSES_MAX);
         channel_pass++) {
        assert_true(channel_pass < channel_passes_max);
        int32_t count;
        if (channel->end < end) {
            count = channel->end - time_local;
        } else {
            count = end - time_local;
        }

        if (count > 0) {
            if (sound_cache->width == 1) {
                sound_channel_from_8_paint(channel, sound_cache, count);
            } else {
                sound_channel_from_16_paint(channel, sound_cache, count);
            }

            time_local += count;
        }

        // if at end of loop, restart
        if (time_local >= channel->end) {
            if (sound_cache->loop_start >= 0) {
                channel->position = sound_cache->loop_start;
                channel->end = time_local + sound_cache->length - channel->position;
            } else { // channel just stopped
                channel->sound_effect = NULL;
                break;
            }
        }
    }
}

void sound_channels_paint(int32_t end_time) {
    // a pass paints PAINT_BUFFER_SIZE samples, or what is left
    const int32_t passes_max =
        end_time > painted_time ? (end_time - painted_time) / PAINT_BUFFER_SIZE + 2 : 1;
    for (int32_t pass = 0; loop_iteration_check(painted_time < end_time, pass, SOUND_PASSES_MAX);
         pass++) {
        assert_true(pass < passes_max);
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
                (static_cast<uint32_t>(end - painted_time)) * sizeof(sound_sample_pair_t)
            )
        );

        // paint in the channels.
        assert_true(channels_total <= CHANNELS_MAX);
        sound_channel_t *channel = channels;
        for (int32_t i = 0; i < channels_total; i++, channel++) {
            if (!channel->sound_effect) {
                continue;
            }
            if (!channel->left_volume && !channel->right_volume) {
                continue;
            }
            sound_channel_paint(channel, end);
        }

        // transfer out according to DMA format
        sound_paint_buffer_transfer(end);
        painted_time = end;
    }
}

void sound_scale_table_initialize(void) {
    for (int32_t i = 0; i < 32; i++) {
        for (int32_t j = 0; j < 256; j++) {
            sound_scale_table[i][j] = (static_cast<signed char>(j)) * i * 8;
        }
    }
    assert_true(sound_scale_table[1][127] == 127 * 8);
    assert_true(sound_scale_table[31][128] == -128 * 31 * 8);
}

void sound_channel_from_8_paint(
    sound_channel_t *channel, sound_effect_cache_t *sound_cache, int32_t count
) {
    assert_true(channel != nullptr);
    assert_true(sound_cache != nullptr);
    assert_true(count >= 0);

    if (channel->left_volume > 255) {
        channel->left_volume = 255;
    }
    if (channel->right_volume > 255) {
        channel->right_volume = 255;
    }

    assert_true((channel->left_volume >> 3) >= 0);
    assert_true((channel->left_volume >> 3) < array_count(sound_scale_table));
    int32_t *left_scale = sound_scale_table[channel->left_volume >> 3];
    assert_true((channel->right_volume >> 3) >= 0);
    assert_true((channel->right_volume >> 3) < array_count(sound_scale_table));
    int32_t *right_scale = sound_scale_table[channel->right_volume >> 3];
    uint8_t *sound_effect = reinterpret_cast<uint8_t *>(
        reinterpret_cast<signed char *>(sound_cache->data) + channel->position
    );

    for (int32_t i = 0; i < count; i++) {
        int32_t data = sound_effect[i];
        paint_buffer[i].left += left_scale[data];
        paint_buffer[i].right += right_scale[data];
    }

    channel->position += count;
}

void sound_channel_from_16_paint(
    sound_channel_t *channel, sound_effect_cache_t *sound_cache, int32_t count
) {
    assert_true(channel != nullptr);
    assert_true(sound_cache != nullptr);
    assert_true(count >= 0);

    int32_t left_volume = channel->left_volume;
    int32_t right_volume = channel->right_volume;
    int16_t *sound_effect = reinterpret_cast<int16_t *>(sound_cache->data) + channel->position;

    for (int32_t i = 0; i < count; i++) {
        int32_t data = sound_effect[i];
        int32_t left = (data * left_volume) >> 8;
        int32_t right = (data * right_volume) >> 8;
        paint_buffer[i].left += left;
        paint_buffer[i].right += right;
    }

    channel->position += count;
}
