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
// gl_mesh.c: triangle model functions

#include "quake_definitions.h"
#include "loop_bound.h"

/*
=================================================================

ALIAS MODEL DISPLAY LIST GENERATION

=================================================================
*/

static model_t *alias_model;
static alias_header_t *alias_header;

constexpr int32_t MESH_COMMANDS_MAX = 8192;
constexpr int32_t STRIP_VERTICES_MAX = 128;

static uint8_t used[8192]; // 0 free, 1 on the best strip, 2 taken by the strip being tried

// the command list holds counts and s/t values that are valid for
// every frame
static int32_t commands[MESH_COMMANDS_MAX];
static int32_t commands_count;

// all frames will have their vertexes rearranged and expanded
// so they are in the order expected by the command list
static int32_t vertex_order[MESH_COMMANDS_MAX];
static int32_t order_count;

static int32_t all_vertices, all_triangles;

static int32_t strip_vertices[STRIP_VERTICES_MAX];
static int32_t strip_triangles[STRIP_VERTICES_MAX];
static int32_t strip_count;

// Finds the first triangle after starttri that faces like it and has the
// edge m1-m2. Returns its index, or -1; *corner gets the corner holding m1.
[[nodiscard]] static int32_t
strip_next_find(int32_t start_triangle, int32_t vertex_1, int32_t vertex_2, int32_t *corner) {
    assert_true(corner != nullptr);
    assert_true(start_triangle >= 0 && start_triangle < header_pointer->triangles_count);
    assert_true(vertex_1 >= 0 && vertex_2 >= 0);
    const triangle_memory_t *first = &triangles[start_triangle];
    const triangle_memory_t *check;
    int32_t j;
    int32_t k;

    for (j = start_triangle + 1, check = &triangles[start_triangle + 1];
         j < loop_bound_check(header_pointer->triangles_count, ALIAS_TRIANGLES_MAX);
         j++, check++) {
        if (check->faces_front != first->faces_front) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            if (check->vertex_index[k] == vertex_1 &&
                check->vertex_index[(k + 1) % 3] == vertex_2) {
                *corner = k;
                return j;
            }
        }
    }
    return -1;
}

// Clears the temporary used flags strip_length and fan_length set.
static void strip_temporary_clear(int32_t start_triangle) {
    assert_true(start_triangle >= 0 && start_triangle < ALIAS_TRIANGLES_MAX);
    assert_true(header_pointer->triangles_count <= ALIAS_TRIANGLES_MAX);
    int32_t j;

    for (j = start_triangle + 1;
         j < loop_bound_check(header_pointer->triangles_count, ALIAS_TRIANGLES_MAX);
         j++) {
        if (used[j] == 2) {
            used[j] = 0;
        }
    }
}

/*
================
strip_length
================
*/
[[nodiscard]] static int32_t strip_length(int32_t start_triangle, int32_t start_vector) {
    assert_true(start_triangle >= 0 && start_triangle < header_pointer->triangles_count);
    assert_true(start_vector >= 0 && start_vector < 3);
    int32_t vertex_1;
    int32_t vertex_2;
    int32_t j;
    int32_t k;
    triangle_memory_t *last;
    triangle_memory_t *check;

    used[start_triangle] = 2;

    last = &triangles[start_triangle];

    strip_vertices[0] = last->vertex_index[(start_vector) % 3];
    strip_vertices[1] = last->vertex_index[(start_vector + 1) % 3];
    strip_vertices[2] = last->vertex_index[(start_vector + 2) % 3];

    strip_triangles[0] = start_triangle;
    strip_count = 1;

    vertex_1 = last->vertex_index[(start_vector + 2) % 3];
    vertex_2 = last->vertex_index[(start_vector + 1) % 3];

    // look for a matching triangle; each one taken is marked used, so this
    // runs at most numtris times
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, ALIAS_TRIANGLES_MAX);
         iteration++) {
        j = strip_next_find(start_triangle, vertex_1, vertex_2, &k);
        // if we can't use this triangle, this tristrip is done
        if (j < 0 || used[j]) {
            break;
        }
        check = &triangles[j];

        // the new edge
        if (strip_count & 1) {
            vertex_2 = check->vertex_index[(k + 2) % 3];
        } else {
            vertex_1 = check->vertex_index[(k + 2) % 3];
        }

        assert_true(strip_count + 2 < STRIP_VERTICES_MAX);
        assert_true(k >= 0 && k < 3);
        strip_vertices[strip_count + 2] = check->vertex_index[(k + 2) % 3];
        strip_triangles[strip_count] = j;
        strip_count++;

        used[j] = 2;
    }

    assert_true(strip_count >= 1 && strip_count < STRIP_VERTICES_MAX);
    strip_temporary_clear(start_triangle);
    return strip_count;
}

/*
===========
fan_length
===========
*/
[[nodiscard]] static int32_t fan_length(int32_t start_triangle, int32_t start_vector) {
    assert_true(start_triangle >= 0 && start_triangle < header_pointer->triangles_count);
    assert_true(start_vector >= 0 && start_vector < 3);
    int32_t vertex_1;
    int32_t vertex_2;
    int32_t j;
    int32_t k;
    triangle_memory_t *last;
    triangle_memory_t *check;

    used[start_triangle] = 2;

    last = &triangles[start_triangle];

    strip_vertices[0] = last->vertex_index[(start_vector) % 3];
    strip_vertices[1] = last->vertex_index[(start_vector + 1) % 3];
    strip_vertices[2] = last->vertex_index[(start_vector + 2) % 3];

    strip_triangles[0] = start_triangle;
    strip_count = 1;

    vertex_1 = last->vertex_index[(start_vector + 0) % 3];
    vertex_2 = last->vertex_index[(start_vector + 2) % 3];

    // look for a matching triangle; each one taken is marked used, so this
    // runs at most numtris times
    for (int32_t iteration = 0; loop_iteration_check(true, iteration, ALIAS_TRIANGLES_MAX);
         iteration++) {
        j = strip_next_find(start_triangle, vertex_1, vertex_2, &k);
        // if we can't use this triangle, this tristrip is done
        if (j < 0 || used[j]) {
            break;
        }
        check = &triangles[j];

        // the new edge
        vertex_2 = check->vertex_index[(k + 2) % 3];

        assert_true(strip_count + 2 < STRIP_VERTICES_MAX);
        assert_true(k >= 0 && k < 3);
        strip_vertices[strip_count + 2] = vertex_2;
        strip_triangles[strip_count] = j;
        strip_count++;

        used[j] = 2;
    }

    assert_true(strip_count >= 1 && strip_count < STRIP_VERTICES_MAX);
    strip_temporary_clear(start_triangle);
    return strip_count;
}

// Tries every start vector as a strip and as a fan for the triangle; returns the longest run
// and fills its vertices and triangles.
[[nodiscard]] static int32_t triangle_best_run_find(
    int32_t triangle, int32_t *best_type, int32_t *best_vertices, int32_t *best_triangles
) {
    assert_true(triangle >= 0 && triangle < header_pointer->triangles_count);
    assert_true(best_type != nullptr && best_vertices != nullptr && best_triangles != nullptr);
    int32_t best_length = 0;
    for (int32_t type = 0; type < 2; type++) {
        for (int32_t start_vector = 0; start_vector < 3; start_vector++) {
            int32_t length;
            if (type == 1) {
                length = strip_length(triangle, start_vector);
            } else {
                length = fan_length(triangle, start_vector);
            }
            if (length > best_length) {
                *best_type = type;
                best_length = length;
                for (int32_t j = 0; j < loop_bound_check(best_length + 2, ALIAS_TRIANGLES_MAX + 2);
                     j++) {
                    best_vertices[j] = strip_vertices[j];
                }
                for (int32_t j = 0; j < loop_bound_check(best_length, ALIAS_TRIANGLES_MAX); j++) {
                    best_triangles[j] = strip_triangles[j];
                }
            }
        }
    }
    return best_length;
}

// Emits a vertex into the reorder buffer and its s/t coordinates into the commands stream.
static void triangle_vertex_emit(int32_t vertex, int32_t first_triangle) {
    assert_true(vertex >= 0 && vertex < header_pointer->vertices_count);
    assert_true(first_triangle >= 0 && first_triangle < header_pointer->triangles_count);
    assert_true(commands_count + 3 <= MESH_COMMANDS_MAX);
    assert_true(order_count < MESH_COMMANDS_MAX);
    vertex_order[order_count++] = vertex;

    float coordinate_s = static_cast<float>(texture_coordinate_vertices[vertex].s);
    float time = static_cast<float>(texture_coordinate_vertices[vertex].t);
    if (!triangles[first_triangle].faces_front && texture_coordinate_vertices[vertex].on_seam) {
        // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
        coordinate_s += static_cast<float>(header_pointer->skin_width / 2); // on back side
    }
    coordinate_s =
        static_cast<float>((static_cast<double>(coordinate_s) + 0.5) / header_pointer->skin_width);
    time = static_cast<float>((static_cast<double>(time) + 0.5) / header_pointer->skin_height);

    *reinterpret_cast<float *>(&commands[commands_count++]) = coordinate_s;
    *reinterpret_cast<float *>(&commands[commands_count++]) = time;
}

/*
================
triangles_build

Generate a list of trifans or strips
for the model, which holds for all frames
================
*/
static void triangles_build(void) {
    assert_true(header_pointer != nullptr);
    assert_true(
        header_pointer->triangles_count > 0 &&
        header_pointer->triangles_count <= ALIAS_TRIANGLES_MAX
    );
    assert_true(header_pointer->skin_width > 0 && header_pointer->skin_height > 0);
    int32_t best_type = 0;
    int32_t best_vertices[1024];
    int32_t best_triangles[1024];

    // build tristrips
    order_count = 0;
    commands_count = 0;
    memory_set(used, 0, sizeof(used));
    for (int32_t i = 0; i < loop_bound_check(header_pointer->triangles_count, ALIAS_TRIANGLES_MAX);
         i++) {
        // pick an unused triangle and start the trifan
        if (used[i]) {
            continue;
        }

        const int32_t best_length =
            triangle_best_run_find(i, &best_type, best_vertices, best_triangles);

        // mark the tris on the best strip as used
        for (int32_t j = 0; j < loop_bound_check(best_length, ALIAS_TRIANGLES_MAX); j++) {
            used[best_triangles[j]] = 1;
        }

        if (best_type == 1) {
            commands[commands_count++] = (best_length + 2);
        } else {
            commands[commands_count++] = -(best_length + 2);
        }

        for (int32_t j = 0; j < loop_bound_check(best_length + 2, ALIAS_TRIANGLES_MAX + 2); j++) {
            triangle_vertex_emit(best_vertices[j], best_triangles[0]);
        }
    }

    assert_true(commands_count < MESH_COMMANDS_MAX);
    commands[commands_count++] = 0; // end of list marker

    console_debug_printf(
        "%3i tri %3i vert %3i cmd\n", header_pointer->triangles_count, order_count, commands_count
    );

    all_vertices += order_count;
    all_triangles += header_pointer->triangles_count;
}

// Loads the cached commands and vertex order of a model's mesh from an open file.
static void mesh_cache_read(FILE *file, const char *cache) {
    assert_true(file != nullptr);
    assert_true(cache != nullptr);
    const bool counts_read =
        file_read(&commands_count, 4, 1, file) && file_read(&order_count, 4, 1, file);
    if (!counts_read || commands_count < 0 ||
        static_cast<size_t>(commands_count) > sizeof(commands) / sizeof(commands[0]) ||
        order_count < 0 ||
        static_cast<size_t>(order_count) > sizeof(vertex_order) / sizeof(vertex_order[0])) {
        system_error("Bad mesh cache %s", cache);
    }
    if (!file_read(
            &commands, static_cast<uint32_t>(commands_count) * sizeof(commands[0]), 1, file
        ) ||
        !file_read(
            &vertex_order, static_cast<uint32_t>(order_count) * sizeof(vertex_order[0]), 1, file
        )) {
        system_error("Bad mesh cache %s", cache);
    }
    file_close(file);
}

// Saves the freshly built commands and vertex order as the model's cached mesh.
static void mesh_cache_write(const char *cache) {
    assert_true(cache != nullptr);
    assert_true(commands_count > 0 && commands_count <= MESH_COMMANDS_MAX);
    char full_path[OPERATING_SYSTEM_PATH_MAX];
    string_format(full_path, "%s/%s", file_game_directory, cache);
    FILE *file = fopen(full_path, "wb");
    if (!file) {
        char gl_directory[OPERATING_SYSTEM_PATH_MAX];

        string_format(gl_directory, "%s/glquake", file_game_directory);
        system_directory_make(gl_directory);
        file = fopen(full_path, "wb");
    }

    if (file) {
        file_write(&commands_count, 4, 1, file);
        file_write(&order_count, 4, 1, file);
        file_write(&commands, static_cast<uint32_t>(commands_count) * sizeof(commands[0]), 1, file);
        file_write(
            &vertex_order, static_cast<uint32_t>(order_count) * sizeof(vertex_order[0]), 1, file
        );
        file_close(file);
    }
}

/*
================
gl_alias_model_display_lists_make
================
*/
void gl_alias_model_display_lists_make(model_t *model, alias_header_t *header) {
    assert_true(model != nullptr);
    assert_true(header != nullptr);
    assert_true(header == header_pointer);
    alias_model = model;
    alias_header = header; // (alias_header_t *)model_extra_data (m);

    // look for a cached version
    char cache[QUAKE_PATH_MAX];
    string_copy(cache, "glquake/");
    path_extension_strip(model->name + strlen("progs/"), cache + strlen("glquake/"));
    string_append(cache, ".ms2");

    FILE *file = file_open_stdio(cache).file;
    if (file) {
        mesh_cache_read(file, cache);
    } else {
        console_printf("meshing %s...\n", model->name);

        triangles_build(); // trifans or lists

        mesh_cache_write(cache);
    }

    // save the data out

    assert_true(commands_count > 0 && commands_count <= MESH_COMMANDS_MAX);
    assert_true(order_count >= 0 && order_count <= MESH_COMMANDS_MAX);
    alias_header->pose_vertices = order_count;

    int32_t *display_list_commands = static_cast<int32_t *>(hunk_allocate(commands_count * 4));
    alias_header->commands = reinterpret_cast<uint8_t *>(display_list_commands) -
                             reinterpret_cast<uint8_t *>(alias_header);
    memory_copy(display_list_commands, commands, static_cast<size_t>(commands_count * 4));

    triangle_vertex_disk_t *vertices = static_cast<triangle_vertex_disk_t *>(hunk_allocate(
        static_cast<int32_t>(
            static_cast<uint32_t>(alias_header->poses_count * alias_header->pose_vertices) *
            sizeof(triangle_vertex_disk_t)
        )
    ));
    alias_header->pose_data =
        reinterpret_cast<uint8_t *>(vertices) - reinterpret_cast<uint8_t *>(alias_header);
    for (int32_t i = 0; i < loop_bound_check(alias_header->poses_count, ALIAS_FRAMES_MAX); i++) {
        for (int32_t j = 0;
             j < loop_bound_check(
                     order_count, static_cast<int32_t>(sizeof(commands) / sizeof(commands[0]))
                 );
             j++) {
            assert_true(vertex_order[j] >= 0 && vertex_order[j] < alias_header->vertices_count);
            assert_true(pose_vertices[i] != nullptr);
            *vertices++ = pose_vertices[i][vertex_order[j]];
        }
    }
}
