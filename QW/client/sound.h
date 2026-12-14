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
// sound.h -- client sound i/o functions

#ifndef SOUND_H
#define SOUND_H

// !!! if this is changed, it much be changed in asm_i386.h too !!!
typedef struct {
    int32_t left;
    int32_t right;
} sound_sample_pair_t;

typedef struct sound_effect_t {
    char name[QUAKE_PATH_MAX];
    cache_user_t cache;
} sound_effect_t;

// !!! if this is changed, it much be changed in asm_i386.h too !!!
typedef struct {
    int32_t length;
    int32_t loop_start;
    int32_t speed;
    int32_t width;
    int32_t stereo;
    uint8_t data[1]; // variable sized
} sound_effect_cache_t;

typedef struct {
    bool game_alive;
    bool sound_alive;
    bool split_buffer;
    int32_t channels;
    int32_t samples;          // mono samples in buffer
    int32_t submission_chunk; // don't mix less than this #
    int32_t sample_position;  // in mono samples
    int32_t sample_bits;
    int32_t speed;
    uint8_t *buffer;
} dma_t;

// !!! if this is changed, it much be changed in asm_i386.h too !!!
typedef struct {
    sound_effect_t *sound_effect;           // sfx number
    int32_t left_volume;                    // 0-255 volume
    int32_t right_volume;                   // 0-255 volume
    int32_t end;                            // end time in global paintsamples
    int32_t position;                       // sample position in sfx
    int32_t looping;                        // where to loop, -1 = no looping
    int32_t entity_number;                  // to allow overriding a specific sound
    int32_t entity_channel;                 //
    vector_3_t origin;                      // origin of sound effect
    vector_component_t distance_multiplier; // distance multiplier (attenuation/clipK)
    int32_t master_volume;                  // 0-255 master volume
} sound_channel_t;

typedef struct {
    int32_t rate;
    int32_t width;
    int32_t channels;
    int32_t loop_start;
    int32_t samples;
    int32_t data_offset; // chunk starts this many bytes from file start
} wave_info_t;

void sound_initialize(void);
void sound_startup(void);
void sound_shutdown(void);
void sound_start(
    int32_t entity_number,
    int32_t entity_channel,
    sound_effect_t *sound_effect,
    vector_3_t origin,
    float volume_fraction,
    float attenuation
);
void sound_static_start(
    sound_effect_t *sound_effect, vector_3_t origin, float volume, float attenuation
);
void sound_stop(int32_t entity_number, int32_t entity_channel);
void sound_all_stop(bool clear);
void sound_buffer_clear(void);
void sound_update(
    vector_3_t origin,
    vector_3_t view_forward,
    vector_3_t view_right_v_right,
    vector_3_t view_up_v_up
);
void sound_extra_update(void);

[[nodiscard]] sound_effect_t *sound_effect_precache(const char *name);
void sound_touch(char *name);
void sound_precache_clear(void);
void sound_precaching_begin(void);
void sound_precaching_end(void);
void sound_channels_paint(int32_t end_time);
void sound_paint_channels_initialize(void);

// picks a channel based on priorities, empty slots, number of channels
[[nodiscard]] sound_channel_t *sound_channel_pick(int32_t entity_number, int32_t entity_channel);

// spatializes a channel
void sound_spatialize(sound_channel_t *channel);

// initializes cycling through a DMA buffer and returns information on it
[[nodiscard]] bool sound_dma_initialize(void);

// gets the current DMA position
[[nodiscard]] int32_t sound_dma_position_get(void);

// shutdown the DMA xfer.
void sound_dma_shutdown(void);

// ====================================================================
// User-setable variables
// ====================================================================

constexpr int32_t CHANNELS_MAX = 128;
constexpr int32_t DYNAMIC_CHANNELS_MAX = 8;

extern sound_channel_t channels[CHANNELS_MAX];
// 0 to DYNAMIC_CHANNELS_MAX-1	= normal entity sounds
// DYNAMIC_CHANNELS_MAX to DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT -1 = water, etc
// DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT to channels_total = static sounds

extern int32_t channels_total;

//
// Fake dma is a synchronous faking of the DMA progress used for
// isolating performance in the renderer.  The fake_dma_updates is
// number of times sound_update() is called per second.
//

extern bool fake_dma;
extern int32_t fake_dma_updates;
extern int32_t painted_time;
extern vector_3_t listener_origin;
extern vector_3_t listener_forward;
extern vector_3_t listener_right;
extern vector_3_t listener_up;
extern volatile dma_t *shared_memory;
extern volatile dma_t sound_dma_state;
extern vector_component_t sound_nominal_clip_distance;

extern console_variable_t load_as_8_bit;
extern console_variable_t background_music_volume;
extern console_variable_t sound_volume;

extern bool sound_initialized;

extern int32_t sound_blocked;

void sound_local_play(const char *sound);
[[nodiscard]] sound_effect_cache_t *sound_load(sound_effect_t *sound_effect);

[[nodiscard]] wave_info_t wave_info_get(char *name, uint8_t *wave, int32_t wave_length);

void sound_scale_table_initialize(void);
void sound_dma_submit(void);

void sound_ambient_off(void);
void sound_ambient_on(void);

#endif
