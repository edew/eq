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
// r_misc.c

#include "quake_definitions.h"
#include "loop_bound.h"

// a player skin is uploaded at most this big, whatever gl_size_max says
constexpr int32_t PLAYER_TEXTURE_WIDTH_MAX = 512;
constexpr int32_t PLAYER_TEXTURE_HEIGHT_MAX = 256;

/*
==================
render_textures_initialize
==================
*/
void render_textures_initialize(void) {
    assert_true(render_no_texture_mipmap == nullptr);
    int32_t x;
    int32_t y;
    int32_t mask;
    uint8_t *destination;

    // create a simple checkerboard texture for the default
    render_no_texture_mipmap = static_cast<texture_t *>(
        hunk_name_allocate(sizeof(texture_t) + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2, "notexture")
    );

    assert_true(render_no_texture_mipmap != nullptr);
    render_no_texture_mipmap->width = render_no_texture_mipmap->height = 16;
    render_no_texture_mipmap->offsets[0] = sizeof(texture_t);
    render_no_texture_mipmap->offsets[1] = render_no_texture_mipmap->offsets[0] + 16 * 16;
    render_no_texture_mipmap->offsets[2] = render_no_texture_mipmap->offsets[1] + 8 * 8;
    render_no_texture_mipmap->offsets[3] = render_no_texture_mipmap->offsets[2] + 4 * 4;

    for (mask = 0; mask < 4; mask++) {
        destination = reinterpret_cast<uint8_t *>(render_no_texture_mipmap) +
                      render_no_texture_mipmap->offsets[mask];
        for (y = 0; y < loop_bound_check((16 >> mask), 16); y++) {
            for (x = 0; x < loop_bound_check((16 >> mask), 16); x++) {
                if ((y < (8 >> mask)) ^ (x < (8 >> mask))) {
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
    assert_true(particle_texture == 0);
    assert_true(texture_extension_number > 0);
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
    assert_true(!environment_map);
    assert_true(client_state.world_model != nullptr);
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
    console_variable_register(&render_network_graph);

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
    console_variable_register(&gl_player_mipmap);
    console_variable_register(&gl_no_colors);
    console_variable_register(&gl_finish);

    console_variable_register(&gl_keep_tjunctions);
    console_variable_register(&gl_report_tjunctions);

    render_bubble_initialize();

    render_particles_initialize();
    render_particle_texture_initialize();

    assert_true(network_graph_texture == 0);
    assert_true(player_textures == 0);
    network_graph_texture = texture_extension_number;
    texture_extension_number++;

    player_textures = texture_extension_number;
    texture_extension_number += CLIENTS_MAX;
}

// Build the 8-bit palette translation for a player's top and bottom colors.
static void
render_player_translate_table_build(int32_t top_color, int32_t bottom_color, uint8_t *translate) {
    assert_true(translate != nullptr);
    assert_true(TOP_RANGE + 16 <= 256 && BOTTOM_RANGE + 16 <= 256);
    int32_t top = top_color;
    if (top < 0) {
        top = 0;
    } else if (top > 13) {
        top = 13;
    }
    int32_t bottom = bottom_color;
    if (bottom < 0) {
        bottom = 0;
    } else if (bottom > 13) {
        bottom = 13;
    }
    top *= 16;
    bottom *= 16;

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

// Scale and translate the 8-bit skin into the 8-bit texture upload.
static void render_player_skin_upload_8_bit(
    const uint8_t *translate,
    const uint8_t *original,
    int32_t in_width,
    uint32_t scaled_width,
    uint32_t scaled_height,
    uint32_t *pixels
) {
    assert_true(translate != nullptr && original != nullptr && pixels != nullptr);
    assert_true(scaled_width > 0 && scaled_height > 0);
    const int32_t texture_input_width = 296;
    const int32_t texture_input_height = 194;
    uint8_t *output_2 = reinterpret_cast<uint8_t *>(pixels);
    memory_set(pixels, 0, sizeof(uint32_t) * 512 * 256);
    const uint32_t fraction_step =
        static_cast<uint32_t>(texture_input_width * 0x10000) / scaled_width;
    for (int32_t i = 0; i < PLAYER_TEXTURE_HEIGHT_MAX && static_cast<uint32_t>(i) < scaled_height;
         i++, output_2 += scaled_width) {
        const uint8_t *in_row =
            original + static_cast<uint32_t>(in_width) *
                           (static_cast<uint32_t>(i * texture_input_height) / scaled_height);
        uint32_t fraction = fraction_step >> 1;
        for (int32_t j = 0; j < PLAYER_TEXTURE_WIDTH_MAX && static_cast<uint32_t>(j) < scaled_width;
             j += 4) {
            output_2[j] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
            output_2[j + 1] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
            output_2[j + 2] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
            output_2[j + 3] = translate[in_row[fraction >> 16]];
            fraction += fraction_step;
        }
    }

    gl_upload_8_extension(
        reinterpret_cast<uint8_t *>(pixels),
        static_cast<int32_t>(scaled_width),
        static_cast<int32_t>(scaled_height),
        false
    );
}

// Scale and translate the 8-bit skin into a 32-bit texture and upload it.
static void render_player_skin_upload_32_bit(
    const uint8_t *translate,
    const uint8_t *original,
    int32_t in_width,
    uint32_t scaled_width,
    uint32_t scaled_height,
    uint32_t *pixels
) {
    assert_true(translate != nullptr && original != nullptr && pixels != nullptr);
    assert_true(scaled_width > 0 && scaled_height > 0);
    const int32_t texture_input_width = 296;
    const int32_t texture_input_height = 194;
    uint32_t translate_32[256];
    for (int32_t i = 0; i < 256; i++) {
        translate_32[i] = draw_8_to_24_table[translate[i]];
    }

    uint32_t *output = pixels;
    memory_set(pixels, 0, sizeof(uint32_t) * 512 * 256);
    const uint32_t fraction_step =
        static_cast<uint32_t>(texture_input_width * 0x10000) / scaled_width;
    for (int32_t i = 0; i < PLAYER_TEXTURE_HEIGHT_MAX && static_cast<uint32_t>(i) < scaled_height;
         i++, output += scaled_width) {
        const uint8_t *in_row =
            original + static_cast<uint32_t>(in_width) *
                           (static_cast<uint32_t>(i * texture_input_height) / scaled_height);
        uint32_t fraction = fraction_step >> 1;
        for (int32_t j = 0; j < PLAYER_TEXTURE_WIDTH_MAX && static_cast<uint32_t>(j) < scaled_width;
             j += 4) {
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

// The player texture size: the GL size limit, crunched by gl_player_mipmap.
static void render_player_skin_scaled_size_get(uint32_t *scaled_width, uint32_t *scaled_height) {
    assert_true(scaled_width != nullptr && scaled_height != nullptr);
    assert_true(gl_player_mipmap.value >= 0);
    *scaled_width = gl_size_max.value < PLAYER_TEXTURE_WIDTH_MAX
                        ? static_cast<uint32_t>(gl_size_max.value)
                        : static_cast<uint32_t>(PLAYER_TEXTURE_WIDTH_MAX);
    *scaled_height = gl_size_max.value < PLAYER_TEXTURE_HEIGHT_MAX
                         ? static_cast<uint32_t>(gl_size_max.value)
                         : static_cast<uint32_t>(PLAYER_TEXTURE_HEIGHT_MAX);
    // allow users to crunch sizes down even more if they want
    *scaled_width >>= static_cast<int32_t>(gl_player_mipmap.value);
    *scaled_height >>= static_cast<int32_t>(gl_player_mipmap.value);

    assert_true(
        *scaled_width > 0 && *scaled_width <= static_cast<uint32_t>(PLAYER_TEXTURE_WIDTH_MAX)
    );
    assert_true(
        *scaled_height > 0 && *scaled_height <= static_cast<uint32_t>(PLAYER_TEXTURE_HEIGHT_MAX)
    );
}

/*
===============
render_player_skin_translate

Translates a skin texture by the per-player color lookup
===============
*/
void render_player_skin_translate(int32_t player_number) {
    assert_true(player_number >= 0 && player_number < CLIENTS_MAX);
    assert_true(player_textures > 0);
    gl_multitexture_disable();

    player_info_t *player = &client_state.players[player_number];
    if (!player->name[0]) {
        return;
    }

    char string[512];
    string_copy(string, info_value_get(player->user_info, "skin"));
    path_extension_strip(string, string);
    if (player->skin && !strcasecmp(string, player->skin->name)) {
        player->skin = NULL;
    }

    if (player->top_color_latched == player->top_color &&
        player->bottom_color_latched == player->bottom_color && player->skin) {
        return;
    }
    player->top_color_latched = player->top_color;
    player->bottom_color_latched = player->bottom_color;

    uint8_t translate[256];
    render_player_translate_table_build(player->top_color, player->bottom_color, translate);

    //
    // locate the original skin pixels
    //
    if (!player->skin) {
        skin_find(player);
    }
    uint8_t *original = skin_cache(player->skin);
    int32_t in_width = 320; // skin data width
    if (original == NULL) {
        original = player_8_bit_texels;
        in_width = 296;
    }

    // because this happens during gameplay, do it fast
    // instead of sending it through gl_upload 8
    gl_bind(player_textures + player_number);

    uint32_t scaled_width;
    uint32_t scaled_height;
    render_player_skin_scaled_size_get(&scaled_width, &scaled_height);
    assert_true(original != nullptr);
    uint32_t pixels[512 * 256];
    if (video_is_8_bit()) { // 8bit texture upload
        render_player_skin_upload_8_bit(
            translate, original, in_width, scaled_width, scaled_height, pixels
        );
        return;
    }
    render_player_skin_upload_32_bit(
        translate, original, in_width, scaled_width, scaled_height, pixels
    );
}

/*
===============
render_map_new
===============
*/
void render_map_new(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(
        client_state.world_model->leafs != nullptr || client_state.world_model->leafs_count == 0
    );
    int32_t i;

    for (i = 0; i < 256; i++) {
        draw_light_style_value[i] = 264; // normal light value
    }

    memory_set(&render_world_entity, 0, sizeof(render_world_entity));
    render_world_entity.model = client_state.world_model;

    // clear out efrags in case the level hasn't been reloaded
    // FIXME: is this one short?
    for (i = 0; i < loop_bound_check(client_state.world_model->leafs_count, MAP_LEAFS_MAX); i++) {
        client_state.world_model->leafs[i].entity_fragments = NULL;
    }

    render_view_leaf = NULL;
    render_particles_clear();

    assert_true(
        client_state.world_model->leafs_count >= 0 &&
        client_state.world_model->leafs_count <= MAP_LEAFS_MAX
    );
    assert_true(client_state.world_model->textures_count >= 0);
    gl_lightmaps_build();

    // identify sky texture
    sky_texture_number = -1;
    mirror_texture_number = -1;
    for (i = 0;
         i < loop_bound_check(client_state.world_model->textures_count, MAP_MIPMAP_TEXTURE_MAX);
         i++) {
        if (!client_state.world_model->textures[i].texture) {
            continue;
        }
        if (!string_compare_limit(client_state.world_model->textures[i].texture->name, "sky", 3)) {
            sky_texture_number = i;
        }
        if (!string_compare_limit(
                client_state.world_model->textures[i].texture->name, "window02_1", 10
            )) {
            mirror_texture_number = i;
        }
        client_state.world_model->textures[i].texture->texture_chain = NULL;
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
    assert_true(client_state.world_model->nodes != nullptr);
    int32_t i;
    float start;
    float stop;
    float time;

    glDrawBuffer(GL_FRONT);
    glFinish();

    start = static_cast<float>(system_double_time());
    for (i = 0; i < 128; i++) {
        render_refresh_definition.view_angles[1] =
            static_cast<vector_component_t>(i / 128.0 * 360.0);
        render_view();
    }

    glFinish();
    stop = static_cast<float>(system_double_time());
    assert_true(stop >= start);
    time = stop - start;
    console_printf(
        "%f seconds (%f fps)\n", static_cast<double>(time), static_cast<double>(128 / time)
    );

    glDrawBuffer(GL_BACK);
    gl_rendering_end();
}

void surface_cache_flush(void) {
}
