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

// render.h -- public interface to refresh functions

#ifndef RENDER_H
#define RENDER_H

constexpr int32_t CLIP_PLANES_MAX = 11;

constexpr int32_t TOP_RANGE = 16; // soldier uniform colors
constexpr int32_t BOTTOM_RANGE = 96;

//=============================================================================

typedef struct entity_fragment_t {
    struct leaf_memory_t *leaf;
    struct entity_fragment_t *leaf_next;
    struct client_entity_t *entity;
    struct entity_fragment_t *entity_next;
} entity_fragment_t;

typedef struct client_entity_t {
    bool force_link; // model changed

    int32_t update_type;

    entity_state_t baseline; // to fill in defaults in updates

    double message_time;           // time of last update
    vector_3_t message_origins[2]; // last two updates (0 is newest)
    vector_3_t origin;
    vector_3_t message_angles[2]; // last two updates (0 is newest)
    vector_3_t angles;
    struct model_t *model;                     // NULL = no model
    struct entity_fragment_t *entity_fragment; // linked list of efrags
    int32_t frame;
    float sync_base; // for client-side animations
    uint8_t *color_map;
    int32_t effects;       // light, particals, etc
    int32_t skin_number;   // for Alias models
    int32_t visible_frame; // last frame this entity was
                           //  found in an active leaf

    int32_t dynamic_light_frame; // dynamic lighting
    int32_t dynamic_light_bits;

    // FIXME: could turn these into a union
    int32_t trivial_accept;
    struct node_memory_t *top_node; // for bmodels, first world node
                                    //  that splits bmodel, or NULL if
                                    //  not split
} client_entity_t;

typedef struct {
    view_rectangle_t view_rectangle;                     // subwindow in video for refresh
                                                         // FIXME: not need vrect next field here?
    view_rectangle_t alias_view_rectangle;               // scaled Alias version
    int32_t view_rectangle_right, view_rectangle_bottom; // right & bottom screen coords
    int32_t alias_view_rectangle_right, alias_view_rectangle_bottom; // scaled Alias versions
    float view_rectangle_right_edge;                      // rightmost right edge we care about,
                                                          //  for use in edge list
    float view_rectangle_float_x, view_rectangle_float_y; // for floating-point compares
    float view_rectangle_float_x_adjust,
        view_rectangle_float_y_adjust;            // left and top edges, for clamping
    int32_t view_rectangle_x_adjust_shift_20;     // (vrect.x + 0.5 - epsilon) << 20
    int32_t view_rectangle_right_adjust_shift_20; // (vrectright + 0.5 - epsilon) << 20
    float view_rectangle_float_right_adjust, view_rectangle_float_bottom_adjust;
    // right and bottom edges, for clamping
    float view_rectangle_float_right;  // rightmost edge, for Alias clamping
    float view_rectangle_float_bottom; // bottommost edge, for Alias clamping
    float horizontal_field_of_view;    // at Z = 1.0, this many X is visible
                                       // 2.0 = 90 degrees
    float x_origin;                    // should probably allways be 0.5
    float y_origin;                    // between be around 0.3 to 0.5

    vector_3_t view_origin;
    vector_3_t view_angles;

    float field_of_view_x, field_of_view_y;

    int32_t ambient_light;
} refresh_definition_t;

//
// refresh
//
extern int32_t reinitialize_surface_cache;

extern refresh_definition_t render_refresh_definition;
extern vector_3_t render_origin, view_plane_normal, view_right, view_up;

extern struct texture_t *render_no_texture_mip;

void render_initialize(void);
void render_textures_initialize(void);
void render_entity_fragments_initialize(void);
void render_view(void); // must set render_refresh_definition first
void render_view_changed(
    view_rectangle_t *view_rectangle_pointer, int32_t line_adjust, float aspect
);
// called whenever render_refresh_definition or vid change
void render_sky_initialize(struct texture_t *mip_texture); // called at level load

void render_entity_fragments_add(client_entity_t *entity);
void render_entity_fragments_remove(client_entity_t *entity);

void render_map_new(void);

void render_particle_effect_parse(void);
void render_particle_effect_run(
    const vector_3_t origin_2, const vector_3_t direction, int32_t color, int32_t count
);
void render_rocket_trail(vector_3_t start, vector_3_t end, int32_t type);

void render_entity_particles(client_entity_t *entity);
void render_blob_explosion(const vector_3_t origin_2);
void render_particle_explosion(const vector_3_t origin_2);
void render_particle_explosion_2(
    const vector_3_t origin_2, int32_t color_start, int32_t color_length
);
void render_lava_splash(const vector_3_t origin_2);
void render_teleport_splash(const vector_3_t origin_2);

void render_dynamic_lights_push(void);

//
// surface cache related
//
// if 1, surface cache is currently empty and
extern bool render_cache_thrash; // set if thrashing the surface cache

[[nodiscard]] int32_t surface_cache_for_resolution(int32_t width, int32_t height);
void surface_cache_flush(void);
void surface_cache_delete(void);
void surface_cache_initialize(void *buffer, int32_t size);
void render_view_rectangle_set(
    view_rectangle_t *view_rectangle_pointer,
    view_rectangle_t *view_rectangle_input,
    int32_t line_adjust
);

#endif
