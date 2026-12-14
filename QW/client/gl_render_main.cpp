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
// r_main.c

#include "quake_definitions.h"
#include "loop_bound.h"

client_entity_t render_world_entity;

bool render_cache_thrash; // compatability

vector_3_t model_origin, render_entity_origin;
client_entity_t *entity_current;

int32_t render_visible_frame_count; // bumped when going to a new PVS
int32_t render_frame_count;         // used for dlight push checking

plane_memory_t frustum[4];

int32_t brush_polygons_count, alias_polygons_count;

bool environment_map; // true during envmap command capture

int32_t texture_current = -1; // to avoid unnecessary texture sets

int32_t textures_count[2] = {-1, -1}; // cached

int32_t particle_texture; // little dot for particles
int32_t player_textures;  // up to 16 color translated skins

int32_t mirror_texture_number; // quake texturenum, not gltexturenum
bool mirror;
plane_memory_t *mirror_plane;

//
// view origin
//
vector_3_t view_up;
vector_3_t view_plane_normal;
vector_3_t view_right;
vector_3_t render_origin;

float render_world_matrix[16];
[[maybe_unused]] static float render_base_world_matrix[16];

//
// screen size info
//
refresh_definition_t render_refresh_definition;

leaf_memory_t *render_view_leaf, *render_view_leaf_old;

texture_t *render_no_texture_mipmap;

int32_t draw_light_style_value[256]; // 8.8 fraction of base light value

console_variable_t render_no_refresh = {"r_norefresh", "0"};
console_variable_t render_draw_entities = {"r_drawentities", "1"};
console_variable_t render_draw_view_model = {"r_drawviewmodel", "1"};
console_variable_t render_speeds = {"r_speeds", "0"};
console_variable_t render_fullbright = {"r_fullbright", "0"};
console_variable_t render_lightmap = {"r_lightmap", "0"};
console_variable_t render_shadows = {"r_shadows", "0"};
console_variable_t render_mirror_alpha = {"r_mirroralpha", "1"};
console_variable_t render_water_alpha = {"r_wateralpha", "1"};
console_variable_t render_dynamic = {"r_dynamic", "1"};
console_variable_t render_no_visibility = {"r_novis", "0"};
console_variable_t render_network_graph = {"r_netgraph", "0"};

console_variable_t gl_clear = {"gl_clear", "0"};
console_variable_t gl_cull = {"gl_cull", "1"};
console_variable_t gl_texture_sort = {"gl_texsort", "1"};
console_variable_t gl_smooth_models = {"gl_smoothmodels", "1"};
console_variable_t gl_affine_models = {"gl_affinemodels", "0"};
console_variable_t gl_polygon_blend = {"gl_polyblend", "1"};
console_variable_t gl_flash_blend = {"gl_flashblend", "1"};
console_variable_t gl_player_mipmap = {"gl_playermip", "0"};
console_variable_t gl_no_colors = {"gl_nocolors", "0"};
console_variable_t gl_keep_tjunctions = {"gl_keeptjunctions", "1"};
console_variable_t gl_report_tjunctions = {"gl_reporttjunctions", "0"};
console_variable_t gl_finish = {"gl_finish", "0"};

extern console_variable_t screen_field_of_view;

/*
=================
render_cull_box

Returns true if the box is completely outside the frustom
=================
*/
bool render_cull_box(vector_3_t minimums, vector_3_t maximums) {
    assert_true(minimums != nullptr && maximums != nullptr);
    assert_true(client_state.world_model != nullptr);

    for (int32_t i = 0; i < 4; i++) {
        if (box_on_plane_side(minimums, maximums, &frustum[i]) == 2) {
            return true;
        }
    }
    return false;
}

void render_rotate_for_entity(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity->model != nullptr);
    glTranslatef(entity->origin[0], entity->origin[1], entity->origin[2]);

    glRotatef(entity->angles[1], 0, 0, 1);
    glRotatef(-entity->angles[0], 0, 1, 0);
    //ZOID: fixed z angle
    glRotatef(entity->angles[2], 1, 0, 0);
}

/*
=============================================================

  SPRITE MODELS

=============================================================
*/

/*
================
render_sprite_frame_get
================
*/
[[nodiscard]] static sprite_frame_memory_t *render_sprite_frame_get(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity->model != nullptr && entity->model->cache.data != nullptr);
    sprite_group_memory_t *sprite_group;
    int32_t i;
    float target_time;

    sprite_memory_t *sprite = static_cast<sprite_memory_t *>(entity->model->cache.data);
    assert_true(sprite->frames_count > 0);
    int32_t frame = entity->frame;

    if ((frame >= sprite->frames_count) || (frame < 0)) {
        console_printf("R_DrawSprite: no such frame %d\n", frame);
        frame = 0;
    }

    sprite_frame_memory_t *sprite_frame;
    if (sprite->frames[frame].type == SPRITE_FRAME_TYPE_SINGLE) {
        sprite_frame = sprite->frames[frame].frame_pointer;
    } else {
        sprite_group =
            reinterpret_cast<sprite_group_memory_t *>(sprite->frames[frame].frame_pointer);
        float *intervals = sprite_group->intervals;
        int32_t frames_count = sprite_group->frames_count;
        assert_true(frames_count > 0);
        float full_interval = intervals[frames_count - 1];

        float time = static_cast<float>(client_state.time + static_cast<double>(entity->sync_base));

        // when loading in model_sprite_group_load, we guaranteed all interval values
        // are positive, so we don't have to worry about division by 0
        target_time =
            time - (static_cast<float>(static_cast<int32_t>(time / full_interval))) * full_interval;

        for (i = 0; i < loop_bound_check((frames_count - 1), ALIAS_FRAMES_MAX); i++) {
            if (intervals[i] > target_time) {
                break;
            }
        }

        sprite_frame = sprite_group->frames[i];
    }

    assert_true(sprite_frame != nullptr);
    return sprite_frame;
}

/*
=================
render_sprite_model_draw

=================
*/
static void render_sprite_model_draw(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity_current != nullptr && entity_current->model != nullptr);

    // don't even bother culling, because it's just a single
    // polygon without a surface cache
    sprite_frame_memory_t *frame = render_sprite_frame_get(entity);
    assert_true(frame != nullptr);
    sprite_memory_t *sprite = static_cast<sprite_memory_t *>(entity_current->model->cache.data);

    float *right;
    float *up;
    if (sprite->type == SPRITE_ORIENTED) { // bullet marks on walls
        vector_3_t view_up_v_up;
        vector_3_t view_right_v_right;
        vector_3_t view_forward;
        angle_vectors(entity_current->angles, view_forward, view_right_v_right, view_up_v_up);
        up = view_up_v_up;
        right = view_right_v_right;
    } else { // normal sprite
        up = view_up;
        right = view_right;
    }

    glColor3f(1, 1, 1);

    gl_multitexture_disable();

    gl_bind(frame->gl_texture_number);

    glEnable(GL_ALPHA_TEST);
    glBegin(GL_QUADS);

    glTexCoord2f(0, 1);
    vector_3_t point;
    vector_multiply_add(entity->origin, frame->down, up, point);
    vector_multiply_add(point, frame->left, right, point);
    glVertex3fv(point);

    glTexCoord2f(0, 0);
    vector_multiply_add(entity->origin, frame->up, up, point);
    vector_multiply_add(point, frame->left, right, point);
    glVertex3fv(point);

    glTexCoord2f(1, 0);
    vector_multiply_add(entity->origin, frame->up, up, point);
    vector_multiply_add(point, frame->right, right, point);
    glVertex3fv(point);

    glTexCoord2f(1, 1);
    vector_multiply_add(entity->origin, frame->down, up, point);
    vector_multiply_add(point, frame->right, right, point);
    glVertex3fv(point);

    glEnd();

    glDisable(GL_ALPHA_TEST);
}

/*
=============================================================

  ALIAS MODELS

=============================================================
*/

static vector_3_t shade_vector;
static float render_shade_light, render_ambient_light;

// precalculated dot products for quantized angles
constexpr int32_t SHADE_DOT_QUANTIZATION = 16;
static float render_alias_vertex_normal_dots[SHADE_DOT_QUANTIZATION][256] =
#include "vertex_normal_dots.h"
    ;

static float *shade_dots = render_alias_vertex_normal_dots[0];

static int32_t pose_number_last;

/*
=============
gl_alias_frame_draw
=============
*/
static void gl_alias_frame_draw(alias_header_t *alias_header, int32_t pose_number) {
    assert_true(alias_header != nullptr);
    assert_true(pose_number >= 0 && pose_number < alias_header->poses_count);

    pose_number_last = pose_number;

    triangle_vertex_disk_t *vertices;
    vertices = reinterpret_cast<triangle_vertex_disk_t *>(
        reinterpret_cast<uint8_t *>(alias_header) + alias_header->pose_data
    );
    vertices += pose_number * alias_header->pose_vertices;
    int32_t *order;
    order = reinterpret_cast<int32_t *>(
        reinterpret_cast<uint8_t *>(alias_header) + alias_header->commands
    );

    for (int32_t iteration = 0; loop_iteration_check(1, iteration, ALIAS_TRIANGLES_MAX);
         iteration++) {
        // get the vertex count and primitive type
        int32_t count = *order++;
        if (!count) {
            break; // done
        }
        if (count < 0) {
            count = -count;
            glBegin(GL_TRIANGLE_FAN);
        } else {
            glBegin(GL_TRIANGLE_STRIP);
        }

        for (int32_t vertex = 0;
             loop_iteration_check(vertex == 0 || (--count) != 0, vertex, ALIAS_TRIANGLES_MAX + 2);
             vertex++) {
            // texture coordinates come from the draw list
            glTexCoord2f(
                (reinterpret_cast<float *>(order))[0], (reinterpret_cast<float *>(order))[1]
            );
            order += 2;

            // normals and vertexes come from the frame list
            float shade = shade_dots[vertices->light_normal_index] * render_shade_light;
            glColor3f(shade, shade, shade);
            glVertex3f(vertices->v[0], vertices->v[1], vertices->v[2]);
            vertices++;
        }

        glEnd();
    }
}

/*
=============
gl_alias_shadow_draw
=============
*/

static void gl_alias_shadow_draw(alias_header_t *alias_header, int32_t pose_number) {
    assert_true(alias_header != nullptr);
    assert_true(pose_number >= 0 && pose_number < alias_header->poses_count);
    assert_true(entity_current != nullptr);
    vector_3_t point;

    const float light_height = entity_current->origin[2] - light_spot[2];

    triangle_vertex_disk_t *vertices = reinterpret_cast<triangle_vertex_disk_t *>(
        reinterpret_cast<uint8_t *>(alias_header) + alias_header->pose_data
    );
    vertices += pose_number * alias_header->pose_vertices;
    int32_t *order = reinterpret_cast<int32_t *>(
        reinterpret_cast<uint8_t *>(alias_header) + alias_header->commands
    );

    const float height = static_cast<float>(static_cast<double>(-light_height) + 1.0);

    for (int32_t iteration = 0; loop_iteration_check(1, iteration, ALIAS_TRIANGLES_MAX);
         iteration++) {
        // get the vertex count and primitive type
        int32_t count = *order++;
        if (!count) {
            break; // done
        }
        if (count < 0) {
            count = -count;
            glBegin(GL_TRIANGLE_FAN);
        } else {
            glBegin(GL_TRIANGLE_STRIP);
        }

        for (int32_t vertex = 0;
             loop_iteration_check(vertex == 0 || (--count) != 0, vertex, ALIAS_TRIANGLES_MAX + 2);
             vertex++) {
            // texture coordinates come from the draw list
            // (skipped for shadows) glTexCoord2fv ((float *)order);
            order += 2;

            // normals and vertexes come from the frame list
            point[0] = static_cast<float>(vertices->v[0]) * alias_header->scale[0] +
                       alias_header->scale_origin[0];
            point[1] = static_cast<float>(vertices->v[1]) * alias_header->scale[1] +
                       alias_header->scale_origin[1];
            point[2] = static_cast<float>(vertices->v[2]) * alias_header->scale[2] +
                       alias_header->scale_origin[2];

            point[0] -= shade_vector[0] * (point[2] + light_height);
            point[1] -= shade_vector[1] * (point[2] + light_height);
            point[2] = height;
            //			height -= 0.001;
            glVertex3fv(point);

            vertices++;
        }

        glEnd();
    }
}

/*
=================
render_alias_frame_setup

=================
*/
static void render_alias_frame_setup(int32_t frame, alias_header_t *alias_header) {
    assert_true(alias_header != nullptr);
    assert_true(alias_header->frames_count > 0);

    if ((frame >= alias_header->frames_count) || (frame < 0)) {
        console_debug_printf("R_AliasSetupFrame: no such frame %d\n", frame);
        frame = 0;
    }

    int32_t pose = alias_header->frames[frame].pose_first;
    int32_t poses_count = alias_header->frames[frame].poses_count;

    if (poses_count > 1) {
        float interval = alias_header->frames[frame].interval;
        pose +=
            static_cast<int32_t>(client_state.time / static_cast<double>(interval)) % poses_count;
    }

    assert_true(pose >= 0 && pose < alias_header->poses_count);
    gl_alias_frame_draw(alias_header, pose);
}

/*
=================
render_alias_model_draw

=================
*/
// Computes the ambient and shade light of an alias model entity: the light
// at its origin plus dynamic lights, clamped, with the per model overrides.
static void render_alias_light_compute(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity->model != nullptr);
    vector_3_t distance;
    const model_t *client_model = entity->model;

    render_ambient_light = render_shade_light =
        static_cast<float>(render_light_point(entity->origin));

    // allways give the gun some light
    if (entity == &client_state.view_model_entity && render_ambient_light < 24) {
        render_ambient_light = render_shade_light = 24;
    }

    for (int32_t light_number = 0; light_number < DYNAMIC_LIGHTS_MAX; light_number++) {
        if (static_cast<double>(client_dynamic_lights[light_number].die) >= client_state.time) {
            vector_subtract(entity->origin, client_dynamic_lights[light_number].origin, distance);
            const float add = client_dynamic_lights[light_number].radius - vector_length(distance);

            if (add > 0) {
                render_ambient_light += add;
                //ZOID models should be affected by dlights as well
                render_shade_light += add;
            }
        }
    }

    // clamp lighting so it doesn't overbright as much
    if (render_ambient_light > 128) {
        render_ambient_light = 128;
    }
    if (render_ambient_light + render_shade_light > 192) {
        render_shade_light = 192 - render_ambient_light;
    }

    // ZOID: never allow players to go totally black
    if (!strcmp(client_model->name, "progs/player.mdl")) {
        if (render_ambient_light < 8) {
            render_ambient_light = render_shade_light = 8;
        }

    } else if (!strcmp(client_model->name, "progs/flame2.mdl") ||
               !strcmp(client_model->name, "progs/flame.mdl")) {
        // HACK HACK HACK -- no fullbright colors, so make torches full light
        render_ambient_light = render_shade_light = 256;
    }
}

// Picks the shading dot table and the shadow direction from the entity yaw.
static void render_alias_shade_set(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(SHADE_DOT_QUANTIZATION > 0);
    shade_dots = render_alias_vertex_normal_dots
        [(static_cast<int32_t>(
             static_cast<double>(entity->angles[1]) * (SHADE_DOT_QUANTIZATION / 360.0)
         )) &
         (SHADE_DOT_QUANTIZATION - 1)];
    render_shade_light = static_cast<float>(static_cast<double>(render_shade_light) / 200.0);

    const float angle = static_cast<float>(static_cast<double>(entity->angles[1] / 180) * M_PI);
    shade_vector[0] = static_cast<vector_component_t>(cos(static_cast<double>(-angle)));
    shade_vector[1] = static_cast<vector_component_t>(sin(static_cast<double>(-angle)));
    shade_vector[2] = 1;
    vector_normalize_direction(shade_vector);
}

// Binds the skin texture for the current entity: its cached player skin when
// it is a colored player, otherwise the model's animated skin.
static void render_alias_skin_bind(const alias_header_t *alias_header) {
    assert_true(alias_header != nullptr);
    assert_true(entity_current != nullptr);
    const int32_t animation = static_cast<int32_t>(client_state.time * 10) & 3;
    // the skin number is a byte from the network; the texture table holds SKINS_MAX skins
    assert_true(entity_current->skin_number >= 0 && entity_current->skin_number < SKINS_MAX);
    gl_bind(alias_header->gl_texture_number[entity_current->skin_number][animation]);

    // we can't dynamically colormap textures, so they are cached
    // seperately for the players.  Heads are just uncolored.
    if (entity_current->scoreboard && !static_cast<bool>(gl_no_colors.value)) {
        const int32_t i = static_cast<int32_t>(entity_current->scoreboard - client_state.players);
        if (!entity_current->scoreboard->skin) {
            skin_find(entity_current->scoreboard);
            render_player_skin_translate(i);
        }
        if (i >= 0 && i < CLIENTS_MAX) {
            gl_bind(player_textures + i);
        }
    }
}

// Draws the planar shadow of an alias model entity.
static void render_alias_shadow_draw(client_entity_t *entity, alias_header_t *alias_header) {
    assert_true(entity != nullptr);
    assert_true(alias_header != nullptr);
    glPushMatrix();
    render_rotate_for_entity(entity);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glColor4f(0, 0, 0, 0.5);
    gl_alias_shadow_draw(alias_header, pose_number_last);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glColor4f(1, 1, 1, 1);
    glPopMatrix();
}

// Draws the triangles of an alias model: the model transform, skin, frame
// pose and the GL state they need.
static void render_alias_triangles_draw(client_entity_t *entity, alias_header_t *alias_header) {
    assert_true(entity != nullptr && entity->model != nullptr);
    assert_true(alias_header != nullptr);
    const model_t *client_model = entity->model;
    //
    // draw all the triangles
    //
    gl_multitexture_disable();

    glPushMatrix();
    render_rotate_for_entity(entity);

    if (!strcmp(client_model->name, "progs/eyes.mdl")) {
        glTranslatef(
            alias_header->scale_origin[0],
            alias_header->scale_origin[1],
            alias_header->scale_origin[2] - (22 + 8)
        );
        // double size of eyes, since they are really hard to see in gl
        glScalef(
            alias_header->scale[0] * 2, alias_header->scale[1] * 2, alias_header->scale[2] * 2
        );
    } else {
        glTranslatef(
            alias_header->scale_origin[0],
            alias_header->scale_origin[1],
            alias_header->scale_origin[2]
        );
        glScalef(alias_header->scale[0], alias_header->scale[1], alias_header->scale[2]);
    }

    render_alias_skin_bind(alias_header);

    if (static_cast<bool>(gl_smooth_models.value)) {
        glShadeModel(GL_SMOOTH);
    }
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

    if (static_cast<bool>(gl_affine_models.value)) {
        glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_FASTEST);
    }

    render_alias_frame_setup(entity_current->frame, alias_header);

    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);

    glShadeModel(GL_FLAT);
    if (static_cast<bool>(gl_affine_models.value)) {
        glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_NICEST);
    }

    glPopMatrix();
}

static void render_alias_model_draw(client_entity_t *entity) {
    assert_true(entity != nullptr);
    assert_true(entity == entity_current);
    assert_true(entity_current->model != nullptr);

    const model_t *client_model = entity_current->model;

    vector_3_t minimums;
    vector_add(entity_current->origin, client_model->minimums, minimums);
    vector_3_t maximums;
    vector_add(entity_current->origin, client_model->maximums, maximums);

    if (render_cull_box(minimums, maximums)) {
        return;
    }

    vector_copy(entity_current->origin, render_entity_origin);
    vector_subtract(render_origin, render_entity_origin, model_origin);

    //
    // get lighting information
    //
    render_alias_light_compute(entity_current);
    render_alias_shade_set(entity);

    //
    // locate the proper data
    //
    alias_header_t *alias_header =
        static_cast<alias_header_t *>(model_extra_data(entity_current->model));

    assert_true(alias_header != nullptr);
    alias_polygons_count += alias_header->triangles_count;

    render_alias_triangles_draw(entity, alias_header);

    if (static_cast<bool>(render_shadows.value)) {
        render_alias_shadow_draw(entity, alias_header);
    }
}

//==================================================================================

/*
=============
render_entities_on_list_draw
=============
*/
static void render_entities_on_list_draw(void) {
    assert_true(
        client_visible_edicts_count >= 0 && client_visible_edicts_count <= VISIBLE_EDICTS_MAX
    );
    assert_true(client_state.world_model != nullptr);

    if (!static_cast<bool>(render_draw_entities.value)) {
        return;
    }

    // draw sprites seperately, because of alpha blending
    int32_t i;
    for (i = 0; i < loop_bound_check(client_visible_edicts_count, VISIBLE_EDICTS_MAX); i++) {
        entity_current = &client_visible_edicts[i];

        assert_true(entity_current->model != nullptr);
        switch (entity_current->model->type) {
            case MODEL_TYPE_ALIAS:
                render_alias_model_draw(entity_current);
                break;

            case MODEL_TYPE_BRUSH:
                render_brush_model_draw(entity_current);
                break;

            default:
                break;
        }
    }

    for (i = 0; i < loop_bound_check(client_visible_edicts_count, VISIBLE_EDICTS_MAX); i++) {
        entity_current = &client_visible_edicts[i];

        assert_true(entity_current->model != nullptr);
        switch (entity_current->model->type) {
            case MODEL_TYPE_SPRITE:
                render_sprite_model_draw(entity_current);
                break;

            default:
                break;
        }
    }
}

/*
=============
render_view_model_draw
=============
*/
// Whether the view model (the gun) should be drawn this frame.
[[nodiscard]] static bool render_view_model_visible(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(client_state.time >= 0.0);
    if (!static_cast<bool>(render_draw_view_model.value) || !camera_view_model_draw()) {
        return false;
    }

    if (environment_map) {
        return false;
    }

    if (!static_cast<bool>(render_draw_entities.value)) {
        return false;
    }

    if (client_state.stats[STAT_ITEMS] & ITEM_INVISIBILITY) {
        return false;
    }

    return client_state.stats[STATISTIC_HEALTH] > 0;
}

static void render_view_model_draw(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(client_state.time >= 0.0);
    if (!render_view_model_visible()) {
        return;
    }

    entity_current = &client_state.view_model_entity;
    if (!entity_current->model) {
        return;
    }

    // the light lookup also sets light_spot, which the shadow code reads; the
    // gun lighting itself is computed in render_alias_light_compute.
    const int32_t light = render_light_point(entity_current->origin);
    assert_true(light >= 0);

    // hack the depth range to prevent view model from poking into walls
    glDepthRange(
        static_cast<GLclampd>(gl_depth_min),
        static_cast<double>(gl_depth_min) + 0.3 * (static_cast<double>(gl_depth_max - gl_depth_min))
    );
    render_alias_model_draw(entity_current);
    glDepthRange(static_cast<GLclampd>(gl_depth_min), static_cast<GLclampd>(gl_depth_max));
}

/*
============
render_polygon_blend
============
*/
static void render_polygon_blend(void) {
    assert_true(view_blend[3] >= 0.0F && view_blend[3] <= 1.0F);
    assert_true(render_world_entity.model != nullptr);
    if (!static_cast<bool>(gl_polygon_blend.value)) {
        return;
    }
    if (!static_cast<bool>(view_blend[3])) {
        return;
    }

    //console_printf("render_polygon_blend(): %4.2f %4.2f %4.2f %4.2f\n",view_blend[0], view_blend[1],	view_blend[2],	view_blend[3]);

    gl_multitexture_disable();

    glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_TEXTURE_2D);

    glLoadIdentity();

    glRotatef(-90, 1, 0, 0); // put Z going up
    glRotatef(90, 0, 0, 1);  // put Z going up

    glColor4fv(view_blend);

    glBegin(GL_QUADS);

    glVertex3f(10, 100, 100);
    glVertex3f(10, -100, 100);
    glVertex3f(10, -100, -100);
    glVertex3f(10, 100, -100);
    glEnd();

    glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_ALPHA_TEST);
}

[[nodiscard]] static int32_t plane_sign_bits(plane_memory_t *output) {
    assert_true(output != nullptr);

    // for fast box on planeside test

    int32_t bits = 0;
    for (int32_t j = 0; j < 3; j++) {
        if (output->normal[j] < 0) {
            bits |= 1 << j;
        }
    }
    assert_true(bits >= 0 && bits < 8);
    return bits;
}

static void render_frustum_set(void) {
    assert_true(
        render_refresh_definition.field_of_view_x > 0.0F &&
        render_refresh_definition.field_of_view_x < 180.0F
    );
    assert_true(
        render_refresh_definition.field_of_view_y > 0.0F &&
        render_refresh_definition.field_of_view_y < 180.0F
    );

    if (float_is_exactly(render_refresh_definition.field_of_view_x, 90)) {
        // front side is visible

        vector_add(view_plane_normal, view_right, frustum[0].normal);
        vector_subtract(view_plane_normal, view_right, frustum[1].normal);

        vector_add(view_plane_normal, view_up, frustum[2].normal);
        vector_subtract(view_plane_normal, view_up, frustum[3].normal);
    } else {
        // rotate VPN right by FOV_X/2 degrees
        rotate_point_around_vector(
            frustum[0].normal,
            view_up,
            view_plane_normal,
            -(90 - render_refresh_definition.field_of_view_x / 2)
        );
        // rotate VPN left by FOV_X/2 degrees
        rotate_point_around_vector(
            frustum[1].normal,
            view_up,
            view_plane_normal,
            90 - render_refresh_definition.field_of_view_x / 2
        );
        // rotate VPN up by FOV_X/2 degrees
        rotate_point_around_vector(
            frustum[2].normal,
            view_right,
            view_plane_normal,
            90 - render_refresh_definition.field_of_view_y / 2
        );
        // rotate VPN down by FOV_X/2 degrees
        rotate_point_around_vector(
            frustum[3].normal,
            view_right,
            view_plane_normal,
            -(90 - render_refresh_definition.field_of_view_y / 2)
        );
    }

    for (int32_t i = 0; i < 4; i++) {
        frustum[i].type = PLANE_ANY_Z;
        frustum[i].distance = vector_dot(render_origin, frustum[i].normal);
        frustum[i].sign_bits = static_cast<uint8_t>(plane_sign_bits(&frustum[i]));
    }
}

/*
===============
render_frame_setup
===============
*/
static void render_frame_setup(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(render_frame_count >= 0);
    // don't allow cheats in multiplayer
    console_variable_float_set(&render_fullbright, 0);
    console_variable_float_set(&render_lightmap, 0);
    if (!string_integer_parse(info_value_get(client_state.server_info, "watervis"))) {
        console_variable_float_set(&render_water_alpha, 1);
    }

    render_animate_light();

    render_frame_count++;

    // build the transformation matrix for the given view angles
    vector_copy(render_refresh_definition.view_origin, render_origin);

    angle_vectors(render_refresh_definition.view_angles, view_plane_normal, view_right, view_up);

    // current viewleaf
    render_view_leaf_old = render_view_leaf;
    render_view_leaf = model_leaf_for_point(render_origin, client_state.world_model);

    assert_true(render_view_leaf != nullptr);
    view_contents_color_set(render_view_leaf->contents);
    view_blend_calculate();

    render_cache_thrash = false;

    brush_polygons_count = 0;
    alias_polygons_count = 0;
}

static void
gl_perspective_set(GLdouble field_of_view_y, GLdouble aspect, GLdouble z_near, GLdouble z_far) {
    assert_true(z_near > 0.0 && z_far > z_near);
    assert_true(aspect > 0.0 && field_of_view_y > 0.0 && field_of_view_y < 180.0);
    GLdouble x_min;
    GLdouble x_max;
    GLdouble y_min;
    GLdouble y_max;

    y_max = z_near * tan(field_of_view_y * M_PI / 360.0);
    y_min = -y_max;

    x_min = y_min * aspect;
    x_max = y_max * aspect;

    glFrustum(x_min, x_max, y_min, y_max, z_near, z_far);
}

/*
=============
render_gl_setup
=============
*/
static void render_viewport_set(void) {
    assert_true(video.width > 0 && video.height > 0);
    assert_true(
        render_refresh_definition.view_rectangle.width > 0 &&
        render_refresh_definition.view_rectangle.height > 0
    );

    int32_t x = static_cast<int32_t>(
        static_cast<uint32_t>(render_refresh_definition.view_rectangle.x * gl_width) / video.width
    );
    int32_t x_2 = static_cast<int32_t>(
        static_cast<uint32_t>(
            (render_refresh_definition.view_rectangle.x +
             render_refresh_definition.view_rectangle.width) *
            gl_width
        ) /
        video.width
    );
    int32_t y = static_cast<int32_t>(
        (video.height - static_cast<uint32_t>(render_refresh_definition.view_rectangle.y)) *
        static_cast<uint32_t>(gl_height) / video.height
    );
    int32_t y_2 = static_cast<int32_t>(
        (video.height - (static_cast<uint32_t>(
                            render_refresh_definition.view_rectangle.y +
                            render_refresh_definition.view_rectangle.height
                        ))) *
        static_cast<uint32_t>(gl_height) / video.height
    );

    // fudge around because of frac screen scale
    if (x > 0) {
        x--;
    }
    if (x_2 < gl_width) {
        x_2++;
    }
    if (y_2 < 0) {
        y_2--;
    }
    if (y < gl_height) {
        y++;
    }

    int32_t width = x_2 - x;
    int32_t handle = y - y_2;

    if (environment_map) {
        x = y_2 = 0;
        width = handle = 256;
    }

    glViewport(gl_x + x, gl_y + y_2, width, handle);
}

// Loads the world to view transform and saves it in render_world_matrix.
static void render_world_matrix_set(void) {
    assert_true(render_refresh_definition.view_rectangle.width > 0);
    assert_true(render_refresh_definition.view_rectangle.height > 0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glRotatef(-90, 1, 0, 0); // put Z going up
    glRotatef(90, 0, 0, 1);  // put Z going up
    glRotatef(-render_refresh_definition.view_angles[2], 1, 0, 0);
    glRotatef(-render_refresh_definition.view_angles[0], 0, 1, 0);
    glRotatef(-render_refresh_definition.view_angles[1], 0, 0, 1);
    glTranslatef(
        -render_refresh_definition.view_origin[0],
        -render_refresh_definition.view_origin[1],
        -render_refresh_definition.view_origin[2]
    );

    glGetFloatv(GL_MODELVIEW_MATRIX, render_world_matrix);
}

static void render_gl_setup(void) {
    assert_true(video.width > 0 && video.height > 0);
    assert_true(
        render_refresh_definition.view_rectangle.width > 0 &&
        render_refresh_definition.view_rectangle.height > 0
    );
    //
    // set up viewpoint
    //
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    render_viewport_set();
    const float screen_aspect = static_cast<float>(render_refresh_definition.view_rectangle.width) /
                                static_cast<float>(render_refresh_definition.view_rectangle.height);
    //	yfov = 2*atan((float)render_refresh_definition.vrect.height/render_refresh_definition.vrect.width)*180/M_PI;
    //	yfov = (2.0 * tan (screen_field_of_view.value/360*M_PI)) / screenaspect;
    //	yfov = 2*atan((float)render_refresh_definition.vrect.height/render_refresh_definition.vrect.width)*(screen_field_of_view.value*2)/M_PI;
    //    gl_perspective_set (yfov,  screenaspect,  4,  4096);
    gl_perspective_set(
        static_cast<GLdouble>(render_refresh_definition.field_of_view_y),
        static_cast<GLdouble>(screen_aspect),
        4,
        4096
    );

    if (mirror) {
        if (static_cast<bool>(mirror_plane->normal[2])) {
            glScalef(1, -1, 1);
        } else {
            glScalef(-1, 1, 1);
        }
        glCullFace(GL_BACK);
    } else {
        glCullFace(GL_FRONT);
    }

    render_world_matrix_set();

    //
    // set drawing parms
    //
    if (static_cast<bool>(gl_cull.value)) {
        glEnable(GL_CULL_FACE);
    } else {
        glDisable(GL_CULL_FACE);
    }

    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_DEPTH_TEST);
}

/*
================
render_scene

render_refresh_definition must be set before the first call
================
*/
static void render_scene(void) {
    assert_true(client_state.world_model != nullptr);
    assert_true(render_world_entity.model != nullptr);
    render_frame_setup();

    render_frustum_set();

    render_gl_setup();

    render_mark_leaves(); // done here so we know if we're in water

    render_world_draw(); // adds static entities to the list

    sound_extra_update(); // don't let sound get messed up if going slow

    render_entities_on_list_draw();

    gl_multitexture_disable();

    render_dynamic_lights();

    render_particles_draw();
}

/*
=============
render_clear
=============
*/
static void render_clear(void) {
    assert_true(!mirror);
    assert_true(render_refresh_definition.view_rectangle.width > 0);
    if (static_cast<double>(render_mirror_alpha.value) != 1.0) {
        if (static_cast<bool>(gl_clear.value)) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        } else {
            glClear(GL_DEPTH_BUFFER_BIT);
        }
        gl_depth_min = 0;
        gl_depth_max = 0.5;
        glDepthFunc(GL_LEQUAL);
    } else if (static_cast<bool>(gl_z_trick.value)) {
        static int32_t trick_frame;

        if (static_cast<bool>(gl_clear.value)) {
            glClear(GL_COLOR_BUFFER_BIT);
        }

        trick_frame++;
        if (trick_frame & 1) {
            gl_depth_min = 0;
            gl_depth_max = static_cast<float>(0.49999);
            glDepthFunc(GL_LEQUAL);
        } else {
            gl_depth_min = 1;
            gl_depth_max = 0.5;
            glDepthFunc(GL_GEQUAL);
        }
    } else {
        if (static_cast<bool>(gl_clear.value)) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        } else {
            glClear(GL_DEPTH_BUFFER_BIT);
        }
        gl_depth_min = 0;
        gl_depth_max = 1;
        glDepthFunc(GL_LEQUAL);
    }

    assert_true(gl_depth_min >= 0.0F && gl_depth_min <= 1.0F);
    assert_true(gl_depth_max >= 0.0F && gl_depth_max <= 1.0F);
    glDepthRange(static_cast<GLclampd>(gl_depth_min), static_cast<GLclampd>(gl_depth_max));
}

/*
================
render_view

render_refresh_definition must be set before the first call
================
*/
void render_view(void) {
    assert_true(
        render_refresh_definition.view_rectangle.width > 0 &&
        render_refresh_definition.view_rectangle.height > 0
    );
    assert_true(video.width > 0 && video.height > 0);
    double time_1 = 0;
    double time_2;

    if (static_cast<bool>(render_no_refresh.value)) {
        return;
    }

    if (!render_world_entity.model || !client_state.world_model) {
        system_error("R_RenderView: NULL worldmodel");
    }

    if (static_cast<bool>(render_speeds.value)) {
        glFinish();
        time_1 = system_double_time();
        brush_polygons_count = 0;
        alias_polygons_count = 0;
    }

    mirror = false;

    if (static_cast<bool>(gl_finish.value)) {
        glFinish();
    }

    render_clear();

    // render normal view
    render_scene();
    render_view_model_draw();
    render_water_surfaces_draw();

    // render mirror view
    //	render_mirror ();

    render_polygon_blend();

    if (static_cast<bool>(render_speeds.value)) {
        //		glFinish ();
        time_2 = system_double_time();
        console_printf(
            "%3i ms  %4i wpoly %4i epoly\n",
            static_cast<int32_t>((time_2 - time_1) * 1000),
            brush_polygons_count,
            alias_polygons_count
        );
    }
}
