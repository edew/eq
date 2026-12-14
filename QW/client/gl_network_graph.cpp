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
// gl_network_graph.cpp

#include "quake_definitions.h"
#include "loop_bound.h"

int32_t network_graph_texture; // netgraph texture

constexpr int32_t NETWORK_GRAPH_HEIGHT = 32;

static uint8_t network_graph_texels[NETWORK_GRAPH_HEIGHT][NETWORK_TIMINGS];

static void render_line_graph(int32_t x, int32_t handle) {
    assert_true(x >= 0 && x < NETWORK_TIMINGS);
    assert_true(handle >= 0);
    int32_t i;
    int32_t size;
    int32_t color;

    size = NETWORK_GRAPH_HEIGHT;

    if (handle == 10000) {
        color = 0x6f; // yellow
    } else if (handle == 9999) {
        color = 0x4f; // red
    } else if (handle == 9998) {
        color = 0xd0; // blue
    } else {
        color = 0xfe; // white
    }

    if (handle > size) {
        handle = size;
    }

    for (i = 0; i < loop_bound_check(handle, NETWORK_GRAPH_HEIGHT); i++) {
        if (i & 1) {
            network_graph_texels[NETWORK_GRAPH_HEIGHT - i - 1][x] = 0xff;
        } else {
            network_graph_texels[NETWORK_GRAPH_HEIGHT - i - 1][x] = static_cast<uint8_t>(color);
        }
    }

    for (; i < loop_bound_check(size, NETWORK_GRAPH_HEIGHT); i++) {
        network_graph_texels[NETWORK_GRAPH_HEIGHT - i - 1][x] = static_cast<uint8_t>(0xff);
    }
}

// Upload the graph pixels as a texture and draw it as a quad at row y.
static void render_network_graph_quad_draw(int32_t y, const uint32_t *pixels) {
    assert_true(pixels != nullptr);
    assert_true(network_graph_texture > 0);
    gl_bind(network_graph_texture);

    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        gl_alpha_format,
        NETWORK_TIMINGS,
        NETWORK_GRAPH_HEIGHT,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        pixels
    );

    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    const int32_t x = 8;
    glColor3f(1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
    glTexCoord2f(1, 0);
    glVertex2f(static_cast<GLfloat>(x + NETWORK_TIMINGS), static_cast<GLfloat>(y));
    glTexCoord2f(1, 1);
    glVertex2f(
        static_cast<GLfloat>(x + NETWORK_TIMINGS), static_cast<GLfloat>(y + NETWORK_GRAPH_HEIGHT)
    );
    glTexCoord2f(0, 1);
    glVertex2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y + NETWORK_GRAPH_HEIGHT));
    glEnd();
}

/*
==============
render_network_graph_draw
==============
*/
void render_network_graph_draw(void) {
    assert_true(network_graph_texture > 0);
    assert_true(client_static.network_channel.outgoing_sequence >= 0);
    uint32_t network_graph_pixels[NETWORK_GRAPH_HEIGHT][NETWORK_TIMINGS];

    const int32_t lost = client_network_calculate();
    for (int32_t first = 0; first < NETWORK_TIMINGS; first++) {
        const int32_t i =
            (client_static.network_channel.outgoing_sequence - first) & NETWORK_TIMINGS_MASK;
        render_line_graph(NETWORK_TIMINGS - 1 - first, packet_latency[i]);
    }

    // now load the netgraph texture into gl and draw it
    for (int32_t row = 0; row < NETWORK_GRAPH_HEIGHT; row++) {
        for (int32_t column = 0; column < NETWORK_TIMINGS; column++) {
            network_graph_pixels[row][column] =
                draw_8_to_24_table[network_graph_texels[row][column]];
        }
    }

    assert_true(lost >= 0 && lost <= 100);
    assert_true(video.width >= 320);
    const int32_t x = static_cast<int32_t>(-((video.width - 320) >> 1));
    int32_t y = static_cast<int32_t>(
        video.height - static_cast<uint32_t>(status_bar_lines) - 24 - NETWORK_GRAPH_HEIGHT - 1
    );

    menu_text_box_draw(x, y, NETWORK_TIMINGS / 8, NETWORK_GRAPH_HEIGHT / 8 + 1);
    y += 8;

    char text[80];
    string_format(text, "%3i%% packet loss", lost);
    draw_string(8, y, text);
    y += 8;

    render_network_graph_quad_draw(y, &network_graph_pixels[0][0]);
}
