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
// gl_render_miscellaneous.cpp

#include "quake_definitions.h"

// Largest texture a player skin is scaled to for upload.
constexpr int32_t PLAYER_TEXTURE_WIDTH_MAX = 512;
constexpr int32_t PLAYER_TEXTURE_HEIGHT_MAX = 256;

/*
==================
render_textures_initialize
==================
*/
void render_textures_initialize(void) {
    assert_true(hunk_low_mark() >= 0);
    int32_t x;
    int32_t y;
    int32_t value;
    uint8_t *destination;

    // create a simple checkerboard texture for the default
    render_no_texture_mip = static_cast<texture_t *>(
        hunk_name_allocate(sizeof(texture_t) + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2, "notexture")
    );
    assert_true(render_no_texture_mip != nullptr);

    render_no_texture_mip->width = render_no_texture_mip->height = 16;
    render_no_texture_mip->offsets[0] = sizeof(texture_t);
    render_no_texture_mip->offsets[1] = render_no_texture_mip->offsets[0] + 16 * 16;
    render_no_texture_mip->offsets[2] = render_no_texture_mip->offsets[1] + 8 * 8;
    render_no_texture_mip->offsets[3] = render_no_texture_mip->offsets[2] + 4 * 4;

    for (value = 0; value < 4; value++) {
        destination = reinterpret_cast<uint8_t *>(render_no_texture_mip) +
                      render_no_texture_mip->offsets[value];
        for (y = 0; y < loop_bound_check(16 >> value, 16); y++) {
            for (x = 0; x < loop_bound_check(16 >> value, 16); x++) {
                if ((y < (8 >> value)) ^ (x < (8 >> value))) {
                    *destination++ = 0;
                } else {
                    *destination++ = 0xff;
                }
            }
        }
    }
}

static uint8_t dot_texture[8][8] = {
    {0, 1, 1, 0, 0, 0, 0, 0},
    {1, 1, 1, 1, 0, 0, 0, 0},
    {1, 1, 1, 1, 0, 0, 0, 0},
    {0, 1, 1, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0, 0},
};

static void render_particle_texture_initialize(void) {
    assert_true(texture_extension_number >= 1);
    assert_true(gl_alpha_format != 0);
    int32_t x;
    int32_t y;
    uint8_t data[8][8][4];

    //
    // particle texture
    //
    particle_texture = texture_extension_number++;
    gl_bind(particle_texture);

    for (x = 0; x < 8; x++) {
        for (y = 0; y < 8; y++) {
            data[y][x][0] = 255;
            data[y][x][1] = 255;
            data[y][x][2] = 255;
            data[y][x][3] = dot_texture[x][y] * 255;
        }
    }
    glTexImage2D(GL_TEXTURE_2D, 0, gl_alpha_format, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);

    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

/*
===============
render_environment_map_command

Grab six views for environment mapping tests
===============
*/
void render_environment_map_command(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(!environment_map);
    uint8_t buffer[256 * 256 * 4];

    glDrawBuffer(GL_FRONT);
    glReadBuffer(GL_FRONT);
    environment_map = true;

    render_refresh_definition.view_rectangle.x = 0;
    render_refresh_definition.view_rectangle.y = 0;
    render_refresh_definition.view_rectangle.width = 256;
    render_refresh_definition.view_rectangle.height = 256;

    render_refresh_definition.view_angles[0] = 0;
    render_refresh_definition.view_angles[1] = 0;
    render_refresh_definition.view_angles[2] = 0;
    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);
    render_view();
    glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    file_write("env0.rgb", buffer, sizeof(buffer));

    render_refresh_definition.view_angles[1] = 90;
    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);
    render_view();
    glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    file_write("env1.rgb", buffer, sizeof(buffer));

    render_refresh_definition.view_angles[1] = 180;
    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);
    render_view();
    glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    file_write("env2.rgb", buffer, sizeof(buffer));

    render_refresh_definition.view_angles[1] = 270;
    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);
    render_view();
    glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    file_write("env3.rgb", buffer, sizeof(buffer));

    render_refresh_definition.view_angles[0] = -90;
    render_refresh_definition.view_angles[1] = 0;
    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);
    render_view();
    glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    file_write("env4.rgb", buffer, sizeof(buffer));

    render_refresh_definition.view_angles[0] = 90;
    render_refresh_definition.view_angles[1] = 0;
    gl_rendering_begin(&gl_x, &gl_y, &gl_width, &gl_height);
    render_view();
    glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    file_write("env5.rgb", buffer, sizeof(buffer));

    environment_map = false;
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    gl_rendering_end();
}

/*
===============
render_initialize
===============
*/
void render_initialize(void) {
    assert_true(hunk_low_mark() >= 0);
    assert_true(texture_extension_number >= 1);
    extern uint8_t *hunk_base;

    command_add("timerefresh", COMMAND_RENDER_TIME_REFRESH_COMMAND);
    command_add("envmap", COMMAND_RENDER_ENVIRONMENT_MAP_COMMAND);
    command_add("pointfile", COMMAND_RENDER_POINT_FILE_READ_COMMAND);

    console_variable_register(&render_no_refresh);
    console_variable_register(&render_lightmap);
    console_variable_register(&render_fullbright);
    console_variable_register(&render_draw_entities);
    console_variable_register(&render_draw_view_model);
    console_variable_register(&render_shadows);
    console_variable_register(&render_mirror_alpha);
    console_variable_register(&render_water_alpha);
    console_variable_register(&render_dynamic);
    console_variable_register(&render_no_visibility);
    console_variable_register(&render_speeds);

    console_variable_register(&gl_finish);
    console_variable_register(&gl_clear);
    console_variable_register(&gl_texture_sort);

    if (gl_multitexture_available) {
        console_variable_value_set("gl_texsort", 0.0);
    }

    console_variable_register(&gl_cull);
    console_variable_register(&gl_smooth_models);
    console_variable_register(&gl_affine_models);
    console_variable_register(&gl_polygon_blend);
    console_variable_register(&gl_flash_blend);
    console_variable_register(&gl_player_mip);
    console_variable_register(&gl_no_colors);

    console_variable_register(&gl_keep_tjunctions);
    console_variable_register(&gl_report_tjunctions);

    console_variable_register(&gl_double_eyes);

    render_particles_initialize();
    render_particle_texture_initialize();

    player_textures = texture_extension_number;
    texture_extension_number += 16;
}

/*
===============
render_player_skin_translate

Translates a skin texture by the per-player color lookup
===============
*/
static void skin_translate_table_build(int32_t top, int32_t bottom, uint8_t *translate) {
    assert_true(translate != nullptr);
    assert_true(top >= 0 && bottom >= 0);
    for (int32_t i = 0; i < 256; i++) {
        translate[i] = static_cast<uint8_t>(i);
    }

    for (int32_t i = 0; i < 16; i++) {
        if (top < 128) { // the artists made some backwards ranges.  sigh.
            translate[TOP_RANGE + i] = static_cast<uint8_t>(top + i);
        } else {
            translate[TOP_RANGE + i] = static_cast<uint8_t>(top + 15 - i);
        }

        if (bottom < 128) {
            translate[BOTTOM_RANGE + i] = static_cast<uint8_t>(bottom + i);
        } else {
            translate[BOTTOM_RANGE + i] = static_cast<uint8_t>(bottom + 15 - i);
        }
    }
}

// Finds the skin pixels of a player's model; returns null when the player has no alias model yet.
[[nodiscard]] static uint8_t *
skin_original_locate(int32_t player_number, int32_t *in_width, int32_t *in_height) {
    assert_true(in_width != nullptr && in_height != nullptr);
    assert_true((1 + player_number) >= 0);
    assert_true((1 + player_number) < array_count(client_entities));
    entity_current = &client_entities[1 + player_number];
    model_t *model = entity_current->model;
    if (!model) {
        return nullptr; // player doesn't have a model yet
    }
    if (model->type != MODEL_TYPE_ALIAS) {
        return nullptr; // only translate skins on alias models
    }

    alias_header_t *alias_header = static_cast<alias_header_t *>(model_extra_data(model));
    int32_t index = alias_header->skin_width * alias_header->skin_height;
    uint8_t *original;
    if (entity_current->skin_number < 0 ||
        entity_current->skin_number >= alias_header->skin_count) {
        console_printf(
            "(%d): Invalid player skin #%d\n", player_number, entity_current->skin_number
        );
        original = reinterpret_cast<uint8_t *>(alias_header) + alias_header->texels[0];
    } else {
        assert_true(entity_current->skin_number >= 0);
        assert_true(entity_current->skin_number < array_count(alias_header->texels));
        original = reinterpret_cast<uint8_t *>(alias_header) +
                   alias_header->texels[entity_current->skin_number];
    }
    if (index & 3) {
        system_error("R_TranslateSkin: s&3");
    }

    *in_width = alias_header->skin_width;
    *in_height = alias_header->skin_height;
    return original;
}

// Uploads a translated skin to an 8 bit texture.
static void skin_8_bit_upload(
    const uint8_t *original,
    const uint8_t *translate,
    int32_t in_width,
    int32_t in_height,
    uint32_t scaled_width,
    uint32_t scaled_height,
    uint32_t *pixels
) {
    assert_true(original != nullptr && translate != nullptr && pixels != nullptr);
    assert_true(scaled_width > 0 && scaled_height > 0);
    uint8_t *out_2 = reinterpret_cast<uint8_t *>(pixels);
    // the result is the destination pointer
    (void)memset(
        pixels, 0, sizeof(uint32_t) * PLAYER_TEXTURE_WIDTH_MAX * PLAYER_TEXTURE_HEIGHT_MAX
    );
    uint32_t fraction_step = static_cast<uint32_t>(in_width * 0x10000) / scaled_width;
    assert_true(scaled_height <= PLAYER_TEXTURE_HEIGHT_MAX);
    assert_true(scaled_width <= PLAYER_TEXTURE_WIDTH_MAX);
    for (int32_t i = 0; static_cast<uint32_t>(i) < scaled_height; i++, out_2 += scaled_width) {
        const uint8_t *in_row =
            original + static_cast<uint32_t>(in_width) *
                           (static_cast<uint32_t>(i * in_height) / scaled_height);
        uint32_t fraction = fraction_step >> 1;
        for (int32_t j = 0; static_cast<uint32_t>(j) < scaled_width; j += 4) {
            out_2[j] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
            out_2[j + 1] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
            out_2[j + 2] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
            out_2[j + 3] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
        }
    }

    gl_upload_8_extension(
        reinterpret_cast<uint8_t *>(pixels),
        static_cast<int32_t>(scaled_width),
        static_cast<int32_t>(scaled_height),
        false,
        false
    );
}

// Uploads a translated skin to a 32 bit texture.
static void skin_32_bit_upload(
    const uint8_t *original,
    const uint8_t *translate,
    int32_t in_width,
    int32_t in_height,
    uint32_t scaled_width,
    uint32_t scaled_height,
    uint32_t *pixels
) {
    assert_true(original != nullptr && translate != nullptr && pixels != nullptr);
    assert_true(scaled_width > 0 && scaled_height > 0);
    uint32_t translate_32[256];
    for (int32_t i = 0; i < 256; i++) {
        translate_32[i] = draw_8_to_24_table[translate[i]];
    }

    uint32_t *output = pixels;
    uint32_t fraction_step = static_cast<uint32_t>(in_width * 0x10000) / scaled_width;
    assert_true(scaled_height <= PLAYER_TEXTURE_HEIGHT_MAX);
    assert_true(scaled_width <= PLAYER_TEXTURE_WIDTH_MAX);
    for (int32_t i = 0; static_cast<uint32_t>(i) < scaled_height; i++, output += scaled_width) {
        const uint8_t *in_row =
            original + static_cast<uint32_t>(in_width) *
                           (static_cast<uint32_t>(i * in_height) / scaled_height);
        uint32_t fraction = fraction_step >> 1;
        for (int32_t j = 0; static_cast<uint32_t>(j) < scaled_width; j += 4) {
            output[j] = translate_32[in_row[fraction >> 16]];
            fraction += fraction_step;
            output[j + 1] = translate_32[in_row[fraction >> 16]];
            fraction += fraction_step;
            output[j + 2] = translate_32[in_row[fraction >> 16]];
            fraction += fraction_step;
            output[j + 3] = translate_32[in_row[fraction >> 16]];
            fraction += fraction_step;
        }
    }
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        gl_solid_format,
        static_cast<GLsizei>(scaled_width),
        static_cast<GLsizei>(scaled_height),
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        pixels
    );

    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

void render_player_skin_translate(int32_t player_number) {
    uint8_t translate[256];
    uint32_t pixels[512 * 256];

    gl_multitexture_disable();

    int32_t top = client_state.scores[player_number].colors & 0xf0;
    int32_t bottom = (client_state.scores[player_number].colors & 15) << 4;

    skin_translate_table_build(top, bottom, translate);

    //
    // locate the original skin pixels
    //
    int32_t in_width;
    int32_t in_height;
    uint8_t *original = skin_original_locate(player_number, &in_width, &in_height);
    if (!original) {
        return;
    }

    // because this happens during gameplay, do it fast
    // instead of sending it through gl_upload 8
    gl_bind(player_textures + player_number);

    uint32_t scaled_width =
        gl_size_max.value < 512 ? static_cast<uint32_t>(gl_size_max.value) : 512;
    uint32_t scaled_height =
        gl_size_max.value < 256 ? static_cast<uint32_t>(gl_size_max.value) : 256;

    // allow users to crunch sizes down even more if they want
    scaled_width >>= static_cast<int32_t>(gl_player_mip.value);
    scaled_height >>= static_cast<int32_t>(gl_player_mip.value);

    if (video_is_8_bit()) { // 8bit texture upload
        skin_8_bit_upload(
            original, translate, in_width, in_height, scaled_width, scaled_height, pixels
        );
        return;
    }

    skin_32_bit_upload(
        original, translate, in_width, in_height, scaled_width, scaled_height, pixels
    );
}

/*
===============
render_map_new
===============
*/
void render_map_new(void) {
    int32_t i;

    for (i = 0; i < 256; i++) {
        draw_light_style_value[i] = 264; // normal light value
    }

    // the result is the destination pointer
    (void)memset(&render_world_entity, 0, sizeof(render_world_entity));
    render_world_entity.model = client_state.world_model;

    // clear out efrags in case the level hasn't been reloaded
    // FIXME: is this one short?
    assert_true(client_state.world_model->leafs_count <= MAP_LEAFS_MAX);
    for (i = 0; i < client_state.world_model->leafs_count; i++) {
        client_state.world_model->leafs[i].entity_fragments = NULL;
    }

    render_view_leaf = NULL;
    render_particles_clear();

    gl_lightmaps_build();

    // identify sky texture
    sky_texture_number = -1;
    mirror_texture_number = -1;
    assert_true(client_state.world_model->textures_count <= MAP_TEXTURES_MAX);
    for (i = 0; i < client_state.world_model->textures_count; i++) {
        if (!client_state.world_model->textures[i]) {
            continue;
        }
        if (!string_compare_limited(client_state.world_model->textures[i]->name, "sky", 3)) {
            sky_texture_number = i;
        }
        if (!string_compare_limited(
                client_state.world_model->textures[i]->name, "window02_1", 10
            )) {
            mirror_texture_number = i;
        }
        client_state.world_model->textures[i]->texture_chain = NULL;
    }
}

/*
====================
render_time_refresh_command

For program optimization
====================
*/
void render_time_refresh_command(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(system_float_time() >= 0);
    int32_t i;
    float start;
    float stop;
    float time;

    glDrawBuffer(GL_FRONT);
    glFinish();

    start = static_cast<float>(system_float_time());
    for (i = 0; i < 128; i++) {
        render_refresh_definition.view_angles[1] =
            static_cast<vector_component_t>(i / 128.0 * 360.0);
        render_view();
    }

    glFinish();
    stop = static_cast<float>(system_float_time());
    time = stop - start;
    console_printf(
        "%f seconds (%f fps)\n", static_cast<double>(time), static_cast<double>(128 / time)
    );

    glDrawBuffer(GL_BACK);
    gl_rendering_end();
}

void surface_cache_flush(void) {
    assert_true(video.width > 0);
    assert_true(video.height > 0);
}
