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
// gl_mesh.cpp: triangle model functions

#include "quake_definitions.h"

/*
=================================================================

ALIAS MODEL DISPLAY LIST GENERATION

=================================================================
*/

static model_t *alias_model;
static alias_header_t *alias_header;

static int8_t used[8192]; // 0 = unused, 1 = used by a strip or fan, 2 = tentatively used

// the command list holds counts and s/t values that are valid for
// every frame
static int32_t commands[8192];
static int32_t commands_count;

// all frames will have their vertexes rearranged and expanded
// so they are in the order expected by the command list
static int32_t vertex_order[8192];
static int32_t order_count;

static int32_t all_vertices, all_triangles;

static int32_t strip_vertices[128];
static int32_t strip_triangles[128];
static int32_t strip_count;

// Finds the first triangle after starttri that faces like it and has the
// edge m1-m2. Returns its index, or -1; *corner gets the corner holding m1.
[[nodiscard]] static int32_t
strip_next_find(int32_t start_triangle, int32_t vertex_1, int32_t vertex_2, int32_t *corner) {
    assert_true(corner != nullptr);

    assert_true(start_triangle >= 0);
    assert_true(start_triangle < array_count(triangles));
    const triangle_memory_t *first = &triangles[start_triangle];

    assert_true(header_pointer->triangles_count <= ALIAS_TRIANGLES_MAX);
    const triangle_memory_t *check;
    int32_t j;
    for (j = start_triangle + 1, check = &triangles[start_triangle + 1];
         j < header_pointer->triangles_count;
         j++, check++) {
        if (check->faces_front != first->faces_front) {
            continue;
        }
        for (int32_t k = 0; k < 3; k++) {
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
    assert_true(header_pointer != nullptr);
    assert_true(start_triangle >= 0);

    assert_true(header_pointer->triangles_count <= ALIAS_TRIANGLES_MAX);
    for (int32_t j = start_triangle + 1; j < header_pointer->triangles_count; j++) {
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
[[nodiscard]] static int32_t strip_length(int32_t start_triangle, int32_t start_vertex) {
    int32_t k;

    used[start_triangle] = 2;

    assert_true(start_triangle >= 0);
    assert_true(start_triangle < array_count(triangles));
    triangle_memory_t *last = &triangles[start_triangle];

    strip_vertices[0] = last->vertex_index[(start_vertex) % 3];
    strip_vertices[1] = last->vertex_index[(start_vertex + 1) % 3];
    strip_vertices[2] = last->vertex_index[(start_vertex + 2) % 3];

    strip_triangles[0] = start_triangle;
    strip_count = 1;

    int32_t vertex_1 = last->vertex_index[(start_vertex + 2) % 3];
    int32_t vertex_2 = last->vertex_index[(start_vertex + 1) % 3];

    // look for a matching triangle; each one taken is marked used, so this
    // runs at most numtris times, and a model has at most ALIAS_TRIANGLES_MAX
    for (int32_t taken = 0; loop_iteration_check(true, taken, ALIAS_TRIANGLES_MAX); taken++) {
        int32_t j = strip_next_find(start_triangle, vertex_1, vertex_2, &k);
        // if we can't use this triangle, this tristrip is done
        if (j < 0 || used[j]) {
            break;
        }
        assert_true(j >= 0);
        assert_true(j < array_count(triangles));
        triangle_memory_t *check = &triangles[j];

        // the new edge
        if (strip_count & 1) {
            vertex_2 = check->vertex_index[(k + 2) % 3];
        } else {
            vertex_1 = check->vertex_index[(k + 2) % 3];
        }

        strip_vertices[strip_count + 2] = check->vertex_index[(k + 2) % 3];
        strip_triangles[strip_count] = j;
        strip_count++;

        used[j] = 2;
    }

    strip_temporary_clear(start_triangle);
    return strip_count;
}

/*
===========
fan_length
===========
*/
[[nodiscard]] static int32_t fan_length(int32_t start_triangle, int32_t start_vertex) {
    int32_t k;

    used[start_triangle] = 2;

    assert_true(start_triangle >= 0);
    assert_true(start_triangle < array_count(triangles));
    triangle_memory_t *last = &triangles[start_triangle];

    strip_vertices[0] = last->vertex_index[(start_vertex) % 3];
    strip_vertices[1] = last->vertex_index[(start_vertex + 1) % 3];
    strip_vertices[2] = last->vertex_index[(start_vertex + 2) % 3];

    strip_triangles[0] = start_triangle;
    strip_count = 1;

    int32_t vertex_1 = last->vertex_index[(start_vertex + 0) % 3];
    int32_t vertex_2 = last->vertex_index[(start_vertex + 2) % 3];

    // look for a matching triangle; each one taken is marked used, so this
    // runs at most numtris times, and a model has at most ALIAS_TRIANGLES_MAX
    for (int32_t taken = 0; loop_iteration_check(true, taken, ALIAS_TRIANGLES_MAX); taken++) {
        int32_t j = strip_next_find(start_triangle, vertex_1, vertex_2, &k);
        // if we can't use this triangle, this tristrip is done
        if (j < 0 || used[j]) {
            break;
        }
        assert_true(j >= 0);
        assert_true(j < array_count(triangles));
        triangle_memory_t *check = &triangles[j];

        // the new edge
        vertex_2 = check->vertex_index[(k + 2) % 3];

        strip_vertices[strip_count + 2] = vertex_2;
        strip_triangles[strip_count] = j;
        strip_count++;

        used[j] = 2;
    }

    strip_temporary_clear(start_triangle);
    return strip_count;
}

/*
================
triangles_build

Generate a list of trifans or strips
for the model, which holds for all frames
================
*/
constexpr int32_t BEST_STRIP_MAX = 1024;

// Finds the longest strip or fan that starts at triangle first, leaving its vertices and
// triangles in best_vertices and best_triangles. Returns its length, and sets best_type to
// 1 for a strip and 0 for a fan.
[[nodiscard]] static int32_t triangles_best_find(
    int32_t first,
    int32_t &best_type,
    int32_t (&best_vertices)[BEST_STRIP_MAX],
    int32_t (&best_triangles)[BEST_STRIP_MAX]
) {
    assert_true(first >= 0);
    assert_true(first < header_pointer->triangles_count);

    int32_t best_length = 0;
    for (int32_t type = 0; type < 2; type++)
    //	type = 1;
    {
        for (int32_t start_vertex = 0; start_vertex < 3; start_vertex++) {
            int32_t length;
            if (type == 1) {
                length = strip_length(first, start_vertex);
            } else {
                length = fan_length(first, start_vertex);
            }
            if (length > best_length) {
                best_type = type;
                best_length = length;
                assert_true(best_length >= 0);
                assert_true(best_length + 2 <= array_count(best_vertices));
                assert_true(best_length <= array_count(best_triangles));
                for (int32_t j = 0; j < best_length + 2; j++) {
                    best_vertices[j] = strip_vertices[j];
                }
                for (int32_t j = 0; j < best_length; j++) {
                    best_triangles[j] = strip_triangles[j];
                }
            }
        }
    }
    return best_length;
}

// Emits the best strip or fan into the command stream and the reorder buffer.
static void triangles_best_emit(
    int32_t best_type,
    int32_t best_length,
    const int32_t (&best_vertices)[BEST_STRIP_MAX],
    const int32_t (&best_triangles)[BEST_STRIP_MAX]
) {
    assert_true(best_length >= 0);
    assert_true(best_length + 2 <= array_count(best_vertices));

    // mark the tris on the best strip as used
    for (int32_t j = 0; j < best_length; j++) {
        used[best_triangles[j]] = 1;
    }

    if (best_type == 1) {
        commands[commands_count++] = (best_length + 2);
    } else {
        commands[commands_count++] = -(best_length + 2);
    }

    for (int32_t j = 0; j < best_length + 2; j++) {
        // emit a vertex into the reorder buffer
        int32_t k = best_vertices[j];
        vertex_order[order_count++] = k;

        // emit s/t coords into the commands stream
        assert_true(k >= 0);
        assert_true(k < array_count(texture_coordinate_vertices));
        float string = static_cast<float>(texture_coordinate_vertices[k].s);
        float coordinate_t = static_cast<float>(texture_coordinate_vertices[k].t);
        if (!triangles[best_triangles[0]].faces_front && texture_coordinate_vertices[k].on_seam) {
            // The halving is integer division in the original; the result is converted afterwards.
            // NOLINTNEXTLINE(bugprone-integer-division)
            string += static_cast<float>(header_pointer->skin_width / 2); // on back side
        }
        string =
            static_cast<float>((static_cast<double>(string) + 0.5) / header_pointer->skin_width);
        coordinate_t = static_cast<float>(
            (static_cast<double>(coordinate_t) + 0.5) / header_pointer->skin_height
        );

        *reinterpret_cast<float *>(&commands[commands_count++]) = string;
        *reinterpret_cast<float *>(&commands[commands_count++]) = coordinate_t;
    }
}

static void triangles_build(void) {
    //
    // build tristrips
    //
    order_count = 0;
    commands_count = 0;
    // the result is the destination pointer
    (void)memset(used, 0, sizeof(used));
    assert_true(header_pointer->triangles_count <= ALIAS_TRIANGLES_MAX);
    int32_t best_type = 0;
    int32_t best_vertices[BEST_STRIP_MAX];
    int32_t best_triangles[BEST_STRIP_MAX];
    for (int32_t i = 0; i < header_pointer->triangles_count; i++) {
        // pick an unused triangle and start the trifan
        if (used[i]) {
            continue;
        }

        int32_t best_length = triangles_best_find(i, best_type, best_vertices, best_triangles);

        triangles_best_emit(best_type, best_length, best_vertices, best_triangles);
    }

    commands[commands_count++] = 0; // end of list marker

    console_debug_printf(
        "%3i tri %3i vert %3i cmd\n", header_pointer->triangles_count, order_count, commands_count
    );

    all_vertices += order_count;
    all_triangles += header_pointer->triangles_count;
}

/*
================
gl_alias_model_display_lists_make
================
*/
// Reads the command stream and the vertex order of the model from its cached mesh file.
static void mesh_cache_read(FILE *file, const char *cache) {
    assert_true(file != nullptr);
    assert_true(cache != nullptr);

    // the counts come from a file that an earlier run wrote: check them
    // against the arrays they size before reading into those
    if (fread(&commands_count, 1, 4, file) != 4 || fread(&order_count, 1, 4, file) != 4) {
        system_error("%s: truncated mesh cache", cache);
    }
    assert_true(commands_count >= 0);
    assert_true(commands_count <= array_count(commands));
    assert_true(order_count >= 0);
    assert_true(order_count <= array_count(vertex_order));
    const size_t commands_bytes = static_cast<uint32_t>(commands_count) * sizeof(commands[0]);
    const size_t order_bytes = static_cast<uint32_t>(order_count) * sizeof(vertex_order[0]);
    if (fread(&commands, 1, commands_bytes, file) != commands_bytes ||
        fread(&vertex_order, 1, order_bytes, file) != order_bytes) {
        system_error("%s: truncated mesh cache", cache);
    }
    // closing a file that was only read cannot lose data
    (void)fclose(file);
}

// Builds the command stream and vertex order from scratch and saves them to the cache.
static void mesh_cache_build(const char *model_name, const char *cache) {
    assert_true(model_name != nullptr);
    assert_true(cache != nullptr);

    //
    // build it from scratch
    //
    console_printf("meshing %s...\n", model_name);

    triangles_build(); // trifans or lists

    //
    // save out the cached version
    //
    char full_path[OPERATING_SYSTEM_PATH_MAX];
    // text longer than the buffer is cut
    (void)snprintf(full_path, sizeof(full_path), "%s/%s", file_game_directory, cache);
    FILE *file = fopen(full_path, "wb");
    if (file) {
        const size_t commands_bytes = static_cast<uint32_t>(commands_count) * sizeof(commands[0]);
        const size_t order_bytes = static_cast<uint32_t>(order_count) * sizeof(vertex_order[0]);
        bool written = fwrite(&commands_count, 1, 4, file) == 4;
        written = written && fwrite(&order_count, 1, 4, file) == 4;
        written = written && fwrite(&commands, 1, commands_bytes, file) == commands_bytes;
        written = written && fwrite(&vertex_order, 1, order_bytes, file) == order_bytes;
        // the cache is only an optimisation: a write that fails is reported and the
        // model is built again next time
        if (fclose(file) != 0 || !written) {
            console_printf("couldn't write %s\n", full_path);
        }
    }
}

void gl_alias_model_display_lists_make(model_t *model, alias_header_t *header) {
    assert_true(model != nullptr);
    assert_true(header != nullptr);

    alias_model = model;
    alias_header = header; // (alias_header_t *)model_extra_data (m);

    //
    // look for a cached version
    //
    char cache[QUAKE_PATH_MAX];
    string_copy(cache, "glquake/");
    path_extension_strip(model->name + strlen("progs/"), cache + strlen("glquake/"));
    string_concatenate(cache, ".ms2");

    FILE *file = file_open_stdio(cache);
    if (file) {
        mesh_cache_read(file, cache);
    } else {
        mesh_cache_build(model->name, cache);
    }

    // save the data out

    alias_header->pose_vertices = order_count;

    int32_t *commands_2 = static_cast<int32_t *>(hunk_allocate(commands_count * 4));
    alias_header->commands =
        reinterpret_cast<uint8_t *>(commands_2) - reinterpret_cast<uint8_t *>(alias_header);
    // the result is the destination pointer
    (void)memcpy(commands_2, commands, static_cast<size_t>(commands_count * 4));

    triangle_vertex_disk_t *vertices = static_cast<triangle_vertex_disk_t *>(hunk_allocate(
        static_cast<int32_t>(
            static_cast<uint32_t>(alias_header->poses_count * alias_header->pose_vertices) *
            sizeof(triangle_vertex_disk_t)
        )
    ));
    alias_header->pose_data =
        reinterpret_cast<uint8_t *>(vertices) - reinterpret_cast<uint8_t *>(alias_header);
    assert_true(alias_header->poses_count <= ALIAS_FRAMES_MAX);
    assert_true(order_count <= array_count(vertex_order));
    for (int32_t i = 0; i < alias_header->poses_count; i++) {
        for (int32_t j = 0; j < order_count; j++) {
            *vertices++ = pose_vertices[i][vertex_order[j]];
        }
    }
}
