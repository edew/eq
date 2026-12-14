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

// draw.c -- this is the only file outside the refresh that touches the
// vid buffer

#include "quake_definitions.h"
#include "loop_bound.h"

static console_variable_t gl_no_bind = {"gl_nobind", "0"};
console_variable_t gl_size_max = {"gl_max_size", "1024"};
static console_variable_t gl_picture_mipmap = {"gl_picmip", "0"};

uint8_t *draw_characters; // 8*8 graphic characters
quake_picture_t *draw_disc;
static quake_picture_t *draw_back_tile;

static int32_t translate_texture;
static int32_t char_texture;
static int32_t crosshair_texture; // crosshair texture

static uint8_t crosshair_data[64] = {
    0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xfe, 0xff, 0xfe, 0xff, 0xfe, 0xff, 0xfe, 0xff,
    0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
};

typedef struct {
    int32_t texture_number;
    float s_low, t_low, s_high, t_high;
} gl_picture_t;

static uint8_t console_background_buffer[sizeof(quake_picture_t) + sizeof(gl_picture_t)];
static quake_picture_t *console_background =
    reinterpret_cast<quake_picture_t *>(&console_background_buffer);

int32_t gl_lightmap_format = 4;
int32_t gl_solid_format = 3;
int32_t gl_alpha_format = 4;

static int32_t gl_filter_min = GL_LINEAR_MIPMAP_NEAREST;
static int32_t gl_filter_max = GL_LINEAR;

static int32_t texels;

typedef struct {
    int32_t texture_number;
    char identifier[64];
    int32_t width, height;
    bool mipmap;
} gl_texture_t;

constexpr int32_t GL_TEXTURES_MAX = 1024;
static gl_texture_t gl_textures[GL_TEXTURES_MAX];
static int32_t gl_textures_count;

void gl_bind(int32_t texture_number) {
    assert_true(texture_number >= 0);
    assert_true(texture_current >= -1);
    if (static_cast<bool>(gl_no_bind.value)) {
        texture_number = char_texture;
    }
    if (texture_current == texture_number) {
        return;
    }
    texture_current = texture_number;
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture_number));
}

/*
=============================================================================

  scrap allocation

  Allocate all the little status bar obejcts into a single texture
  to crutch up stupid hardware / drivers

=============================================================================
*/

constexpr int32_t SCRAPS_MAX = 1;
constexpr int32_t BLOCK_WIDTH = 256;
constexpr int32_t BLOCK_HEIGHT = 256;

static int32_t scrap_allocated[SCRAPS_MAX][BLOCK_WIDTH];
static uint8_t scrap_texels[SCRAPS_MAX][BLOCK_WIDTH * BLOCK_HEIGHT * 4];
static bool scrap_dirty;
static int32_t scrap_texture_number;

// returns a texture number and the position inside it
[[nodiscard]] static int32_t
scrap_block_allocate(int32_t width, int32_t handle, int32_t *x, int32_t *y) {
    assert_true(x != nullptr && y != nullptr);
    assert_true(width > 0 && width <= BLOCK_WIDTH);
    assert_true(handle > 0 && handle <= BLOCK_HEIGHT);
    int32_t i;
    int32_t j;
    int32_t best;
    int32_t best_2;
    int32_t texture_number;

    for (texture_number = 0; texture_number < SCRAPS_MAX; texture_number++) {
        best = BLOCK_HEIGHT;

        for (i = 0; i < loop_bound_check(BLOCK_WIDTH - width, BLOCK_WIDTH); i++) {
            best_2 = 0;

            for (j = 0; j < loop_bound_check(width, BLOCK_WIDTH); j++) {
                if (scrap_allocated[texture_number][i + j] >= best) {
                    break;
                }
                if (scrap_allocated[texture_number][i + j] > best_2) {
                    best_2 = scrap_allocated[texture_number][i + j];
                }
            }
            if (j == width) { // this is a valid spot
                *x = i;
                *y = best = best_2;
            }
        }

        if (best + handle > BLOCK_HEIGHT) {
            continue;
        }

        for (i = 0; i < loop_bound_check(width, BLOCK_WIDTH); i++) {
            scrap_allocated[texture_number][*x + i] = best + handle;
        }

        assert_true(texture_number >= 0 && texture_number < SCRAPS_MAX);
        assert_true(*x >= 0 && *x + width <= BLOCK_WIDTH);
        assert_true(*y >= 0 && *y + handle <= BLOCK_HEIGHT);
        return texture_number;
    }

    system_error("Scrap_AllocBlock: full");
}

static int32_t scrap_uploads;

static void scrap_upload(void) {
    assert_true(scrap_dirty);
    assert_true(scrap_texture_number >= 0);
    scrap_uploads++;
    gl_bind(scrap_texture_number);
    gl_upload_8(scrap_texels[0], BLOCK_WIDTH, BLOCK_HEIGHT, false, true);
    scrap_dirty = false;
}

//=============================================================================
/* Support Routines */

typedef struct cache_picture_t {
    char name[QUAKE_PATH_MAX];
    quake_picture_t picture;
    uint8_t padding[32]; // for appended glpic
} cache_picture_t;

constexpr int32_t CACHED_PICTURES_MAX = 128;
static cache_picture_t menu_cache_pictures[CACHED_PICTURES_MAX];
static int32_t menu_cache_pictures_count;

static uint8_t menu_player_pixels[4096];

static int32_t picture_texels;
static int32_t picture_count;

quake_picture_t *draw_picture_from_wad(const char *name) {
    assert_true(name != nullptr);
    assert_true(picture_count >= 0);
    quake_picture_t *picture;
    gl_picture_t *gl_picture;

    picture = static_cast<quake_picture_t *>(wad_lump_name_get(name));
    gl_picture = reinterpret_cast<gl_picture_t *>(picture->data);
    assert_true(picture != nullptr);
    assert_true(picture->width > 0 && picture->width <= IMAGE_DIMENSION_MAX);
    assert_true(picture->height > 0 && picture->height <= IMAGE_DIMENSION_MAX);

    // load little ones into the scrap
    if (picture->width < 64 && picture->height < 64) {
        int32_t x;
        int32_t y;
        int32_t i;
        int32_t j;
        int32_t k;
        int32_t texture_number;

        texture_number = scrap_block_allocate(picture->width, picture->height, &x, &y);
        scrap_dirty = true;
        k = 0;
        for (i = 0; i < loop_bound_check(picture->height, IMAGE_DIMENSION_MAX); i++) {
            for (j = 0; j < loop_bound_check(picture->width, IMAGE_DIMENSION_MAX); j++, k++) {
                scrap_texels[texture_number][(y + i) * BLOCK_WIDTH + x + j] = picture->data[k];
            }
        }
        texture_number += scrap_texture_number;
        gl_picture->texture_number = texture_number;
        gl_picture->s_low =
            static_cast<float>((x + 0.01) / static_cast<double>(static_cast<float>(BLOCK_WIDTH)));
        gl_picture->s_high = static_cast<float>(
            (x + picture->width - 0.01) / static_cast<double>(static_cast<float>(BLOCK_WIDTH))
        );
        gl_picture->t_low =
            static_cast<float>((y + 0.01) / static_cast<double>(static_cast<float>(BLOCK_WIDTH)));
        gl_picture->t_high = static_cast<float>(
            (y + picture->height - 0.01) / static_cast<double>(static_cast<float>(BLOCK_WIDTH))
        );

        picture_count++;
        picture_texels += picture->width * picture->height;
    } else {
        gl_picture->texture_number = gl_picture_texture_load(picture);
        gl_picture->s_low = 0;
        gl_picture->s_high = 1;
        gl_picture->t_low = 0;
        gl_picture->t_high = 1;
    }
    assert_true(gl_picture->texture_number >= 0);
    return picture;
}

/*
================
draw_picture_cache
================
*/
quake_picture_t *draw_picture_cache(const char *path) {
    assert_true(path != nullptr);
    assert_true(menu_cache_pictures_count >= 0 && menu_cache_pictures_count <= CACHED_PICTURES_MAX);
    cache_picture_t *picture;
    int32_t i;
    quake_picture_t *picture_data;
    gl_picture_t *gl_picture;

    for (picture = menu_cache_pictures, i = 0;
         i < loop_bound_check(menu_cache_pictures_count, CACHED_PICTURES_MAX);
         picture++, i++) {
        if (!strcmp(path, picture->name)) {
            return &picture->picture;
        }
    }

    if (menu_cache_pictures_count == CACHED_PICTURES_MAX) {
        system_error("menu_numcachepics == MAX_CACHED_PICS");
    }
    menu_cache_pictures_count++;
    string_copy(picture->name, path);

    //
    // load the pic from disk
    //
    picture_data = reinterpret_cast<quake_picture_t *>(file_temporary_load(path));
    if (!picture_data) {
        system_error("Draw_CachePic: failed to load %s", path);
    }
    picture_swap(picture_data);
    assert_true(picture_data->width > 0 && picture_data->width <= IMAGE_DIMENSION_MAX);
    assert_true(picture_data->height > 0 && picture_data->height <= IMAGE_DIMENSION_MAX);

    // HACK HACK HACK --- we need to keep the bytes for
    // the translatable player picture just for the menu
    // configuration dialog
    if (!strcmp(path, "gfx/menuplyr.lmp")) {
        assert_true(
            picture_data->width * picture_data->height <=
            static_cast<int32_t>(sizeof(menu_player_pixels))
        );
        memory_copy(
            menu_player_pixels,
            picture_data->data,
            static_cast<size_t>(picture_data->width * picture_data->height)
        );
    }

    picture->picture.width = picture_data->width;
    picture->picture.height = picture_data->height;

    gl_picture = reinterpret_cast<gl_picture_t *>(picture->picture.data);
    gl_picture->texture_number = gl_picture_texture_load(picture_data);
    gl_picture->s_low = 0;
    gl_picture->s_high = 1;
    gl_picture->t_low = 0;
    gl_picture->t_high = 1;

    return &picture->picture;
}

static void draw_character_to_console_background(int32_t number, uint8_t *destination) {
    assert_true(destination != nullptr);
    assert_true(number >= 0 && number < 256);
    assert_true(draw_characters != nullptr);
    int32_t row;
    int32_t column;
    uint8_t *source;
    int32_t draw_line;
    int32_t x;

    row = number >> 4;
    column = number & 15;
    source = draw_characters + (row << 10) + (column << 3);

    for (draw_line = 0; draw_line < 8; draw_line++) {
        for (x = 0; x < 8; x++) {
            if (source[x] != 255) {
                destination[x] = 0x60 + source[x];
            }
        }
        source += 128;
        destination += 320;
    }
}

typedef struct {
    const char *name;
    int32_t minimize, maximize;
} gl_mode_t;

static gl_mode_t modes[] = {
    {"GL_NEAREST", GL_NEAREST, GL_NEAREST},
    {"GL_LINEAR", GL_LINEAR, GL_LINEAR},
    {"GL_NEAREST_MIPMAP_NEAREST", GL_NEAREST_MIPMAP_NEAREST, GL_NEAREST},
    {"GL_LINEAR_MIPMAP_NEAREST", GL_LINEAR_MIPMAP_NEAREST, GL_LINEAR},
    {"GL_NEAREST_MIPMAP_LINEAR", GL_NEAREST_MIPMAP_LINEAR, GL_NEAREST},
    {"GL_LINEAR_MIPMAP_LINEAR", GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR}
};

/*
===============
draw_texture_mode_command
===============
*/
void draw_texture_mode_command(void) {
    assert_true(gl_textures_count >= 0 && gl_textures_count <= GL_TEXTURES_MAX);
    assert_true(command_argument_count_get() >= 1);
    int32_t i;
    gl_texture_t *gl_texture;

    if (command_argument_count_get() == 1) {
        for (i = 0; i < 6; i++) {
            if (gl_filter_min == modes[i].minimize) {
                console_printf("%s\n", modes[i].name);
                return;
            }
        }
        console_printf("current filter is unknown???\n");
        return;
    }

    for (i = 0; i < 6; i++) {
        if (!string_compare_case_insensitive(modes[i].name, command_argument_get(1))) {
            break;
        }
    }
    if (i == 6) {
        console_printf("bad filter name\n");
        return;
    }

    gl_filter_min = modes[i].minimize;
    gl_filter_max = modes[i].maximize;

    // change all the existing mipmap texture objects
    for (i = 0, gl_texture = gl_textures; i < loop_bound_check(gl_textures_count, GL_TEXTURES_MAX);
         i++, gl_texture++) {
        if (gl_texture->mipmap) {
            gl_bind(gl_texture->texture_number);
            glTexParameterf(
                GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLfloat>(gl_filter_min)
            );
            glTexParameterf(
                GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLfloat>(gl_filter_max)
            );
        }
    }
}

/*
===============
draw_initialize
===============
*/
static void draw_characters_load(void) {
    assert_true(gl_textures_count == 0);
    draw_characters = static_cast<uint8_t *>(wad_lump_name_get("conchars"));
    assert_true(draw_characters != nullptr);
    for (int32_t i = 0; i < 256 * 64; i++) {
        if (draw_characters[i] == 0) {
            draw_characters[i] = 255; // proper transparent color
        }
    }
}

// Loads gfx/conback.lmp, writes the version string into it and turns it into
// a texture.
static void draw_console_background_load(void) {
    assert_true(console_background != nullptr);
    assert_true(video.console_width > 0);
    const int32_t start = hunk_low_mark();

    quake_picture_t *console_background_picture =
        reinterpret_cast<quake_picture_t *>(file_hunk_load("gfx/conback.lmp"));
    if (!console_background_picture) {
        system_error("Couldn't load gfx/conback.lmp");
    }
    picture_swap(console_background_picture);

    char version[40];
    string_format(version, "%4.2f", VERSION);
    uint8_t *destination =
        console_background_picture->data + 320 + 320 * 186 - 11 - 8 * strlen(version);
    const int32_t version_length = static_cast<int32_t>(strlen(version));
    for (int32_t column = 0;
         column < loop_bound_check(version_length, static_cast<int32_t>(sizeof(version)));
         column++) {
        draw_character_to_console_background(version[column], destination + (column << 3));
    }

    assert_true(
        console_background_picture->width > 0 &&
        console_background_picture->width <= IMAGE_DIMENSION_MAX
    );
    assert_true(
        console_background_picture->height > 0 &&
        console_background_picture->height <= IMAGE_DIMENSION_MAX
    );
    console_background->width = console_background_picture->width;
    console_background->height = console_background_picture->height;
    uint8_t *color_data_new = console_background_picture->data;

    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    gl_picture_t *gl_picture = reinterpret_cast<gl_picture_t *>(console_background->data);
    gl_picture->texture_number = gl_texture_load(
        "conback",
        console_background->width,
        console_background->height,
        color_data_new,
        false,
        false
    );
    gl_picture->s_low = 0;
    gl_picture->s_high = 1;
    gl_picture->t_low = 0;
    gl_picture->t_high = 1;
    console_background->width = static_cast<int32_t>(video.console_width);
    console_background->height = static_cast<int32_t>(video.console_height);

    // free loaded console
    hunk_low_mark_free_to(start);
}

void draw_initialize(void) {
    assert_true(gl_textures_count == 0);
    assert_true(menu_cache_pictures_count == 0);

    console_variable_register(&gl_no_bind);
    console_variable_register(&gl_size_max);
    console_variable_register(&gl_picture_mipmap);

    // Mesa can only handle 256 wide textures
    if (!string_compare_case_insensitive_limit(gl_renderer, "Mesa", 4)) {
        console_variable_set("gl_max_size", "256");
    }

    command_add("gl_texturemode", COMMAND_DRAW_TEXTURE_MODE_COMMAND);

    // load the console background and the charset
    // by hand, because we need to write the version
    // string into the background before turning
    // it into a texture
    draw_characters_load();

    // now turn them into textures
    char_texture = gl_texture_load("charset", 128, 128, draw_characters, false, true);
    //	draw_crosshair_adjust();
    crosshair_texture = gl_texture_load("crosshair", 8, 8, crosshair_data, false, true);

    draw_console_background_load();

    // save a texture slot for translated picture
    translate_texture = texture_extension_number++;

    // save slots for scraps
    scrap_texture_number = texture_extension_number;
    texture_extension_number += SCRAPS_MAX;

    //
    // get the other pics we need
    //
    draw_disc = draw_picture_from_wad("disc");
    draw_back_tile = draw_picture_from_wad("backtile");
}

/*
================
draw_character

Draws one 8*8 graphics character with 0 being transparent.
It can be clipped to the top of the screen to allow the console to be
smoothly scrolled off.
================
*/
void draw_character(int32_t x, int32_t y, int32_t number) {
    assert_true(draw_characters != nullptr);
    assert_true(char_texture >= 0);
    int32_t row;
    int32_t column;
    float fractional_row;
    float fractional_column;
    float size;

    if (number == 32) {
        return; // space
    }

    number &= 255;

    if (y <= -8) {
        return; // totally off screen
    }

    row = number >> 4;
    column = number & 15;

    fractional_row = static_cast<float>(row * 0.0625);
    fractional_column = static_cast<float>(column * 0.0625);
    size = 0.0625;

    gl_bind(char_texture);

    glBegin(GL_QUADS);
    glTexCoord2f(fractional_column, fractional_row);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(fractional_column + size, fractional_row);
    glVertex2f(static_cast<GLfloat>(x + 8), static_cast<GLfloat>(y));
    glTexCoord2f(fractional_column + size, fractional_row + size);
    glVertex2f(static_cast<GLfloat>(x + 8), static_cast<GLfloat>(y + 8));
    glTexCoord2f(fractional_column, fractional_row + size);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + 8));
    glEnd();
}

/*
================
draw_string
================
*/
void draw_string(int32_t x, int32_t y, const char *string) {
    assert_true(string != nullptr);
    assert_true(x > -TEXT_LENGTH_MAX * 8 && x < TEXT_LENGTH_MAX * 8);
    for (int32_t iteration = 0; loop_iteration_check(*string, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        draw_character(x, y, *string);
        string++;
        x += 8;
    }
}

/*
================
draw_alternate_string
================
*/
void draw_alternate_string(int32_t x, int32_t y, char *string) {
    assert_true(string != nullptr);
    assert_true(x > -TEXT_LENGTH_MAX * 8 && x < TEXT_LENGTH_MAX * 8);
    for (int32_t iteration = 0; loop_iteration_check(*string, iteration, TEXT_LENGTH_MAX);
         iteration++) {
        draw_character(x, y, (*string) | 0x80);
        string++;
        x += 8;
    }
}

void draw_crosshair(void) {
    assert_true(crosshair_texture >= 0);
    assert_true(screen_view_rectangle.width >= 0 && screen_view_rectangle.height >= 0);
    int32_t x;
    int32_t y;
    uint8_t *color_bytes;

    if (crosshair.integer == 2) {
        x = static_cast<int32_t>(
            // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
            static_cast<float>(screen_view_rectangle.x + screen_view_rectangle.width / 2 - 3) +
            client_crosshair_x.value
        );
        y = static_cast<int32_t>(
            // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
            static_cast<float>(screen_view_rectangle.y + screen_view_rectangle.height / 2 - 3) +
            client_crosshair_y.value
        );

        glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        color_bytes = reinterpret_cast<uint8_t *>(
            &draw_8_to_24_table[static_cast<uint8_t>(crosshair_color.value)]
        );
        glColor4ubv(color_bytes);
        gl_bind(crosshair_texture);

        glBegin(GL_QUADS);
        glTexCoord2f(0, 0);
        glVertex2f(static_cast<GLfloat>(x - 4), static_cast<GLfloat>(y - 4));
        glTexCoord2f(1, 0);
        glVertex2f(static_cast<GLfloat>(x + 12), static_cast<GLfloat>(y - 4));
        glTexCoord2f(1, 1);
        glVertex2f(static_cast<GLfloat>(x + 12), static_cast<GLfloat>(y + 12));
        glTexCoord2f(0, 1);
        glVertex2f(static_cast<GLfloat>(x - 4), static_cast<GLfloat>(y + 12));
        glEnd();

        glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    } else if (static_cast<bool>(crosshair.value)) {
        draw_character(
            static_cast<int32_t>(
                // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
                static_cast<float>(screen_view_rectangle.x + screen_view_rectangle.width / 2 - 4) +
                client_crosshair_x.value
            ),
            static_cast<int32_t>(
                // NOLINTNEXTLINE(bugprone-integer-division): the original's integer division, truncating on purpose, before the float conversion
                static_cast<float>(screen_view_rectangle.y + screen_view_rectangle.height / 2 - 4) +
                client_crosshair_y.value
            ),
            '+'
        );
    }
}

/*
================
draw_debug_character

Draws a single character directly to the upper right corner of the screen.
This is for debugging lockups by drawing different chars in different parts
of the code.
================
*/
void draw_debug_character(char /* num */) {
}

/*
=============
draw_picture
=============
*/
void draw_picture(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(picture->width > 0 && picture->height > 0);
    gl_picture_t *gl_picture;

    if (scrap_dirty) {
        scrap_upload();
    }
    gl_picture = reinterpret_cast<gl_picture_t *>(picture->data);
    glColor4f(1, 1, 1, 1);
    gl_bind(gl_picture->texture_number);
    glBegin(GL_QUADS);
    glTexCoord2f(gl_picture->s_low, gl_picture->t_low);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(gl_picture->s_high, gl_picture->t_low);
    glVertex2f(static_cast<GLfloat>(x + picture->width), static_cast<GLfloat>(y));
    glTexCoord2f(gl_picture->s_high, gl_picture->t_high);
    glVertex2f(static_cast<GLfloat>(x + picture->width), static_cast<GLfloat>(y + picture->height));
    glTexCoord2f(gl_picture->s_low, gl_picture->t_high);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + picture->height));
    glEnd();
}

/*
=============
draw_alpha_picture
=============
*/
static void draw_alpha_picture(int32_t x, int32_t y, quake_picture_t *picture, float alpha) {
    assert_true(picture != nullptr);
    assert_true(alpha >= 0.0F && alpha <= 2.0F);
    gl_picture_t *gl_picture;

    if (scrap_dirty) {
        scrap_upload();
    }
    gl_picture = reinterpret_cast<gl_picture_t *>(picture->data);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND);
    //	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glCullFace(GL_FRONT);
    glColor4f(1, 1, 1, alpha);
    gl_bind(gl_picture->texture_number);
    glBegin(GL_QUADS);
    glTexCoord2f(gl_picture->s_low, gl_picture->t_low);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(gl_picture->s_high, gl_picture->t_low);
    glVertex2f(static_cast<GLfloat>(x + picture->width), static_cast<GLfloat>(y));
    glTexCoord2f(gl_picture->s_high, gl_picture->t_high);
    glVertex2f(static_cast<GLfloat>(x + picture->width), static_cast<GLfloat>(y + picture->height));
    glTexCoord2f(gl_picture->s_low, gl_picture->t_high);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + picture->height));
    glEnd();
    glColor4f(1, 1, 1, 1);
    glEnable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
}

void draw_sub_picture(
    int32_t x,
    int32_t y,
    quake_picture_t *picture,
    int32_t source_x,
    int32_t source_y,
    int32_t width,
    int32_t height
) {
    assert_true(picture != nullptr);
    assert_true(picture->width > 0 && picture->height > 0);
    assert_true(source_x >= 0 && source_y >= 0);
    assert_true(width >= 0 && height >= 0);
    gl_picture_t *gl_picture;
    float s_low_new;
    float t_low_new;
    float s_high_new;
    float t_high_new;
    float gl_width_old;
    float gl_height_old;

    if (scrap_dirty) {
        scrap_upload();
    }
    gl_picture = reinterpret_cast<gl_picture_t *>(picture->data);

    gl_width_old = gl_picture->s_high - gl_picture->s_low;
    gl_height_old = gl_picture->t_high - gl_picture->t_low;

    s_low_new = gl_picture->s_low +
                (static_cast<float>(source_x) * gl_width_old) / static_cast<float>(picture->width);
    s_high_new =
        s_low_new + (static_cast<float>(width) * gl_width_old) / static_cast<float>(picture->width);

    t_low_new = gl_picture->t_low + (static_cast<float>(source_y) * gl_height_old) /
                                        static_cast<float>(picture->height);
    t_high_new = t_low_new +
                 (static_cast<float>(height) * gl_height_old) / static_cast<float>(picture->height);

    glColor4f(1, 1, 1, 1);
    gl_bind(gl_picture->texture_number);
    glBegin(GL_QUADS);
    glTexCoord2f(s_low_new, t_low_new);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(s_high_new, t_low_new);
    glVertex2f(static_cast<GLfloat>(x + width), static_cast<GLfloat>(y));
    glTexCoord2f(s_high_new, t_high_new);
    glVertex2f(static_cast<GLfloat>(x + width), static_cast<GLfloat>(y + height));
    glTexCoord2f(s_low_new, t_high_new);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + height));
    glEnd();
}

/*
=============
draw_picture_transparent
=============
*/
void draw_picture_transparent(int32_t x, int32_t y, quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(picture->width > 0 && picture->height > 0);
    if (x < 0 || static_cast<uint32_t>(x + picture->width) > video.width || y < 0 ||
        static_cast<uint32_t>(y + picture->height) > video.height) {
        system_error("Draw_TransPic: bad coordinates");
    }

    draw_picture(x, y, picture);
}

/*
=============
draw_picture_transparent_translate

Only used for the player color selection menu
=============
*/
void draw_picture_transparent_translate(
    int32_t x, int32_t y, quake_picture_t *picture, const uint8_t *translation
) {
    assert_true(picture != nullptr && translation != nullptr);
    assert_true(picture->width > 0 && picture->height > 0);
    assert_true(
        picture->width * picture->height <= static_cast<int32_t>(sizeof(menu_player_pixels))
    );
    int32_t value;
    int32_t column;
    uint32_t transparent[64 * 64];
    uint32_t *destination;
    uint8_t *source;
    int32_t position;

    gl_bind(translate_texture);

    destination = transparent;
    for (value = 0; value < 64; value++, destination += 64) {
        source = &menu_player_pixels[((value * picture->height) >> 6) * picture->width];
        for (column = 0; column < 64; column++) {
            position = source[(column * picture->width) >> 6];
            if (position == 255) {
                destination[column] = static_cast<uint32_t>(position);
            } else {
                destination[column] = draw_8_to_24_table[translation[position]];
            }
        }
    }

    glTexImage2D(
        GL_TEXTURE_2D, 0, gl_alpha_format, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, transparent
    );

    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glColor3f(1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(1, 0);
    glVertex2f(static_cast<GLfloat>(x + picture->width), static_cast<GLfloat>(y));
    glTexCoord2f(1, 1);
    glVertex2f(static_cast<GLfloat>(x + picture->width), static_cast<GLfloat>(y + picture->height));
    glTexCoord2f(0, 1);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + picture->height));
    glEnd();
}

/*
================
draw_console_background

================
*/
void draw_console_background(int32_t lines) {
    assert_true(console_background != nullptr);
    assert_true(lines >= 0);
    char version[80];
    int32_t x;
    int32_t i;
    int32_t y;

    y = static_cast<int32_t>((video.height * 3) >> 2);
    if (lines > y) {
        draw_picture(
            0, static_cast<int32_t>(static_cast<uint32_t>(lines) - video.height), console_background
        );
    } else {
        draw_alpha_picture(
            0,
            static_cast<int32_t>(static_cast<uint32_t>(lines) - video.height),
            console_background,
            static_cast<float>(1.2 * lines) / static_cast<float>(y)
        );
    }

    // hack the version number directly into the pic
    //	y = lines-186;
    y = lines - 14;
    if (!client_static.download) {
        string_format(version, "LinuxGL (%4.2f) QuakeWorld", LINUX_VERSION);
        x = static_cast<int32_t>(
            video.console_width - (strlen(version) * 8 + 11) - (video.console_width * 8 / 320) * 7
        );
        const int32_t version_length_second = static_cast<int32_t>(strlen(version));
        for (i = 0;
             i < loop_bound_check(version_length_second, static_cast<int32_t>(sizeof(version)));
             i++) {
            draw_character(x + i * 8, y, version[i] | 0x80);
        }
    }
}

/*
=============
draw_tile_clear

This repeats a 64*64 tile graphic to fill the screen around a sized down
refresh window.
=============
*/
void draw_tile_clear(int32_t x, int32_t y, int32_t width, int32_t handle) {
    assert_true(draw_back_tile != nullptr);
    assert_true(width >= 0 && handle >= 0);
    glColor3f(1, 1, 1);
    gl_bind(*reinterpret_cast<int32_t *>(draw_back_tile->data));
    glBegin(GL_QUADS);
    glTexCoord2f(static_cast<GLfloat>(x / 64.0), static_cast<GLfloat>(y / 64.0));
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(static_cast<GLfloat>((x + width) / 64.0), static_cast<GLfloat>(y / 64.0));
    glVertex2f(static_cast<GLfloat>(x + width), static_cast<GLfloat>(y));
    glTexCoord2f(
        static_cast<GLfloat>((x + width) / 64.0), static_cast<GLfloat>((y + handle) / 64.0)
    );
    glVertex2f(static_cast<GLfloat>(x + width), static_cast<GLfloat>(y + handle));
    glTexCoord2f(static_cast<GLfloat>(x / 64.0), static_cast<GLfloat>((y + handle) / 64.0));
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + handle));
    glEnd();
}

/*
=============
draw_fill

Fills a box of pixels with a single color
=============
*/
void draw_fill(int32_t x, int32_t y, int32_t width, int32_t handle, int32_t character) {
    assert_true(host_base_palette != nullptr);
    assert_true(character >= 0 && character < 256);
    glDisable(GL_TEXTURE_2D);
    glColor3f(
        static_cast<GLfloat>(host_base_palette[character * 3] / 255.0),
        static_cast<GLfloat>(host_base_palette[character * 3 + 1] / 255.0),
        static_cast<GLfloat>(host_base_palette[character * 3 + 2] / 255.0)
    );

    glBegin(GL_QUADS);

    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glVertex2f(static_cast<GLfloat>(x + width), static_cast<GLfloat>(y));
    glVertex2f(static_cast<GLfloat>(x + width), static_cast<GLfloat>(y + handle));
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + handle));

    glEnd();
    glColor3f(1, 1, 1);
    glEnable(GL_TEXTURE_2D);
}

//=============================================================================

/*
================
draw_fade_screen

================
*/
void draw_fade_screen(void) {
    assert_true(video.width > 0);
    assert_true(video.height > 0);
    glEnable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(0, 0, 0, static_cast<GLfloat>(0.8));
    glBegin(GL_QUADS);

    glVertex2f(0, 0);
    glVertex2f(static_cast<GLfloat>(video.width), 0);
    glVertex2f(static_cast<GLfloat>(video.width), static_cast<GLfloat>(video.height));
    glVertex2f(0, static_cast<GLfloat>(video.height));

    glEnd();
    glColor4f(1, 1, 1, 1);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);

    status_bar_changed();
}

//=============================================================================

/*
================
draw_disc_begin

Draws the little blue disc in the corner of the screen.
Call before beginning any disc IO.
================
*/
void draw_disc_begin(void) {
    assert_true(video.width >= 0 && video.height >= 0);
    assert_true(draw_disc == nullptr || draw_disc->width > 0);
    if (!draw_disc) {
        return;
    }
    glDrawBuffer(GL_FRONT);
    draw_picture(static_cast<int32_t>(video.width - 24), 0, draw_disc);
    glDrawBuffer(GL_BACK);
}

/*
================
draw_disc_end

Erases the disc icon.
Call after completing any disc IO
================
*/
void draw_disc_end(void) {
}

/*
================
gl_two_dimensional_set

Setup as if the screen was 320*200
================
*/
void gl_two_dimensional_set(void) {
    assert_true(gl_width > 0 && gl_height > 0);
    assert_true(video.width > 0 && video.height > 0);
    glViewport(gl_x, gl_y, gl_width, gl_height);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, video.width, video.height, 0, -99999, 99999);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glEnable(GL_ALPHA_TEST);
    //	glDisable (GL_ALPHA_TEST);

    glColor4f(1, 1, 1, 1);
}

//====================================================================

/*
================
gl_texture_find
================
*/
int32_t gl_texture_find(char *identifier) {
    assert_true(identifier != nullptr);
    assert_true(gl_textures_count >= 0 && gl_textures_count <= GL_TEXTURES_MAX);
    int32_t i;
    gl_texture_t *gl_texture;

    for (i = 0, gl_texture = gl_textures; i < loop_bound_check(gl_textures_count, GL_TEXTURES_MAX);
         i++, gl_texture++) {
        if (!strcmp(identifier, gl_texture->identifier)) {
            return gl_textures[i].texture_number;
        }
    }

    return -1;
}

/*
================
gl_texture_resample
================
*/
static void gl_texture_resample(
    uint32_t *input,
    int32_t in_width,
    int32_t in_height,
    uint32_t *output,
    int32_t out_width,
    int32_t out_height
) {
    assert_true(input != nullptr && output != nullptr);
    assert_true(in_width > 0 && in_height > 0);
    assert_true(out_width > 0 && out_height > 0);
    assert_true(out_width <= IMAGE_DIMENSION_MAX && out_height <= IMAGE_DIMENSION_MAX);
    int32_t i;
    int32_t j;
    uint32_t *in_row;
    uint32_t fraction;
    uint32_t fraction_step;

    fraction_step = static_cast<uint32_t>(in_width * 0x10000 / out_width);
    for (i = 0; i < loop_bound_check(out_height, IMAGE_DIMENSION_MAX); i++, output += out_width) {
        in_row = input + in_width * (i * in_height / out_height);
        fraction = fraction_step >> 1;
        for (j = 0; j < loop_bound_check(out_width, IMAGE_DIMENSION_MAX); j += 4) {
            output[j] = in_row[fraction >> 16];
            fraction += fraction_step;
            output[j + 1] = in_row[fraction >> 16];
            fraction += fraction_step;
            output[j + 2] = in_row[fraction >> 16];
            fraction += fraction_step;
            output[j + 3] = in_row[fraction >> 16];
            fraction += fraction_step;
        }
    }
}

/*
================
gl_texture_resample_8_bit -- JACK
================
*/
static void gl_texture_resample_8_bit(
    uint8_t *input,
    int32_t in_width,
    int32_t in_height,
    uint8_t *output,
    int32_t out_width,
    int32_t out_height
) {
    assert_true(input != nullptr && output != nullptr);
    assert_true(in_width > 0 && in_height > 0);
    assert_true(out_width > 0 && out_height > 0);
    assert_true(out_width <= IMAGE_DIMENSION_MAX && out_height <= IMAGE_DIMENSION_MAX);
    int32_t i;
    int32_t j;
    uint8_t *in_row;
    uint32_t fraction;
    uint32_t fraction_step;

    fraction_step = static_cast<uint32_t>(in_width * 0x10000 / out_width);
    for (i = 0; i < loop_bound_check(out_height, IMAGE_DIMENSION_MAX); i++, output += out_width) {
        in_row = input + in_width * (i * in_height / out_height);
        fraction = fraction_step >> 1;
        for (j = 0; j < loop_bound_check(out_width, IMAGE_DIMENSION_MAX); j += 4) {
            output[j] = in_row[fraction >> 16];
            fraction += fraction_step;
            output[j + 1] = in_row[fraction >> 16];
            fraction += fraction_step;
            output[j + 2] = in_row[fraction >> 16];
            fraction += fraction_step;
            output[j + 3] = in_row[fraction >> 16];
            fraction += fraction_step;
        }
    }
}

/*
================
gl_mipmap

Operates in place, quartering the size of the texture
================
*/
static void gl_mipmap(uint8_t *input, int32_t width, int32_t height) {
    assert_true(input != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    int32_t i;
    int32_t j;
    uint8_t *output;

    width <<= 2;
    height >>= 1;
    output = input;
    for (i = 0; i < loop_bound_check(height, IMAGE_DIMENSION_MAX); i++, input += width) {
        for (j = 0; j < loop_bound_check(width, IMAGE_DIMENSION_MAX);
             j += 8, output += 4, input += 8) {
            output[0] = (input[0] + input[4] + input[width + 0] + input[width + 4]) >> 2;
            output[1] = (input[1] + input[5] + input[width + 1] + input[width + 5]) >> 2;
            output[2] = (input[2] + input[6] + input[width + 2] + input[width + 6]) >> 2;
            output[3] = (input[3] + input[7] + input[width + 3] + input[width + 7]) >> 2;
        }
    }
}

/*
================
gl_mipmap_8_bit

Mipping for 8 bit textures
================
*/
static void gl_mipmap_8_bit(uint8_t *input, int32_t width, int32_t height) {
    assert_true(input != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    int32_t i;
    int32_t j;
    uint8_t *output;
    uint16_t result;
    uint16_t value;
    uint16_t second;
    uint8_t *pixel_1;
    uint8_t *pixel_2;
    uint8_t *pixel_3;
    uint8_t *pixel_4;

    height >>= 1;
    output = input;
    for (i = 0; i < loop_bound_check(height, IMAGE_DIMENSION_MAX); i++, input += width) {
        for (j = 0; j < loop_bound_check(width, IMAGE_DIMENSION_MAX);
             j += 2, output += 1, input += 2) {
            pixel_1 = reinterpret_cast<uint8_t *>(&draw_8_to_24_table[input[0]]);
            pixel_2 = reinterpret_cast<uint8_t *>(&draw_8_to_24_table[input[1]]);
            pixel_3 = reinterpret_cast<uint8_t *>(&draw_8_to_24_table[input[width + 0]]);
            pixel_4 = reinterpret_cast<uint8_t *>(&draw_8_to_24_table[input[width + 1]]);

            result = (pixel_1[0] + pixel_2[0] + pixel_3[0] + pixel_4[0]);
            result >>= 5;
            value = (pixel_1[1] + pixel_2[1] + pixel_3[1] + pixel_4[1]);
            value >>= 5;
            second = (pixel_1[2] + pixel_2[2] + pixel_3[2] + pixel_4[2]);
            second >>= 5;

            output[0] = draw_15_to_8_table[(result << 0) + (value << 5) + (second << 10)];
        }
    }
}

/*
===============
gl_upload_32
===============
*/
// Rounds the picture size up to a power of two, then applies the picture
// mipmap and size limit cvars.
static void gl_scaled_dimensions_compute(
    int32_t width, int32_t height, int32_t &scaled_width, int32_t &scaled_height
) {
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    for (scaled_width = 1; scaled_width < loop_bound_check(width, IMAGE_DIMENSION_MAX);
         scaled_width <<= 1) {
    }
    for (scaled_height = 1; scaled_height < loop_bound_check(height, IMAGE_DIMENSION_MAX);
         scaled_height <<= 1) {
    }

    scaled_width >>= static_cast<int32_t>(gl_picture_mipmap.value);
    scaled_height >>= static_cast<int32_t>(gl_picture_mipmap.value);

    if (static_cast<float>(scaled_width) > gl_size_max.value) {
        scaled_width = static_cast<int32_t>(gl_size_max.value);
    }
    if (static_cast<float>(scaled_height) > gl_size_max.value) {
        scaled_height = static_cast<int32_t>(gl_size_max.value);
    }
}

// Sets the minification and magnification filters of the bound texture.
static void gl_texture_filters_set(bool mipmap) {
    assert_true(gl_filter_min > 0);
    assert_true(gl_filter_max > 0);
    if (mipmap) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLfloat>(gl_filter_min));
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLfloat>(gl_filter_max));
    } else {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLfloat>(gl_filter_max));
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLfloat>(gl_filter_max));
    }
}

// Uploads the mipmap chain below level 0 of a 32 bit RGBA texture.
static void gl_upload_32_mipmap_levels(
    uint32_t *scaled, int32_t scaled_width, int32_t scaled_height, int32_t samples
) {
    assert_true(scaled != nullptr);
    assert_true(scaled_width > 0 && scaled_height > 0);
    int32_t mipmap_level = 0;
    for (int32_t iteration = 0; loop_iteration_check(
             scaled_width > 1 || scaled_height > 1, iteration, IMAGE_MIPMAP_LEVELS_MAX
         );
         iteration++) {
        gl_mipmap(reinterpret_cast<uint8_t *>(scaled), scaled_width, scaled_height);
        scaled_width >>= 1;
        scaled_height >>= 1;
        if (scaled_width < 1) {
            scaled_width = 1;
        }
        if (scaled_height < 1) {
            scaled_height = 1;
        }
        mipmap_level++;
        glTexImage2D(
            GL_TEXTURE_2D,
            mipmap_level,
            samples,
            scaled_width,
            scaled_height,
            0,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            scaled
        );
    }
}

void gl_upload_32(uint32_t *data, int32_t width, int32_t height, bool mipmap, bool alpha) {
    assert_true(data != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    static uint32_t scaled[1024 * 512]; // [512*256];
    int32_t scaled_width;
    int32_t scaled_height;
    gl_scaled_dimensions_compute(width, height, scaled_width, scaled_height);

    if (static_cast<uint32_t>(scaled_width * scaled_height) > sizeof(scaled) / 4) {
        system_error("GL_LoadTexture: too big");
    }

    assert_true(scaled_width > 0 && scaled_height > 0);
    const int32_t samples = alpha ? gl_alpha_format : gl_solid_format;

    texels += scaled_width * scaled_height;

    if (scaled_width == width && scaled_height == height && !mipmap) {
        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            samples,
            scaled_width,
            scaled_height,
            0,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            data
        );
    } else {
        if (scaled_width == width && scaled_height == height) {
            memory_copy(scaled, data, static_cast<size_t>(width * height * 4));
        } else {
            gl_texture_resample(data, width, height, scaled, scaled_width, scaled_height);
        }

        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            samples,
            scaled_width,
            scaled_height,
            0,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            scaled
        );
        if (mipmap) {
            gl_upload_32_mipmap_levels(scaled, scaled_width, scaled_height, samples);
        }
    }

    gl_texture_filters_set(mipmap);
}

// Uploads the mipmap chain below level 0 of an 8 bit paletted texture.
static void
gl_upload_8_mipmap_levels(uint8_t *scaled, int32_t scaled_width, int32_t scaled_height) {
    assert_true(scaled != nullptr);
    assert_true(scaled_width > 0 && scaled_height > 0);
    int32_t mipmap_level = 0;
    for (int32_t iteration = 0; loop_iteration_check(
             scaled_width > 1 || scaled_height > 1, iteration, IMAGE_MIPMAP_LEVELS_MAX
         );
         iteration++) {
        gl_mipmap_8_bit(scaled, scaled_width, scaled_height);
        scaled_width >>= 1;
        scaled_height >>= 1;
        if (scaled_width < 1) {
            scaled_width = 1;
        }
        if (scaled_height < 1) {
            scaled_height = 1;
        }
        mipmap_level++;
        glTexImage2D(
            GL_TEXTURE_2D,
            mipmap_level,
            GL_COLOR_INDEX8_EXT,
            scaled_width,
            scaled_height,
            0,
            GL_COLOR_INDEX,
            GL_UNSIGNED_BYTE,
            scaled
        );
    }
}

void gl_upload_8_extension(uint8_t *data, int32_t width, int32_t height, bool mipmap) {
    assert_true(data != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    static uint8_t scaled[1024 * 512]; // [512*256];
    int32_t scaled_width;
    int32_t scaled_height;

    gl_scaled_dimensions_compute(width, height, scaled_width, scaled_height);

    if (static_cast<uint32_t>(scaled_width * scaled_height) > sizeof(scaled)) {
        system_error("GL_LoadTexture: too big");
    }

    assert_true(scaled_width > 0 && scaled_height > 0);
    texels += scaled_width * scaled_height;

    if (scaled_width == width && scaled_height == height && !mipmap) {
        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            GL_COLOR_INDEX8_EXT,
            scaled_width,
            scaled_height,
            0,
            GL_COLOR_INDEX,
            GL_UNSIGNED_BYTE,
            data
        );
    } else {
        if (scaled_width == width && scaled_height == height) {
            memory_copy(scaled, data, static_cast<size_t>(width * height));
        } else {
            gl_texture_resample_8_bit(data, width, height, scaled, scaled_width, scaled_height);
        }

        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            GL_COLOR_INDEX8_EXT,
            scaled_width,
            scaled_height,
            0,
            GL_COLOR_INDEX,
            GL_UNSIGNED_BYTE,
            scaled
        );
        if (mipmap) {
            gl_upload_8_mipmap_levels(scaled, scaled_width, scaled_height);
        }
    }

    gl_texture_filters_set(mipmap);
}

/*
===============
gl_upload_8
===============
*/
void gl_upload_8(uint8_t *data, int32_t width, int32_t height, bool mipmap, bool alpha) {
    assert_true(data != nullptr);
    assert_true(width > 0 && width <= IMAGE_DIMENSION_MAX);
    assert_true(height > 0 && height <= IMAGE_DIMENSION_MAX);
    static uint32_t transparent[640 * 480]; // FIXME, temporary
    int32_t i;
    int32_t size;
    bool no_alpha;
    int32_t position;

    size = width * height;
    assert_true(size <= static_cast<int32_t>(sizeof(transparent) / sizeof(transparent[0])));
    // if there are no transparent pixels, make it a 3 component
    // texture even if it was specified as otherwise
    if (alpha) {
        no_alpha = true;
        for (i = 0; i < loop_bound_check(size, IMAGE_PIXELS_MAX); i++) {
            position = data[i];
            if (position == 255) {
                no_alpha = false;
            }
            transparent[i] = draw_8_to_24_table[position];
        }

        if (no_alpha) {
            alpha = false;
        }
    } else {
        if (size & 3) {
            system_error("GL_Upload8: s&3");
        }
        for (i = 0; i < size; i += 4) {
            transparent[i] = draw_8_to_24_table[data[i]];
            transparent[i + 1] = draw_8_to_24_table[data[i + 1]];
            transparent[i + 2] = draw_8_to_24_table[data[i + 2]];
            transparent[i + 3] = draw_8_to_24_table[data[i + 3]];
        }
    }

    if (video_is_8_bit() && !alpha && (data != scrap_texels[0])) {
        gl_upload_8_extension(data, width, height, mipmap);
        return;
    }

    gl_upload_32(transparent, width, height, mipmap, alpha);
}

/*
================
gl_texture_load
================
*/
int32_t gl_texture_load(
    const char *identifier, int32_t width, int32_t height, uint8_t *data, bool mipmap, bool alpha
) {
    assert_true(identifier != nullptr && data != nullptr);
    assert_true(width > 0 && height > 0);
    assert_true(gl_textures_count >= 0 && gl_textures_count < GL_TEXTURES_MAX);
    int32_t i;
    gl_texture_t *gl_texture;

    // see if the texture is allready present
    if (identifier[0]) {
        for (i = 0, gl_texture = gl_textures;
             i < loop_bound_check(gl_textures_count, GL_TEXTURES_MAX);
             i++, gl_texture++) {
            if (!strcmp(identifier, gl_texture->identifier)) {
                if (width != gl_texture->width || height != gl_texture->height) {
                    system_error("GL_LoadTexture: cache mismatch");
                }
                return gl_textures[i].texture_number;
            }
        }
    } else {
        gl_texture = &gl_textures[gl_textures_count];
    }
    gl_textures_count++;

    string_copy(gl_texture->identifier, identifier);
    gl_texture->texture_number = texture_extension_number;
    gl_texture->width = width;
    gl_texture->height = height;
    gl_texture->mipmap = mipmap;

    gl_bind(texture_extension_number);

    gl_upload_8(data, width, height, mipmap, alpha);

    texture_extension_number++;

    assert_true(gl_textures_count <= GL_TEXTURES_MAX);
    return texture_extension_number - 1;
}

/*
================
gl_picture_texture_load
================
*/
int32_t gl_picture_texture_load(quake_picture_t *picture) {
    assert_true(picture != nullptr);
    assert_true(picture->width > 0 && picture->height > 0);
    return gl_texture_load("", picture->width, picture->height, picture->data, false, true);
}

/****************************************/

static GLenum target_old = TEXTURE0_SGIS;

void gl_texture_select(GLenum target) {
    assert_true(target >= TEXTURE0_SGIS && target <= TEXTURE0_SGIS + 1);
    assert_true(target_old >= TEXTURE0_SGIS && target_old <= TEXTURE0_SGIS + 1);
    if (!gl_multitexture_available) {
        return;
    }
    if (target == target_old) {
        return;
    }
    textures_count[target_old - TEXTURE0_SGIS] = texture_current;
    texture_current = textures_count[target - TEXTURE0_SGIS];
    target_old = target;
}
