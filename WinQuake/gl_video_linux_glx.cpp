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
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/vt.h>
#include <stdarg.h>
#include <stdio.h>
#include <signal.h>

#include <dlfcn.h>

#include "quake_definitions.h"
#include "frame_capture.h"
#include "simulator_link.h"

#include <GL/glx.h>

#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <X11/Xatom.h>

constexpr int32_t WARP_WIDTH = 320;
constexpr int32_t WARP_HEIGHT = 200;

static Display *x_display = NULL;
static int32_t screen_number;
static Window x_window;
static GLXContext gl_context = NULL;

constexpr int32_t KEY_MASK = (KeyPressMask | KeyReleaseMask);
constexpr int32_t MOUSE_MASK =
    (ButtonPressMask | ButtonReleaseMask | PointerMotionMask | ButtonMotionMask);
constexpr int32_t X_MASK = (KEY_MASK | MOUSE_MASK | VisibilityChangeMask | StructureNotifyMask);

uint16_t draw_8_to_16_table[256];
uint32_t draw_8_to_24_table[256];
uint8_t draw_15_to_8_table[65536];

static console_variable_t video_mode = {"vid_mode", "0", false};

static bool mouse_avail;
static bool mouse_active;
static int32_t mouse_x, mouse_y;
static int32_t mouse_x_old, mouse_y_old;

static console_variable_t input_mouse = {"in_mouse", "1", false};
static console_variable_t mouse_filter = {"m_filter", "0"};

static int32_t win_x, win_y;

static int32_t screen_width, screen_height;

static Atom window_manager_delete_window;

/*-----------------------------------------------------------------------*/

//int		texture_mode = GL_NEAREST;
//int		texture_mode = GL_NEAREST_MIPMAP_NEAREST;
//int		texture_mode = GL_NEAREST_MIPMAP_LINEAR;
int32_t texture_mode = GL_LINEAR;
//int		texture_mode = GL_LINEAR_MIPMAP_NEAREST;
//int		texture_mode = GL_LINEAR_MIPMAP_LINEAR;

int32_t texture_extension_number = 1;

float gl_depth_min, gl_depth_max;

console_variable_t gl_z_trick = {"gl_ztrick", "1"};

const char *gl_vendor;
const char *gl_renderer;
const char *gl_version;
const char *gl_extensions;

static void (*gl_color_table_extension)(int32_t, int32_t, int32_t, int32_t, int32_t, const void *);

static bool is_8_bit = false;
bool is_permedia = false;
bool gl_multitexture_available = false;

/*-----------------------------------------------------------------------*/

// Returns 0 when the symbol is not in this family.
[[nodiscard]] static int32_t x11_navigation_key_translate(KeySym key_symbol) {
    assert_true(key_symbol <= 0x1FFFFFFF);
    int32_t key = 0;
    switch (key_symbol) {
        case XK_KP_Page_Up:
        case XK_Page_Up:
            key = KEY_PAGE_UP;
            break;

        case XK_KP_Page_Down:
        case XK_Page_Down:
            key = KEY_PAGE_DOWN;
            break;

        case XK_KP_Home:
        case XK_Home:
            key = KEY_HOME;
            break;

        case XK_KP_End:
        case XK_End:
            key = KEY_END;
            break;

        case XK_KP_Left:
        case XK_Left:
            key = KEY_LEFT_ARROW;
            break;

        case XK_KP_Right:
        case XK_Right:
            key = KEY_RIGHT_ARROW;
            break;

        case XK_KP_Down:
        case XK_Down:
            key = KEY_DOWN_ARROW;
            break;

        case XK_KP_Up:
        case XK_Up:
            key = KEY_UP_ARROW;
            break;

        default:
            break;
    }
    assert_true(key >= 0);
    return key;
}

// Returns 0 when the symbol is not in this family.
[[nodiscard]] static int32_t x11_function_key_translate(KeySym key_symbol) {
    assert_true(key_symbol <= 0x1FFFFFFF);
    int32_t key = 0;
    switch (key_symbol) {
        case XK_F1:
            key = KEY_F1;
            break;

        case XK_F2:
            key = KEY_F2;
            break;

        case XK_F3:
            key = KEY_F3;
            break;

        case XK_F4:
            key = KEY_F4;
            break;

        case XK_F5:
            key = KEY_F5;
            break;

        case XK_F6:
            key = KEY_F6;
            break;

        case XK_F7:
            key = KEY_F7;
            break;

        case XK_F8:
            key = KEY_F8;
            break;

        case XK_F9:
            key = KEY_F9;
            break;

        case XK_F10:
            key = KEY_F10;
            break;

        case XK_F11:
            key = KEY_F11;
            break;

        case XK_F12:
            key = KEY_F12;
            break;

        default:
            break;
    }
    assert_true(key >= 0);
    return key;
}

// Returns 0 when the symbol is not in this family.
[[nodiscard]] static int32_t x11_editing_key_translate(KeySym key_symbol) {
    assert_true(key_symbol <= 0x1FFFFFFF);
    int32_t key = 0;
    switch (key_symbol) {
        case XK_Escape:
            key = KEY_ESCAPE;
            break;

        case XK_KP_Enter:
        case XK_Return:
            key = KEY_ENTER;
            break;

        case XK_Tab:
            key = KEY_TAB;
            break;

        case XK_BackSpace:
            key = KEY_BACKSPACE;
            break;

        case XK_KP_Delete:
        case XK_Delete:
            key = KEY_DELETE;
            break;

        case XK_Pause:
            key = KEY_PAUSE;
            break;

        default:
            break;
    }
    assert_true(key >= 0);
    return key;
}

// Returns 0 when the symbol is not in this family.
[[nodiscard]] static int32_t x11_modifier_key_translate(KeySym key_symbol) {
    assert_true(key_symbol <= 0x1FFFFFFF);
    int32_t key = 0;
    switch (key_symbol) {
        case XK_Shift_L:
        case XK_Shift_R:
            key = KEY_SHIFT;
            break;

        case XK_Execute:
        case XK_Control_L:
        case XK_Control_R:
            key = KEY_CONTROL;
            break;

        case XK_Alt_L:
        case XK_Meta_L:
        case XK_Alt_R:
        case XK_Meta_R:
            key = KEY_ALT;
            break;

        case XK_KP_Begin:
            key = '5';
            break;

        case XK_KP_Insert:
        case XK_Insert:
            key = KEY_INSERT;
            break;

        case XK_KP_Multiply:
            key = '*';
            break;
        case XK_KP_Add:
            key = '+';
            break;
        case XK_KP_Subtract:
            key = '-';
            break;
        case XK_KP_Divide:
            key = '/';
            break;

        default:
            break;
    }
    assert_true(key >= 0);
    return key;
}

[[nodiscard]] static int32_t x11_key_translate(XKeyEvent *event) {
    assert_true(event != nullptr);
    assert_true(event->type == KeyPress || event->type == KeyRelease);
    char buffer[64];
    KeySym key_symbol;

    // an X request status is not needed: failures arrive as X error events
    (void)XLookupString(event, buffer, sizeof buffer, &key_symbol, nullptr);

    int32_t key = x11_navigation_key_translate(key_symbol);
    if (key == 0) {
        key = x11_function_key_translate(key_symbol);
    }
    if (key == 0) {
        key = x11_editing_key_translate(key_symbol);
    }
    if (key == 0) {
        key = x11_modifier_key_translate(key_symbol);
    }
    if (key == 0) {
        key = *reinterpret_cast<uint8_t *>(buffer);
        if (key >= 'A' && key <= 'Z') {
            key = key - 'A' + 'a';
        }
    }

    assert_true(key >= 0);
    return key;
}

[[nodiscard]] static Cursor null_cursor_create(Display *display, Window root) {
    assert_true(display != nullptr);
    assert_true(root != None);
    Pixmap cursor_mask;
    XGCValues graphics_context_values;
    GC graphics_context;
    XColor dummy_color;
    Cursor cursor;

    cursor_mask = XCreatePixmap(display, root, 1, 1, 1 /*depth*/);
    graphics_context_values.function = GXclear;
    graphics_context = XCreateGC(display, cursor_mask, GCFunction, &graphics_context_values);
    // an X request status is not needed: failures arrive as X error events
    (void)XFillRectangle(display, cursor_mask, graphics_context, 0, 0, 1, 1);
    dummy_color.pixel = 0;
    dummy_color.red = 0;
    dummy_color.flags = 04;
    cursor =
        XCreatePixmapCursor(display, cursor_mask, cursor_mask, &dummy_color, &dummy_color, 0, 0);
    (void)XFreePixmap(display, cursor_mask);
    (void)XFreeGC(display, graphics_context);
    return cursor;
}

static void install_grabs(void) {
    assert_true(x_display != nullptr);
    assert_true(x_window != 0);
    assert_true(screen_width > 0);
    // inviso cursor
    // an X request status is not needed: failures arrive as X error events
    (void)XDefineCursor(x_display, x_window, null_cursor_create(x_display, x_window));

    // an X request status is not needed: failures arrive as X error events
    (void)XGrabPointer(
        x_display, x_window, True, 0, GrabModeAsync, GrabModeAsync, x_window, None, CurrentTime
    );

    // an X request status is not needed: failures arrive as X error events
    (void)XWarpPointer(x_display, None, x_window, 0, 0, 0, 0, screen_width / 2, screen_height / 2);

    // an X request status is not needed: failures arrive as X error events
    (void)XGrabKeyboard(x_display, x_window, False, GrabModeAsync, GrabModeAsync, CurrentTime);

    mouse_active = true;

    //	XSync(dpy, True);
}

static void uninstall_grabs(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    if (!x_display || !x_window) {
        return;
    }

    // an X request status is not needed: failures arrive as X error events
    (void)XUngrabPointer(x_display, CurrentTime);
    (void)XUngrabKeyboard(x_display, CurrentTime);

    // inviso cursor
    // an X request status is not needed: failures arrive as X error events
    (void)XUndefineCursor(x_display, x_window);

    mouse_active = false;
}

// Maps an X button number to the engine's mouse button offset, or -1.
[[nodiscard]] static int32_t x11_mouse_button_translate(uint32_t button) {
    assert_true(button <= 255);
    int32_t value = -1;
    if (button == 1) {
        value = 0;
    } else if (button == 2) {
        value = 2;
    } else if (button == 3) {
        value = 1;
    }
    assert_true(value >= -1 && value <= 2);
    return value;
}

// Accumulates pointer motion; returns true when the pointer needs warping.
[[nodiscard]] static bool
x11_motion_handle(const XMotionEvent *motion, int32_t *window_center_x, int32_t *window_center_y) {
    assert_true(motion != nullptr);
    assert_true(window_center_x != nullptr && window_center_y != nullptr);
    if (!mouse_active) {
        return false;
    }
    mouse_x += (motion->x - *window_center_x) * 2;
    mouse_y += (motion->y - *window_center_y) * 2;
    *window_center_x = motion->x;
    *window_center_y = motion->y;
    return (mouse_x != 0) || (mouse_y != 0);
}

static void x11_button_handle(const XButtonEvent *button_event, bool down) {
    assert_true(button_event != nullptr);
    assert_true(button_event->type == ButtonPress || button_event->type == ButtonRelease);
    int32_t value = x11_mouse_button_translate(button_event->button);
    if (value >= 0) {
        key_event(KEY_MOUSE_1 + value, down);
    }
}

// Handles one X event; returns true when the pointer needs warping.
[[nodiscard]] static bool
x11_event_handle(XEvent *event, int32_t *window_center_x, int32_t *window_center_y) {
    assert_true(event != nullptr);
    assert_true(window_center_x != nullptr && window_center_y != nullptr);
    bool warp = false;
    switch (event->type) {
        case KeyPress:
        case KeyRelease:
            key_event(x11_key_translate(&event->xkey), event->type == KeyPress);
            break;

        case MotionNotify:
            warp = x11_motion_handle(&event->xmotion, window_center_x, window_center_y);
            break;

        case ButtonPress:
        case ButtonRelease:
            x11_button_handle(&event->xbutton, event->type == ButtonPress);
            break;

        case CreateNotify:
            win_x = event->xcreatewindow.x;
            win_y = event->xcreatewindow.y;
            break;

        case ConfigureNotify:
            win_x = event->xconfigure.x;
            win_y = event->xconfigure.y;
            break;

        case ClientMessage:
            if (static_cast<Atom>(event->xclient.data.l[0]) == window_manager_delete_window) {
                system_quit();
            }
            break;
        default:
            break;
    }
    return warp;
}

static void events_handle(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    bool warp_enabled = false;
    int32_t window_center_x = screen_width / 2;
    int32_t window_center_y = screen_height / 2;

    if (!x_display) {
        return;
    }

    for (int32_t handled = 0;
         loop_iteration_check(XPending(x_display) != 0, handled, INPUT_EVENTS_PER_CALL_MAX);
         handled++) {
        XEvent event;
        // an X request status is not needed: failures arrive as X error events
        (void)XNextEvent(x_display, &event);

        // With a virtual clock (-fixedfps) the run must not depend on the
        // outside world, so input from the X server is discarded.
        if ((static_cast<bool>(system_fixed_frame_time) || simulator_active) &&
            event.type >= KeyPress && event.type <= MotionNotify) {
            continue;
        }

        if (x11_event_handle(&event, &window_center_x, &window_center_y)) {
            warp_enabled = true;
        }
        if (host_error_state.pending) {
            return;
        }
    }

    if (warp_enabled) {
        /* move the mouse to the window center again */
        // an X request status is not needed: failures arrive as X error events
        (void)XWarpPointer(
            x_display, None, x_window, 0, 0, 0, 0, screen_width / 2, screen_height / 2
        );
    }
}

static void input_deactivate_mouse(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    if (!mouse_avail || !x_display || !x_window) {
        return;
    }

    if (mouse_active) {
        uninstall_grabs();
        mouse_active = false;
    }
}

static void input_activate_mouse(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    if (!mouse_avail || !x_display || !x_window) {
        return;
    }

    if (!mouse_active) {
        mouse_x = mouse_y = 0; // don't spazz
        install_grabs();
        mouse_active = true;
    }
}

void video_shutdown(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    assert_true(x_window == 0 || x_display != nullptr);
    frame_capture_shutdown();
    if (!gl_context || !x_display) {
        return;
    }
    input_deactivate_mouse();
    if (x_display) {
        if (gl_context) {
            glXDestroyContext(x_display, gl_context);
        }
        if (x_window) {
            // an X request status is not needed: failures arrive as X error events
            (void)XDestroyWindow(x_display, x_window);
        }
        // an X request status is not needed: failures arrive as X error events
        (void)XCloseDisplay(x_display);
    }
    x_display = NULL;
    x_window = 0;
    gl_context = NULL;
}

[[noreturn]] static void signal_handler(int32_t signal_number) {
    assert_true(signal_number > 0);
    assert_true(signal_number < NSIG);
    (void)printf("Received signal %d, exiting...\n", signal_number); // exiting next anyway
    system_quit();
}

static void signal_handler_install(int32_t signal_number) {
    assert_true(signal_number > 0);
    assert_true(signal_number < NSIG);

    if (signal(signal_number, signal_handler) == SIG_ERR) {
        console_printf("Could not trap signal %d\n", signal_number);
    }
}

static void signal_handlers_initialize(void) {
    assert_true(x_display != nullptr);
    assert_true(!mouse_active);
    signal_handler_install(SIGHUP);
    signal_handler_install(SIGINT);
    signal_handler_install(SIGQUIT);
    signal_handler_install(SIGILL);
    signal_handler_install(SIGTRAP);
    signal_handler_install(SIGIOT);
    signal_handler_install(SIGBUS);
    signal_handler_install(SIGFPE);
    signal_handler_install(SIGSEGV);
    signal_handler_install(SIGTERM);
}

void video_shift_palette(uint8_t * /* p */) {
    assert_true(draw_8_to_24_table[255] <= 0xffffff);
    assert_true(screen_width >= 0);
    //	video_palette_set(p);
}

void video_palette_set(uint8_t *palette) {
    assert_true(palette != nullptr);
    uint8_t *palette_2;
    uint32_t result;
    uint32_t green;
    uint32_t value_1;
    uint32_t value_2;
    int32_t red_1;
    int32_t green_1;
    int32_t byte_1;
    int32_t k;
    uint16_t i;
    uint32_t *table;
    int32_t distance;
    int32_t best_distance;

    //
    // 8 8 8 encoding
    //
    palette_2 = palette;
    table = draw_8_to_24_table;
    for (i = 0; i < 256; i++) {
        result = palette_2[0];
        green = palette_2[1];
        value_1 = palette_2[2];
        palette_2 += 3;

        value_2 =
            (static_cast<uint32_t>(255 << 24)) + (result << 0) + (green << 8) + (value_1 << 16);
        *table++ = value_2;
    }
    draw_8_to_24_table[255] &= 0xffffff;               // 255 is transparent
    assert_true((draw_8_to_24_table[0] >> 24) == 255); // every other entry is opaque

    for (i = 0; i < (1 << 15); i++) {
        /* Maps
		000000000000000
		000000000011111 = Red  = 0x1F
		000001111100000 = Blue = 0x03E0
		111110000000000 = Grn  = 0x7C00
		*/
        result = static_cast<uint32_t>(((i & 0x1F) << 3) + 4);
        green = ((i & 0x03E0) >> 2) + 4;
        value_1 = ((i & 0x7C00) >> 7) + 4;
        palette_2 = reinterpret_cast<uint8_t *>(draw_8_to_24_table);
        for (value_2 = 0, k = 0, best_distance = 10000 * 10000; value_2 < 256;
             value_2++, palette_2 += 4) {
            red_1 = static_cast<int32_t>(result) - static_cast<int32_t>(palette_2[0]);
            green_1 = static_cast<int32_t>(green) - static_cast<int32_t>(palette_2[1]);
            byte_1 = static_cast<int32_t>(value_1) - static_cast<int32_t>(palette_2[2]);
            distance = (red_1 * red_1) + (green_1 * green_1) + (byte_1 * byte_1);
            if (distance < best_distance) {
                k = static_cast<int32_t>(value_2);
                best_distance = distance;
            }
        }
        draw_15_to_8_table[i] = static_cast<uint8_t>(k);
    }
}

static void multi_texture_extensions_check(void) {
    assert_true(gl_extensions != nullptr);
    assert_true(!gl_multitexture_available);
    void *projection_object;

    if (strstr(gl_extensions, "GL_SGIS_multitexture ") && !argument_find("-nomtex")) {
        console_printf("Found GL_SGIS_multitexture...\n");

        projection_object = dlopen(NULL, RTLD_LAZY);
        if (projection_object == NULL) {
            console_printf("Unable to open symbol list for main program.\n");
            return;
        }

        gl_multitexture_coordinate_2f_sgis =
            reinterpret_cast<gl_multitexture_coordinate_function_t>(
                dlsym(projection_object, "glMTexCoord2fSGIS")
            );
        gl_select_texture_sgis = reinterpret_cast<gl_select_texture_function_t>(
            dlsym(projection_object, "glSelectTextureSGIS")
        );

        if (gl_multitexture_coordinate_2f_sgis && gl_select_texture_sgis) {
            console_printf("Multitexture extensions found.\n");
            gl_multitexture_available = true;
        } else {
            console_printf("Symbol not found, disabled.\n");
        }

        // the symbol table handle of the program is released; a failure leaves it open

        (void)dlclose(projection_object);
    }
}

/*
===============
gl_initialize
===============
*/
static void gl_initialize(void) {
    assert_true(x_display != nullptr);
    assert_true(gl_context != nullptr);
    gl_vendor = reinterpret_cast<const char *>(glGetString(GL_VENDOR));
    console_printf("GL_VENDOR: %s\n", gl_vendor);
    gl_renderer = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    console_printf("GL_RENDERER: %s\n", gl_renderer);

    gl_version = reinterpret_cast<const char *>(glGetString(GL_VERSION));
    console_printf("GL_VERSION: %s\n", gl_version);
    gl_extensions = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
    console_printf("GL_EXTENSIONS: %s\n", gl_extensions);

    //	console_printf ("%s %s\n", gl_renderer, gl_version);

    multi_texture_extensions_check();

    glClearColor(1, 0, 0, 0);
    glCullFace(GL_FRONT);
    glEnable(GL_TEXTURE_2D);

    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, static_cast<GLclampf>(0.666));

    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glShadeModel(GL_FLAT);

    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    //	glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

/*
=================
gl_rendering_begin

=================
*/
void gl_rendering_begin(int32_t *x, int32_t *y, int32_t *width, int32_t *height) {
    assert_true(x != nullptr);
    assert_true(y != nullptr);
    assert_true(width != nullptr);
    assert_true(height != nullptr);

    *x = *y = 0;
    *width = screen_width;
    *height = screen_height;

    //	glViewport (*x, *y, *width, *height);
}

void gl_rendering_end(void) {
    assert_true(x_display != nullptr);
    assert_true(x_window != 0);
    frame_capture_take(host_frame_count);
    glFlush();
    glXSwapBuffers(x_display, x_window);
}

[[nodiscard]] bool video_is_8_bit(void) {
    assert_true(!is_8_bit || gl_extensions != nullptr);
    assert_true(!is_8_bit || gl_color_table_extension != nullptr);
    return is_8_bit;
}

static void video_palette_8_bit_initialize(void) {
    assert_true(gl_extensions != nullptr);
    assert_true(!is_8_bit);
    // Check for 8bit Extensions and initialize them.
    int32_t i;
    void *projection_object;

    projection_object = dlopen(NULL, RTLD_LAZY);
    if (projection_object == NULL) {
        console_printf("Unable to open symbol list for main program.\n");
        return;
    }

    bool palette_extension_found = false;
    if (strstr(gl_extensions, "GL_EXT_shared_texture_palette")) {
        gl_color_table_extension =
            reinterpret_cast<void (*)(int32_t, int32_t, int32_t, int32_t, int32_t, const void *)>(
                dlsym(projection_object, "glColorTableEXT")
            );
        palette_extension_found = gl_color_table_extension != NULL;
    }
    if (palette_extension_found) {
        char the_palette[256 * 3];
        char *old_palette;
        char *new_palette;

        console_printf_safe("8-bit GL extensions enabled.\n");
        glEnable(GL_SHARED_TEXTURE_PALETTE_EXT);
        old_palette = reinterpret_cast<char *>(draw_8_to_24_table);
        new_palette = the_palette;
        for (i = 0; i < 256; i++) {
            *new_palette++ = *old_palette++;
            *new_palette++ = *old_palette++;
            *new_palette++ = *old_palette++;
            old_palette++;
        }
        gl_color_table_extension(
            GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGB, 256, GL_RGB, GL_UNSIGNED_BYTE, the_palette
        );
        is_8_bit = true;
    }

    // the symbol table handle of the program is released; a failure leaves it open

    (void)dlclose(projection_object);
}

static void video_console_size_parse(void) {
    assert_true(command_line_argument_count >= 0);
    assert_true(command_line_argument_count <= array_count(command_line_argument_values));
    int32_t i;
    i = argument_find("-conwidth");
    if (i != 0) {
        video.console_width =
            static_cast<uint32_t>(string_to_integer(command_line_argument_values[i + 1]));
    } else {
        video.console_width = 640;
    }

    video.console_width &= 0xfff8; // make it a multiple of eight

    if (video.console_width < 320) {
        video.console_width = 320;
    }

    // pick a conheight that matches with correct aspect
    video.console_height = video.console_width * 3 / 4;

    i = argument_find("-conheight");
    if (i != 0) {
        video.console_height =
            static_cast<uint32_t>(string_to_integer(command_line_argument_values[i + 1]));
    }
    if (video.console_height < 200) {
        video.console_height = 200;
    }

    assert_true(video.console_width >= 320);
}

static void x11_window_hints_set(void) {
    assert_true(x_display != nullptr);
    assert_true(x_window != None);
    // Ask the window manager for keyboard focus.
    XWMHints *window_manager_hints = XAllocWMHints();
    if (window_manager_hints) {
        window_manager_hints->flags = InputHint;
        window_manager_hints->input = True;
        // an X request status is not needed: failures arrive as X error events
        (void)XSetWMHints(x_display, x_window, window_manager_hints);
        (void)XFree(window_manager_hints);
    }
}

static void x11_window_full_screen_request(void) {
    assert_true(x_display != nullptr);
    assert_true(x_window != None);
    Atom window_manager_state = XInternAtom(x_display, "_NET_WM_STATE", False);
    Atom window_manager_full_screen = XInternAtom(x_display, "_NET_WM_STATE_FULLSCREEN", False);
    // an X request status is not needed: failures arrive as X error events
    (void)XChangeProperty(
        x_display,
        x_window,
        window_manager_state,
        XA_ATOM,
        32,
        PropModeReplace,
        reinterpret_cast<uint8_t *>(&window_manager_full_screen),
        1
    );
}

static void x11_window_open(
    XVisualInfo *visibility_info, Window root, int32_t width, int32_t height, bool full_screen
) {
    assert_true(visibility_info != nullptr);
    assert_true(x_display != nullptr);
    assert_true(width > 0 && height > 0);
    /* window attributes */
    XSetWindowAttributes window_attributes;
    window_attributes.background_pixel = 0;
    window_attributes.border_pixel = 0;
    window_attributes.colormap =
        XCreateColormap(x_display, root, visibility_info->visual, AllocNone);
    window_attributes.event_mask = X_MASK;
    uint32_t mask = CWBackPixel | CWBorderPixel | CWColormap | CWEventMask;

    x_window = XCreateWindow(
        x_display,
        root,
        0,
        0,
        static_cast<uint32_t>(width),
        static_cast<uint32_t>(height),
        0,
        visibility_info->depth,
        InputOutput,
        visibility_info->visual,
        mask,
        &window_attributes
    );

    // an X request status is not needed: failures arrive as X error events
    (void)XStoreName(x_display, x_window, "Quake");

    x11_window_hints_set();

    window_manager_delete_window = XInternAtom(x_display, "WM_DELETE_WINDOW", False);
    // an X request status is not needed: failures arrive as X error events
    (void)XSetWMProtocols(x_display, x_window, &window_manager_delete_window, 1);

    if (full_screen) {
        x11_window_full_screen_request();
    }

    // an X request status is not needed: failures arrive as X error events
    (void)XMapWindow(x_display, x_window);

    // an X request status is not needed: failures arrive as X error events
    (void)XFlush(x_display);
}

// Opens the display and creates and maps the window; returns the chosen visual.
// A fullscreen request without an explicit size takes the display's size.
[[nodiscard]] static XVisualInfo *
x11_window_create(int32_t *width, int32_t *height, bool full_screen) {
    assert_true(width != nullptr && height != nullptr);
    assert_true(*width > 0 && *height > 0);
    int32_t visual_attributes[] = {
        GLX_RGBA,
        GLX_RED_SIZE,
        1,
        GLX_GREEN_SIZE,
        1,
        GLX_BLUE_SIZE,
        1,
        GLX_DOUBLEBUFFER,
        GLX_DEPTH_SIZE,
        1,
        None
    };
    x_display = XOpenDisplay(NULL);
    if (!x_display) {
        (void)fprintf(stderr, "Error couldn't open the X display\n"); // the process exits next
        exit(1);
    }

    screen_number = DefaultScreen(x_display);
    Window root = RootWindow(x_display, screen_number);

    XVisualInfo *visibility_info = glXChooseVisual(x_display, screen_number, visual_attributes);
    if (!visibility_info) {
        (void)fprintf(
            stderr, "qkHack: Error couldn't get an RGB, Double-buffered, Depth visual\n"
        ); // the process exits next
        exit(1);
    }

    // Fullscreen is requested from the window manager (EWMH) at the
    // display's native resolution, unless a size was given explicitly.
    if (full_screen) {
        if (!argument_find("-width")) {
            *width = DisplayWidth(x_display, screen_number);
        }
        if (!argument_find("-height")) {
            *height = DisplayHeight(x_display, screen_number);
        }
    }

    x11_window_open(visibility_info, root, *width, *height, full_screen);

    return visibility_info;
}

static void video_dimensions_set(int32_t width, int32_t height) {
    assert_true(width > 0 && height > 0);
    assert_true(video.console_width >= 320);
    if (video.console_height > static_cast<uint32_t>(height)) {
        video.console_height = static_cast<uint32_t>(height);
    }
    if (video.console_width > static_cast<uint32_t>(width)) {
        video.console_width = static_cast<uint32_t>(width);
    }
    video.width = video.console_width;
    video.height = video.console_height;

    video.aspect = static_cast<float>(
        (static_cast<double>(static_cast<float>(video.height) / static_cast<float>(video.width))) *
        (320.0 / 240.0)
    );
    video.pages_count = 2;

    assert_true(video.width > 0 && video.height > 0);
}

static void video_state_initialize(void) {
    assert_true(host_color_map != nullptr);
    assert_true(x_display == nullptr);
    console_variable_register(&video_mode);
    console_variable_register(&input_mouse);
    console_variable_register(&mouse_filter);
    console_variable_register(&gl_z_trick);

    video.warp_width_max = WARP_WIDTH;
    video.warp_height_max = WARP_HEIGHT;
    video.color_map = host_color_map;
    video.fullbright =
        256 - endian_little_long(*(reinterpret_cast<int32_t *>(video.color_map) + 2048));
}

static void video_directory_make(void) {
    assert_true(file_game_directory[0] != '\0');
    assert_true(strlen(file_game_directory) < sizeof(file_game_directory));
    char gl_direction[OPERATING_SYSTEM_PATH_MAX];
    // a path longer than the buffer is cut; the directory is then not made where expected
    (void)snprintf(gl_direction, sizeof(gl_direction), "%s/glquake", file_game_directory);
    system_directory_make(gl_direction);
}

void video_initialize(uint8_t *palette) {
    assert_true(palette != nullptr);
    assert_true(host_color_map != nullptr);
    int32_t width = 640;
    int32_t height = 480;

    video_state_initialize();

    // interpret command-line params

    // set vid parameters
    bool full_screen = argument_find("-fullscreen") != 0;

    int32_t i = argument_find("-width");
    if (i != 0) {
        assert_true((i + 1) >= 0);
        assert_true((i + 1) < array_count(command_line_argument_values));
        width = string_decimal_to_integer(command_line_argument_values[i + 1]);
    }

    i = argument_find("-height");
    if (i != 0) {
        height = string_decimal_to_integer(command_line_argument_values[i + 1]);
    }

    video_console_size_parse();

    XVisualInfo *visibility_info = x11_window_create(&width, &height, full_screen);

    gl_context = glXCreateContext(x_display, visibility_info, NULL, True);

    // an X request status is not needed: failures arrive as X error events
    (void)glXMakeCurrent(x_display, x_window, gl_context);

    screen_width = width;
    screen_height = height;

    video_dimensions_set(width, height);

    signal_handlers_initialize(); // trap evil signals

    gl_initialize();

    video_directory_make();

    video_palette_set(palette);

    // Check for 8-bit paletted texture extensions and initialize them.
    video_palette_8_bit_initialize();

    frame_capture_initialize(
        command_line_argument_count, command_line_argument_values, screen_width, screen_height
    );

    console_printf_safe("Video mode %dx%d initialized.\n", width, height);

    video.recalculate_refresh_definition = 1; // force a surface cache flush
}

void system_key_events_send(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    simulator_input_pump();
    events_handle();
}

void input_initialize(void) {
    assert_true(!mouse_active);
    assert_true(!mouse_avail);
    mouse_avail = (argument_find("-nomouse") == 0);
}

void input_shutdown(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
}

/*
===========
input_commands_process
===========
*/
void input_commands_process(void) {
    assert_true(!mouse_active || x_display != nullptr);
    assert_true(!mouse_active || mouse_avail);
    if (!x_display || !x_window) {
        return;
    }

    if (key_destination == KEY_DESTINATION_GAME) {
        input_activate_mouse();
    } else {
        input_deactivate_mouse();
    }
}

/*
===========
input_move
===========
*/
// Mouse movement supplied by the simulator.
void input_mouse_simulate(int32_t delta_x, int32_t delta_y) {
    assert_true(simulator_active);
    assert_true(!mouse_active || mouse_avail);
    mouse_x += delta_x;
    mouse_y += delta_y;
}

static void input_mouse_move(user_command_t *command) {
    assert_true(!mouse_active || mouse_avail);
    assert_true(command != nullptr);

    if (!mouse_avail && !simulator_active) {
        return;
    }

    if (static_cast<bool>(mouse_filter.value)) {
        mouse_x = static_cast<int32_t>((mouse_x + mouse_x_old) * 0.5);
        mouse_y = static_cast<int32_t>((mouse_y + mouse_y_old) * 0.5);
    }
    mouse_x_old = mouse_x;
    mouse_y_old = mouse_y;

    mouse_x = static_cast<int32_t>(static_cast<float>(mouse_x) * (sensitivity.value));
    mouse_y = static_cast<int32_t>(static_cast<float>(mouse_y) * (sensitivity.value));

    // add mouse X/Y movement to cmd
    if ((input_strafe.state & 1) ||
        (static_cast<bool>(look_strafe.value) && (input_mouse_look.state & 1))) {
        command->side_move += mouse_side.value * static_cast<float>(mouse_x);
    } else {
        client_state.view_angles[ANGLE_YAW] -= mouse_yaw.value * static_cast<float>(mouse_x);
    }

    if (input_mouse_look.state & 1) {
        view_pitch_drift_stop();
    }

    if ((input_mouse_look.state & 1) && !(input_strafe.state & 1)) {
        client_state.view_angles[ANGLE_PITCH] += mouse_pitch.value * static_cast<float>(mouse_y);
        if (client_state.view_angles[ANGLE_PITCH] > 80) {
            client_state.view_angles[ANGLE_PITCH] = 80;
        }
        if (client_state.view_angles[ANGLE_PITCH] < -70) {
            client_state.view_angles[ANGLE_PITCH] = -70;
        }
    } else {
        if ((input_strafe.state & 1) && noclip_angle_hack) {
            command->up_move -= mouse_forward.value * static_cast<float>(mouse_y);
        } else {
            command->forward_move -= mouse_forward.value * static_cast<float>(mouse_y);
        }
    }
    mouse_x = mouse_y = 0;
}

void input_move(user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(screen_width >= 0);
    input_mouse_move(command);
}
