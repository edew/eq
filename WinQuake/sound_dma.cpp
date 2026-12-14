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
// sound_dma.cpp -- main control for any streaming sound output device

#include "quake_definitions.h"

static void sound_update_internal();

// =======================================================================
// Internal sound data & structures
// =======================================================================

sound_channel_t channels[CHANNELS_MAX];
int32_t channels_total;

int32_t sound_blocked = 0;
static bool sound_ambient = true;
bool sound_initialized = false;

// pointer should go away
volatile dma_t *shared_memory = nullptr;
volatile dma_t sound_dma_state;

vector_3_t listener_origin;
vector_3_t listener_forward;
vector_3_t listener_right;
vector_3_t listener_up;
vector_component_t sound_nominal_clip_distance = 1000.0;

static int32_t sound_time; // sample PAIRS
int32_t painted_time;      // sample PAIRS

constexpr int32_t SOUND_EFFECT_MAX = 512;
// the console tokenizer keeps at most this many arguments of a command line
constexpr int32_t SOUND_COMMAND_ARGUMENTS_MAX = 80;
static sound_effect_t *known_sound_effect; // hunk allocated [SOUND_EFFECT_MAX]
static int32_t sound_effect_count;

static sound_effect_t *ambient_sound_effect[AMBIENT_SOUNDS_COUNT];

static int32_t sound_started = 0;

console_variable_t background_music_volume = {"bgmvolume", "1", true};
console_variable_t sound_volume = {"volume", "0.7", true};

static console_variable_t no_sound = {"nosound", "0"};
static console_variable_t precache = {"precache", "1"};
console_variable_t load_as_8_bit = {"loadas8bit", "0"};
static console_variable_t background_music_buffer = {"bgmbuffer", "4096"};
static console_variable_t ambient_level = {"ambient_level", "0.3"};
static console_variable_t ambient_fade = {"ambient_fade", "100"};
static console_variable_t sound_no_extra_update = {"snd_noextraupdate", "0"};
static console_variable_t sound_show = {"snd_show", "0"};
static console_variable_t sound_mix_ahead = {"_snd_mixahead", "0.1", true};

// ====================================================================
// User-setable variables
// ====================================================================

//
// Fake dma is a synchronous faking of the DMA progress used for
// isolating performance in the renderer.  The fake_dma_updates is
// number of times sound_update() is called per second.
//

bool fake_dma = false;
int32_t fake_dma_updates = 15;

void sound_ambient_off(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
    sound_ambient = false;
}

void sound_ambient_on(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
    sound_ambient = true;
}

void sound_info_command(void) {
    assert_true(channels_total >= 0);
    assert_true(channels_total <= CHANNELS_MAX);
    if (!sound_started || !shared_memory) {
        console_printf("sound system not started\n");
        return;
    }

    console_printf("%5d stereo\n", shared_memory->channels - 1);
    console_printf("%5d samples\n", shared_memory->samples);
    console_printf("%5d samplepos\n", shared_memory->sample_position);
    console_printf("%5d samplebits\n", shared_memory->sample_bits);
    console_printf("%5d submission_chunk\n", shared_memory->submission_chunk);
    console_printf("%5d speed\n", shared_memory->speed);
    console_printf(
        "0x%x dma buffer\n",
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(shared_memory->buffer))
    );
    console_printf("%5d total_channels\n", channels_total);
}

/*
================
sound_startup
================
*/

void sound_startup(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(sound_effect_count >= 0);
    int32_t result;

    if (!sound_initialized) {
        return;
    }

    if (!fake_dma) {
        result = static_cast<int32_t>(sound_dma_initialize());

        if (!result) {
            console_printf("S_Startup: SNDDMA_Init failed.\n");
            sound_started = 0;
            return;
        }
    }

    sound_started = 1;
}

// Registers the sound commands and variables.
static void sound_commands_register(void) {
    assert_true(!sound_initialized);
    assert_true(sound_started == 0);

    command_add("play", COMMAND_SOUND_PLAY);
    command_add("playvol", COMMAND_SOUND_PLAY_VOLUME);
    command_add("stopsound", COMMAND_SOUND_ALL_STOP_COMMAND);
    command_add("soundlist", COMMAND_SOUND_LIST_COMMAND);
    command_add("soundinfo", COMMAND_SOUND_INFO_COMMAND);

    console_variable_register(&no_sound);
    console_variable_register(&sound_volume);
    console_variable_register(&precache);
    console_variable_register(&load_as_8_bit);
    console_variable_register(&background_music_volume);
    console_variable_register(&background_music_buffer);
    console_variable_register(&ambient_level);
    console_variable_register(&ambient_fade);
    console_variable_register(&sound_no_extra_update);
    console_variable_register(&sound_show);
    console_variable_register(&sound_mix_ahead);
}

// Builds the DMA buffer descriptor used when no sound device is opened.
static void sound_fake_dma_create(void) {
    assert_true(shared_memory == nullptr || fake_dma);
    assert_true(sound_initialized);

    if (fake_dma) {
        shared_memory =
            static_cast<volatile dma_t *>(hunk_name_allocate(sizeof(*shared_memory), "shm"));
        shared_memory->split_buffer = false;
        shared_memory->sample_bits = 16;
        shared_memory->speed = 22050;
        shared_memory->channels = 2;
        shared_memory->samples = 32768;
        shared_memory->sample_position = 0;
        shared_memory->sound_alive = true;
        shared_memory->game_alive = true;
        shared_memory->submission_chunk = 1;
        shared_memory->buffer = static_cast<uint8_t *>(hunk_name_allocate(1 << 16, "shmbuf"));
    }
}

/*
================
sound_initialize
================
*/
void sound_initialize(void) {
    assert_true(sound_started == 0);
    assert_true(!sound_initialized);
    console_printf("\nSound Initialization\n");

    if (argument_find("-nosound")) {
        return;
    }

    if (argument_find("-simsound")) {
        fake_dma = true;
    }

    sound_commands_register();

    if (host_parameters.memory_size < 0x800000) {
        console_variable_set("loadas8bit", "1");
        console_printf("loading all sounds as 8bit\n");
    }

    sound_initialized = true;

    sound_startup();

    sound_scale_table_initialize();

    known_sound_effect = static_cast<sound_effect_t *>(
        hunk_name_allocate(SOUND_EFFECT_MAX * sizeof(sound_effect_t), "sfx_t")
    );
    sound_effect_count = 0;

    // create a piece of DMA memory
    sound_fake_dma_create();

    if (shared_memory) {
        console_printf("Sound sampling rate: %i\n", shared_memory->speed);
    }

    // provides a tick sound until washed clean

    //	if (shm->buffer)
    //		shm->buffer[4] = shm->buffer[5] = 0x7f;	// force a pop for debugging

    ambient_sound_effect[AMBIENT_WATER] = sound_effect_precache("ambience/water1.wav");
    ambient_sound_effect[AMBIENT_SKY] = sound_effect_precache("ambience/wind2.wav");

    sound_all_stop(true);
}

// =======================================================================
// Shutdown sound engine
// =======================================================================

void sound_shutdown(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(sound_started == 0 || sound_initialized);
    if (!sound_started) {
        return;
    }

    if (shared_memory) {
        shared_memory->game_alive = false;
    }

    shared_memory = nullptr;
    sound_started = 0;

    if (!fake_dma) {
        sound_dma_shutdown();
    }
}

// =======================================================================
// Load a sound
// =======================================================================

/*
==================
sound_name_find

==================
*/
[[nodiscard]] static sound_effect_t *sound_name_find(const char *name) {
    int32_t i;
    sound_effect_t *sound_effect;

    if (!name) {
        system_error("S_FindName: NULL\n");
    }

    if (string_length(name) >= QUAKE_PATH_MAX) {
        system_error("Sound name too long: %s", name);
    }

    // see if already loaded
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
    for (i = 0; i < sound_effect_count; i++) {
        if (!string_compare(known_sound_effect[i].name, name)) {
            return &known_sound_effect[i];
        }
    }

    if (sound_effect_count == SOUND_EFFECT_MAX) {
        system_error("S_FindName: out of sfx_t");
    }

    sound_effect = &known_sound_effect[i];
    string_copy(
        sound_effect->name, name
    ); // the result is the destination; the length was checked above

    sound_effect_count++;

    return sound_effect;
}

/*
==================
sound_touch

==================
*/
void sound_touch(char *name) {
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
    sound_effect_t *sound_effect;

    if (!sound_started) {
        return;
    }

    sound_effect = sound_name_find(name);
    // touching the entry only keeps it from being evicted
    (void)cache_check(&sound_effect->cache);
}

/*
==================
sound_effect_precache

==================
*/
[[nodiscard]] sound_effect_t *sound_effect_precache(const char *name) {
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
    sound_effect_t *sound_effect;

    if (!sound_started || static_cast<bool>(no_sound.value)) {
        return NULL;
    }

    sound_effect = sound_name_find(name);

    // cache it in
    if (static_cast<bool>(precache.value)) {
        // precaching only fills the sound cache
        (void)sound_load(sound_effect);
    }

    return sound_effect;
}

//=============================================================================

/*
=================
sound_channel_pick
=================
*/
[[nodiscard]] sound_channel_t *sound_channel_pick(int32_t entity_number, int32_t entity_channel) {
    int32_t channel_index;
    int32_t first_to_die;
    int32_t life_left;

    // Check for replacement sound, or find the best one to replace
    first_to_die = -1;
    life_left = 0x7fffffff;
    for (channel_index = AMBIENT_SOUNDS_COUNT;
         channel_index < AMBIENT_SOUNDS_COUNT + DYNAMIC_CHANNELS_MAX;
         channel_index++) {
        if (entity_channel != 0 // channel 0 never overrides
            && channels[channel_index].entity_number == entity_number &&
            (channels[channel_index].entity_channel == entity_channel ||
             entity_channel == -1)) { // allways override sound from same entity
            first_to_die = channel_index;
            break;
        }

        // don't let monster sounds override player sounds
        if (channels[channel_index].entity_number == client_state.view_entity &&
            entity_number != client_state.view_entity && channels[channel_index].sound_effect) {
            continue;
        }

        if (channels[channel_index].end - painted_time < life_left) {
            life_left = channels[channel_index].end - painted_time;
            first_to_die = channel_index;
        }
    }

    if (first_to_die == -1) {
        return NULL;
    }

    if (channels[first_to_die].sound_effect) {
        channels[first_to_die].sound_effect = NULL;
    }

    assert_true(first_to_die >= 0);
    assert_true(first_to_die < array_count(channels));
    return &channels[first_to_die];
}

/*
=================
sound_spatialize
=================
*/
void sound_spatialize(sound_channel_t *channel) {
    assert_true(shared_memory != nullptr);
    assert_true(channel != nullptr);

    vector_component_t dot;
    vector_component_t distance;
    vector_component_t left_scale;
    vector_component_t right_scale;
    vector_component_t scale;
    vector_3_t source_vector;

    // anything coming from the view entity will allways be full volume
    if (channel->entity_number == client_state.view_entity) {
        channel->left_volume = channel->master_volume;
        channel->right_volume = channel->master_volume;
        return;
    }

    // calculate stereo seperation and distance attenuation

    // The arguments are in the order the operation needs.
    // NOLINTNEXTLINE(readability-suspicious-call-argument)
    vector_subtract(channel->origin, listener_origin, source_vector);

    distance = vector_normalize(source_vector) * channel->distance_multiplier;

    dot = vector_dot(listener_right, source_vector);

    if (shared_memory->channels == 1) {
        right_scale = 1.0;
        left_scale = 1.0;
    } else {
        right_scale = static_cast<vector_component_t>(1.0 + static_cast<double>(dot));
        left_scale = static_cast<vector_component_t>(1.0 - static_cast<double>(dot));
    }

    // add in distance effect
    scale = static_cast<vector_component_t>(
        (1.0 - static_cast<double>(distance)) * static_cast<double>(right_scale)
    );
    channel->right_volume =
        static_cast<int32_t>(static_cast<vector_component_t>(channel->master_volume) * scale);
    if (channel->right_volume < 0) {
        channel->right_volume = 0;
    }

    scale = static_cast<vector_component_t>(
        (1.0 - static_cast<double>(distance)) * static_cast<double>(left_scale)
    );
    channel->left_volume =
        static_cast<int32_t>(static_cast<vector_component_t>(channel->master_volume) * scale);
    if (channel->left_volume < 0) {
        channel->left_volume = 0;
    }
}

// =======================================================================
// Start a sound effect
// =======================================================================

// If an identical sound has also been started this frame, offsets the
// position a bit to keep it from just making the first one louder.
static void sound_identical_offset(sound_channel_t *target_channel, sound_effect_t *sound_effect) {
    assert_true(target_channel != nullptr);
    assert_true(sound_effect != nullptr);

    assert_true(AMBIENT_SOUNDS_COUNT >= 0);
    assert_true(AMBIENT_SOUNDS_COUNT + DYNAMIC_CHANNELS_MAX <= array_count(channels));
    sound_channel_t *check = &channels[AMBIENT_SOUNDS_COUNT];
    for (int32_t channel_index = AMBIENT_SOUNDS_COUNT;
         channel_index < AMBIENT_SOUNDS_COUNT + DYNAMIC_CHANNELS_MAX;
         channel_index++, check++) {
        if (check == target_channel) {
            continue;
        }
        if (check->sound_effect == sound_effect && !check->position) {
            int32_t skip = random_integer() % static_cast<int32_t>(0.1 * shared_memory->speed);
            if (skip >= target_channel->end) {
                skip = target_channel->end - 1;
            }
            target_channel->position += skip;
            target_channel->end -= skip;
            break;
        }
    }
}

void sound_start(
    int32_t entity_number,
    int32_t entity_channel,
    sound_effect_t *sound_effect,
    vector_3_t origin,
    float volume_fraction,
    float attenuation
) {
    assert_true(origin != nullptr);
    assert_true(attenuation >= 0.0F);

    if (!sound_started) {
        return;
    }

    if (!sound_effect) {
        return;
    }

    if (static_cast<bool>(no_sound.value)) {
        return;
    }

    int32_t volume = static_cast<int32_t>(volume_fraction * 255);

    // pick a channel to play on
    sound_channel_t *target_channel = sound_channel_pick(entity_number, entity_channel);
    if (!target_channel) {
        return;
    }

    // the result is the destination pointer
    (void)memset(target_channel, 0, sizeof(*target_channel));
    vector_copy(origin, target_channel->origin);
    target_channel->distance_multiplier = attenuation / sound_nominal_clip_distance;
    target_channel->master_volume = volume;
    target_channel->entity_number = entity_number;
    target_channel->entity_channel = entity_channel;
    sound_spatialize(target_channel);

    if (!target_channel->left_volume && !target_channel->right_volume) {
        return; // not audible at all
    }

    // new channel
    sound_effect_cache_t *sound_cache = sound_load(sound_effect);
    if (!sound_cache) {
        target_channel->sound_effect = NULL;
        return; // couldn't load the sound's data
    }

    target_channel->sound_effect = sound_effect;
    target_channel->position = 0.0;
    target_channel->end = painted_time + sound_cache->length;

    sound_identical_offset(target_channel, sound_effect);
}

void sound_stop(int32_t entity_number, int32_t entity_channel) {
    assert_true(channels_total >= 0);
    assert_true(channels_total <= CHANNELS_MAX);
    int32_t i;

    for (i = 0; i < DYNAMIC_CHANNELS_MAX; i++) {
        if (channels[i].entity_number == entity_number &&
            channels[i].entity_channel == entity_channel) {
            channels[i].end = 0;
            channels[i].sound_effect = NULL;
            return;
        }
    }
}

void sound_all_stop(bool clear) {
    assert_true(channels_total >= 0);
    assert_true(channels_total <= CHANNELS_MAX);
    int32_t i;

    if (!sound_started) {
        return;
    }

    channels_total = DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT; // no statics

    for (i = 0; i < CHANNELS_MAX; i++) {
        if (channels[i].sound_effect) {
            channels[i].sound_effect = NULL;
        }
    }

    memory_set(channels, 0, CHANNELS_MAX * sizeof(sound_channel_t));

    if (clear) {
        sound_buffer_clear();
    }
}

void sound_all_stop_command(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(channels_total >= 0);
    sound_all_stop(true);
}

void sound_buffer_clear(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(sound_started == 0 || sound_initialized);
    int32_t clear;

    if (!sound_started || !shared_memory || !shared_memory->buffer) {
        return;
    }

    assert_true(shared_memory->samples > 0);
    assert_true(shared_memory->sample_bits == 8 || shared_memory->sample_bits == 16);
    if (shared_memory->sample_bits == 8) {
        clear = 0x80;
    } else {
        clear = 0;
    }

    {
        memory_set(
            shared_memory->buffer, clear, shared_memory->samples * shared_memory->sample_bits / 8
        );
    }
}

/*
=================
sound_static_start
=================
*/
void sound_static_start(
    sound_effect_t *sound_effect, vector_3_t origin, float volume, float attenuation
) {
    assert_true(origin != nullptr);

    sound_channel_t *channel;
    sound_effect_cache_t *sound_cache;

    if (!sound_effect) {
        return;
    }

    if (channels_total == CHANNELS_MAX) {
        console_printf("total_channels == MAX_CHANNELS\n");
        return;
    }

    assert_true(channels_total >= 0);
    assert_true(channels_total < array_count(channels));
    channel = &channels[channels_total];
    channels_total++;

    sound_cache = sound_load(sound_effect);
    if (!sound_cache) {
        return;
    }

    if (sound_cache->loop_start == -1) {
        console_printf("Sound %s not looped\n", sound_effect->name);
        return;
    }

    channel->sound_effect = sound_effect;
    vector_copy(origin, channel->origin);
    channel->master_volume = static_cast<int32_t>(volume);
    channel->distance_multiplier = (attenuation / 64) / sound_nominal_clip_distance;
    channel->end = painted_time + sound_cache->length;

    sound_spatialize(channel);
}

//=============================================================================

/*
===================
sound_ambient_sounds_update
===================
*/
static void sound_ambient_sounds_update(void) {
    assert_true(channels_total >= 0);
    assert_true(channels_total <= CHANNELS_MAX);
    leaf_memory_t *value;
    float volume;
    int32_t ambient_channel;
    sound_channel_t *channel;

    if (!sound_ambient) {
        return;
    }

    // calc ambient sound levels
    if (!client_state.world_model) {
        return;
    }

    value = model_leaf_for_point(listener_origin, client_state.world_model);
    if (!value || !static_cast<bool>(ambient_level.value)) {
        for (ambient_channel = 0; ambient_channel < AMBIENT_SOUNDS_COUNT; ambient_channel++) {
            channels[ambient_channel].sound_effect = NULL;
        }
        return;
    }

    for (ambient_channel = 0; ambient_channel < AMBIENT_SOUNDS_COUNT; ambient_channel++) {
        channel = &channels[ambient_channel];
        channel->sound_effect = ambient_sound_effect[ambient_channel];

        volume =
            ambient_level.value * static_cast<float>(value->ambient_sound_level[ambient_channel]);
        if (volume < 8) {
            volume = 0;
        }

        // don't adjust volume too fast
        if (static_cast<float>(channel->master_volume) < volume) {
            channel->master_volume = static_cast<int32_t>(
                channel->master_volume + (host_frame_time * static_cast<double>(ambient_fade.value))
            );
            if (static_cast<float>(channel->master_volume) > volume) {
                channel->master_volume = static_cast<int32_t>(volume);
            }
        } else if (static_cast<float>(channel->master_volume) > volume) {
            channel->master_volume = static_cast<int32_t>(
                channel->master_volume - (host_frame_time * static_cast<double>(ambient_fade.value))
            );
            if (static_cast<float>(channel->master_volume) < volume) {
                channel->master_volume = static_cast<int32_t>(volume);
            }
        }

        channel->left_volume = channel->right_volume = channel->master_volume;
    }
}

// Folds a static channel's volume into a previous channel playing the same
// sound effect, so we don't mix five torches every frame.  Returns the
// channel to try first for the next static sound.
[[nodiscard]] static sound_channel_t *
sound_static_channel_combine(sound_channel_t *channel, int32_t index, sound_channel_t *combine) {
    assert_true(channel != nullptr);
    assert_true(index >= DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT);
    assert_true(index < channels_total);

    // see if it can just use the last one
    if (combine && combine->sound_effect == channel->sound_effect) {
        combine->left_volume += channel->left_volume;
        combine->right_volume += channel->right_volume;
        channel->left_volume = channel->right_volume = 0;
        return combine;
    }
    // search for one
    combine = channels + DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT;
    int32_t j = DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT;
    for (; j < index; j++, combine++) {
        if (combine->sound_effect == channel->sound_effect) {
            break;
        }
    }

    if (j == channels_total) {
        return nullptr;
    }
    if (combine != channel) {
        combine->left_volume += channel->left_volume;
        combine->right_volume += channel->right_volume;
        channel->left_volume = channel->right_volume = 0;
    }
    return combine;
}

// Prints how many channels are audible (the sound_show debugging output).
static void sound_active_channels_print(void) {
    assert_true(channels_total >= 0);
    assert_true(channels_total <= CHANNELS_MAX);

    int32_t total = 0;
    sound_channel_t *channel = channels;
    for (int32_t i = 0; i < channels_total; i++, channel++) {
        if (channel->sound_effect && (channel->left_volume || channel->right_volume)) {
            total++;
        }
    }

    console_printf("----(%i)----\n", total);
}

/*
============
sound_update

Called once each time through the main loop
============
*/
void sound_update(vector_3_t origin, vector_3_t forward, vector_3_t right, vector_3_t up) {
    assert_true(channels_total >= 0);
    assert_true(channels_total <= CHANNELS_MAX);
    assert_true(origin != nullptr);
    assert_true(forward != nullptr);
    assert_true(right != nullptr);
    assert_true(up != nullptr);

    if (!sound_started || (sound_blocked > 0)) {
        return;
    }

    vector_copy(origin, listener_origin);
    vector_copy(forward, listener_forward);
    vector_copy(right, listener_right);
    vector_copy(up, listener_up);

    // update general area ambient sound sources
    sound_ambient_sounds_update();

    sound_channel_t *combine = NULL;

    // update spatialization for static and dynamic sounds
    sound_channel_t *channel = channels + AMBIENT_SOUNDS_COUNT;
    for (int32_t i = AMBIENT_SOUNDS_COUNT; i < channels_total; i++, channel++) {
        if (!channel->sound_effect) {
            continue;
        }
        assert_true(i < CHANNELS_MAX);
        sound_spatialize(channel); // respatialize channel
        if (!channel->left_volume && !channel->right_volume) {
            continue;
        }

        // try to combine static sounds with a previous channel of the same
        // sound effect so we don't mix five torches every frame

        if (i >= DYNAMIC_CHANNELS_MAX + AMBIENT_SOUNDS_COUNT) {
            combine = sound_static_channel_combine(channel, i, combine);
        }
    }

    //
    // debugging output
    //
    if (static_cast<bool>(sound_show.value)) {
        sound_active_channels_print();
    }

    // mix some sound
    sound_update_internal();
}

static void sound_time_get(void) {
    assert_true(shared_memory != nullptr);
    assert_true(shared_memory->channels > 0);
    int32_t sample_position;
    static int32_t buffers;
    static int32_t old_sample_position;
    int32_t full_samples;

    full_samples = shared_memory->samples / shared_memory->channels;

    // it is possible to miscount buffers if it has wrapped twice between
    // calls to sound_update.  Oh well.
    sample_position = sound_dma_position_get();
    assert_true(sample_position >= 0);

    if (sample_position < old_sample_position) {
        buffers++; // buffer wrapped

        if (painted_time > 0x40000000) { // time to chop things off to avoid 32 bit limits
            buffers = 0;
            painted_time = full_samples;
            sound_all_stop(true);
        }
    }
    old_sample_position = sample_position;

    sound_time = buffers * full_samples + sample_position / shared_memory->channels;
}

void sound_extra_update(void) {
    assert_true(sound_started == 0 || sound_started == 1);
    assert_true(sound_blocked >= 0);
    if (static_cast<bool>(sound_no_extra_update.value)) {
        return; // don't pollute timings
    }
    sound_update_internal();
}

void sound_update_internal(void) {
    assert_true(sound_blocked >= 0);
    assert_true(sound_started == 0 || sound_initialized);
    uint32_t end_time;
    int32_t samples;

    if (!sound_started || (sound_blocked > 0)) {
        return;
    }

    assert_true(shared_memory != nullptr);
    assert_true(shared_memory->speed > 0);
    // Updates DMA time
    sound_time_get();

    // check to make sure that we haven't overshot
    if (painted_time < sound_time) {
        //console_printf ("sound_update_internal : overflow\n");
        painted_time = sound_time;
    }

    // mix ahead of current position
    end_time = static_cast<uint32_t>(
        static_cast<float>(sound_time) +
        sound_mix_ahead.value * static_cast<float>(shared_memory->speed)
    );
    samples = shared_memory->samples >> (shared_memory->channels - 1);
    if (end_time - static_cast<uint32_t>(sound_time) > static_cast<uint32_t>(samples)) {
        end_time = static_cast<uint32_t>(sound_time + samples);
    }

    sound_channels_paint(static_cast<int32_t>(end_time));

    sound_dma_submit();
}

/*
===============================================================================

console functions

===============================================================================
*/

void sound_play(void) {
    assert_true(sound_effect_count >= 0);
    static int32_t hash = 345;
    int32_t i;
    char name[256];
    sound_effect_t *sound_effect;

    assert_true(command_argument_count_get() >= 0);
    assert_true(command_argument_count_get() <= SOUND_COMMAND_ARGUMENTS_MAX);
    for (i = 1; i < command_argument_count_get(); i++) {
        if (!string_find_last_character(command_argument_get(i), '.')) {
            string_copy(name, command_argument_get(i));
            string_concatenate(name, ".wav");
        } else {
            string_copy(name, command_argument_get(i));
        }
        sound_effect = sound_effect_precache(name);
        sound_start(hash++, 0, sound_effect, listener_origin, 1.0, 1.0);
    }
}

void sound_play_volume(void) {
    assert_true(sound_effect_count >= 0);
    static int32_t hash = 543;
    int32_t i;
    float volume;
    char name[256];
    sound_effect_t *sound_effect;

    assert_true(command_argument_count_get() >= 0);
    assert_true(command_argument_count_get() <= SOUND_COMMAND_ARGUMENTS_MAX);
    for (i = 1; i < command_argument_count_get(); i += 2) {
        if (!string_find_last_character(command_argument_get(i), '.')) {
            string_copy(name, command_argument_get(i));
            string_concatenate(name, ".wav");
        } else {
            string_copy(name, command_argument_get(i));
        }
        sound_effect = sound_effect_precache(name);
        volume = string_to_float(command_argument_get(i + 1));
        sound_start(hash++, 0, sound_effect, listener_origin, volume, 1.0);
    }
}

void sound_list_command(void) {
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
    assert_true(known_sound_effect != nullptr);
    int32_t i;
    sound_effect_t *sound_effect;
    sound_effect_cache_t *sound_cache;
    int32_t size;
    int32_t total;

    total = 0;
    for (sound_effect = known_sound_effect, i = 0; i < sound_effect_count; i++, sound_effect++) {
        sound_cache = static_cast<sound_effect_cache_t *>(cache_check(&sound_effect->cache));
        if (!sound_cache) {
            continue;
        }
        size = sound_cache->length * sound_cache->width * (sound_cache->stereo + 1);
        total += size;
        if (sound_cache->loop_start >= 0) {
            console_printf("L");
        } else {
            console_printf(" ");
        }
        console_printf("(%2db) %6i : %s\n", sound_cache->width * 8, size, sound_effect->name);
    }
    console_printf("Total resident: %i\n", total);
}

void sound_local_play(const char *sound) {
    assert_true(sound != nullptr);
    assert_true(sound_effect_count >= 0);
    sound_effect_t *sound_effect;

    if (static_cast<bool>(no_sound.value)) {
        return;
    }
    if (!sound_started) {
        return;
    }

    sound_effect = sound_effect_precache(sound);
    if (!sound_effect) {
        console_printf("S_LocalSound: can't cache %s\n", sound);
        return;
    }
    sound_start(client_state.view_entity, -1, sound_effect, vector_3_origin, 1, 1);
}

void sound_precache_clear(void) {
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
}

void sound_precaching_begin(void) {
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
}

void sound_precaching_end(void) {
    assert_true(sound_effect_count >= 0);
    assert_true(sound_effect_count <= SOUND_EFFECT_MAX);
}
