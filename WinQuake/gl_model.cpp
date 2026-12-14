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
// gl_model.cpp -- model loading and caching

// models are the only shared resource between a client and server running
// on the same machine.

#include "quake_definitions.h"

model_t *load_model;
static char load_name[32]; // for hunk tags

static void model_sprite_load(model_t *model, void *buffer);
static void model_brush_load(model_t *model, void *buffer);
static void model_alias_load(model_t *model, void *buffer);
[[nodiscard]] static model_t *model_load(model_t *model, bool crash);

static uint8_t model_no_visibility[MAP_LEAFS_MAX / 8];

constexpr int32_t MODEL_KNOWN_MAX = 512;
static model_t model_known[MODEL_KNOWN_MAX];
static int32_t model_known_count;

console_variable_t gl_subdivide_size = {"gl_subdivide_size", "128", true};

/*
===============
model_initialize
===============
*/
void model_initialize(void) {
    assert_true(model_known_count == 0);
    assert_true(load_model == nullptr);
    console_variable_register(&gl_subdivide_size);
    // the result is the destination pointer
    (void)memset(model_no_visibility, 0xff, sizeof(model_no_visibility));
}

/*
===============
model_initialize

Caches the data if needed
===============
*/
[[nodiscard]] void *model_extra_data(model_t *model) {
    assert_true(model != nullptr);
    assert_true(model >= model_known);
    assert_true(model < model_known + MODEL_KNOWN_MAX);

    void *value = cache_check(&model->cache);
    if (value) {
        return value;
    }

    // the model is read back through model->cache.data, tested next
    (void)model_load(model, true);

    if (!model->cache.data) {
        system_error("Mod_Extradata: caching failed");
    }
    return model->cache.data;
}

/*
===============
model_leaf_for_point
===============
*/
[[nodiscard]] leaf_memory_t *model_leaf_for_point(vector_3_t point, model_t *model) {
    assert_true(point != nullptr);

    if (!model || !model->nodes) {
        system_error("Mod_PointInLeaf: bad model");
    }

    node_memory_t *node = model->nodes;
    assert_true(node->plane != nullptr || node->contents < 0);
    // a path through the tree visits each node at most once
    for (uint32_t depth = 0; depth <= static_cast<uint32_t>(MAP_NODES_MAX); depth++) {
        if (node->contents < 0) {
            return reinterpret_cast<leaf_memory_t *>(node);
        }
        plane_memory_t *plane = node->plane;
        float distance = vector_dot(point, plane->normal) - plane->distance;
        if (distance > 0) {
            node = node->children[0];
        } else {
            node = node->children[1];
        }
    }

    system_error("Mod_PointInLeaf: the tree has a loop");
}

/*
===================
model_visibility_decompress
===================
*/
[[nodiscard]] static uint8_t *model_visibility_decompress(uint8_t *input, model_t *model) {
    assert_true(model != nullptr);
    assert_true(model->leafs_count >= 0);
    assert_true(model->leafs_count <= MAP_LEAFS_MAX);

    static uint8_t decompressed[MAP_LEAFS_MAX / 8];

    int32_t row = (model->leafs_count + 7) >> 3;
    uint8_t *output = decompressed;

    if (!input) { // no vis info, so make all visible
        for (; row > 0; row--) {
            *output++ = 0xff;
        }
        return decompressed;
    }

    // every pass reads at least one byte of the compressed visibility lump
    for (uint32_t pass = 0; pass < static_cast<uint32_t>(MAP_VISIBILITY_MAX); pass++) {
        if (*input) {
            *output++ = *input++;
        } else {
            int32_t character = input[1];
            input += 2;
            for (; character > 0; character--) {
                *output++ = 0;
            }
        }
        if (output - decompressed >= row) {
            return decompressed;
        }
    }
    system_error("model_visibility_decompress: no end to the visibility data");
}

[[nodiscard]] uint8_t *model_leaf_pvs(leaf_memory_t *leaf, model_t *model) {
    assert_true(leaf != nullptr);
    assert_true(model != nullptr);

    if (leaf == model->leafs) {
        return model_no_visibility;
    }
    return model_visibility_decompress(leaf->compressed_visibility, model);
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
    for (i = 0, model = model_known; i < model_known_count; i++, model++) {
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
[[nodiscard]] model_t *model_name_find(const char *name) {
    assert_true(name != nullptr);

    if (!name[0]) {
        system_error("Mod_ForName: NULL name");
    }

    //
    // search the currently loaded models
    //
    assert_true(model_known_count <= MODEL_KNOWN_MAX);
    int32_t i;
    model_t *model;
    for (i = 0, model = model_known; i < model_known_count; i++, model++) {
        if (!strcmp(model->name, name)) {
            break;
        }
    }

    if (i == model_known_count) {
        if (model_known_count == MODEL_KNOWN_MAX) {
            system_error("mod_numknown == MAX_MOD_KNOWN");
        }
        string_copy(model->name, name);
        model->need_load = true;
        model_known_count++;
    }

    return model;
}

/*
==================
model_touch

==================
*/
void model_touch(char *name) {
    assert_true(name != nullptr);
    assert_true(model_known_count >= 0);

    model_t *model = model_name_find(name);

    if (!model->need_load) {
        if (model->type == MODEL_TYPE_ALIAS) {
            // touching the entry only keeps it from being evicted
            (void)cache_check(&model->cache);
        }
    }
}

/*
==================
model_load

Loads a model into the cache
==================
*/
// Calls the loader that matches the header of the model file.
static void model_loader_dispatch(model_t *model, uint32_t *buffer) {
    assert_true(model != nullptr);
    assert_true(buffer != nullptr);

    model->need_load = false;

    switch (endian_little_long(static_cast<int32_t>(*buffer))) {
        case ID_POLYGON_HEADER:
            model_alias_load(model, buffer);
            break;

        case ID_SPRITE_HEADER:
            model_sprite_load(model, buffer);
            break;

        default:
            model_brush_load(model, buffer);
            break;
    }
}

[[nodiscard]] model_t *model_load(model_t *model, bool crash) {
    assert_true(model != nullptr);
    assert_true(model >= model_known);
    assert_true(model < model_known + MODEL_KNOWN_MAX);

    if (!model->need_load) {
        if (model->type == MODEL_TYPE_ALIAS) {
            void *destination = cache_check(&model->cache);
            if (destination) {
                return model;
            }
        } else {
            return model; // not cached at all
        }
    }

    //
    // load the file
    //
    uint8_t stack_buffer[1024]; // avoid dirtying the cache heap
    uint32_t *buffer = reinterpret_cast<uint32_t *>(
        file_stack_load(model->name, stack_buffer, sizeof(stack_buffer))
    );
    if (!buffer) {
        if (crash) {
            system_error("Mod_NumForName: %s not found", model->name);
        }
        return NULL;
    }

    //
    // allocate a new model
    //
    path_file_base(model->name, load_name, static_cast<int32_t>(sizeof(load_name)));

    load_model = model;

    // fill it in with the apropriate loader
    model_loader_dispatch(model, buffer);

    return model;
}

/*
==================
model_for_name

Loads in a model for the given name
==================
*/
[[nodiscard]] model_t *model_for_name(const char *name, bool crash) {
    assert_true(name != nullptr);

    model_t *model = model_name_find(name);
    assert_true(model != nullptr);

    return model_load(model, crash);
}

/*
===============================================================================

					BRUSHMODEL LOADING

===============================================================================
*/

static uint8_t *model_base;

/*
=================
model_textures_load
=================
*/
// Most frames of one texture animation (frames 0-9, or the alternate A-J).
constexpr int32_t ANIMATION_FRAMES_MAX = 10;

// Converts one miptex of the lump to host order and uploads it as texture number index.
static void model_texture_load(mip_texture_lump_disk_t *mip_texture_lump, int32_t index) {
    assert_true(mip_texture_lump != nullptr);
    assert_true(index >= 0);
    assert_true(index < MAP_TEXTURES_MAX);

    mip_texture_lump->data_offset[index] = endian_little_long(mip_texture_lump->data_offset[index]);
    if (mip_texture_lump->data_offset[index] == -1) {
        return;
    }
    mip_texture_t *mip_texture = reinterpret_cast<mip_texture_t *>(
        reinterpret_cast<uint8_t *>(mip_texture_lump) + mip_texture_lump->data_offset[index]
    );
    mip_texture->width =
        static_cast<uint32_t>(endian_little_long(static_cast<int32_t>(mip_texture->width)));
    mip_texture->height =
        static_cast<uint32_t>(endian_little_long(static_cast<int32_t>(mip_texture->height)));
    for (int32_t j = 0; j < MIP_LEVELS; j++) {
        mip_texture->offsets[j] = static_cast<uint32_t>(
            endian_little_long(static_cast<int32_t>(mip_texture->offsets[j]))
        );
    }

    if ((mip_texture->width & 15) || (mip_texture->height & 15)) {
        system_error("Texture %s is not 16 aligned", mip_texture->name);
    }
    int32_t pixels = static_cast<int32_t>(mip_texture->width * mip_texture->height / 64 * 85);
    texture_t *texture = static_cast<texture_t *>(hunk_name_allocate(
        static_cast<int32_t>(sizeof(texture_t) + static_cast<uint32_t>(pixels)), load_name
    ));
    load_model->textures[index] = texture;

    // the result is the destination pointer
    (void)memcpy(texture->name, mip_texture->name, sizeof(texture->name));
    texture->width = mip_texture->width;
    texture->height = mip_texture->height;
    for (int32_t j = 0; j < MIP_LEVELS; j++) {
        texture->offsets[j] = mip_texture->offsets[j] + sizeof(texture_t) - sizeof(mip_texture_t);
    }
    // the pixels immediately follow the structures
    // the result is the destination pointer
    (void)memcpy(texture + 1, mip_texture + 1, static_cast<size_t>(pixels));

    if (!string_compare_limited(mip_texture->name, "sky", 3)) {
        render_sky_initialize(texture);
    } else {
        texture_mode = GL_LINEAR_MIPMAP_NEAREST; //_LINEAR;
        texture->gl_texture_number = gl_texture_load(
            mip_texture->name,
            static_cast<int32_t>(texture->width),
            static_cast<int32_t>(texture->height),
            reinterpret_cast<uint8_t *>(texture + 1),
            true,
            false
        );
        texture_mode = GL_LINEAR;
    }
}

// Links frames[0..count) into one cycle that continues with other_frames.
static void model_animation_cycle_link(
    texture_t *const *frames,
    int32_t count,
    texture_t *const *other_frames,
    int32_t other_count,
    const char *name
) {
    assert_true(frames != nullptr);
    assert_true(count >= 0);
    assert_true(count <= ANIMATION_FRAMES_MAX);
    assert_true(other_count >= 0);
    assert_true(other_count <= ANIMATION_FRAMES_MAX);

    constexpr int32_t ANIMATION_CYCLE = 2;
    for (int32_t j = 0; j < count; j++) {
        texture_t *texture = frames[j];
        if (!texture) {
            system_error("Missing frame %i of %s", j, name);
        }
        texture->animation_total = count * ANIMATION_CYCLE;
        texture->animation_min = j * ANIMATION_CYCLE;
        texture->animation_max = (j + 1) * ANIMATION_CYCLE;
        texture->animation_next = frames[(j + 1) % count];
        if (other_count) {
            texture->alternate_animations = other_frames[0];
        }
    }
}

// Sorts the animation frame of texture_2 (a '+' texture of the same animation as
// texture) into the primary or alternate frame list.
static void model_animation_frame_add(
    texture_t *texture,
    texture_t *texture_2,
    texture_t **animations,
    int32_t *max,
    texture_t **alt_animations,
    int32_t *alt_max
) {
    assert_true(texture != nullptr);
    assert_true(texture_2 != nullptr);

    // Plain char is signed on this target and the original code relies on the sign extension.
    // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
    int32_t number = texture_2->name[1];
    if (number >= 'a' && number <= 'z') {
        number -= 'a' - 'A';
    }
    if (number >= '0' && number <= '9') {
        number -= '0';
        animations[number] = texture_2;
        if (number + 1 > *max) {
            *max = number + 1;
        }
    } else if (number >= 'A' && number <= 'J') {
        number = number - 'A';
        alt_animations[number] = texture_2;
        if (number + 1 > *alt_max) {
            *alt_max = number + 1;
        }
    } else {
        system_error("Bad animating texture %s", texture->name);
    }
}

// Sequences the animation that starts at texture number index.
static void model_animation_sequence(int32_t index, int32_t mip_textures_count) {
    assert_true(index >= 0);
    assert_true(index < mip_textures_count);
    assert_true(mip_textures_count <= MAP_TEXTURES_MAX);

    texture_t *texture = load_model->textures[index];
    texture_t *animations[ANIMATION_FRAMES_MAX];

    // find the number of frames in the animation
    // the result is the destination pointer
    (void)memset(static_cast<void *>(animations), 0, sizeof(animations));
    // the result is the destination pointer
    texture_t *alt_animations[ANIMATION_FRAMES_MAX];
    (void)memset(static_cast<void *>(alt_animations), 0, sizeof(alt_animations));

    // Plain char is signed on this target and the original code relies on the sign extension.
    // NOLINTNEXTLINE(bugprone-signed-char-misuse,cert-str34-c)
    int32_t max = texture->name[1];
    int32_t alt_max = 0;
    if (max >= 'a' && max <= 'z') {
        max -= 'a' - 'A';
    }
    if (max >= '0' && max <= '9') {
        max -= '0';
        alt_max = 0;
        animations[max] = texture;
        max++;
    } else if (max >= 'A' && max <= 'J') {
        alt_max = max - 'A';
        max = 0;
        alt_animations[alt_max] = texture;
        alt_max++;
    } else {
        system_error("Bad animating texture %s", texture->name);
    }

    for (int32_t j = index + 1; j < mip_textures_count; j++) {
        texture_t *texture_2 = load_model->textures[j];
        if (!texture_2 || texture_2->name[0] != '+') {
            continue;
        }
        if (strcmp(texture_2->name + 2, texture->name + 2) != 0) {
            continue;
        }
        model_animation_frame_add(texture, texture_2, animations, &max, alt_animations, &alt_max);
    }

    // link them all together
    model_animation_cycle_link(animations, max, alt_animations, alt_max, texture->name);
    model_animation_cycle_link(alt_animations, alt_max, animations, max, texture->name);
}

static void model_textures_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr);
    assert_true(lump->file_length >= 0);

    if (!lump->file_length) {
        load_model->textures_count = 0;
        return;
    }
    mip_texture_lump_disk_t *mip_texture_lump =
        reinterpret_cast<mip_texture_lump_disk_t *>(model_base + lump->file_offset);

    mip_texture_lump->mip_texture_count = endian_little_long(mip_texture_lump->mip_texture_count);

    load_model->textures_count = mip_texture_lump->mip_texture_count;
    assert_true(load_model->textures_count >= 0);
    assert_true(load_model->textures_count <= MAP_TEXTURES_MAX);
    if (mip_texture_lump->mip_texture_count < 0 ||
        mip_texture_lump->mip_texture_count > MAP_TEXTURES_MAX) {
        system_error(
            "Mod_LoadTextures: %i textures in %s, at most %i",
            mip_texture_lump->mip_texture_count,
            load_model->name,
            MAP_TEXTURES_MAX
        );
    }

    for (int32_t i = 0; i < mip_texture_lump->mip_texture_count; i++) {
        model_texture_load(mip_texture_lump, i);
    }

    //
    // sequence the animations
    //
    for (int32_t i = 0; i < mip_texture_lump->mip_texture_count; i++) {
        texture_t *texture = load_model->textures[i];
        if (!texture || texture->name[0] != '+') {
            continue;
        }
        if (texture->animation_next) {
            continue; // allready sequenced
        }
        model_animation_sequence(i, mip_texture_lump->mip_texture_count);
    }
}

/*
=================
model_lighting_load
=================
*/
static void model_lighting_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(lump->file_length >= 0);
    assert_true(lump->file_offset >= 0);

    if (!lump->file_length) {
        load_model->light_data = NULL;
        return;
    }
    load_model->light_data =
        static_cast<uint8_t *>(hunk_name_allocate(lump->file_length, load_name));
    // the result is the destination pointer
    (void)memcpy(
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
    assert_true(lump != nullptr);
    assert_true(lump->file_length >= 0);
    assert_true(lump->file_offset >= 0);

    if (!lump->file_length) {
        load_model->visibility_data = NULL;
        return;
    }
    load_model->visibility_data =
        static_cast<uint8_t *>(hunk_name_allocate(lump->file_length, load_name));
    // the result is the destination pointer
    (void)memcpy(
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
    assert_true(lump != nullptr);
    assert_true(lump->file_length >= 0);
    assert_true(lump->file_offset >= 0);

    if (!lump->file_length) {
        load_model->entities = NULL;
        return;
    }
    load_model->entities = static_cast<char *>(hunk_name_allocate(lump->file_length, load_name));
    // the result is the destination pointer
    (void)memcpy(
        load_model->entities, model_base + lump->file_offset, static_cast<size_t>(lump->file_length)
    );
}

/*
=================
model_vertices_load
=================
*/
static void model_vertices_load(lump_t *lump) {
    assert_true(lump != nullptr);

    vertex_disk_t *input = reinterpret_cast<vertex_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    vertex_memory_t *output;
    output = static_cast<vertex_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->vertices = output;
    load_model->vertices_count = count;

    assert_true(count <= MAP_VERTICES_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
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
    assert_true(lump != nullptr);

    model_disk_t *input = reinterpret_cast<model_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    model_disk_t *output;
    output = static_cast<model_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->submodels = output;
    load_model->submodels_count = count;

    assert_true(count <= MAP_MODELS_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
        for (int32_t j = 0; j < 3; j++) { // spread the mins / maxs by a pixel
            output->minimums[j] = endian_little_float(input->minimums[j]) - 1;
            output->maximums[j] = endian_little_float(input->maximums[j]) + 1;
            output->origin[j] = endian_little_float(input->origin[j]);
        }
        for (int32_t j = 0; j < MAP_HULLS_MAX; j++) {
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
    assert_true(lump != nullptr);

    edge_disk_t *input = reinterpret_cast<edge_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    edge_memory_t *output;
    output = static_cast<edge_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>((static_cast<uint32_t>(count + 1)) * sizeof(*output)), load_name
    ));

    load_model->edges = output;
    load_model->edges_count = count;

    assert_true(count <= MAP_EDGES_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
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
    assert_true(lump != nullptr);

    texture_info_t *input = reinterpret_cast<texture_info_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    texture_info_memory_t *output;
    output = static_cast<texture_info_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->texture_info = output;
    load_model->texture_info_count = count;

    assert_true(count <= MAP_TEXTURE_INFO_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
        for (int32_t j = 0; j < 8; j++) {
            output->vectors[0][j] = endian_little_float(input->vectors[0][j]);
        }
        float length_1 = vector_length(output->vectors[0]);
        float length_2 = vector_length(output->vectors[1]);
        length_1 = (length_1 + length_2) / 2;
        if (static_cast<double>(length_1) < 0.32) {
            output->mip_adjust = 4;
        } else if (static_cast<double>(length_1) < 0.49) {
            output->mip_adjust = 3;
        } else if (static_cast<double>(length_1) < 0.99) {
            output->mip_adjust = 2;
        } else {
            output->mip_adjust = 1;
        }

        int32_t mip_texture = endian_little_long(input->mip_texture);
        output->flags = endian_little_long(input->flags);

        if (load_model->textures_count == 0) {
            output->texture = render_no_texture_mip; // checkerboard texture
            output->flags = 0;
        } else {
            if (mip_texture >= load_model->textures_count) {
                system_error("miptex >= loadmodel->numtextures");
            }
            assert_true(mip_texture >= 0);
            assert_true(mip_texture < array_count(load_model->textures));
            output->texture = load_model->textures[mip_texture];
            if (!output->texture) {
                output->texture = render_no_texture_mip; // texture not found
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
    assert_true(surface != nullptr);
    assert_true(surface->texture_info != nullptr);
    assert_true(surface->edges_count >= 0);

    float minimums[2];
    vertex_memory_t *value_2;
    int32_t bounds_minimums[2];
    int32_t bounds_maximums[2];

    minimums[0] = minimums[1] = 999999;
    float maximums[2];
    maximums[0] = maximums[1] = -99999;

    texture_info_memory_t *texture = surface->texture_info;

    for (int32_t i = 0; i < surface->edges_count; i++) {
        int32_t edge = load_model->surface_edges[surface->edge_first + i];
        if (edge >= 0) {
            value_2 = &load_model->vertices[load_model->edges[edge].v[0]];
        } else {
            value_2 = &load_model->vertices[load_model->edges[-edge].v[1]];
        }

        for (int32_t j = 0; j < 2; j++) {
            float value_1 = value_2->position[0] * texture->vectors[j][0] +
                            value_2->position[1] * texture->vectors[j][1] +
                            value_2->position[2] * texture->vectors[j][2] + texture->vectors[j][3];
            if (value_1 < minimums[j]) {
                minimums[j] = value_1;
            }
            if (value_1 > maximums[j]) {
                maximums[j] = value_1;
            }
        }
    }

    for (int32_t i = 0; i < 2; i++) {
        bounds_minimums[i] = static_cast<int32_t>(floor(static_cast<double>(minimums[i] / 16)));
        bounds_maximums[i] = static_cast<int32_t>(ceil(static_cast<double>(maximums[i] / 16)));

        surface->texture_minimums[i] = static_cast<int16_t>(bounds_minimums[i] * 16);
        surface->extents[i] = static_cast<int16_t>((bounds_maximums[i] - bounds_minimums[i]) * 16);
        if (!(texture->flags & TEXTURE_SPECIAL) && surface->extents[i] > 512 /* 256 */) {
            system_error("Bad surface extents");
        }
    }
}

/*
=================
model_faces_load
=================
*/
// Fills in one surface from its on-disk face: plane, lighting and drawing flags.
static void model_face_load(const face_disk_t *input, surface_memory_t *output) {
    assert_true(input != nullptr);
    assert_true(output != nullptr);

    output->edge_first = endian_little_long(input->edge_first);
    output->edges_count = endian_little_short(input->edges_count);
    output->flags = 0;

    int32_t plane_number = endian_little_short(input->plane_number);
    int32_t side = endian_little_short(input->side);
    if (side) {
        output->flags |= SURFACE_PLANE_BACK;
    }

    output->plane = load_model->planes + plane_number;

    output->texture_info = load_model->texture_info + endian_little_short(input->texture_info);

    surface_extents_calculate(output);

    // lighting info

    for (int32_t i = 0; i < SURFACE_LIGHT_STYLES_MAX; i++) {
        output->styles[i] = input->styles[i];
    }
    int32_t light_offset = endian_little_long(input->light_offset);
    if (light_offset == -1) {
        output->samples = NULL;
    } else {
        output->samples = load_model->light_data + light_offset;
    }

    // set the drawing flags flag

    if (!string_compare_limited(output->texture_info->texture->name, "sky", 3)) // sky
    {
        output->flags |= (SURFACE_DRAW_SKY | SURFACE_DRAW_TILED);
        gl_surface_subdivide(output); // cut up polygon for warps
        return;
    }

    if (!string_compare_limited(output->texture_info->texture->name, "*", 1)) // turbulent
    {
        output->flags |= (SURFACE_DRAW_TURBULENCE | SURFACE_DRAW_TILED);
        for (int32_t i = 0; i < 2; i++) {
            output->extents[i] = 16384;
            output->texture_minimums[i] = -8192;
        }
        gl_surface_subdivide(output); // cut up polygon for warps
    }
}

static void model_faces_load(lump_t *lump) {
    assert_true(lump != nullptr);

    const face_disk_t *input = reinterpret_cast<face_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    surface_memory_t *output = static_cast<surface_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->surfaces = output;
    load_model->surfaces_count = count;

    assert_true(count <= MAP_FACES_MAX);
    for (int32_t surface_number = 0; surface_number < count; surface_number++, input++, output++) {
        model_face_load(input, output);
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
    static node_memory_t *stack_node[MODEL_PARENT_STACK];
    static node_memory_t *stack_parent[MODEL_PARENT_STACK];
    int32_t depth = 0;

    stack_node[depth] = node;
    stack_parent[depth] = parent;
    depth++;
    // a tree of MAP_NODES_MAX nodes has at most twice as many node and leaf
    // references
    for (int32_t visits = 0; visits <= 2 * MAP_NODES_MAX + 1; visits++) {
        if (depth <= 0) {
            return;
        }
        depth--;
        assert_true(depth >= 0);
        assert_true(depth < array_count(stack_node));
        node = stack_node[depth];
        assert_true(depth >= 0);
        assert_true(depth < array_count(stack_parent));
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
    if (depth > 0) {
        system_error("Mod_SetParent: node tree has a cycle");
    }
}

/*
=================
model_nodes_load
=================
*/
static void model_nodes_load(lump_t *lump) {
    assert_true(lump != nullptr);

    node_disk_t *input = reinterpret_cast<node_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    node_memory_t *output;
    output = static_cast<node_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->nodes = output;
    load_model->nodes_count = count;

    assert_true(count <= MAP_NODES_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
        for (int32_t j = 0; j < 3; j++) {
            output->minimums_maximums[j] = endian_little_short(input->minimums[j]);
            output->minimums_maximums[3 + j] = endian_little_short(input->maximums[j]);
        }

        int32_t value = endian_little_long(input->plane_number);
        output->plane = load_model->planes + value;

        output->surface_first =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->face_first)));
        output->surfaces_count =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->faces_count)));

        for (int32_t j = 0; j < 2; j++) {
            value = endian_little_short(input->children[j]);
            if (value >= 0) {
                output->children[j] = load_model->nodes + value;
            } else {
                output->children[j] =
                    reinterpret_cast<node_memory_t *>(load_model->leafs + (-1 - value));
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
    assert_true(lump != nullptr);

    leaf_disk_t *input = reinterpret_cast<leaf_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    leaf_memory_t *output;
    output = static_cast<leaf_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->leafs = output;
    load_model->leafs_count = count;

    assert_true(count <= MAP_LEAFS_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
        for (int32_t j = 0; j < 3; j++) {
            output->minimums_maximums[j] = endian_little_short(input->minimums[j]);
            output->minimums_maximums[3 + j] = endian_little_short(input->maximums[j]);
        }

        int32_t value = endian_little_long(input->contents);
        output->contents = value;

        output->mark_surface_first =
            endian_little_short(static_cast<int16_t>(input->mark_surface_first));
        output->mark_surfaces_count =
            endian_little_short(static_cast<int16_t>(input->mark_surfaces_count));

        value = endian_little_long(input->visibility_offset);
        if (value == -1) {
            output->compressed_visibility = NULL;
        } else {
            output->compressed_visibility = load_model->visibility_data + value;
        }
        output->entity_fragments = NULL;

        for (int32_t j = 0; j < 4; j++) {
            output->ambient_sound_level[j] = input->ambient_level[j];
        }

        // gl underwater warp
        if (output->contents != CONTENTS_EMPTY) {
            assert_true(output->mark_surfaces_count <= MAP_MARK_SURFACES_MAX);
            for (int32_t j = 0; j < output->mark_surfaces_count; j++) {
                load_model->surfaces[load_model->mark_surfaces[output->mark_surface_first + j]]
                    .flags |= SURFACE_UNDERWATER;
            }
        }
    }
}

/*
=================
model_clip_nodes_load
=================
*/
static void model_clip_nodes_load(lump_t *lump) {
    assert_true(lump != nullptr);

    clip_node_disk_t *input = reinterpret_cast<clip_node_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    clip_node_disk_t *output;
    output = static_cast<clip_node_disk_t *>(hunk_name_allocate(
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

    assert_true(count <= MAP_CLIP_NODES_MAX);
    for (int32_t i = 0; i < count; i++, output++, input++) {
        output->plane_number = endian_little_long(input->plane_number);
        output->children[0] = endian_little_short(input->children[0]);
        output->children[1] = endian_little_short(input->children[1]);
    }
}

/*
=================
model_hull_0_make

Deplicate the drawing hull structure as a clipping hull
=================
*/
static void model_hull_0_make(void) {
    assert_true(load_model != nullptr);
    assert_true(load_model->nodes != nullptr);

    hull_t *hull = &load_model->hulls[0];

    node_memory_t *input = load_model->nodes;
    int32_t count = load_model->nodes_count;
    clip_node_disk_t *output;
    output = static_cast<clip_node_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    hull->clip_nodes = output;
    hull->clip_node_first = 0;
    hull->clip_node_last = count - 1;
    hull->planes = load_model->planes;

    assert_true(count <= MAP_NODES_MAX);
    for (int32_t i = 0; i < count; i++, output++, input++) {
        output->plane_number = input->plane - load_model->planes;
        for (int32_t j = 0; j < 2; j++) {
            node_memory_t *child = input->children[j];
            if (child->contents < 0) {
                output->children[j] = static_cast<int16_t>(child->contents);
            } else {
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
    assert_true(lump != nullptr);

    int16_t *input = reinterpret_cast<int16_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    int32_t *output;
    output = static_cast<int32_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->mark_surfaces = output;
    load_model->mark_surfaces_count = count;

    assert_true(count <= MAP_MARK_SURFACES_MAX);
    for (int32_t i = 0; i < count; i++) {
        int32_t j = endian_little_short(input[i]);
        if (j >= load_model->surfaces_count) {
            system_error("Mod_ParseMarksurfaces: bad surface number");
        }
        output[i] = j;
    }
}

/*
=================
model_surface_edges_load
=================
*/
static void model_surface_edges_load(lump_t *lump) {
    assert_true(lump != nullptr);

    int32_t *input = reinterpret_cast<int32_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    int32_t *output;
    output = static_cast<int32_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->surface_edges = output;
    load_model->surface_edges_count = count;

    assert_true(count <= MAP_SURFACE_EDGES_MAX);
    for (int32_t i = 0; i < count; i++) {
        output[i] = endian_little_long(input[i]);
    }
}

/*
=================
model_planes_load
=================
*/
static void model_planes_load(lump_t *lump) {
    assert_true(lump != nullptr);

    plane_disk_t *input = reinterpret_cast<plane_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    int32_t count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    plane_memory_t *output;
    output = static_cast<plane_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count * 2) * sizeof(*output)), load_name
    ));

    load_model->planes = output;
    load_model->planes_count = count;

    assert_true(count <= MAP_PLANES_MAX);
    for (int32_t i = 0; i < count; i++, input++, output++) {
        int32_t bits = 0;
        for (int32_t j = 0; j < 3; j++) {
            output->normal[j] = endian_little_float(input->normal[j]);
            if (output->normal[j] < 0) {
                bits |= 1 << j;
            }
        }

        output->distance = endian_little_float(input->distance);
        output->type = static_cast<uint8_t>(endian_little_long(input->type));
        output->sign_bits = static_cast<uint8_t>(bits);
    }
}

/*
=================
radius_from_bounds
=================
*/
[[nodiscard]] static float radius_from_bounds(vector_3_t minimums, vector_3_t maximums) {
    assert_true(minimums != nullptr);
    assert_true(maximums != nullptr);

    vector_3_t corner;

    for (int32_t i = 0; i < 3; i++) {
        corner[i] = fabs(static_cast<double>(minimums[i])) > fabs(static_cast<double>(maximums[i]))
                        ? static_cast<vector_component_t>(fabs(static_cast<double>(minimums[i])))
                        : static_cast<vector_component_t>(fabs(static_cast<double>(maximums[i])));
    }

    return vector_length(corner);
}

/*
=================
model_brush_load
=================
*/
// Loads every lump of the brush model file into the hunk.
static void model_lumps_load(bsp_header_disk_t *header) {
    assert_true(header != nullptr);
    assert_true(load_model != nullptr);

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

// Copies the hulls, bounds and surfaces of the submodel with the given index into model.
static void model_submodel_setup(model_t *model, int32_t index) {
    assert_true(model != nullptr);
    assert_true(index >= 0);
    assert_true(index < model->submodels_count);

    model_disk_t *brush_model = &model->submodels[index];

    model->hulls[0].clip_node_first = brush_model->head_node[0];
    for (int32_t j = 1; j < MAP_HULLS_MAX; j++) {
        model->hulls[j].clip_node_first = brush_model->head_node[j];
        model->hulls[j].clip_node_last = model->clip_nodes_count - 1;
    }

    model->model_surface_first = brush_model->face_first;
    model->model_surfaces_count = brush_model->faces_count;

    vector_copy(brush_model->maximums, model->maximums);
    vector_copy(brush_model->minimums, model->minimums);

    model->radius = radius_from_bounds(model->minimums, model->maximums);

    model->leafs_count = brush_model->visible_leafs;
}

void model_brush_load(model_t *model, void *buffer) {
    assert_true(model != nullptr);
    assert_true(buffer != nullptr);
    assert_true(load_model != nullptr);

    load_model->type = MODEL_TYPE_BRUSH;

    bsp_header_disk_t *header = static_cast<bsp_header_disk_t *>(buffer);

    int32_t version = endian_little_long(header->version);
    if (version != BSP_VERSION) {
        system_error(
            "Mod_LoadBrushModel: %s has wrong version number (%i should be %i)",
            model->name,
            version,
            BSP_VERSION
        );
    }

    // swap all the lumps
    model_base = reinterpret_cast<uint8_t *>(header);

    for (uint32_t i = 0; i < sizeof(bsp_header_disk_t) / 4; i++) {
        (reinterpret_cast<int32_t *>(header))[i] =
            endian_little_long((reinterpret_cast<int32_t *>(header))[i]);
    }

    // load into heap
    model_lumps_load(header);

    model_hull_0_make();

    model->frames_count = 2; // regular and alternate animation

    //
    // set up the submodels (FIXME: this is confusing)
    //
    const int32_t submodels_count = model->submodels_count;
    assert_true(submodels_count <= MAP_MODELS_MAX);
    for (int32_t i = 0; i < submodels_count; i++) {
        model_submodel_setup(model, i);

        if (i < submodels_count - 1) { // duplicate the basic information
            char name[10];

            // text longer than the buffer is cut
            (void)snprintf(name, sizeof(name), "*%i", i + 1);
            load_model = model_name_find(name);
            *load_model = *model;
            string_copy(load_model->name, name);
            model = load_model;
        }
    }
}

/*
==============================================================================

ALIAS MODELS

==============================================================================
*/

alias_header_t *header_pointer;

texture_vertex_disk_t texture_coordinate_vertices[ALIAS_VERTICES_MAX];
triangle_memory_t triangles[ALIAS_TRIANGLES_MAX];

// a pose is a single set of vertexes.  a frame may be
// an animating sequence of poses
triangle_vertex_disk_t *pose_vertices[ALIAS_FRAMES_MAX];
static int32_t pose_number;

/*
=================
model_alias_frame_load
=================
*/
[[nodiscard]] static void *
model_alias_frame_load(void *input, alias_frame_description_memory_t *frame) {
    assert_true(frame != nullptr);
    assert_true(input != nullptr);
    assert_true(pose_number >= 0);
    assert_true(
        pose_number < array_count(pose_vertices)
    ); // the model has more frames than the pose table holds

    alias_frame_disk_t *alias_frame = static_cast<alias_frame_disk_t *>(input);

    string_copy(frame->name, alias_frame->name);
    frame->pose_first = pose_number;
    frame->poses_count = 1;

    for (int32_t i = 0; i < 3; i++) {
        // these are byte values, so we don't have to worry about
        // endianness
        frame->bounding_box_min.v[i] = alias_frame->bounding_box_min.v[i];
        frame->bounding_box_min.v[i] = alias_frame->bounding_box_max.v[i];
    }

    triangle_vertex_disk_t *input_frame =
        reinterpret_cast<triangle_vertex_disk_t *>(alias_frame + 1);

    pose_vertices[pose_number] = input_frame;
    pose_number++;

    input_frame += header_pointer->vertices_count;

    return input_frame;
}

/*
=================
model_alias_group_load
=================
*/
[[nodiscard]] static void *
model_alias_group_load(void *input, alias_frame_description_memory_t *frame) {
    assert_true(frame != nullptr);

    alias_group_disk_t *input_group = static_cast<alias_group_disk_t *>(input);

    int32_t frames_count = endian_little_long(input_group->frames_count);

    frame->pose_first = pose_number;
    frame->poses_count = frames_count;

    for (int32_t i = 0; i < 3; i++) {
        // these are byte values, so we don't have to worry about endianness
        frame->bounding_box_min.v[i] = input_group->bounding_box_min.v[i];
        frame->bounding_box_min.v[i] = input_group->bounding_box_max.v[i];
    }

    alias_interval_disk_t *input_intervals =
        reinterpret_cast<alias_interval_disk_t *>(input_group + 1);

    frame->interval = endian_little_float(input_intervals->interval);

    input_intervals += frames_count;

    void *temporary = input_intervals;

    // a group's poses go into the same table as every other frame's
    assert_true(frames_count >= 0);
    assert_true(frames_count <= array_count(pose_vertices) - pose_number);
    for (int32_t i = 0; i < frames_count; i++) {
        pose_vertices[pose_number] = reinterpret_cast<triangle_vertex_disk_t *>(
            static_cast<alias_frame_disk_t *>(temporary) + 1
        );
        pose_number++;

        temporary = reinterpret_cast<triangle_vertex_disk_t *>(
                        static_cast<alias_frame_disk_t *>(temporary) + 1
                    ) +
                    header_pointer->vertices_count;
    }

    return temporary;
}

//=========================================================

/*
=================
model_skin_flood_fill

Fill background pixels so mipmapping doesn't have haloes - Ed
=================
*/

typedef struct {
    int16_t x, y;
} flood_fill_t;

// must be a power of 2
constexpr int32_t FLOOD_FILL_QUEUE_SIZE = 0x1000;
constexpr int32_t FLOOD_FILL_QUEUE_MASK = (FLOOD_FILL_QUEUE_SIZE - 1);

static void model_skin_flood_fill_step(
    uint8_t *position,
    int32_t offset,
    int32_t x,
    int32_t y,
    int32_t delta_x,
    int32_t delta_y,
    uint8_t fill_color,
    flood_fill_t *queue,
    int32_t &input_point,
    int32_t &filled_color_current
) {
    assert_true(position != nullptr);
    assert_true(queue != nullptr);

    if (position[offset] == fill_color) {
        position[offset] = 255;
        queue[input_point].x = static_cast<int16_t>(x + delta_x);
        queue[input_point].y = static_cast<int16_t>(y + delta_y);
        input_point = (input_point + 1) & FLOOD_FILL_QUEUE_MASK;
    } else if (position[offset] != 255) {
        filled_color_current = position[offset];
    }
}

// The index of the first opaque black palette entry, or 0 when there is none.
[[nodiscard]] static int32_t model_skin_opaque_black_find(void) {
    for (int32_t i = 0; i < 256; ++i) {
        if (draw_8_to_24_table[i] == (255 << 0)) // alpha 1.0
        {
            return i;
        }
    }
    return 0;
}

// Fills the neighbours of the queued pixel (x, y) and stores the colour it ends up with.
static void model_skin_flood_fill_neighbors(
    uint8_t *skin,
    int32_t skin_width,
    int32_t skin_height,
    int32_t x,
    int32_t y,
    uint8_t fill_color,
    flood_fill_t *queue,
    int32_t &input_point,
    int32_t filled_color
) {
    assert_true(skin != nullptr);
    assert_true(queue != nullptr);

    int32_t filled_color_current = filled_color;
    uint8_t *position = &skin[x + skin_width * y];

    if (x > 0) {
        model_skin_flood_fill_step(
            position, -1, x, y, -1, 0, fill_color, queue, input_point, filled_color_current
        );
    }
    if (x < skin_width - 1) {
        model_skin_flood_fill_step(
            position, 1, x, y, 1, 0, fill_color, queue, input_point, filled_color_current
        );
    }
    if (y > 0) {
        model_skin_flood_fill_step(
            position, -skin_width, x, y, 0, -1, fill_color, queue, input_point, filled_color_current
        );
    }
    if (y < skin_height - 1) {
        model_skin_flood_fill_step(
            position, skin_width, x, y, 0, 1, fill_color, queue, input_point, filled_color_current
        );
    }
    skin[x + skin_width * y] = static_cast<uint8_t>(filled_color_current);
}

static void model_skin_flood_fill(uint8_t *skin, int32_t skin_width, int32_t skin_height) {
    assert_true(skin != nullptr);
    assert_true(skin_width >= 0);
    assert_true(skin_height >= 0);

    uint8_t fill_color = *skin; // assume this is the pixel to fill
    int32_t input_point = 0;
    int32_t output_point = 0;
    // attempt to find opaque black
    int32_t filled_color = model_skin_opaque_black_find();
    assert_true(filled_color >= 0);
    assert_true(filled_color < 256);

    // can't fill to filled color or to transparent color (used as visited marker)
    if ((fill_color == filled_color) || (fill_color == 255)) {
        return;
    }

    flood_fill_t queue[FLOOD_FILL_QUEUE_SIZE];
    queue[input_point].x = 0;
    queue[input_point].y = 0;
    input_point = (input_point + 1) & FLOOD_FILL_QUEUE_MASK;

    // a pixel is queued once, when it is filled, and the first one is the corner
    const int32_t skin_pixels_count = skin_width * skin_height;
    for (int32_t popped = 0;
         loop_iteration_check(output_point != input_point, popped, IMAGE_PIXELS_MAX + 1);
         popped++) {
        assert_true(popped < skin_pixels_count + 1);
        assert_true(output_point >= 0);
        assert_true(output_point < array_count(queue));
        int32_t x = queue[output_point].x;
        int32_t y = queue[output_point].y;

        output_point = (output_point + 1) & FLOOD_FILL_QUEUE_MASK;

        model_skin_flood_fill_neighbors(
            skin, skin_width, skin_height, x, y, fill_color, queue, input_point, filled_color
        );
    }
}

// Loads the single skin number i at skin_type. Returns the skin type that follows it.
[[nodiscard]] static alias_skin_type_disk_t *
model_skin_single_load(alias_skin_type_disk_t *skin_type, uint8_t *skin, int32_t i, int32_t index) {
    assert_true(skin_type != nullptr);
    assert_true(skin != nullptr);

    model_skin_flood_fill(skin, header_pointer->skin_width, header_pointer->skin_height);

    // save 8 bit texels for the player model to remap
    uint8_t *texels = static_cast<uint8_t *>(hunk_name_allocate(index, load_name));
    header_pointer->texels[i] = texels - reinterpret_cast<uint8_t *>(header_pointer);
    // the result is the destination pointer
    (void)memcpy(texels, reinterpret_cast<uint8_t *>(skin_type + 1), static_cast<size_t>(index));
    char name[32];
    // text longer than the buffer is cut
    (void)snprintf(name, sizeof(name), "%s_%i", load_model->name, i);
    header_pointer->gl_texture_number[i][0] = header_pointer->gl_texture_number[i][1] =
        header_pointer->gl_texture_number[i][2] = header_pointer->gl_texture_number[i][3] =
            gl_texture_load(
                name,
                header_pointer->skin_width,
                header_pointer->skin_height,
                reinterpret_cast<uint8_t *>(skin_type + 1),
                true,
                false
            );
    return reinterpret_cast<alias_skin_type_disk_t *>(
        reinterpret_cast<uint8_t *>(skin_type + 1) + index
    );
}

// Loads the animating skin group number i at skin_type. Returns the skin type that follows it.
[[nodiscard]] static alias_skin_type_disk_t *
model_skin_group_load(alias_skin_type_disk_t *skin_type, uint8_t *skin, int32_t i, int32_t index) {
    assert_true(skin_type != nullptr);
    assert_true(skin != nullptr);

    // animating skin group.  yuck.
    skin_type++;
    alias_skin_group_disk_t *input_skin_group =
        reinterpret_cast<alias_skin_group_disk_t *>(skin_type);
    int32_t group_skins = endian_little_long(input_skin_group->skin_count);
    alias_skin_interval_disk_t *input_skin_intervals =
        reinterpret_cast<alias_skin_interval_disk_t *>(input_skin_group + 1);

    skin_type = reinterpret_cast<alias_skin_type_disk_t *>(input_skin_intervals + group_skins);

    assert_true(group_skins >= 0);
    assert_true(group_skins <= LINKED_LIST_LENGTH_MAX);
    int32_t j = 0;
    for (; j < group_skins; j++) {
        model_skin_flood_fill(skin, header_pointer->skin_width, header_pointer->skin_height);
        if (j == 0) {
            uint8_t *texels = static_cast<uint8_t *>(hunk_name_allocate(index, load_name));
            header_pointer->texels[i] = texels - reinterpret_cast<uint8_t *>(header_pointer);
            // the result is the destination pointer
            (void)memcpy(
                texels, reinterpret_cast<uint8_t *>(skin_type), static_cast<size_t>(index)
            );
        }
        char name[32];
        // text longer than the buffer is cut
        (void)snprintf(name, sizeof(name), "%s_%i_%i", load_model->name, i, j);
        header_pointer->gl_texture_number[i][j & 3] = gl_texture_load(
            name,
            header_pointer->skin_width,
            header_pointer->skin_height,
            reinterpret_cast<uint8_t *>(skin_type),
            true,
            false
        );
        skin_type = reinterpret_cast<alias_skin_type_disk_t *>(
            reinterpret_cast<uint8_t *>(skin_type) + index
        );
    }
    int32_t k = j;
    for (/* */; j < 4; j++) {
        header_pointer->gl_texture_number[i][j & 3] = header_pointer->gl_texture_number[i][j - k];
    }
    return skin_type;
}

/*
===============
model_skins_all_load
===============
*/
[[nodiscard]] static void *
model_skins_all_load(int32_t skin_count, alias_skin_type_disk_t *skin_type) {
    assert_true(skin_count >= 0);

    uint8_t *skin = reinterpret_cast<uint8_t *>(skin_type + 1);

    if (skin_count < 1 || skin_count > SKINS_MAX) {
        system_error("Mod_LoadAliasModel: Invalid # of skins: %d\n", skin_count);
    }

    int32_t index = header_pointer->skin_width * header_pointer->skin_height;

    for (int32_t i = 0; i < skin_count; i++) {
        if (skin_type->type == ALIAS_SKIN_SINGLE) {
            skin_type = model_skin_single_load(skin_type, skin, i, index);
        } else {
            skin_type = model_skin_group_load(skin_type, skin, i, index);
        }
    }

    return skin_type;
}

//=========================================================================

/*
=================
model_alias_load
=================
*/
// Reads the counts that size the model from the on-disk header, checking their limits.
static void model_alias_header_limits_check(
    const model_t *model, const alias_model_header_disk_t *input_model
) {
    assert_true(model != nullptr);
    assert_true(input_model != nullptr);

    if (header_pointer->skin_height > INTERLEAVED_BITMAP_HEIGHT_MAX) {
        system_error(
            "model %s has a skin taller than %d", model->name, INTERLEAVED_BITMAP_HEIGHT_MAX
        );
    }

    header_pointer->vertices_count = endian_little_long(input_model->vertices_count);

    if (header_pointer->vertices_count <= 0) {
        system_error("model %s has no vertices", model->name);
    }

    if (header_pointer->vertices_count > ALIAS_VERTICES_MAX) {
        system_error("model %s has too many vertices", model->name);
    }

    header_pointer->triangles_count = endian_little_long(input_model->triangles_count);

    if (header_pointer->triangles_count <= 0) {
        system_error("model %s has no triangles", model->name);
    }

    header_pointer->frames_count = endian_little_long(input_model->frames_count);
    if (header_pointer->frames_count < 1) {
        system_error("Mod_LoadAliasModel: Invalid # of frames: %d\n", header_pointer->frames_count);
    }
}

// Allocates the working header and fills it in from the on-disk header, checking its limits.
static void model_alias_header_load(model_t *model, alias_model_header_disk_t *input_model) {
    assert_true(model != nullptr);
    assert_true(input_model != nullptr);

    int32_t version = endian_little_long(input_model->version);
    if (version != ALIAS_VERSION) {
        system_error(
            "%s has wrong version number (%i should be %i)", model->name, version, ALIAS_VERSION
        );
    }

    //
    // allocate space for a working header, plus all the data except the frames,
    // skin and group info
    //
    int32_t size = static_cast<int32_t>(
        sizeof(alias_header_t) +
        (static_cast<uint32_t>(endian_little_long(input_model->frames_count) - 1)) *
            sizeof(header_pointer->frames[0])
    );
    header_pointer = static_cast<alias_header_t *>(hunk_name_allocate(size, load_name));

    model->flags = endian_little_long(input_model->flags);

    //
    // endian-adjust and copy the data, starting with the alias model header
    //
    header_pointer->bounding_radius = endian_little_float(input_model->bounding_radius);
    header_pointer->skin_count = endian_little_long(input_model->skin_count);
    header_pointer->skin_width = endian_little_long(input_model->skin_width);
    header_pointer->skin_height = endian_little_long(input_model->skin_height);

    model_alias_header_limits_check(model, input_model);

    header_pointer->size = static_cast<float>(
        static_cast<double>(endian_little_float(input_model->size)) * ALIAS_BASE_SIZE_RATIO
    );
    model->sync_type = static_cast<sync_type_t>(endian_little_long(input_model->sync_type));
    model->frames_count = header_pointer->frames_count;

    for (int32_t i = 0; i < 3; i++) {
        header_pointer->scale[i] = endian_little_float(input_model->scale[i]);
        header_pointer->scale_origin[i] = endian_little_float(input_model->scale_origin[i]);
        header_pointer->eye_position[i] = endian_little_float(input_model->eye_position[i]);
    }
}

// Loads the frames of the model, which start at frame_type_disk.
static void model_alias_frames_load(alias_frame_type_disk_t *frame_type_disk) {
    assert_true(frame_type_disk != nullptr);
    assert_true(header_pointer != nullptr);

    //
    // load the frames
    //
    pose_number = 0;

    for (int32_t i = 0; i < header_pointer->frames_count; i++) {
        alias_frame_type_t frame_type =
            static_cast<alias_frame_type_t>(endian_little_long(frame_type_disk->type));

        if (frame_type == ALIAS_SINGLE) {
            frame_type_disk = static_cast<alias_frame_type_disk_t *>(
                model_alias_frame_load(frame_type_disk + 1, &header_pointer->frames[i])
            );
        } else {
            frame_type_disk = static_cast<alias_frame_type_disk_t *>(
                model_alias_group_load(frame_type_disk + 1, &header_pointer->frames[i])
            );
        }
    }
}

// Loads the skins, texture coordinates, triangles and frames that follow the header.
static void model_alias_body_load(alias_model_header_disk_t *input_model) {
    assert_true(input_model != nullptr);
    assert_true(header_pointer != nullptr);

    //
    // load the skins
    //
    alias_skin_type_disk_t *skin_type = reinterpret_cast<alias_skin_type_disk_t *>(&input_model[1]);
    skin_type = static_cast<alias_skin_type_disk_t *>(
        model_skins_all_load(header_pointer->skin_count, skin_type)
    );

    //
    // load base s and t vertices
    //
    texture_vertex_disk_t *texture_vertices = reinterpret_cast<texture_vertex_disk_t *>(skin_type);

    for (int32_t i = 0; i < header_pointer->vertices_count; i++) {
        texture_coordinate_vertices[i].on_seam = endian_little_long(texture_vertices[i].on_seam);
        texture_coordinate_vertices[i].s = endian_little_long(texture_vertices[i].s);
        texture_coordinate_vertices[i].t = endian_little_long(texture_vertices[i].t);
    }

    //
    // load triangle lists
    //
    triangle_disk_t *input_triangles =
        reinterpret_cast<triangle_disk_t *>(&texture_vertices[header_pointer->vertices_count]);

    for (int32_t i = 0; i < header_pointer->triangles_count; i++) {
        triangles[i].faces_front = endian_little_long(input_triangles[i].faces_front);

        for (int32_t j = 0; j < 3; j++) {
            triangles[i].vertex_index[j] = endian_little_long(input_triangles[i].vertex_index[j]);
        }
    }

    model_alias_frames_load(
        reinterpret_cast<alias_frame_type_disk_t *>(
            &input_triangles[header_pointer->triangles_count]
        )
    );

    header_pointer->poses_count = pose_number;
}

void model_alias_load(model_t *model, void *buffer) {
    assert_true(model != nullptr);
    assert_true(buffer != nullptr);

    int32_t start = hunk_low_mark();

    alias_model_header_disk_t *input_model = static_cast<alias_model_header_disk_t *>(buffer);

    model_alias_header_load(model, input_model);
    model_alias_body_load(input_model);

    model->type = MODEL_TYPE_ALIAS;

    // FIXME: do this right
    model->minimums[0] = model->minimums[1] = model->minimums[2] = -16;
    model->maximums[0] = model->maximums[1] = model->maximums[2] = 16;

    //
    // build the draw lists
    //
    gl_alias_model_display_lists_make(model, header_pointer);

    //
    // move the complete, relocatable alias model to the cache
    //
    int32_t end = hunk_low_mark();
    int32_t total = end - start;

    // the allocation is read back through the cache entry's data, tested next
    (void)cache_allocate(&model->cache, total, load_name);
    if (!model->cache.data) {
        return;
    }
    // the result is the destination pointer
    (void)memcpy(model->cache.data, header_pointer, static_cast<size_t>(total));

    hunk_low_mark_free_to(start);
}

//=============================================================================

// What loading one sprite frame (or group) produces: the in-memory frame and
// where the next frame's data starts in the file
typedef struct {
    sprite_frame_memory_t *frame;
    void *next_input;
} sprite_load_result_t;

/*
=================
model_sprite_frame_load
=================
*/
[[nodiscard]] static sprite_load_result_t
model_sprite_frame_load(void *input, int32_t frame_number) {
    assert_true(input != nullptr);
    assert_true(frame_number >= 0);

    sprite_frame_disk_t *input_frame = static_cast<sprite_frame_disk_t *>(input);

    int32_t width = endian_little_long(input_frame->width);
    int32_t height = endian_little_long(input_frame->height);
    assert_true(width >= 0);
    assert_true(width <= IMAGE_DIMENSION_MAX);
    assert_true(height >= 0);
    assert_true(height <= IMAGE_DIMENSION_MAX);
    int32_t size = width * height;

    sprite_frame_memory_t *sprite_frame = static_cast<sprite_frame_memory_t *>(
        hunk_name_allocate(sizeof(sprite_frame_memory_t), load_name)
    );

    memory_set(sprite_frame, 0, sizeof(sprite_frame_memory_t));

    sprite_frame->width = width;
    sprite_frame->height = height;
    int32_t origin[2];
    origin[0] = endian_little_long(input_frame->origin[0]);
    origin[1] = endian_little_long(input_frame->origin[1]);

    sprite_frame->up = static_cast<float>(origin[1]);
    sprite_frame->down = static_cast<float>(origin[1] - height);
    sprite_frame->left = static_cast<float>(origin[0]);
    sprite_frame->right = static_cast<float>(width + origin[0]);

    // text longer than the buffer is cut
    char name[64];
    (void)snprintf(name, sizeof(name), "%s_%i", load_model->name, frame_number);
    sprite_frame->gl_texture_number = gl_texture_load(
        name, width, height, reinterpret_cast<uint8_t *>(input_frame + 1), true, true
    );

    sprite_load_result_t result;
    result.frame = sprite_frame;
    result.next_input =
        reinterpret_cast<uint8_t *>(input_frame) + sizeof(sprite_frame_disk_t) + size;
    return result;
}

/*
=================
model_sprite_group_load
=================
*/
[[nodiscard]] static sprite_load_result_t
model_sprite_group_load(void *input, int32_t frame_number) {
    sprite_group_disk_t *input_group = static_cast<sprite_group_disk_t *>(input);

    int32_t frames_count = endian_little_long(input_group->frames_count);

    sprite_group_memory_t *sprite_group;
    sprite_group = static_cast<sprite_group_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(
            sizeof(sprite_group_memory_t) +
            (static_cast<uint32_t>(frames_count - 1)) * sizeof(sprite_group->frames[0])
        ),
        load_name
    ));

    sprite_group->frames_count = frames_count;

    sprite_interval_disk_t *input_intervals =
        reinterpret_cast<sprite_interval_disk_t *>(input_group + 1);

    float *output_intervals = static_cast<float *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(frames_count) * sizeof(float)), load_name
    ));

    sprite_group->intervals = output_intervals;

    assert_true(frames_count <= LINKED_LIST_LENGTH_MAX);
    for (int32_t i = 0; i < frames_count; i++) {
        *output_intervals = endian_little_float(input_intervals->interval);
        if (static_cast<double>(*output_intervals) <= 0.0) {
            system_error("Mod_LoadSpriteGroup: interval<=0");
        }

        output_intervals++;
        input_intervals++;
    }

    void *temporary = input_intervals;

    assert_true(frames_count <= LINKED_LIST_LENGTH_MAX);
    for (int32_t i = 0; i < frames_count; i++) {
        sprite_load_result_t frame_result =
            model_sprite_frame_load(temporary, frame_number * 100 + i);
        sprite_group->frames[i] = frame_result.frame;
        temporary = frame_result.next_input;
    }

    sprite_load_result_t result;
    result.frame = reinterpret_cast<sprite_frame_memory_t *>(sprite_group);
    result.next_input = temporary;
    return result;
}

/*
=================
model_sprite_load
=================
*/
// Loads the frames of a sprite, which start at frame_type_disk.
static void
model_sprite_frames_load(sprite_memory_t *sprite, sprite_frame_type_disk_t *frame_type_disk) {
    assert_true(sprite != nullptr);
    assert_true(frame_type_disk != nullptr);

    for (int32_t i = 0; i < sprite->frames_count; i++) {
        sprite_frame_type_t frame_type =
            static_cast<sprite_frame_type_t>(endian_little_long(frame_type_disk->type));
        sprite->frames[i].type = frame_type;

        sprite_load_result_t result;
        if (frame_type == SPRITE_FRAME_TYPE_SINGLE) {
            result = model_sprite_frame_load(frame_type_disk + 1, i);
        } else {
            result = model_sprite_group_load(frame_type_disk + 1, i);
        }
        sprite->frames[i].frame_pointer = result.frame;
        frame_type_disk = static_cast<sprite_frame_type_disk_t *>(result.next_input);
    }
}

void model_sprite_load(model_t *model, void *buffer) {
    assert_true(model != nullptr);
    assert_true(buffer != nullptr);
    assert_true(load_model != nullptr);

    sprite_disk_t *input = static_cast<sprite_disk_t *>(buffer);

    int32_t version = endian_little_long(input->version);
    if (version != SPRITE_VERSION) {
        system_error(
            "%s has wrong version number "
            "(%i should be %i)",
            model->name,
            version,
            SPRITE_VERSION
        );
    }

    int32_t frames_count = endian_little_long(input->frames_count);

    int32_t size = static_cast<int32_t>(
        sizeof(sprite_memory_t) +
        (static_cast<uint32_t>(frames_count - 1)) * sizeof(sprite_memory_t::frames)
    );

    sprite_memory_t *sprite = static_cast<sprite_memory_t *>(hunk_name_allocate(size, load_name));

    model->cache.data = sprite;

    sprite->type = endian_little_long(input->type);
    sprite->width_max = endian_little_long(input->width);
    sprite->height_max = endian_little_long(input->height);
    sprite->beam_length = endian_little_float(input->beam_length);
    model->sync_type = static_cast<sync_type_t>(endian_little_long(input->sync_type));
    sprite->frames_count = frames_count;

    int32_t half_width = sprite->width_max / 2;
    int32_t half_height = sprite->height_max / 2;
    model->minimums[0] = model->minimums[1] = static_cast<vector_component_t>(-half_width);
    model->maximums[0] = model->maximums[1] = static_cast<vector_component_t>(half_width);
    model->minimums[2] = static_cast<vector_component_t>(-half_height);
    model->maximums[2] = static_cast<vector_component_t>(half_height);

    //
    // load the frames
    //
    if (frames_count < 1) {
        system_error("Mod_LoadSpriteModel: Invalid # of frames: %d\n", frames_count);
    }

    model->frames_count = frames_count;

    model_sprite_frames_load(sprite, reinterpret_cast<sprite_frame_type_disk_t *>(input + 1));

    model->type = MODEL_TYPE_SPRITE;
}

//=============================================================================

/*
================
model_print
================
*/
void model_print(void) {
    assert_true(model_known_count >= 0);

    console_printf("Cached models:\n");
    assert_true(model_known_count <= MODEL_KNOWN_MAX);
    int32_t i;
    model_t *model;
    for (i = 0, model = model_known; i < model_known_count; i++, model++) {
        console_printf("%8p : %s\n", model->cache.data, model->name);
    }
}
