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
// models.c -- model loading and caching

// models are the only shared resource between a client and server running
// on the same machine.

#include "quakeworld_server_definitions.h"
#include "loop_bound.h"

static model_t *load_model;
static char load_name[32]; // for hunk tags

void model_sprite_load(model_t *model, void *buffer);
static void model_brush_load(model_t *model, void *buffer);
void model_alias_load(model_t *model, void *buffer);
[[nodiscard]] static model_t *model_load(model_t *model, bool crash);

static uint8_t model_no_visibility[MAP_LEAFS_MAX / 8];

constexpr int32_t MODEL_KNOWN_MAX = 256;
static model_t model_known[MODEL_KNOWN_MAX];
static int32_t model_known_count;

static texture_t render_no_texture_mipmap;

/*
===============
model_initialize
===============
*/
void model_initialize(void) {
    assert_true(model_known_count >= 0 && model_known_count <= MODEL_KNOWN_MAX);
    memory_set(model_no_visibility, 0xff, sizeof(model_no_visibility));
}

/*
===============
model_leaf_for_point
===============
*/
leaf_memory_t *model_leaf_for_point(vector_3_t vector, model_t *model) {
    assert_true(vector != nullptr);

    if (!model || !model->nodes) {
        server_error("Mod_PointInLeaf: bad model");
    }

    node_memory_t *node = model->nodes;
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, MAP_NODES_MAX); iteration++) {
        assert_true(node != nullptr);
        if (node->contents < 0) {
            return reinterpret_cast<leaf_memory_t *>(node);
        }
        plane_memory_t *plane = node->plane;
        assert_true(plane != nullptr);
        float delta = vector_dot(vector, plane->normal) - plane->distance;
        if (delta > 0) {
            node = node->children[0];
        } else {
            node = node->children[1];
        }
    }

    return NULL; // never reached
}

/*
===================
model_visibility_decompress
===================
*/
[[nodiscard]] static uint8_t *model_visibility_decompress(uint8_t *input, model_t *model) {
    assert_true(model != nullptr);
    assert_true(model->leafs_count >= 0 && model->leafs_count <= MAP_LEAFS_MAX);
    static uint8_t decompressed[MAP_LEAFS_MAX / 8];

    int32_t row = (model->leafs_count + 7) >> 3;
    uint8_t *output = decompressed;

    if (!input) { // no vis info, so make all visible
        for (int32_t iteration = 0; loop_iteration_check(row != 0, iteration, PVS_ROW_BYTES_MAX);
             iteration++) {
            assert_true(output - decompressed < static_cast<ptrdiff_t>(sizeof(decompressed)));
            *output++ = 0xff;
            row--;
        }
        assert_true(output - decompressed <= static_cast<ptrdiff_t>(sizeof(decompressed)));
        return decompressed;
    }

    int32_t character;
    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 || (output - decompressed < row), iteration, PVS_ROW_BYTES_MAX
         );
         iteration++) {
        if (*input) {
            assert_true(output - decompressed < static_cast<ptrdiff_t>(sizeof(decompressed)));
            *output++ = *input++;
            continue;
        }

        character = input[1];
        input += 2;
        for (int32_t run = 0; loop_iteration_check(character != 0, run, UINT8_MAX); run++) {
            assert_true(output - decompressed < static_cast<ptrdiff_t>(sizeof(decompressed)));
            *output++ = 0;
            character--;
        }
    }

    assert_true(output - decompressed <= static_cast<ptrdiff_t>(sizeof(decompressed)));
    return decompressed;
}

uint8_t *model_leaf_pvs(leaf_memory_t *leaf, model_t *model) {
    assert_true(leaf != nullptr && model != nullptr);
    assert_true(model->leafs != nullptr && leaf >= model->leafs);
    if (leaf == model->leafs) {
        return model_no_visibility;
    }
    uint8_t *const row = model_visibility_decompress(leaf->compressed_visibility, model);
    assert_true(row != nullptr);
    return row;
}

/*
===================
model_clear_all
===================
*/
void model_clear_all(void) {
    assert_true(model_known_count >= 0);
    assert_true(model_known_count <= MODEL_KNOWN_MAX);

    int32_t i;
    model_t *model;
    for (i = 0, model = model_known; i < loop_bound_check(model_known_count, MODEL_KNOWN_MAX);
         i++, model++) {
        if (model->type != MODEL_TYPE_ALIAS) {
            model->need_load = true;
        }
    }
}

/*
==================
model_name_find

==================
*/
[[nodiscard]] static model_t *model_name_find(const char *name) {
    assert_true(name != nullptr);
    assert_true(model_known_count >= 0 && model_known_count <= MODEL_KNOWN_MAX);

    if (!name[0]) {
        server_error("Mod_ForName: NULL name");
    }

    int32_t i;
    model_t *model;
    //
    // search the currently loaded models
    //
    for (i = 0, model = model_known; i < loop_bound_check(model_known_count, MODEL_KNOWN_MAX);
         i++, model++) {
        if (!strcmp(model->name, name)) {
            break;
        }
    }

    if (i == model_known_count) {
        if (model_known_count == MODEL_KNOWN_MAX) {
            server_error("mod_numknown == MAX_MOD_KNOWN");
        }
        string_copy(model->name, name);
        model->need_load = true;
        model_known_count++;
    }

    assert_true(model >= model_known && model < model_known + MODEL_KNOWN_MAX);
    assert_true(model->name[0] != 0);
    return model;
}

/*
==================
model_load

Loads a model into the cache
==================
*/
static model_t *model_load(model_t *model, bool crash) {
    assert_true(model != nullptr);
    assert_true(model >= model_known && model < model_known + MODEL_KNOWN_MAX);
    assert_true(model->name[0] != 0);
    uint8_t stack_buffer[1024]; // avoid dirtying the cache heap

    if (!model->need_load) {
        void *value;
        if (model->type == MODEL_TYPE_ALIAS) {
            value = cache_check(&model->cache);
            if (value) {
                return model;
            }
        } else {
            return model; // not cached at all
        }
    }

    uint32_t *buffer;
    //
    // load the file
    //
    buffer = reinterpret_cast<uint32_t *>(
        file_stack_load(model->name, stack_buffer, sizeof(stack_buffer))
    );
    if (!buffer) {
        if (crash) {
            server_error("Mod_NumForName: %s not found", model->name);
        }
        return NULL;
    }

    //
    // allocate a new model
    //
    path_file_base(model->name, load_name, sizeof(load_name));

    load_model = model;

    //
    // fill it in
    //

    // call the apropriate loader
    model->need_load = false;

    model_brush_load(model, buffer);

    return model;
}

/*
==================
model_for_name

Loads in a model for the given name
==================
*/
model_t *model_for_name(const char *name, bool crash) {
    assert_true(name != nullptr);
    assert_true(name[0] != 0);

    model_t *model = model_name_find(name);

    model_t *const loaded = model_load(model, crash);
    assert_true(loaded != nullptr || !crash);
    return loaded;
}

/*
===============================================================================

					BRUSHMODEL LOADING

===============================================================================
*/

static uint8_t *model_base;

/*
=================
model_texture_load

Copies one miptex of the lump to the hunk, byte swapping its header.
=================
*/
static void model_texture_load(mipmap_texture_lump_disk_t *texture_lump, lump_t *lump, int32_t i) {
    assert_true(texture_lump != nullptr && lump != nullptr);
    assert_true(i >= 0 && i < MAP_MIPMAP_TEXTURE_MAX);
    texture_lump->data_offset[i] = endian_little_long(texture_lump->data_offset[i]);
    if (texture_lump->data_offset[i] == -1) {
        return;
    }
    assert_true(
        texture_lump->data_offset[i] >= 0 && texture_lump->data_offset[i] < lump->file_length
    );
    mipmap_texture_t *mipmap_texture = reinterpret_cast<mipmap_texture_t *>(
        reinterpret_cast<uint8_t *>(texture_lump) + texture_lump->data_offset[i]
    );
    mipmap_texture->width =
        static_cast<uint32_t>(endian_little_long(static_cast<int32_t>(mipmap_texture->width)));
    mipmap_texture->height =
        static_cast<uint32_t>(endian_little_long(static_cast<int32_t>(mipmap_texture->height)));
    for (int32_t j = 0; j < MIPMAP_LEVELS; j++) {
        mipmap_texture->offsets[j] = static_cast<uint32_t>(
            endian_little_long(static_cast<int32_t>(mipmap_texture->offsets[j]))
        );
    }

    if ((mipmap_texture->width & 15) || (mipmap_texture->height & 15)) {
        server_error("Texture %s is not 16 aligned", mipmap_texture->name);
    }
    int32_t pixels = static_cast<int32_t>(mipmap_texture->width * mipmap_texture->height / 64 * 85);
    assert_true(pixels >= 0 && pixels <= MAP_MIPMAP_TEXTURE_MAX);
    texture_t *texture = static_cast<texture_t *>(hunk_name_allocate(
        static_cast<int32_t>(sizeof(texture_t) + static_cast<uint32_t>(pixels)), load_name
    ));
    load_model->textures[i].texture = texture;

    memory_copy(texture->name, mipmap_texture->name, sizeof(texture->name));
    texture->width = mipmap_texture->width;
    texture->height = mipmap_texture->height;
    for (int32_t j = 0; j < MIPMAP_LEVELS; j++) {
        texture->offsets[j] =
            mipmap_texture->offsets[j] + sizeof(texture_t) - sizeof(mipmap_texture_t);
    }
    // the pixels immediately follow the structures
    memory_copy(texture + 1, mipmap_texture + 1, static_cast<size_t>(pixels));
}

constexpr int32_t TEXTURE_ANIMATION_FRAMES_MAX = 10;

struct texture_animation_t {
    texture_t *frames[TEXTURE_ANIMATION_FRAMES_MAX];
    texture_t *alternate_frames[TEXTURE_ANIMATION_FRAMES_MAX];
    int32_t frames_count;
    int32_t alternate_frames_count;
};

[[nodiscard]] static int32_t texture_animation_character_upper(int32_t character) {
    assert_true(character >= 0 && character < 256);
    assert_true(MIPMAP_LEVELS > 0);
    if (character >= 'a' && character <= 'z') {
        return character - ('a' - 'A');
    }
    return character;
}

/*
=================
model_texture_animation_collect

Finds the frames of the animation that starts with texture i.
=================
*/
static void model_texture_animation_collect(
    texture_animation_t *animation, texture_t *texture, int32_t i, int32_t count
) {
    assert_true(animation != nullptr && texture != nullptr);
    assert_true(i >= 0 && count >= 0 && count <= MAP_MIPMAP_TEXTURE_MAX);
    memory_set(static_cast<void *>(animation->frames), 0, sizeof(animation->frames));
    memory_set(
        static_cast<void *>(animation->alternate_frames), 0, sizeof(animation->alternate_frames)
    );

    int32_t max = static_cast<uint8_t>(texture->name[1]);
    int32_t a_less_max = 0;
    max = texture_animation_character_upper(max);
    if (max >= '0' && max <= '9') {
        max -= '0';
        a_less_max = 0;
        animation->frames[max] = texture;
        max++;
    } else if (max >= 'A' && max <= 'J') {
        a_less_max = max - 'A';
        max = 0;
        animation->alternate_frames[a_less_max] = texture;
        a_less_max++;
    } else {
        server_error("Bad animating texture %s", texture->name);
    }

    for (int32_t j = i + 1; j < loop_bound_check(count, MAP_MIPMAP_TEXTURE_MAX); j++) {
        texture_t *texture_next = load_model->textures[j].texture;
        if (!texture_next || texture_next->name[0] != '+') {
            continue;
        }
        if (strcmp(texture_next->name + 2, texture->name + 2) != 0) {
            continue;
        }

        int32_t number = static_cast<uint8_t>(texture_next->name[1]);
        number = texture_animation_character_upper(number);
        if (number >= '0' && number <= '9') {
            number -= '0';
            animation->frames[number] = texture_next;
            if (number + 1 > max) {
                max = number + 1;
            }
        } else if (number >= 'A' && number <= 'J') {
            number = number - 'A';
            animation->alternate_frames[number] = texture_next;
            if (number + 1 > a_less_max) {
                a_less_max = number + 1;
            }
        } else {
            server_error("Bad animating texture %s", texture->name);
        }
    }
    assert_true(max >= 0 && max <= TEXTURE_ANIMATION_FRAMES_MAX);
    assert_true(a_less_max >= 0 && a_less_max <= TEXTURE_ANIMATION_FRAMES_MAX);
    animation->frames_count = max;
    animation->alternate_frames_count = a_less_max;
}

/*
=================
model_texture_animation_link

Links all the frames of one animation together.
=================
*/
static void model_texture_animation_link(texture_animation_t *animation, texture_t *texture) {
    assert_true(animation != nullptr && texture != nullptr);
    int32_t max = animation->frames_count;
    int32_t a_less_max = animation->alternate_frames_count;
    assert_true(max >= 0 && max <= TEXTURE_ANIMATION_FRAMES_MAX);
    assert_true(a_less_max >= 0 && a_less_max <= TEXTURE_ANIMATION_FRAMES_MAX);
    constexpr int32_t ANIMATION_CYCLE = 2;
    for (int32_t j = 0; j < max; j++) {
        texture_t *texture_next = animation->frames[j];
        if (!texture_next) {
            server_error("Missing frame %i of %s", j, texture->name);
        }
        texture_next->animation_total = max * ANIMATION_CYCLE;
        texture_next->animation_min = j * ANIMATION_CYCLE;
        texture_next->animation_max = (j + 1) * ANIMATION_CYCLE;
        texture_next->animation_next = animation->frames[(j + 1) % max];
        if (a_less_max) {
            texture_next->alternate_animations = animation->alternate_frames[0];
        }
    }
    for (int32_t j = 0; j < a_less_max; j++) {
        texture_t *texture_next = animation->alternate_frames[j];
        if (!texture_next) {
            server_error("Missing frame %i of %s", j, texture->name);
        }
        texture_next->animation_total = a_less_max * ANIMATION_CYCLE;
        texture_next->animation_min = j * ANIMATION_CYCLE;
        texture_next->animation_max = (j + 1) * ANIMATION_CYCLE;
        texture_next->animation_next = animation->alternate_frames[(j + 1) % a_less_max];
        if (max) {
            texture_next->alternate_animations = animation->frames[0];
        }
    }
}

/*
=================
model_textures_load
=================
*/
static void model_textures_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);
    if (!lump->file_length) {
        load_model->textures = NULL;
        return;
    }
    mipmap_texture_lump_disk_t *texture_lump =
        reinterpret_cast<mipmap_texture_lump_disk_t *>(model_base + lump->file_offset);

    texture_lump->mipmap_texture_count = endian_little_long(texture_lump->mipmap_texture_count);

    assert_true(
        texture_lump->mipmap_texture_count >= 0 &&
        texture_lump->mipmap_texture_count <= MAP_MIPMAP_TEXTURE_MAX
    );
    load_model->textures_count = texture_lump->mipmap_texture_count;
    load_model->textures = static_cast<texture_slot_t *>(hunk_name_allocate(
        static_cast<int32_t>(
            static_cast<uint32_t>(texture_lump->mipmap_texture_count) *
            sizeof(*load_model->textures)
        ),
        load_name
    ));

    for (int32_t i = 0;
         i < loop_bound_check(texture_lump->mipmap_texture_count, MAP_MIPMAP_TEXTURE_MAX);
         i++) {
        model_texture_load(texture_lump, lump, i);
    }

    //
    // sequence the animations
    //
    for (int32_t i = 0;
         i < loop_bound_check(texture_lump->mipmap_texture_count, MAP_MIPMAP_TEXTURE_MAX);
         i++) {
        texture_t *texture = load_model->textures[i].texture;
        if (!texture || texture->name[0] != '+') {
            continue;
        }
        if (texture->animation_next) {
            continue; // allready sequenced
        }
        texture_animation_t animation;
        model_texture_animation_collect(&animation, texture, i, texture_lump->mipmap_texture_count);
        model_texture_animation_link(&animation, texture);
    }
}

/*
=================
model_lighting_load
=================
*/
static void model_lighting_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);
    if (!lump->file_length) {
        load_model->light_data = NULL;
        return;
    }
    load_model->light_data =
        static_cast<uint8_t *>(hunk_name_allocate(lump->file_length, load_name));
    assert_true(lump->file_length <= MAP_LIGHTING_MAX);
    memory_copy(
        load_model->light_data,
        model_base + lump->file_offset,
        static_cast<size_t>(lump->file_length)
    );
}

/*
=================
model_visibility_load
=================
*/
static void model_visibility_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);
    if (!lump->file_length) {
        load_model->visibility_data = NULL;
        return;
    }
    load_model->visibility_data =
        static_cast<uint8_t *>(hunk_name_allocate(lump->file_length, load_name));
    assert_true(lump->file_length <= MAP_VISIBILITY_MAX);
    memory_copy(
        load_model->visibility_data,
        model_base + lump->file_offset,
        static_cast<size_t>(lump->file_length)
    );
}

/*
=================
model_entities_load
=================
*/
static void model_entities_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);
    if (!lump->file_length) {
        load_model->entities = NULL;
        return;
    }
    load_model->entities = static_cast<char *>(hunk_name_allocate(lump->file_length, load_name));
    assert_true(lump->file_length <= MAP_ENTITY_STRING_MAX);
    memory_copy(
        load_model->entities, model_base + lump->file_offset, static_cast<size_t>(lump->file_length)
    );
}

/*
=================
model_vertices_load
=================
*/
static void model_vertices_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    vertex_disk_t *input = reinterpret_cast<vertex_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_VERTICES_MAX);
    vertex_memory_t *output = static_cast<vertex_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->vertices = output;
    load_model->vertices_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_VERTICES_MAX); i++, input++, output++) {
        output->position[0] = endian_little_float(input->point[0]);
        output->position[1] = endian_little_float(input->point[1]);
        output->position[2] = endian_little_float(input->point[2]);
    }
}

/*
=================
model_submodels_load
=================
*/
static void model_submodels_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    model_disk_t *input = reinterpret_cast<model_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_MODELS_MAX);
    model_disk_t *output = static_cast<model_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->submodels = output;
    load_model->submodels_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_MODELS_MAX); i++, input++, output++) {
        int32_t j;
        for (j = 0; j < 3; j++) { // spread the mins / maxs by a pixel
            output->minimums[j] = endian_little_float(input->minimums[j]) - 1;
            output->maximums[j] = endian_little_float(input->maximums[j]) + 1;
            output->origin[j] = endian_little_float(input->origin[j]);
        }
        for (j = 0; j < MAP_HULLS_MAX; j++) {
            output->head_node[j] = endian_little_long(input->head_node[j]);
        }
        output->visible_leafs = endian_little_long(input->visible_leafs);
        output->face_first = endian_little_long(input->face_first);
        output->faces_count = endian_little_long(input->faces_count);
    }
}

/*
=================
model_edges_load
=================
*/
static void model_edges_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    edge_disk_t *input = reinterpret_cast<edge_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_EDGES_MAX);
    edge_memory_t *output = static_cast<edge_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>((static_cast<uint32_t>(count + 1)) * sizeof(*output)), load_name
    ));

    load_model->edges = output;
    load_model->edges_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_EDGES_MAX); i++, input++, output++) {
        output->v[0] =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->v[0])));
        output->v[1] =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->v[1])));
    }
}

/*
=================
model_texture_info_load
=================
*/
static void model_texture_info_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    texture_info_t *input = reinterpret_cast<texture_info_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_TEXTURE_INFO_MAX);
    texture_info_memory_t *output = static_cast<texture_info_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->texture_info = output;
    load_model->texture_info_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_TEXTURE_INFO_MAX); i++, input++, output++) {
        for (int32_t j = 0; j < 4; j++) {
            output->vectors[0][j] = endian_little_float(input->vectors[0][j]);
            output->vectors[1][j] = endian_little_float(input->vectors[1][j]);
        }
        float length_1 = vector_length(output->vectors[0]);
        float length_2 = vector_length(output->vectors[1]);
        if (length_1 + length_2 < 2 /*0.001*/) {
            output->mipmap_adjust = 1;
        } else {
            output->mipmap_adjust =
                static_cast<float>(1 / floor(static_cast<double>((length_1 + length_2) / 2)));
        }

        int32_t mipmap_texture = endian_little_long(input->mipmap_texture);
        assert_true(mipmap_texture >= 0);
        output->flags = endian_little_long(input->flags);

        if (!load_model->textures) {
            output->texture = &render_no_texture_mipmap; // checkerboard texture
            output->flags = 0;
        } else {
            if (mipmap_texture >= load_model->textures_count) {
                server_error("miptex >= loadmodel->numtextures");
            }
            output->texture = load_model->textures[mipmap_texture].texture;
            if (!output->texture) {
                output->texture = &render_no_texture_mipmap; // texture not found
                output->flags = 0;
            }
        }
    }
}

/*
================
surface_extents_calculate

Fills in s->texturemins[] and s->extents[]
================
*/
static void surface_extents_calculate(surface_memory_t *surface) {
    assert_true(surface != nullptr && surface->texture_info != nullptr);
    assert_true(
        surface->edge_first >= 0 &&
        surface->edge_first + surface->edges_count <= load_model->surface_edges_count
    );
    assert_true(load_model->edges != nullptr && load_model->vertices != nullptr);

    float minimums[2];
    minimums[0] = minimums[1] = 999999;
    float maximums[2];
    maximums[0] = maximums[1] = -99999;

    texture_info_memory_t *texture = surface->texture_info;

    vertex_memory_t *vector;
    float value;
    for (int32_t i = 0; i < loop_bound_check(surface->edges_count, MAP_SURFACE_EDGES_MAX); i++) {
        int32_t index = load_model->surface_edges[surface->edge_first + i];
        assert_true(index > -load_model->edges_count && index < load_model->edges_count);
        if (index >= 0) {
            assert_true(load_model->edges[index].v[0] < load_model->vertices_count);
            vector = &load_model->vertices[load_model->edges[index].v[0]];
        } else {
            assert_true(load_model->edges[-index].v[1] < load_model->vertices_count);
            vector = &load_model->vertices[load_model->edges[-index].v[1]];
        }

        for (int32_t j = 0; j < 2; j++) {
            value = vector->position[0] * texture->vectors[j][0] +
                    vector->position[1] * texture->vectors[j][1] +
                    vector->position[2] * texture->vectors[j][2] + texture->vectors[j][3];
            if (value < minimums[j]) {
                minimums[j] = value;
            }
            if (value > maximums[j]) {
                maximums[j] = value;
            }
        }
    }

    int32_t box_maximums[2];
    int32_t box_minimums[2];
    for (int32_t i = 0; i < 2; i++) {
        box_minimums[i] = static_cast<int32_t>(floor(static_cast<double>(minimums[i] / 16)));
        box_maximums[i] = static_cast<int32_t>(ceil(static_cast<double>(maximums[i] / 16)));

        surface->texture_minimums[i] = static_cast<int16_t>(box_minimums[i] * 16);
        surface->extents[i] = static_cast<int16_t>((box_maximums[i] - box_minimums[i]) * 16);
        if (!(texture->flags & TEXTURE_SPECIAL) && surface->extents[i] > 256) {
            server_error("Bad surface extents");
        }
    }
}

/*
=================
model_faces_load
=================
*/
static void model_face_flags_set(surface_memory_t *output, const face_disk_t *input) {
    assert_true(output != nullptr && input != nullptr);
    assert_true(output->texture_info != nullptr);
    // set the drawing flags flag
    if (!string_compare_limit(output->texture_info->texture->name, "sky", 3)) // sky
    {
        output->flags |= (SURFACE_DRAW_SKY | SURFACE_DRAW_TILED);
        return;
    }

    if (!string_compare_limit(output->texture_info->texture->name, "*", 1)) // turbulent
    {
        output->flags |= (SURFACE_DRAW_TURBULENCE | SURFACE_DRAW_TILED);
        for (int32_t i = 0; i < 2; i++) {
            output->extents[i] = 16384;
            output->texture_minimums[i] = -8192;
        }
    }
}

static void model_faces_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);
    face_disk_t *input = reinterpret_cast<face_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_FACES_MAX);
    surface_memory_t *output = static_cast<surface_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->surfaces = output;
    load_model->surfaces_count = count;

    for (int32_t surface_number = 0; surface_number < loop_bound_check(count, MAP_FACES_MAX);
         surface_number++, input++, output++) {
        output->edge_first = endian_little_long(input->edge_first);
        output->edges_count = endian_little_short(input->edges_count);
        output->flags = 0;

        int32_t plane_number = endian_little_short(input->plane_number);
        int32_t side = endian_little_short(input->side);
        if (side) {
            output->flags |= SURFACE_PLANE_BACK;
        }

        assert_true(plane_number >= 0 && plane_number < load_model->planes_count);
        assert_true(
            endian_little_short(input->texture_info) >= 0 &&
            endian_little_short(input->texture_info) < load_model->texture_info_count
        );
        output->plane = load_model->planes + plane_number;

        output->texture_info = load_model->texture_info + endian_little_short(input->texture_info);

        surface_extents_calculate(output);

        // lighting info

        for (int32_t i = 0; i < SURFACE_LIGHT_STYLES_MAX; i++) {
            output->styles[i] = input->styles[i];
        }
        int32_t light_offset = endian_little_long(input->light_offset);
        assert_true(light_offset >= -1);
        if (light_offset == -1) {
            output->samples = NULL;
        } else {
            output->samples = load_model->light_data + light_offset;
        }

        model_face_flags_set(output, input);
    }
}

/*
=================
model_parent_set
=================
*/
constexpr int32_t MODEL_PARENT_STACK = 1024;

// Sets every node's and leaf's parent pointer, visiting the tree depth first
// with child 0 first (a leaf shared by several nodes keeps the last one).
static void model_parent_set(node_memory_t *node, node_memory_t *parent) {
    assert_true(node != nullptr);
    assert_true(load_model->nodes != nullptr);
    static node_memory_t *stack_node[MODEL_PARENT_STACK];
    static node_memory_t *stack_parent[MODEL_PARENT_STACK];
    int32_t depth = 0;

    stack_node[depth] = node;
    stack_parent[depth] = parent;
    depth++;
    // a tree of MAP_NODES_MAX nodes has at most twice as many node and leaf
    // references
    for (int32_t visits = 0; depth > 0; visits++) {
        if (visits > 2 * MAP_NODES_MAX + 1) {
            system_error("Mod_SetParent: node tree has a cycle");
        }
        depth--;
        assert_true(depth >= 0 && depth < MODEL_PARENT_STACK);
        node = stack_node[depth];
        node->parent = stack_parent[depth];
        if (node->contents < 0) {
            continue;
        }
        if (depth + 2 > MODEL_PARENT_STACK) {
            system_error("Mod_SetParent: node tree deeper than %d", MODEL_PARENT_STACK / 2);
        }
        stack_node[depth] = node->children[1];
        stack_parent[depth] = node;
        depth++;
        stack_node[depth] = node->children[0];
        stack_parent[depth] = node;
        depth++;
    }
}

/*
=================
model_nodes_load
=================
*/
static void model_nodes_load(lump_t *lump) {
    assert_true(load_model->planes != nullptr && load_model->leafs != nullptr);
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    node_disk_t *input = reinterpret_cast<node_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_NODES_MAX);
    node_memory_t *output = static_cast<node_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->nodes = output;
    load_model->nodes_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_NODES_MAX); i++, input++, output++) {
        for (int32_t j = 0; j < 3; j++) {
            output->minimums_maximums[j] = endian_little_short(input->minimums[j]);
            output->minimums_maximums[3 + j] = endian_little_short(input->maximums[j]);
        }

        int32_t position = endian_little_long(input->plane_number);
        assert_true(position >= 0 && position < load_model->planes_count);
        output->plane = load_model->planes + position;

        output->surface_first =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->face_first)));
        output->surfaces_count =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->faces_count)));

        for (int32_t j = 0; j < 2; j++) {
            position = endian_little_short(input->children[j]);
            assert_true(position < count && -1 - position < load_model->leafs_count);
            if (position >= 0) {
                output->children[j] = load_model->nodes + position;
            } else {
                output->children[j] =
                    reinterpret_cast<node_memory_t *>(load_model->leafs + (-1 - position));
            }
        }
    }

    model_parent_set(load_model->nodes, NULL); // sets nodes and leafs
}

/*
=================
model_leafs_load
=================
*/
static void model_leafs_load(lump_t *lump) {
    assert_true(load_model->mark_surfaces != nullptr || load_model->mark_surfaces_count == 0);
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    leaf_disk_t *input = reinterpret_cast<leaf_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_LEAFS_MAX);
    leaf_memory_t *output = static_cast<leaf_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->leafs = output;
    load_model->leafs_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_LEAFS_MAX); i++, input++, output++) {
        for (int32_t j = 0; j < 3; j++) {
            output->minimums_maximums[j] = endian_little_short(input->minimums[j]);
            output->minimums_maximums[3 + j] = endian_little_short(input->maximums[j]);
        }

        int32_t position = endian_little_long(input->contents);
        output->contents = position;

        output->mark_surface_first =
            load_model->mark_surfaces +
            endian_little_short(static_cast<int16_t>(input->mark_surface_first));
        output->mark_surfaces_count =
            endian_little_short(static_cast<int16_t>(input->mark_surfaces_count));

        assert_true(output->contents < 0);
        assert_true(
            output->mark_surface_first >= load_model->mark_surfaces &&
            output->mark_surface_first + output->mark_surfaces_count <=
                load_model->mark_surfaces + load_model->mark_surfaces_count
        );
        position = endian_little_long(input->visibility_offset);
        assert_true(position >= -1);
        if (position == -1) {
            output->compressed_visibility = NULL;
        } else {
            output->compressed_visibility = load_model->visibility_data + position;
        }
        output->entity_fragments = NULL;

        for (int32_t j = 0; j < 4; j++) {
            output->ambient_sound_level[j] = input->ambient_level[j];
        }
    }
}

/*
=================
model_clip_nodes_load
=================
*/
static void model_clip_nodes_load(lump_t *lump) {
    assert_true(load_model->planes != nullptr);
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    clip_node_disk_t *input = reinterpret_cast<clip_node_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_CLIP_NODES_MAX);
    clip_node_disk_t *output = static_cast<clip_node_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->clip_nodes = output;
    load_model->clip_nodes_count = count;

    hull_t *hull = &load_model->hulls[1];
    hull->clip_nodes = output;
    hull->clip_node_first = 0;
    hull->clip_node_last = count - 1;
    hull->planes = load_model->planes;
    hull->clip_minimums[0] = -16;
    hull->clip_minimums[1] = -16;
    hull->clip_minimums[2] = -24;
    hull->clip_maximums[0] = 16;
    hull->clip_maximums[1] = 16;
    hull->clip_maximums[2] = 32;

    hull = &load_model->hulls[2];
    hull->clip_nodes = output;
    hull->clip_node_first = 0;
    hull->clip_node_last = count - 1;
    hull->planes = load_model->planes;
    hull->clip_minimums[0] = -32;
    hull->clip_minimums[1] = -32;
    hull->clip_minimums[2] = -24;
    hull->clip_maximums[0] = 32;
    hull->clip_maximums[1] = 32;
    hull->clip_maximums[2] = 64;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_CLIP_NODES_MAX); i++, output++, input++) {
        output->plane_number = endian_little_long(input->plane_number);
        output->children[0] = endian_little_short(input->children[0]);
        output->children[1] = endian_little_short(input->children[1]);
        assert_true(output->plane_number >= 0 && output->plane_number < load_model->planes_count);
        assert_true(output->children[0] < count && output->children[1] < count);
    }
}

/*
=================
model_hull_0_make

Deplicate the drawing hull structure as a clipping hull
=================
*/
static void model_hull_0_make(void) {
    assert_true(load_model->nodes != nullptr && load_model->planes != nullptr);
    assert_true(load_model->nodes_count >= 0 && load_model->nodes_count <= MAP_NODES_MAX);

    hull_t *hull = &load_model->hulls[0];

    node_memory_t *input = load_model->nodes;
    int32_t count = load_model->nodes_count;
    clip_node_disk_t *output = static_cast<clip_node_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    hull->clip_nodes = output;
    hull->clip_node_first = 0;
    hull->clip_node_last = count - 1;
    hull->planes = load_model->planes;

    node_memory_t *child;
    for (int32_t i = 0; i < loop_bound_check(count, MAP_CLIP_NODES_MAX); i++, output++, input++) {
        output->plane_number = input->plane - load_model->planes;
        assert_true(output->plane_number >= 0 && output->plane_number < load_model->planes_count);
        for (int32_t j = 0; j < 2; j++) {
            child = input->children[j];
            if (child->contents < 0) {
                output->children[j] = static_cast<int16_t>(child->contents);
            } else {
                assert_true(child - load_model->nodes < count);
                output->children[j] = static_cast<int16_t>(child - load_model->nodes);
            }
        }
    }
}

/*
=================
model_mark_surfaces_load
=================
*/
static void model_mark_surfaces_load(lump_t *lump) {
    assert_true(load_model->surfaces != nullptr || load_model->surfaces_count == 0);
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    int16_t *input = reinterpret_cast<int16_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_MARK_SURFACES_MAX);
    surface_slot_t *output = static_cast<surface_slot_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->mark_surfaces = output;
    load_model->mark_surfaces_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_MARK_SURFACES_MAX); i++) {
        int32_t j = endian_little_short(input[i]);
        assert_true(j >= 0);
        if (j >= load_model->surfaces_count) {
            server_error("Mod_ParseMarksurfaces: bad surface number");
        }
        output[i].surface = load_model->surfaces + j;
    }
}

/*
=================
model_surface_edges_load
=================
*/
static void model_surface_edges_load(lump_t *lump) {
    assert_true(lump->file_length <= MAP_SURFACE_EDGES_MAX * 4);
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    int32_t *input = reinterpret_cast<int32_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count >= 0 && count <= MAP_SURFACE_EDGES_MAX);
    int32_t *output = static_cast<int32_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->surface_edges = output;
    load_model->surface_edges_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_SURFACE_EDGES_MAX); i++) {
        output[i] = endian_little_long(input[i]);
    }
}

/*
=================
model_planes_load
=================
*/
static void model_planes_load(lump_t *lump) {
    assert_true(lump != nullptr && load_model != nullptr);
    assert_true(lump->file_offset >= 0 && lump->file_length >= 0);

    plane_disk_t *input = reinterpret_cast<plane_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        server_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    plane_memory_t *output = static_cast<plane_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count * 2) * sizeof(*output)), load_name
    ));

    assert_true(count >= 0 && count <= MAP_PLANES_MAX);
    load_model->planes = output;
    load_model->planes_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_PLANES_MAX); i++, input++, output++) {
        int32_t bits = 0;
        for (int32_t j = 0; j < 3; j++) {
            output->normal[j] = endian_little_float(input->normal[j]);
            if (output->normal[j] < 0) {
                bits |= 1 << j;
            }
        }

        output->distance = endian_little_float(input->distance);
        output->type = static_cast<uint8_t>(endian_little_long(input->type));
        assert_true(output->type <= 5);
        output->sign_bits = static_cast<uint8_t>(bits);
    }
}

/*
=================
model_brush_load
=================
*/
static void model_submodels_setup(model_t *model) {
    assert_true(model != nullptr);
    assert_true(model->submodels_count >= 0 && model->submodels_count <= MAP_MODELS_MAX);
    //
    // set up the submodels (FIXME: this is confusing)
    //
    for (int32_t i = 0; i < model->submodels_count; i++) {
        model_disk_t *submodel = &model->submodels[i];

        assert_true(submodel->head_node[0] >= 0 && submodel->head_node[0] < model->nodes_count);
        model->hulls[0].clip_node_first = submodel->head_node[0];
        for (int32_t j = 1; j < MAP_HULLS_MAX; j++) {
            model->hulls[j].clip_node_first = submodel->head_node[j];
            model->hulls[j].clip_node_last = model->clip_nodes_count - 1;
        }

        model->model_surface_first = submodel->face_first;
        model->model_surfaces_count = submodel->faces_count;

        vector_copy(submodel->maximums, model->maximums);
        vector_copy(submodel->minimums, model->minimums);

        model->leafs_count = submodel->visible_leafs;

        if (i < model->submodels_count - 1) { // duplicate the basic information
            char name[10];

            string_format(name, "*%i", i + 1);
            load_model = model_name_find(name);
            *load_model = *model;
            string_copy(load_model->name, name);
            model = load_model;
        }
    }
}

static void model_check_sums_calculate(model_t *model, bsp_header_disk_t *header) {
    assert_true(model != nullptr && header != nullptr);
    assert_true(model_base == reinterpret_cast<uint8_t *>(header));
    model->check_sum = 0;
    model->check_sum_2 = 0;

    // checksum all of the map, except for entities
    for (int32_t i = 0; i < HEADER_LUMPS; i++) {
        if (i == LUMP_ENTITIES) {
            continue;
        }
        assert_true(header->lumps[i].file_offset >= 0 && header->lumps[i].file_length >= 0);
        model->check_sum ^= static_cast<uint32_t>(endian_little_long(
            static_cast<int32_t>(block_checksum(
                model_base + header->lumps[i].file_offset, header->lumps[i].file_length
            ))
        ));

        if (i == LUMP_VISIBILITY || i == LUMP_LEAFS || i == LUMP_NODES) {
            continue;
        }
        model->check_sum_2 ^= static_cast<uint32_t>(endian_little_long(
            static_cast<int32_t>(block_checksum(
                model_base + header->lumps[i].file_offset, header->lumps[i].file_length
            ))
        ));
    }
}

static void model_lumps_load(bsp_header_disk_t *header) {
    assert_true(header != nullptr);
    assert_true(model_base == reinterpret_cast<uint8_t *>(header));
    model_vertices_load(&header->lumps[LUMP_VERTICES]);
    model_edges_load(&header->lumps[LUMP_EDGES]);
    model_surface_edges_load(&header->lumps[LUMP_SURFACE_EDGES]);
    model_textures_load(&header->lumps[LUMP_TEXTURES]);
    model_lighting_load(&header->lumps[LUMP_LIGHTING]);
    model_planes_load(&header->lumps[LUMP_PLANES]);
    model_texture_info_load(&header->lumps[LUMP_TEXTURE_INFO]);
    model_faces_load(&header->lumps[LUMP_FACES]);
    model_mark_surfaces_load(&header->lumps[LUMP_MARK_SURFACES]);
    model_visibility_load(&header->lumps[LUMP_VISIBILITY]);
    model_leafs_load(&header->lumps[LUMP_LEAFS]);
    model_nodes_load(&header->lumps[LUMP_NODES]);
    model_clip_nodes_load(&header->lumps[LUMP_CLIP_NODES]);
    model_entities_load(&header->lumps[LUMP_ENTITIES]);
    model_submodels_load(&header->lumps[LUMP_MODELS]);
}

static void model_brush_load(model_t *model, void *buffer) {
    assert_true(model != nullptr && buffer != nullptr);
    assert_true(load_model == model);
    assert_true(model->name[0] != 0);

    load_model->type = MODEL_TYPE_BRUSH;

    bsp_header_disk_t *header = static_cast<bsp_header_disk_t *>(buffer);

    int32_t version = endian_little_long(header->version);
    if (version != BSP_VERSION) {
        server_error(
            "Mod_LoadBrushModel: %s has wrong version number (%i should be %i)",
            model->name,
            version,
            BSP_VERSION
        );
    }

    // swap all the lumps
    model_base = reinterpret_cast<uint8_t *>(header);

    for (int32_t i = 0; static_cast<uint32_t>(i) < sizeof(bsp_header_disk_t) / 4; i++) {
        (reinterpret_cast<int32_t *>(header))[i] =
            endian_little_long((reinterpret_cast<int32_t *>(header))[i]);
    }

    // load into heap

    model_check_sums_calculate(model, header);
    model_lumps_load(header);

    model_hull_0_make();

    assert_true(model->submodels_count >= 0 && model->submodels_count <= MAP_MODELS_MAX);
    model->frames_count = 2; // regular and alternate animation

    model_submodels_setup(model);
}
