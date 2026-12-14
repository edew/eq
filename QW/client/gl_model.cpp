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

#include "quake_definitions.h"
#include "loop_bound.h"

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
    memory_set(model_no_visibility, 0xff, sizeof(model_no_visibility));
}

/*
===============
model_initialize

Caches the data if needed
===============
*/
void *model_extra_data(model_t *model) {
    assert_true(model != nullptr);
    assert_true(model->name[0] != 0);
    void *result;

    result = cache_check(&model->cache);
    if (result) {
        return result;
    }

    // the model is loaded in place; the caller already holds it.
    (void)model_load(model, true);

    if (!model->cache.data) {
        system_error("Mod_Extradata: caching failed");
    }
    assert_true(model->cache.data != nullptr);
    return model->cache.data;
}

/*
===============
model_leaf_for_point
===============
*/
leaf_memory_t *model_leaf_for_point(vector_3_t vector, model_t *model) {
    assert_true(vector != nullptr);
    assert_true(model_known_count >= 0 && model_known_count <= MODEL_KNOWN_MAX);
    node_memory_t *node;
    float delta;
    plane_memory_t *plane;

    if (!model || !model->nodes) {
        system_error("Mod_PointInLeaf: bad model");
    }

    node = model->nodes;
    for (int32_t iteration = 0; loop_iteration_check(1, iteration, MAP_NODES_MAX); iteration++) {
        if (node->contents < 0) {
            return reinterpret_cast<leaf_memory_t *>(node);
        }
        plane = node->plane;
        assert_true(plane != nullptr);
        assert_true(node->children[0] != nullptr && node->children[1] != nullptr);
        delta = vector_dot(vector, plane->normal) - plane->distance;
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
    int32_t character;
    uint8_t *output;
    int32_t row;

    row = (model->leafs_count + 7) >> 3;
    output = decompressed;

    if (!input) { // no vis info, so make all visible
        for (int32_t iteration = 0; loop_iteration_check(row, iteration, PVS_ROW_BYTES_MAX);
             iteration++) {
            *output++ = 0xff;
            row--;
        }
        return decompressed;
    }

    for (int32_t iteration = 0; loop_iteration_check(
             iteration == 0 || (output - decompressed < row), iteration, PVS_ROW_BYTES_MAX
         );
         iteration++) {
        if (*input) {
            *output++ = *input++;
            continue;
        }

        character = input[1];
        input += 2;
        for (int32_t run = 0; loop_iteration_check(character, run, UINT8_MAX); run++) {
            *output++ = 0;
            character--;
        }
    }

    return decompressed;
}

uint8_t *model_leaf_pvs(leaf_memory_t *leaf, model_t *model) {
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
    int32_t i;
    model_t *model;

    if (!name[0]) {
        system_error("Mod_ForName: NULL name");
    }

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
            system_error("mod_numknown == MAX_MOD_KNOWN");
        }
        string_copy(model->name, name);
        model->need_load = true;
        model_known_count++;
    }

    assert_true(model >= model_known && model < model_known + MODEL_KNOWN_MAX);
    assert_true(model_known_count <= MODEL_KNOWN_MAX);
    return model;
}

/*
==================
model_touch

==================
*/
void model_touch(char *name) {
    assert_true(name != nullptr);
    assert_true(model_known_count >= 0 && model_known_count <= MODEL_KNOWN_MAX);
    model_t *model;

    model = model_name_find(name);

    if (!model->need_load) {
        if (model->type == MODEL_TYPE_ALIAS) {
            // touching the entry marks it recently used; the data is not needed.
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
static model_t *model_load(model_t *model, bool crash) {
    assert_true(model != nullptr);
    assert_true(model >= model_known && model < model_known + MODEL_KNOWN_MAX);
    uint8_t stack_buffer[1024]; // avoid dirtying the cache heap

    if (!model->need_load) {
        if (model->type == MODEL_TYPE_ALIAS) {
            void *value = cache_check(&model->cache);
            if (value) {
                return model;
            }
        } else {
            return model; // not cached at all
        }
    }

    //
    // load the file
    //
    uint32_t *buffer = reinterpret_cast<uint32_t *>(
        file_stack_load(model->name, stack_buffer, sizeof(stack_buffer))
    );
    if (!buffer) {
        if (crash) {
            system_error("Mod_NumForName: %s not found", model->name);
        }
        return NULL;
    }

    // allocate a new model
    path_file_base(model->name, load_name, sizeof(load_name));

    load_model = model;

    // call the apropriate loader
    model->need_load = false;

    assert_true(file_size >= static_cast<int32_t>(sizeof(uint32_t)));
    assert_true(model->name[0] != 0);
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
    assert_true(model_known_count >= 0 && model_known_count <= MODEL_KNOWN_MAX);
    model_t *model;

    model = model_name_find(name);

    assert_true(model != nullptr);
    assert_true(model >= model_known && model < model_known + MODEL_KNOWN_MAX);
    return model_load(model, crash);
}

/*
===============================================================================

					BRUSHMODEL LOADING

===============================================================================
*/

static uint8_t *model_base;

// Copies one miptex of the lump into a hunk texture and uploads it.
static void model_texture_load(mipmap_texture_lump_disk_t *texture_lump, int32_t i) {
    assert_true(texture_lump != nullptr);
    assert_true(i >= 0 && i < texture_lump->mipmap_texture_count);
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
        system_error("Texture %s is not 16 aligned", mipmap_texture->name);
    }
    assert_true(
        mipmap_texture->width > 0 &&
        mipmap_texture->width <= static_cast<uint32_t>(IMAGE_DIMENSION_MAX)
    );
    assert_true(
        mipmap_texture->height > 0 &&
        mipmap_texture->height <= static_cast<uint32_t>(IMAGE_DIMENSION_MAX)
    );
    const int32_t pixels =
        static_cast<int32_t>(mipmap_texture->width * mipmap_texture->height / 64 * 85);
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

    if (!string_compare_limit(mipmap_texture->name, "sky", 3)) {
        render_sky_initialize(texture);
    } else {
        texture_mode = GL_LINEAR_MIPMAP_NEAREST; //_LINEAR;
        texture->gl_texture_number = gl_texture_load(
            mipmap_texture->name,
            static_cast<int32_t>(texture->width),
            static_cast<int32_t>(texture->height),
            reinterpret_cast<uint8_t *>(texture + 1),
            true,
            false
        );
        texture_mode = GL_LINEAR;
    }
}

// Reads the animation frame letter or digit of a "+" texture name into one of the two
// sequences. Returns the frame number; is_alternate says which sequence it belongs to.
[[nodiscard]] static int32_t
texture_animation_frame(const texture_t *texture, const texture_t *first, bool *is_alternate) {
    assert_true(texture != nullptr && first != nullptr && is_alternate != nullptr);
    assert_true(texture->name[0] == '+');
    int32_t number = character_sign_extend(texture->name[1]);
    if (number >= 'a' && number <= 'z') {
        number -= 'a' - 'A';
    }
    if (number >= '0' && number <= '9') {
        *is_alternate = false;
        return number - '0';
    }
    if (number >= 'A' && number <= 'J') {
        *is_alternate = true;
        return number - 'A';
    }
    system_error("Bad animating texture %s", first->name);
}

// Links the frames of one animation sequence into a cycle.
static void texture_animation_link(
    texture_t **frames, int32_t count, texture_t *alternate_first, const texture_t *texture
) {
    assert_true(frames != nullptr && texture != nullptr);
    assert_true(count >= 0 && count <= 10);
    constexpr int32_t ANIMATION_CYCLE = 2;
    for (int32_t j = 0; j < count; j++) {
        texture_t *frame = frames[j];
        if (!frame) {
            system_error("Missing frame %i of %s", j, texture->name);
        }
        frame->animation_total = count * ANIMATION_CYCLE;
        frame->animation_min = j * ANIMATION_CYCLE;
        frame->animation_max = (j + 1) * ANIMATION_CYCLE;
        frame->animation_next = frames[(j + 1) % count];
        if (alternate_first) {
            frame->alternate_animations = alternate_first;
        }
    }
}

// Finds all the frames of the animation that texture i starts, and links them together.
static void texture_animation_sequence(int32_t i, int32_t texture_slots_count) {
    assert_true(i >= 0 && i < texture_slots_count);
    assert_true(texture_slots_count <= MAP_MIPMAP_TEXTURE_MAX);
    texture_t *texture = load_model->textures[i].texture;
    texture_t *animations[10];
    texture_t *a_less_animations[10];

    // find the number of frames in the animation
    memory_set(static_cast<void *>(animations), 0, sizeof(animations));
    memory_set(static_cast<void *>(a_less_animations), 0, sizeof(a_less_animations));

    int32_t max = 0;
    int32_t a_less_max = 0;
    bool is_alternate = false;
    const int32_t first = texture_animation_frame(texture, texture, &is_alternate);
    if (is_alternate) {
        a_less_animations[first] = texture;
        a_less_max = first + 1;
    } else {
        animations[first] = texture;
        max = first + 1;
    }

    for (int32_t j = i + 1; j < loop_bound_check(texture_slots_count, MAP_MIPMAP_TEXTURE_MAX);
         j++) {
        texture_t *texture_next = load_model->textures[j].texture;
        if (!texture_next || texture_next->name[0] != '+') {
            continue;
        }
        if (strcmp(texture_next->name + 2, texture->name + 2) != 0) {
            continue;
        }

        // NOLINTNEXTLINE(readability-suspicious-call-argument): the animation frame of texture_next relative to texture, as intended
        const int32_t number = texture_animation_frame(texture_next, texture, &is_alternate);
        if (is_alternate) {
            a_less_animations[number] = texture_next;
            if (number + 1 > a_less_max) {
                a_less_max = number + 1;
            }
        } else {
            animations[number] = texture_next;
            if (number + 1 > max) {
                max = number + 1;
            }
        }
    }

    // link them all together
    texture_animation_link(animations, max, a_less_max ? a_less_animations[0] : nullptr, texture);
    texture_animation_link(a_less_animations, a_less_max, max ? animations[0] : nullptr, texture);
}

/*
=================
model_textures_load
=================
*/
static void model_textures_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);

    if (!lump->file_length) {
        load_model->textures = NULL;
        return;
    }
    mipmap_texture_lump_disk_t *texture_lump =
        reinterpret_cast<mipmap_texture_lump_disk_t *>(model_base + lump->file_offset);

    texture_lump->mipmap_texture_count = endian_little_long(texture_lump->mipmap_texture_count);
    assert_true(
        texture_lump->mipmap_texture_count > 0 &&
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
        texture_lump->data_offset[i] = endian_little_long(texture_lump->data_offset[i]);
        assert_true(
            texture_lump->data_offset[i] == -1 ||
            (texture_lump->data_offset[i] >= 0 && texture_lump->data_offset[i] < lump->file_length)
        );
        if (texture_lump->data_offset[i] == -1) {
            continue;
        }
        model_texture_load(texture_lump, i);
    }

    // sequence the animations
    for (int32_t i = 0;
         i < loop_bound_check(texture_lump->mipmap_texture_count, MAP_MIPMAP_TEXTURE_MAX);
         i++) {
        const texture_t *texture = load_model->textures[i].texture;
        if (!texture || texture->name[0] != '+') {
            continue;
        }
        if (texture->animation_next) {
            continue; // allready sequenced
        }
        texture_animation_sequence(i, texture_lump->mipmap_texture_count);
    }
}

/*
=================
model_lighting_load
=================
*/
static void model_lighting_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    if (!lump->file_length) {
        load_model->light_data = NULL;
        return;
    }
    assert_true(lump->file_length <= MAP_LIGHTING_MAX);
    load_model->light_data =
        static_cast<uint8_t *>(hunk_name_allocate(lump->file_length, load_name));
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
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    if (!lump->file_length) {
        load_model->visibility_data = NULL;
        return;
    }
    assert_true(lump->file_length <= MAP_VISIBILITY_MAX);
    load_model->visibility_data =
        static_cast<uint8_t *>(hunk_name_allocate(lump->file_length, load_name));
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
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    if (!lump->file_length) {
        load_model->entities = NULL;
        return;
    }
    assert_true(lump->file_length <= MAP_ENTITY_STRING_MAX);
    load_model->entities = static_cast<char *>(hunk_name_allocate(lump->file_length, load_name));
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
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    vertex_disk_t *input;
    vertex_memory_t *output;
    int32_t i;
    int32_t count;

    input = reinterpret_cast<vertex_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_VERTICES_MAX);
    output = static_cast<vertex_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->vertices = output;
    load_model->vertices_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_VERTICES_MAX); i++, input++, output++) {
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
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    model_disk_t *input;
    model_disk_t *output;
    int32_t i;
    int32_t j;
    int32_t count;

    input = reinterpret_cast<model_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_MODELS_MAX);
    output = static_cast<model_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->submodels = output;
    load_model->submodels_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_MODELS_MAX); i++, input++, output++) {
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
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    edge_disk_t *input;
    edge_memory_t *output;
    int32_t i;
    int32_t count;

    input = reinterpret_cast<edge_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_EDGES_MAX);
    output = static_cast<edge_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>((static_cast<uint32_t>(count + 1)) * sizeof(*output)), load_name
    ));

    load_model->edges = output;
    load_model->edges_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_EDGES_MAX); i++, input++, output++) {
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
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    texture_info_memory_t *output;
    int32_t count;

    texture_info_t *input = reinterpret_cast<texture_info_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_TEXTURE_INFO_MAX);
    output = static_cast<texture_info_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->texture_info = output;
    load_model->texture_info_count = count;

    for (int32_t i = 0; i < loop_bound_check(count, MAP_TEXTURE_INFO_MAX); i++, input++, output++) {
        for (int32_t j = 0; j < 8; j++) {
            output->vectors[0][j] = endian_little_float(input->vectors[0][j]);
        }
        const float length_1 =
            (vector_length(output->vectors[0]) + vector_length(output->vectors[1])) / 2;
        if (static_cast<double>(length_1) < 0.32) {
            output->mipmap_adjust = 4;
        } else if (static_cast<double>(length_1) < 0.49) {
            output->mipmap_adjust = 3;
        } else if (static_cast<double>(length_1) < 0.99) {
            output->mipmap_adjust = 2;
        } else {
            output->mipmap_adjust = 1;
        }

        const int32_t mipmap_texture = endian_little_long(input->mipmap_texture);
        output->flags = endian_little_long(input->flags);

        if (!load_model->textures) {
            output->texture = render_no_texture_mipmap; // checkerboard texture
            output->flags = 0;
        } else {
            if (mipmap_texture >= load_model->textures_count) {
                system_error("miptex >= loadmodel->numtextures");
            }
            assert_true(mipmap_texture >= 0);
            output->texture = load_model->textures[mipmap_texture].texture;
            if (!output->texture) {
                output->texture = render_no_texture_mipmap; // texture not found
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
    assert_true(surface->texture_info != nullptr && load_model != nullptr);
    float minimums[2];
    float maximums[2];
    float value;
    int32_t i;
    int32_t j;
    int32_t index;
    vertex_memory_t *vector;
    texture_info_memory_t *texture;
    int32_t box_minimums[2];
    int32_t box_maximums[2];

    minimums[0] = minimums[1] = 999999;
    maximums[0] = maximums[1] = -99999;

    texture = surface->texture_info;

    for (i = 0; i < loop_bound_check(surface->edges_count, MAP_SURFACE_EDGES_MAX); i++) {
        assert_true(
            surface->edge_first >= 0 && surface->edge_first + i < load_model->surface_edges_count
        );
        index = load_model->surface_edges[surface->edge_first + i];
        assert_true(index > -load_model->edges_count && index < load_model->edges_count);
        if (index >= 0) {
            vector = &load_model->vertices[load_model->edges[index].v[0]];
        } else {
            vector = &load_model->vertices[load_model->edges[-index].v[1]];
        }

        for (j = 0; j < 2; j++) {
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

    for (i = 0; i < 2; i++) {
        box_minimums[i] = static_cast<int32_t>(floor(static_cast<double>(minimums[i] / 16)));
        box_maximums[i] = static_cast<int32_t>(ceil(static_cast<double>(maximums[i] / 16)));

        surface->texture_minimums[i] = static_cast<int16_t>(box_minimums[i] * 16);
        surface->extents[i] = static_cast<int16_t>((box_maximums[i] - box_minimums[i]) * 16);
        if (!(texture->flags & TEXTURE_SPECIAL) && surface->extents[i] > 512 /* 256 */) {
            system_error("Bad surface extents");
        }
    }
}

// Converts one disk face into its in-memory surface.
static void model_face_load(const face_disk_t *input, surface_memory_t *output) {
    assert_true(input != nullptr && output != nullptr);
    assert_true(load_model != nullptr && load_model->planes != nullptr);
    output->edge_first = endian_little_long(input->edge_first);
    output->edges_count = endian_little_short(input->edges_count);
    output->flags = 0;

    const int32_t plane_number = endian_little_short(input->plane_number);
    assert_true(plane_number >= 0 && plane_number < load_model->planes_count);
    const int32_t side = endian_little_short(input->side);
    if (side) {
        output->flags |= SURFACE_PLANE_BACK;
    }

    output->plane = load_model->planes + plane_number;

    assert_true(
        endian_little_short(input->texture_info) >= 0 &&
        endian_little_short(input->texture_info) < load_model->texture_info_count
    );
    output->texture_info = load_model->texture_info + endian_little_short(input->texture_info);

    assert_true(output->edge_first >= 0 && output->edges_count >= 0);
    assert_true(output->edge_first + output->edges_count <= load_model->surface_edges_count);
    surface_extents_calculate(output);

    // lighting info
    for (int32_t i = 0; i < SURFACE_LIGHT_STYLES_MAX; i++) {
        output->styles[i] = input->styles[i];
    }
    const int32_t light_offset = endian_little_long(input->light_offset);
    if (light_offset == -1) {
        output->samples = NULL;
    } else {
        output->samples = load_model->light_data + light_offset;
    }

    // set the drawing flags flag
    if (!string_compare_limit(output->texture_info->texture->name, "sky", 3)) { // sky
        output->flags |= (SURFACE_DRAW_SKY | SURFACE_DRAW_TILED);
        gl_surface_subdivide(output); // cut up polygon for warps
        return;
    }

    if (!string_compare_limit(output->texture_info->texture->name, "*", 1)) { // turbulent
        output->flags |= (SURFACE_DRAW_TURBULENCE | SURFACE_DRAW_TILED);
        for (int32_t i = 0; i < 2; i++) {
            output->extents[i] = 16384;
            output->texture_minimums[i] = -8192;
        }
        gl_surface_subdivide(output); // cut up polygon for warps
    }
}

/*
=================
model_faces_load
=================
*/
static void model_faces_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);

    const face_disk_t *input = reinterpret_cast<face_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    const int32_t count =
        static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_FACES_MAX);
    surface_memory_t *output = static_cast<surface_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->surfaces = output;
    load_model->surfaces_count = count;

    for (int32_t surface_number = 0; surface_number < loop_bound_check(count, MAP_FACES_MAX);
         surface_number++, input++, output++) {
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
    assert_true(node != nullptr);
    assert_true(parent == nullptr || parent->contents >= 0);
    static node_memory_t *stack_node[MODEL_PARENT_STACK];
    static node_memory_t *stack_parent[MODEL_PARENT_STACK];
    int32_t depth = 0;
    int32_t visits;

    stack_node[depth] = node;
    stack_parent[depth] = parent;
    depth++;
    // a tree of MAP_NODES_MAX nodes has at most twice as many node and leaf
    // references
    for (visits = 0; depth > 0; visits++) {
        if (visits > 2 * MAP_NODES_MAX + 1) {
            system_error("Mod_SetParent: node tree has a cycle");
        }
        depth--;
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
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    int32_t i;
    int32_t j;
    int32_t count;
    int32_t position;
    node_disk_t *input;
    node_memory_t *output;

    input = reinterpret_cast<node_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_NODES_MAX);
    output = static_cast<node_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->nodes = output;
    load_model->nodes_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_NODES_MAX); i++, input++, output++) {
        for (j = 0; j < 3; j++) {
            output->minimums_maximums[j] = endian_little_short(input->minimums[j]);
            output->minimums_maximums[3 + j] = endian_little_short(input->maximums[j]);
        }

        position = endian_little_long(input->plane_number);
        assert_true(position >= 0 && position < load_model->planes_count);
        output->plane = load_model->planes + position;

        output->surface_first =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->face_first)));
        output->surfaces_count =
            static_cast<uint16_t>(endian_little_short(static_cast<int16_t>(input->faces_count)));

        for (j = 0; j < 2; j++) {
            position = endian_little_short(input->children[j]);
            assert_true(
                position < load_model->nodes_count && -1 - position < load_model->leafs_count
            );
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
// Converts one disk leaf into its in-memory leaf, flagging its surfaces for the GL warps.
static void model_leaf_load(const leaf_disk_t *input, leaf_memory_t *output, bool is_not_map) {
    assert_true(input != nullptr && output != nullptr);
    assert_true(load_model != nullptr && load_model->mark_surfaces != nullptr);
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

    assert_true(output->mark_surface_first - load_model->mark_surfaces >= 0);
    assert_true(
        output->mark_surface_first - load_model->mark_surfaces + output->mark_surfaces_count <=
        load_model->mark_surfaces_count
    );
    position = endian_little_long(input->visibility_offset);
    if (position == -1) {
        output->compressed_visibility = NULL;
    } else {
        output->compressed_visibility = load_model->visibility_data + position;
    }
    output->entity_fragments = NULL;

    for (int32_t j = 0; j < 4; j++) {
        output->ambient_sound_level[j] = input->ambient_level[j];
    }

    // gl underwater warp
    if (output->contents != CONTENTS_EMPTY) {
        for (int32_t j = 0;
             j < loop_bound_check(output->mark_surfaces_count, MAP_MARK_SURFACES_MAX);
             j++) {
            output->mark_surface_first[j].surface->flags |= SURFACE_UNDERWATER;
        }
    }
    if (is_not_map) {
        for (int32_t j = 0;
             j < loop_bound_check(output->mark_surfaces_count, MAP_MARK_SURFACES_MAX);
             j++) {
            output->mark_surface_first[j].surface->flags |= SURFACE_DO_NOT_WARP;
        }
    }
}

static void model_leafs_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);

    const leaf_disk_t *input = reinterpret_cast<leaf_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    const int32_t count =
        static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_LEAFS_MAX);
    leaf_memory_t *output = static_cast<leaf_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->leafs = output;
    load_model->leafs_count = count;
    char string[80];
    string_format(string, "maps/%s.bsp", info_value_get(client_state.server_info, "map"));
    const bool is_not_map = strcmp(string, load_model->name) != 0;
    for (int32_t i = 0; i < loop_bound_check(count, MAP_LEAFS_MAX); i++, input++, output++) {
        model_leaf_load(input, output, is_not_map);
    }
}

/*
=================
model_clip_nodes_load
=================
*/
static void model_clip_nodes_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    clip_node_disk_t *input;
    clip_node_disk_t *output;
    int32_t i;
    int32_t count;
    hull_t *hull;

    input = reinterpret_cast<clip_node_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_CLIP_NODES_MAX);
    output = static_cast<clip_node_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->clip_nodes = output;
    load_model->clip_nodes_count = count;

    hull = &load_model->hulls[1];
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

    for (i = 0; i < loop_bound_check(count, MAP_CLIP_NODES_MAX); i++, output++, input++) {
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
    assert_true(load_model != nullptr);
    assert_true(load_model->nodes != nullptr && load_model->planes != nullptr);
    node_memory_t *input;
    node_memory_t *child;
    clip_node_disk_t *output;
    int32_t i;
    int32_t j;
    int32_t count;
    hull_t *hull;

    hull = &load_model->hulls[0];

    input = load_model->nodes;
    count = load_model->nodes_count;
    assert_true(count > 0 && count <= MAP_NODES_MAX);
    output = static_cast<clip_node_disk_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    hull->clip_nodes = output;
    hull->clip_node_first = 0;
    hull->clip_node_last = count - 1;
    hull->planes = load_model->planes;

    for (i = 0; i < loop_bound_check(count, MAP_CLIP_NODES_MAX); i++, output++, input++) {
        output->plane_number = input->plane - load_model->planes;
        for (j = 0; j < 2; j++) {
            child = input->children[j];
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
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    int32_t i;
    int32_t j;
    int32_t count;
    int16_t *input;
    surface_slot_t *output;

    input = reinterpret_cast<int16_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_MARK_SURFACES_MAX);
    output = static_cast<surface_slot_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->mark_surfaces = output;
    load_model->mark_surfaces_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_MARK_SURFACES_MAX); i++) {
        j = endian_little_short(input[i]);
        if (j >= load_model->surfaces_count) {
            system_error("Mod_ParseMarksurfaces: bad surface number");
        }
        assert_true(j >= 0);
        output[i].surface = load_model->surfaces + j;
    }
}

/*
=================
model_surface_edges_load
=================
*/
static void model_surface_edges_load(lump_t *lump) {
    assert_true(lump != nullptr);
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    int32_t i;
    int32_t count;
    int32_t *input;
    int32_t *output;

    input = reinterpret_cast<int32_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_SURFACE_EDGES_MAX);
    output = static_cast<int32_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count) * sizeof(*output)), load_name
    ));

    load_model->surface_edges = output;
    load_model->surface_edges_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_SURFACE_EDGES_MAX); i++) {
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
    assert_true(load_model != nullptr && model_base != nullptr);
    assert_true(lump->file_length >= 0 && lump->file_offset >= 0);
    int32_t i;
    int32_t j;
    plane_memory_t *output;
    plane_disk_t *input;
    int32_t count;
    int32_t bits;

    input = reinterpret_cast<plane_disk_t *>(model_base + lump->file_offset);
    if (static_cast<uint32_t>(lump->file_length) % sizeof(*input)) {
        system_error("MOD_LoadBmodel: funny lump size in %s", load_model->name);
    }
    count = static_cast<int32_t>(static_cast<uint32_t>(lump->file_length) / sizeof(*input));
    assert_true(count > 0 && count <= MAP_PLANES_MAX);
    output = static_cast<plane_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(count * 2) * sizeof(*output)), load_name
    ));

    load_model->planes = output;
    load_model->planes_count = count;

    for (i = 0; i < loop_bound_check(count, MAP_PLANES_MAX); i++, input++, output++) {
        bits = 0;
        for (j = 0; j < 3; j++) {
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
    int32_t i;
    vector_3_t corner;

    for (i = 0; i < 3; i++) {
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
// Checksums all of the map, except for entities.
static void model_checksums_calculate(model_t *model, const bsp_header_disk_t *header) {
    assert_true(model != nullptr && header != nullptr);
    assert_true(model_base != nullptr);
    model->check_sum = 0;
    model->check_sum_2 = 0;

    for (int32_t i = 0; i < HEADER_LUMPS; i++) {
        if (i == LUMP_ENTITIES) {
            continue;
        }
        model->check_sum ^=
            block_checksum(model_base + header->lumps[i].file_offset, header->lumps[i].file_length);

        if (i == LUMP_VISIBILITY || i == LUMP_LEAFS || i == LUMP_NODES) {
            continue;
        }
        model->check_sum_2 ^=
            block_checksum(model_base + header->lumps[i].file_offset, header->lumps[i].file_length);
    }
}

// Sets up the submodels (FIXME: this is confusing). Each one but the last is copied into a
// model of its own named "*N".
static void model_submodels_set_up(model_t *model) {
    assert_true(model != nullptr && model->submodels != nullptr);
    assert_true(model->submodels_count >= 1 && model->submodels_count <= MAP_MODELS_MAX);
    for (int32_t i = 0; i < model->submodels_count; i++) {
        const model_disk_t *submodel = &model->submodels[i];

        model->hulls[0].clip_node_first = submodel->head_node[0];
        for (int32_t j = 1; j < MAP_HULLS_MAX; j++) {
            model->hulls[j].clip_node_first = submodel->head_node[j];
            model->hulls[j].clip_node_last = model->clip_nodes_count - 1;
        }

        assert_true(submodel->face_first >= 0 && submodel->faces_count >= 0);
        assert_true(submodel->face_first + submodel->faces_count <= model->surfaces_count);
        model->model_surface_first = submodel->face_first;
        model->model_surfaces_count = submodel->faces_count;

        vector_copy(submodel->maximums, model->maximums);
        vector_copy(submodel->minimums, model->minimums);

        model->radius = radius_from_bounds(model->minimums, model->maximums);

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

static void model_brush_load(model_t *model, void *buffer) {
    assert_true(model != nullptr && buffer != nullptr);
    assert_true(load_model == model);

    load_model->type = MODEL_TYPE_BRUSH;

    bsp_header_disk_t *header = static_cast<bsp_header_disk_t *>(buffer);

    const int32_t version = endian_little_long(header->version);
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

    for (int32_t i = 0; static_cast<uint32_t>(i) < sizeof(bsp_header_disk_t) / 4; i++) {
        (reinterpret_cast<int32_t *>(header))[i] =
            endian_little_long((reinterpret_cast<int32_t *>(header))[i]);
    }

    model_checksums_calculate(model, header);

    // load into heap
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

    model_hull_0_make();

    assert_true(model->nodes != nullptr && model->planes != nullptr);
    assert_true(model->submodels_count >= 1 && model->submodels_count <= MAP_MODELS_MAX);
    model->frames_count = 2; // regular and alternate animation

    model_submodels_set_up(model);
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

uint8_t player_8_bit_texels[320 * 200];

/*
=================
model_alias_frame_load
=================
*/
[[nodiscard]] static void *
model_alias_frame_load(void *input, alias_frame_description_memory_t *frame) {
    assert_true(input != nullptr && frame != nullptr);
    assert_true(header_pointer != nullptr);
    assert_true(pose_number >= 0 && pose_number < ALIAS_FRAMES_MAX);
    triangle_vertex_disk_t *disk_frame;
    int32_t i;
    alias_frame_disk_t *disk_alias_frame;

    disk_alias_frame = static_cast<alias_frame_disk_t *>(input);

    string_copy(frame->name, disk_alias_frame->name);
    frame->pose_first = pose_number;
    frame->poses_count = 1;

    for (i = 0; i < 3; i++) {
        // these are byte values, so we don't have to worry about
        // endianness
        frame->bounding_box_min.v[i] = disk_alias_frame->bounding_box_min.v[i];
        frame->bounding_box_min.v[i] = disk_alias_frame->bounding_box_max.v[i];
    }

    disk_frame = reinterpret_cast<triangle_vertex_disk_t *>(disk_alias_frame + 1);

    pose_vertices[pose_number] = disk_frame;
    pose_number++;

    disk_frame += header_pointer->vertices_count;

    return disk_frame;
}

/*
=================
model_alias_group_load
=================
*/
[[nodiscard]] static void *
model_alias_group_load(void *input, alias_frame_description_memory_t *frame) {
    assert_true(input != nullptr && frame != nullptr);
    assert_true(header_pointer != nullptr);
    alias_group_disk_t *disk_group;
    int32_t i;
    int32_t frames_count;
    alias_interval_disk_t *pin_intervals;
    void *temporary;

    disk_group = static_cast<alias_group_disk_t *>(input);

    frames_count = endian_little_long(disk_group->frames_count);
    assert_true(frames_count >= 1 && frames_count <= ALIAS_FRAMES_MAX);
    assert_true(pose_number >= 0 && pose_number + frames_count <= ALIAS_FRAMES_MAX);

    frame->pose_first = pose_number;
    frame->poses_count = frames_count;

    for (i = 0; i < 3; i++) {
        // these are byte values, so we don't have to worry about endianness
        frame->bounding_box_min.v[i] = disk_group->bounding_box_min.v[i];
        frame->bounding_box_min.v[i] = disk_group->bounding_box_max.v[i];
    }

    pin_intervals = reinterpret_cast<alias_interval_disk_t *>(disk_group + 1);

    frame->interval = endian_little_float(pin_intervals->interval);

    pin_intervals += frames_count;

    temporary = pin_intervals;

    for (i = 0; i < loop_bound_check(frames_count, ALIAS_FRAMES_MAX); i++) {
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
    int32_t &queue_in,
    int32_t &filled_color_found
) {
    assert_true(position != nullptr && queue != nullptr);
    assert_true(queue_in >= 0 && queue_in < FLOOD_FILL_QUEUE_SIZE);
    if (position[offset] == fill_color) {
        position[offset] = 255;
        queue[queue_in].x = static_cast<int16_t>(x + delta_x);
        queue[queue_in].y = static_cast<int16_t>(y + delta_y);
        queue_in = (queue_in + 1) & FLOOD_FILL_QUEUE_MASK;
    } else if (position[offset] != 255) {
        filled_color_found = position[offset];
    }
}

// Finds the palette index of opaque black, or 0 when there is none.
[[nodiscard]] static int32_t palette_opaque_black_find() {
    for (int32_t i = 0; i < 256; ++i) {
        if (draw_8_to_24_table[i] == (255 << 0)) { // alpha 1.0
            assert_true(i >= 0 && i < 256);
            return i;
        }
    }
    assert_true(draw_8_to_24_table[0] != (255 << 0)); // no entry matched
    return 0;
}

static void model_skin_flood_fill(uint8_t *skin, int32_t skin_width, int32_t skin_height) {
    assert_true(skin != nullptr);
    assert_true(skin_width > 0 && skin_width <= IMAGE_DIMENSION_MAX);
    assert_true(skin_height > 0 && skin_height <= IMAGE_DIMENSION_MAX);
    uint8_t fill_color = *skin; // assume this is the pixel to fill
    flood_fill_t queue[FLOOD_FILL_QUEUE_SIZE];
    int32_t queue_in = 0;
    int32_t queue_out = 0;
    const int32_t filled_color = palette_opaque_black_find();

    // can't fill to filled color or to transparent color (used as visited marker)
    if ((fill_color == filled_color) || (fill_color == 255)) {
        //printf( "not filling skin from %d to %d\n", fillcolor, filledcolor );
        return;
    }

    queue[queue_in].x = 0;
    queue[queue_in].y = 0;
    queue_in = (queue_in + 1) & FLOOD_FILL_QUEUE_MASK;

    for (int32_t iteration = 0;
         loop_iteration_check(queue_out != queue_in, iteration, IMAGE_PIXELS_MAX);
         iteration++) {
        int32_t x = queue[queue_out].x;
        int32_t y = queue[queue_out].y;
        int32_t filled_color_found = filled_color;
        uint8_t *position = &skin[x + skin_width * y];

        queue_out = (queue_out + 1) & FLOOD_FILL_QUEUE_MASK;

        if (x > 0) {
            model_skin_flood_fill_step(
                position, -1, x, y, -1, 0, fill_color, queue, queue_in, filled_color_found
            );
        }
        if (x < skin_width - 1) {
            model_skin_flood_fill_step(
                position, 1, x, y, 1, 0, fill_color, queue, queue_in, filled_color_found
            );
        }
        if (y > 0) {
            model_skin_flood_fill_step(
                position, -skin_width, x, y, 0, -1, fill_color, queue, queue_in, filled_color_found
            );
        }
        if (y < skin_height - 1) {
            model_skin_flood_fill_step(
                position, skin_width, x, y, 0, 1, fill_color, queue, queue_in, filled_color_found
            );
        }
        skin[x + skin_width * y] = static_cast<uint8_t>(filled_color_found);
    }
}

// Loads one single skin; returns the type header that follows it.
[[nodiscard]] static alias_skin_type_disk_t *
model_skin_single_load(int32_t i, uint8_t *skin, alias_skin_type_disk_t *skin_type, int32_t size) {
    assert_true(skin != nullptr && skin_type != nullptr);
    assert_true(i >= 0 && i < SKINS_MAX);
    model_skin_flood_fill(skin, header_pointer->skin_width, header_pointer->skin_height);

    // save 8 bit texels for the player model to remap
    if (!strcmp(load_model->name, "progs/player.mdl")) {
        if (static_cast<uint32_t>(size) > sizeof(player_8_bit_texels)) {
            system_error("Player skin too large");
        }
        memory_copy(
            player_8_bit_texels,
            reinterpret_cast<uint8_t *>(skin_type + 1),
            static_cast<size_t>(size)
        );
    }
    char name[32];
    string_format(name, "%s_%i", load_model->name, i);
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
        reinterpret_cast<uint8_t *>(skin_type + 1) + size
    );
}

// Loads one animating skin group; returns the type header that follows it.
[[nodiscard]] static alias_skin_type_disk_t *
model_skin_group_load(int32_t i, uint8_t *skin, alias_skin_type_disk_t *skin_type, int32_t size) {
    assert_true(skin != nullptr && skin_type != nullptr);
    assert_true(i >= 0 && i < SKINS_MAX);
    // animating skin group.  yuck.
    skin_type++;
    alias_skin_group_disk_t *disk_skin_group =
        reinterpret_cast<alias_skin_group_disk_t *>(skin_type);
    const int32_t group_skins = endian_little_long(disk_skin_group->skin_count);
    assert_true(group_skins >= 1 && group_skins <= ALIAS_FRAMES_MAX);
    alias_skin_interval_disk_t *disk_skin_intervals =
        reinterpret_cast<alias_skin_interval_disk_t *>(disk_skin_group + 1);

    skin_type = reinterpret_cast<alias_skin_type_disk_t *>(disk_skin_intervals + group_skins);

    int32_t j;
    for (j = 0; j < loop_bound_check(group_skins, ALIAS_FRAMES_MAX); j++) {
        model_skin_flood_fill(skin, header_pointer->skin_width, header_pointer->skin_height);
        char name[32];
        string_format(name, "%s_%i_%i", load_model->name, i, j);
        header_pointer->gl_texture_number[i][j & 3] = gl_texture_load(
            name,
            header_pointer->skin_width,
            header_pointer->skin_height,
            reinterpret_cast<uint8_t *>(skin_type),
            true,
            false
        );
        skin_type = reinterpret_cast<alias_skin_type_disk_t *>(
            reinterpret_cast<uint8_t *>(skin_type) + size
        );
    }
    const int32_t k = j;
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
    assert_true(skin_type != nullptr);
    assert_true(header_pointer != nullptr && load_model != nullptr);
    uint8_t *skin = reinterpret_cast<uint8_t *>(skin_type + 1);

    if (skin_count < 1 || skin_count > SKINS_MAX) {
        system_error("Mod_LoadAliasModel: Invalid # of skins: %d\n", skin_count);
    }

    assert_true(
        header_pointer->skin_width > 0 && header_pointer->skin_width <= IMAGE_DIMENSION_MAX
    );
    assert_true(
        header_pointer->skin_height > 0 &&
        header_pointer->skin_height <= INTERLEAVED_BITMAP_HEIGHT_MAX
    );
    const int32_t size = header_pointer->skin_width * header_pointer->skin_height;

    for (int32_t i = 0; i < skin_count; i++) {
        if (skin_type->type == ALIAS_SKIN_SINGLE) {
            skin_type = model_skin_single_load(i, skin, skin_type, size);
        } else {
            skin_type = model_skin_group_load(i, skin, skin_type, size);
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
// Tells the server the checksum of the player and eyes models, as the server checks them.
static void alias_model_checksum_report(const void *buffer) {
    assert_true(buffer != nullptr);
    assert_true(load_model != nullptr && file_size > 0);
    if (strcmp(load_model->name, "progs/player.mdl") != 0 &&
        strcmp(load_model->name, "progs/eyes.mdl") != 0) {
        return;
    }
    uint16_t crc;
    char text[40];

    crc_initialize(&crc);
    int32_t length = file_size;
    const uint8_t *cursor = static_cast<const uint8_t *>(buffer);
    for (int32_t iteration = 0; loop_iteration_check(length, iteration, FILE_LENGTH_MAX);
         iteration++, length--, cursor++) {
        crc_byte_process(&crc, *cursor);
    }

    string_format(text, "%d", static_cast<int32_t>(crc));
    info_value_set(
        client_static.user_info,
        !strcmp(load_model->name, "progs/player.mdl") ? PLAYER_MODEL_NAME : EYES_MODEL_NAME,
        text,
        INFO_STRING_MAX
    );

    if (client_static.state >= CLIENT_CONNECTION_STATE_CONNECTED) {
        message_byte_write(&client_static.network_channel.message, CLIENT_TO_SERVER_STRING_COMMAND);
        string_format(
            text,
            "setinfo %s %d",
            !strcmp(load_model->name, "progs/player.mdl") ? PLAYER_MODEL_NAME : EYES_MODEL_NAME,
            static_cast<int32_t>(crc)
        );
        sized_buffer_print(&client_static.network_channel.message, text);
    }
}

// Endian-adjusts and copies the alias model header into the working header.
static void alias_header_read(model_t *model, const alias_model_header_disk_t *disk_model) {
    assert_true(model != nullptr && disk_model != nullptr);
    assert_true(header_pointer != nullptr);
    header_pointer->bounding_radius = endian_little_float(disk_model->bounding_radius);
    header_pointer->skin_count = endian_little_long(disk_model->skin_count);
    header_pointer->skin_width = endian_little_long(disk_model->skin_width);
    header_pointer->skin_height = endian_little_long(disk_model->skin_height);

    if (header_pointer->skin_height > INTERLEAVED_BITMAP_HEIGHT_MAX) {
        system_error(
            "model %s has a skin taller than %d", model->name, INTERLEAVED_BITMAP_HEIGHT_MAX
        );
    }

    header_pointer->vertices_count = endian_little_long(disk_model->vertices_count);

    if (header_pointer->vertices_count <= 0) {
        system_error("model %s has no vertices", model->name);
    }

    if (header_pointer->vertices_count > ALIAS_VERTICES_MAX) {
        system_error("model %s has too many vertices", model->name);
    }

    header_pointer->triangles_count = endian_little_long(disk_model->triangles_count);

    if (header_pointer->triangles_count <= 0) {
        system_error("model %s has no triangles", model->name);
    }

    header_pointer->frames_count = endian_little_long(disk_model->frames_count);
    if (header_pointer->frames_count < 1) {
        system_error("Mod_LoadAliasModel: Invalid # of frames: %d\n", header_pointer->frames_count);
    }

    header_pointer->size = static_cast<float>(
        static_cast<double>(endian_little_float(disk_model->size)) * ALIAS_BASE_SIZE_RATIO
    );
    model->sync_type = static_cast<sync_type_t>(endian_little_long(disk_model->sync_type));
    model->frames_count = header_pointer->frames_count;

    for (int32_t i = 0; i < 3; i++) {
        header_pointer->scale[i] = endian_little_float(disk_model->scale[i]);
        header_pointer->scale_origin[i] = endian_little_float(disk_model->scale_origin[i]);
        header_pointer->eye_position[i] = endian_little_float(disk_model->eye_position[i]);
    }
}

// Loads the base s and t vertices and the triangle lists that follow the skins; returns the
// frame header that follows them.
[[nodiscard]] static alias_frame_type_disk_t *
alias_geometry_load(alias_skin_type_disk_t *skin_type) {
    assert_true(skin_type != nullptr && header_pointer != nullptr);
    assert_true(
        header_pointer->vertices_count > 0 && header_pointer->vertices_count <= ALIAS_VERTICES_MAX
    );
    // load base s and t vertices
    const texture_vertex_disk_t *disk_texture_coordinate_vertices =
        reinterpret_cast<texture_vertex_disk_t *>(skin_type);

    for (int32_t i = 0; i < header_pointer->vertices_count; i++) {
        texture_coordinate_vertices[i].on_seam =
            endian_little_long(disk_texture_coordinate_vertices[i].on_seam);
        texture_coordinate_vertices[i].s =
            endian_little_long(disk_texture_coordinate_vertices[i].s);
        texture_coordinate_vertices[i].t =
            endian_little_long(disk_texture_coordinate_vertices[i].t);
    }

    // load triangle lists
    assert_true(header_pointer->triangles_count <= ALIAS_TRIANGLES_MAX);
    assert_true(header_pointer->skin_count >= 1 && header_pointer->skin_count <= SKINS_MAX);
    const triangle_disk_t *disk_triangles = reinterpret_cast<const triangle_disk_t *>(
        &disk_texture_coordinate_vertices[header_pointer->vertices_count]
    );

    for (int32_t i = 0; i < header_pointer->triangles_count; i++) {
        triangles[i].faces_front = endian_little_long(disk_triangles[i].faces_front);

        for (int32_t j = 0; j < 3; j++) {
            triangles[i].vertex_index[j] = endian_little_long(disk_triangles[i].vertex_index[j]);
            assert_true(
                triangles[i].vertex_index[j] >= 0 &&
                triangles[i].vertex_index[j] < header_pointer->vertices_count
            );
        }
    }
    return reinterpret_cast<alias_frame_type_disk_t *>(
        const_cast<triangle_disk_t *>(&disk_triangles[header_pointer->triangles_count])
    );
}

// Loads the frames and frame groups of the model.
static void alias_frames_load(alias_frame_type_disk_t *frame_type_header, int32_t frames_count) {
    assert_true(frame_type_header != nullptr && header_pointer != nullptr);
    assert_true(frames_count >= 1);
    pose_number = 0;
    for (int32_t i = 0; i < frames_count; i++) {
        const alias_frame_type_t frame_type =
            static_cast<alias_frame_type_t>(endian_little_long(frame_type_header->type));

        if (frame_type == ALIAS_SINGLE) {
            frame_type_header = static_cast<alias_frame_type_disk_t *>(
                model_alias_frame_load(frame_type_header + 1, &header_pointer->frames[i])
            );
        } else {
            frame_type_header = static_cast<alias_frame_type_disk_t *>(
                model_alias_group_load(frame_type_header + 1, &header_pointer->frames[i])
            );
        }
    }
}

// Moves the complete, relocatable alias model from the hunk to the cache.
static void alias_model_cache(model_t *model, int32_t start) {
    assert_true(model != nullptr && header_pointer != nullptr);
    const int32_t end = hunk_low_mark();
    assert_true(start >= 0 && end >= start);
    const int32_t total = end - start;

    // the next line tests cache.data.
    (void)cache_allocate(&model->cache, total, load_name);
    if (!model->cache.data) {
        return;
    }
    memory_copy(model->cache.data, header_pointer, static_cast<size_t>(total));

    hunk_low_mark_free_to(start);
}

static void model_alias_load(model_t *model, void *buffer) {
    assert_true(model != nullptr && buffer != nullptr);
    assert_true(load_model == model);

    alias_model_checksum_report(buffer);

    const int32_t start = hunk_low_mark();

    alias_model_header_disk_t *disk_model = static_cast<alias_model_header_disk_t *>(buffer);

    const int32_t version = endian_little_long(disk_model->version);
    if (version != ALIAS_VERSION) {
        system_error(
            "%s has wrong version number (%i should be %i)", model->name, version, ALIAS_VERSION
        );
    }

    // allocate space for a working header, plus all the data except the frames,
    // skin and group info
    const int32_t size = static_cast<int32_t>(
        sizeof(alias_header_t) +
        (static_cast<uint32_t>(endian_little_long(disk_model->frames_count) - 1)) *
            sizeof(header_pointer->frames[0])
    );
    header_pointer = static_cast<alias_header_t *>(hunk_name_allocate(size, load_name));

    model->flags = endian_little_long(disk_model->flags);

    // endian-adjust and copy the data, starting with the alias model header
    alias_header_read(model, disk_model);
    const int32_t frames_count = header_pointer->frames_count;

    // load the skins
    alias_skin_type_disk_t *skin_type = reinterpret_cast<alias_skin_type_disk_t *>(&disk_model[1]);
    skin_type = static_cast<alias_skin_type_disk_t *>(
        model_skins_all_load(header_pointer->skin_count, skin_type)
    );

    alias_frame_type_disk_t *frame_type_header = alias_geometry_load(skin_type);

    // load the frames
    alias_frames_load(frame_type_header, frames_count);

    assert_true(pose_number >= frames_count && pose_number <= ALIAS_FRAMES_MAX);
    header_pointer->poses_count = pose_number;

    model->type = MODEL_TYPE_ALIAS;

    // FIXME: do this right
    model->minimums[0] = model->minimums[1] = model->minimums[2] = -16;
    model->maximums[0] = model->maximums[1] = model->maximums[2] = 16;

    // build the draw lists
    gl_alias_model_display_lists_make(model, header_pointer);

    alias_model_cache(model, start);
}

//=============================================================================

// What loading a sprite frame or group gives back: the frame, and where the
// disk data continues after it.
typedef struct {
    sprite_frame_memory_t *frame;
    void *input_next;
} sprite_load_result_t;

/*
=================
model_sprite_frame_load
=================
*/
[[nodiscard]] static sprite_load_result_t
model_sprite_frame_load(void *input, int32_t frame_number) {
    assert_true(input != nullptr);
    assert_true(frame_number >= 0 && load_model != nullptr);
    sprite_frame_disk_t *disk_frame;
    sprite_frame_memory_t *sprite_frame;
    int32_t width;
    int32_t height;
    int32_t size;
    int32_t origin[2];
    char name[64];

    disk_frame = static_cast<sprite_frame_disk_t *>(input);

    width = endian_little_long(disk_frame->width);
    height = endian_little_long(disk_frame->height);
    size = width * height;
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);

    sprite_frame = static_cast<sprite_frame_memory_t *>(
        hunk_name_allocate(sizeof(sprite_frame_memory_t), load_name)
    );

    memory_set(sprite_frame, 0, sizeof(sprite_frame_memory_t));

    sprite_frame->width = width;
    sprite_frame->height = height;
    origin[0] = endian_little_long(disk_frame->origin[0]);
    origin[1] = endian_little_long(disk_frame->origin[1]);

    sprite_frame->up = static_cast<float>(origin[1]);
    sprite_frame->down = static_cast<float>(origin[1] - height);
    sprite_frame->left = static_cast<float>(origin[0]);
    sprite_frame->right = static_cast<float>(width + origin[0]);

    string_format(name, "%s_%i", load_model->name, frame_number);
    sprite_frame->gl_texture_number = gl_texture_load(
        name, width, height, reinterpret_cast<uint8_t *>(disk_frame + 1), true, true
    );

    sprite_load_result_t result;
    result.frame = sprite_frame;
    result.input_next =
        reinterpret_cast<uint8_t *>(disk_frame) + sizeof(sprite_frame_disk_t) + size;
    return result;
}

/*
=================
model_sprite_group_load
=================
*/
[[nodiscard]] static sprite_load_result_t
model_sprite_group_load(void *input, int32_t frame_number) {
    assert_true(input != nullptr);
    assert_true(frame_number >= 0 && load_model != nullptr);
    sprite_group_disk_t *disk_group;
    sprite_group_memory_t *sprite_group;
    int32_t i;
    int32_t frames_count;
    sprite_interval_disk_t *pin_intervals;
    float *intervals_output;
    void *temporary;

    disk_group = static_cast<sprite_group_disk_t *>(input);

    frames_count = endian_little_long(disk_group->frames_count);
    assert_true(frames_count >= 1 && frames_count <= SPRITE_FRAMES_MAX);

    sprite_group = static_cast<sprite_group_memory_t *>(hunk_name_allocate(
        static_cast<int32_t>(
            sizeof(sprite_group_memory_t) +
            (static_cast<uint32_t>(frames_count - 1)) * sizeof(sprite_group->frames[0])
        ),
        load_name
    ));

    sprite_group->frames_count = frames_count;

    pin_intervals = reinterpret_cast<sprite_interval_disk_t *>(disk_group + 1);

    intervals_output = static_cast<float *>(hunk_name_allocate(
        static_cast<int32_t>(static_cast<uint32_t>(frames_count) * sizeof(float)), load_name
    ));

    sprite_group->intervals = intervals_output;

    for (i = 0; i < loop_bound_check(frames_count, SPRITE_FRAMES_MAX); i++) {
        *intervals_output = endian_little_float(pin_intervals->interval);
        if (static_cast<double>(*intervals_output) <= 0.0) {
            system_error("Mod_LoadSpriteGroup: interval<=0");
        }

        intervals_output++;
        pin_intervals++;
    }

    temporary = pin_intervals;

    for (i = 0; i < loop_bound_check(frames_count, SPRITE_FRAMES_MAX); i++) {
        sprite_load_result_t loaded = model_sprite_frame_load(temporary, frame_number * 100 + i);
        sprite_group->frames[i] = loaded.frame;
        temporary = loaded.input_next;
    }

    sprite_load_result_t result;
    result.frame = reinterpret_cast<sprite_frame_memory_t *>(sprite_group);
    result.input_next = temporary;
    return result;
}

/*
=================
model_sprite_load
=================
*/
// Loads the single frames and frame groups of a sprite.
static void sprite_frames_load(
    sprite_memory_t *sprite, sprite_frame_type_disk_t *frame_type_header, int32_t frames_count
) {
    assert_true(sprite != nullptr && frame_type_header != nullptr);
    assert_true(frames_count >= 1 && frames_count <= SPRITE_FRAMES_MAX);
    for (int32_t i = 0; i < frames_count; i++) {
        const sprite_frame_type_t frame_type =
            static_cast<sprite_frame_type_t>(endian_little_long(frame_type_header->type));
        sprite->frames[i].type = frame_type;

        sprite_load_result_t loaded;
        if (frame_type == SPRITE_FRAME_TYPE_SINGLE) {
            loaded = model_sprite_frame_load(frame_type_header + 1, i);
        } else {
            loaded = model_sprite_group_load(frame_type_header + 1, i);
        }
        sprite->frames[i].frame_pointer = loaded.frame;
        frame_type_header = static_cast<sprite_frame_type_disk_t *>(loaded.input_next);
    }
}

static void model_sprite_load(model_t *model, void *buffer) {
    assert_true(model != nullptr && buffer != nullptr);
    assert_true(load_model == model);
    sprite_disk_t *input = static_cast<sprite_disk_t *>(buffer);

    const int32_t version = endian_little_long(input->version);
    if (version != SPRITE_VERSION) {
        system_error(
            "%s has wrong version number "
            "(%i should be %i)",
            model->name,
            version,
            SPRITE_VERSION
        );
    }

    const int32_t frames_count = endian_little_long(input->frames_count);
    assert_true(frames_count >= 1 && frames_count <= SPRITE_FRAMES_MAX);

    const int32_t size = static_cast<int32_t>(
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

    const int32_t half_width = sprite->width_max / 2; // truncating, like the original
    const int32_t half_height = sprite->height_max / 2;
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

    sprite_frames_load(
        sprite, reinterpret_cast<sprite_frame_type_disk_t *>(input + 1), frames_count
    );

    model->type = MODEL_TYPE_SPRITE;
}

//=============================================================================
