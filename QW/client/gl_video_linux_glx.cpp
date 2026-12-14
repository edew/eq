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

#include "quake_definitions.h"
#include "loop_bound.h"
#include "frame_capture.h"
#include "simulator_link.h"

#include <GL/glx.h>

#include <X11/keysym.h>
#include <X11/cursorfont.h>

constexpr int32_t WARP_WIDTH = 320;
constexpr int32_t WARP_HEIGHT = 200;

static Display *x_display = NULL;
static Window win;
static GLXContext gl_context = NULL;

static float windowed_mouse_old = 0;

// long, because Xlib's event masks and XSelectInput take a long
constexpr int32_t KEY_MASK = KeyPressMask | KeyReleaseMask;
constexpr int32_t MOUSE_MASK = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;

constexpr int32_t X_MASK = KEY_MASK | MOUSE_MASK | VisibilityChangeMask;

uint16_t draw_8_to_16_table[256];
uint32_t draw_8_to_24_table[256];
uint8_t draw_15_to_8_table[65536];

console_variable_t windowed_mouse = {"_windowed_mouse", "0", true};
static console_variable_t video_mode = {"vid_mode", "0", false};

static float mouse_x, mouse_y;
static float mouse_x_old, mouse_y_old;

static console_variable_t mouse_filter = {"m_filter", "0"};

static int32_t screen_width, screen_height;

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

static bool is_8_bit = false;
bool gl_multitexture_available = false;

/*-----------------------------------------------------------------------*/

// Translates the cursor and paging keys.  Returns 0 for any other key.
[[nodiscard]] static int32_t x11_navigation_key_translate(KeySym key_symbol) {
    assert_true(key_symbol != XK_VoidSymbol);
    assert_true(key_symbol <= 0x1008FFFFUL); // the highest X11 key symbol
    switch (key_symbol) {
        case XK_KP_Page_Up:
        case XK_Page_Up:
            return KEY_PAGE_UP;
        case XK_KP_Page_Down:
        case XK_Page_Down:
            return KEY_PAGE_DOWN;
        case XK_KP_Home:
        case XK_Home:
            return KEY_HOME;
        case XK_KP_End:
        case XK_End:
            return KEY_END;
        case XK_KP_Left:
        case XK_Left:
            return KEY_LEFT_ARROW;
        case XK_KP_Right:
        case XK_Right:
            return KEY_RIGHT_ARROW;
        case XK_KP_Down:
        case XK_Down:
            return KEY_DOWN_ARROW;
        case XK_KP_Up:
        case XK_Up:
            return KEY_UP_ARROW;
        default:
            return 0;
    }
}

// Translates the function keys.  Returns 0 for any other key.
[[nodiscard]] static int32_t x11_function_key_translate(KeySym key_symbol) {
    assert_true(key_symbol != XK_VoidSymbol);
    assert_true(key_symbol <= 0x1008FFFFUL); // the highest X11 key symbol
    switch (key_symbol) {
        case XK_F1:
            return KEY_F1;
        case XK_F2:
            return KEY_F2;
        case XK_F3:
            return KEY_F3;
        case XK_F4:
            return KEY_F4;
        case XK_F5:
            return KEY_F5;
        case XK_F6:
            return KEY_F6;
        case XK_F7:
            return KEY_F7;
        case XK_F8:
            return KEY_F8;
        case XK_F9:
            return KEY_F9;
        case XK_F10:
            return KEY_F10;
        case XK_F11:
            return KEY_F11;
        case XK_F12:
            return KEY_F12;
        default:
            return 0;
    }
}

// Translates the editing, modifier and keypad operator keys.  Returns 0 for
// any other key.
[[nodiscard]] static int32_t x11_special_key_translate(KeySym key_symbol) {
    assert_true(key_symbol != XK_VoidSymbol);
    assert_true(key_symbol <= 0x1008FFFFUL); // the highest X11 key symbol
    switch (key_symbol) {
        case XK_Escape:
            return KEY_ESCAPE;
        case XK_KP_Enter:
        case XK_Return:
            return KEY_ENTER;
        case XK_Tab:
            return KEY_TAB;
        case XK_BackSpace:
            return KEY_BACKSPACE;
        case XK_KP_Delete:
        case XK_Delete:
            return KEY_DELETE;
        case XK_Pause:
            return KEY_PAUSE;
        case XK_Shift_L:
        case XK_Shift_R:
            return KEY_SHIFT;
        case XK_Execute:
        case XK_Control_L:
        case XK_Control_R:
            return KEY_CONTROL;
        case XK_Alt_L:
        case XK_Meta_L:
        case XK_Alt_R:
        case XK_Meta_R:
            return KEY_ALT;
        case XK_KP_Begin:
            return '5';
        case XK_KP_Insert:
        case XK_Insert:
            return KEY_INSERT;
        case XK_KP_Multiply:
            return '*';
        case XK_KP_Add:
            return '+';
        case XK_KP_Subtract:
            return '-';
        case XK_KP_Divide:
            return '/';
        default:
            return 0;
    }
}

[[nodiscard]] static int32_t x11_key_translate(XKeyEvent *event) {
    assert_true(event != nullptr);
    assert_true(event->type == KeyPress || event->type == KeyRelease);
    KeySym key_symbol;

    // Xlib's return value carries no information here; failures reach the X error handler.
    char buffer[64];
    (void)XLookupString(event, buffer, sizeof buffer, &key_symbol, nullptr);

    int32_t key = x11_navigation_key_translate(key_symbol);
    if (key == 0) {
        key = x11_function_key_translate(key_symbol);
    }
    if (key == 0) {
        key = x11_special_key_translate(key_symbol);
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

static void install_grabs(void) {
    assert_true(x_display != nullptr);
    assert_true(video.width > 0 && video.height > 0);
    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XGrabPointer(
        x_display, win, True, 0, GrabModeAsync, GrabModeAsync, win, None, CurrentTime
    );

    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XWarpPointer(
        x_display,
        None,
        win,
        0,
        0,
        0,
        0,
        static_cast<int>(video.width / 2),
        static_cast<int>(video.height / 2)
    );

    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XGrabKeyboard(x_display, win, False, GrabModeAsync, GrabModeAsync, CurrentTime);

    //	XSync(dpy, True);
}

static void uninstall_grabs(void) {
    assert_true(x_display != nullptr);
    assert_true(win != 0);
    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XUngrabPointer(x_display, CurrentTime);
    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XUngrabKeyboard(x_display, CurrentTime);

    //	XSync(dpy, True);
}

// Sends a key event for an X mouse button.  Buttons 2 and 3 are swapped.
static void x11_mouse_button_event(uint32_t button, bool down) {
    assert_true(button <= 255);
    assert_true(KEY_MOUSE_1 > 0);
    int32_t second = -1;
    if (button == 1) {
        second = 0;
    } else if (button == 2) {
        second = 2;
    } else if (button == 3) {
        second = 1;
    }
    if (second >= 0) {
        key_event(KEY_MOUSE_1 + second, down);
    }
}

// Turns pointer motion into mouse deltas and recenters the pointer.
static void x11_pointer_motion(const XMotionEvent *motion) {
    assert_true(motion != nullptr);
    assert_true(x_display != nullptr);
    if (static_cast<bool>(windowed_mouse.value)) {
        mouse_x = static_cast<float>(motion->x - static_cast<int32_t>(video.width / 2));
        mouse_y = static_cast<float>(motion->y - static_cast<int32_t>(video.height / 2));

        /* move the mouse to the window center again */
        // Xlib's return value carries no information here; failures reach the X error handler.
        (void)XSelectInput(x_display, win, X_MASK & ~PointerMotionMask);
        // Xlib's return value carries no information here; failures reach the X error handler.
        (void)XWarpPointer(
            x_display,
            None,
            win,
            0,
            0,
            0,
            0,
            static_cast<int>((video.width / 2)),
            static_cast<int>((video.height / 2))
        );
        // Xlib's return value carries no information here; failures reach the X error handler.
        (void)XSelectInput(x_display, win, X_MASK);
    }
}

static void event_get(void) {
    assert_true(x_display == nullptr || win != 0);
    assert_true(screen_width >= 0 && screen_height >= 0);
    XEvent event;

    if (!x_display) {
        return;
    }

    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XNextEvent(x_display, &event);

    // under the simulator, input comes only from the simulator
    if (simulator_active && event.type >= KeyPress && event.type <= MotionNotify) {
        return;
    }

    switch (event.type) {
        case KeyPress:
        case KeyRelease:
            key_event(x11_key_translate(&event.xkey), event.type == KeyPress);
            break;

        case MotionNotify:
            x11_pointer_motion(&event.xmotion);
            break;

        case ButtonPress:
            x11_mouse_button_event(event.xbutton.button, true);
            break;

        case ButtonRelease:
            x11_mouse_button_event(event.xbutton.button, false);
            break;
        default:
            break;
    }

    if (!float_is_exactly(windowed_mouse_old, windowed_mouse.value)) {
        windowed_mouse_old = windowed_mouse.value;

        if (!static_cast<bool>(windowed_mouse.value)) {
            /* ungrab the pointer */
            uninstall_grabs();
        } else {
            /* grab the pointer */
            install_grabs();
        }
    }
}

void video_shutdown(void) {
    assert_true(screen_width >= 0 && screen_height >= 0);
    assert_true(gl_context == nullptr || x_display != nullptr);
    frame_capture_shutdown();
    if (!gl_context) {
        return;
    }

    glXDestroyContext(x_display, gl_context);
}

[[noreturn]] static void signal_handler(int32_t signal) {
    assert_true(signal > 0 && signal < NSIG);
    assert_true(signal != SIGKILL && signal != SIGSTOP);
    // a failed diagnostic print has no recovery: the terminal is gone.
    (void)printf("Received signal %d, exiting...\n", signal);
    system_quit();
}

static void signal_handlers_initialize(void) {
    assert_true(x_display != nullptr);
    assert_true(gl_context != nullptr);
    signal_handler_install(SIGHUP, signal_handler);
    signal_handler_install(SIGINT, signal_handler);
    signal_handler_install(SIGQUIT, signal_handler);
    signal_handler_install(SIGILL, signal_handler);
    signal_handler_install(SIGTRAP, signal_handler);
    signal_handler_install(SIGIOT, signal_handler);
    signal_handler_install(SIGBUS, signal_handler);
    signal_handler_install(SIGFPE, signal_handler);
    signal_handler_install(SIGSEGV, signal_handler);
    signal_handler_install(SIGTERM, signal_handler);
}

void video_shift_palette(const uint8_t *palette) {
    assert_true(palette != nullptr);
    assert_true(x_display == nullptr || win != 0);
    //	video_palette_set(p);
}

// Builds the 15 bit to 8 bit color lookup by nearest palette entry.
static void video_palette_15_to_8_make(void) {
    assert_true(video.color_map != nullptr);
    assert_true((draw_8_to_24_table[255] >> 24) == 0); // 255 is transparent
    for (uint32_t i = 0; i < (1 << 15); i++) {
        /* Maps
 			000000000000000
 			000000000011111 = Red  = 0x1F
 			000001111100000 = Blue = 0x03E0
 			111110000000000 = Grn  = 0x7C00
 			*/
        const uint32_t red = static_cast<uint32_t>(((i & 0x1F) << 3) + 4);
        const uint32_t green = ((i & 0x03E0) >> 2) + 4;
        const uint32_t blue = ((i & 0x7C00) >> 7) + 4;
        const uint8_t *palette_bytes = reinterpret_cast<uint8_t *>(draw_8_to_24_table);
        int32_t k = 0;
        float best_distance = 10000.0;
        for (uint32_t packed_color = 0; packed_color < 256; packed_color++, palette_bytes += 4) {
            const int32_t red_1 =
                static_cast<int32_t>(red) - static_cast<int32_t>(palette_bytes[0]);
            const int32_t green_1 =
                static_cast<int32_t>(green) - static_cast<int32_t>(palette_bytes[1]);
            const int32_t blue_1 =
                static_cast<int32_t>(blue) - static_cast<int32_t>(palette_bytes[2]);
            const float distance = static_cast<float>(
                sqrt(((red_1 * red_1) + (green_1 * green_1) + (blue_1 * blue_1)))
            );
            if (distance < best_distance) {
                k = static_cast<int32_t>(packed_color);
                best_distance = distance;
            }
        }
        draw_15_to_8_table[i] = static_cast<uint8_t>(k);
    }
}

void video_palette_set(const uint8_t *palette) {
    assert_true(palette != nullptr);
    assert_true(video.color_map != nullptr);
    static bool palette_flag = false;

    //
    // 8 8 8 encoding
    //
    console_printf("Converting 8to24\n");

    const uint8_t *palette_bytes = palette;
    uint32_t *table = draw_8_to_24_table;
    for (uint16_t i = 0; i < 256; i++) {
        const uint32_t red = palette_bytes[0];
        const uint32_t green = palette_bytes[1];
        const uint32_t blue = palette_bytes[2];
        palette_bytes += 3;

        //		v = (255<<24) + (r<<16) + (g<<8) + (b<<0);
        //		v = (255<<0) + (r<<8) + (g<<16) + (b<<24);
        const uint32_t packed_color =
            (static_cast<uint32_t>(255 << 24)) + (red << 0) + (green << 8) + (blue << 16);
        *table++ = packed_color;
    }
    draw_8_to_24_table[255] &= 0xffffff; // 255 is transparent

    // JACK: 3D distance calcs - k is last closest, l is the distance.
    // FIXME: Precalculate this and cache to disk.
    if (palette_flag) {
        return;
    }
    palette_flag = true;

    FILE *file = file_open_stdio("glquake/15to8.pal").file;
    if (file) {
        if (!file_read(draw_15_to_8_table, 1 << 15, 1, file)) {
            system_error("Bad palette table glquake/15to8.pal");
        }
        file_close(file);
    } else {
        video_palette_15_to_8_make();
        char string[255];
        string_format(string, "%s/glquake", file_game_directory);
        system_directory_make(string);
        string_format(string, "%s/glquake/15to8.pal", file_game_directory);
        file = fopen(string, "wb");
        if (file != NULL) {
            file_write(draw_15_to_8_table, 1 << 15, 1, file);
            file_close(file);
        }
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
    assert_true(x != nullptr && y != nullptr);
    assert_true(width != nullptr && height != nullptr);

    *x = *y = 0;
    *width = screen_width;
    *height = screen_height;
    assert_true(*width > 0 && *height > 0);

    //    if (!wglMakeCurrent( maindc, baseRC ))
    //		system_error ("wglMakeCurrent failed");

    //	glViewport (*x, *y, *width, *height);
}

void gl_rendering_end(void) {
    assert_true(x_display != nullptr);
    assert_true(win != 0);
    frame_capture_take(host_frame_count);
    glFlush();
    glXSwapBuffers(x_display, win);
}

bool video_is_8_bit(void) {
    assert_true(!is_8_bit || gl_context != nullptr);
    assert_true(screen_width >= 0 && screen_height >= 0);
    return is_8_bit;
}

// Reads the window size from the command line and sets the console size.
static void video_command_line_parse(int32_t *width, int32_t *height) {
    assert_true(width != nullptr && height != nullptr);
    assert_true(command_line_argument_count >= 0);
    int32_t i;
    // interpret command-line params

    // set vid parameters
    i = argument_find("-width");
    if (i != 0) {
        assert_true(i + 1 < command_line_argument_count); // the option needs its value
        *width = string_integer_parse(command_line_argument_values[i + 1]);
    }
    i = argument_find("-height");
    if (i != 0) {
        assert_true(i + 1 < command_line_argument_count);
        *height = string_integer_parse(command_line_argument_values[i + 1]);
    }

    i = argument_find("-conwidth");
    if (i != 0) {
        assert_true(i + 1 < command_line_argument_count);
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
        assert_true(i + 1 < command_line_argument_count);
        video.console_height =
            static_cast<uint32_t>(string_to_integer(command_line_argument_values[i + 1]));
    }
    if (video.console_height < 200) {
        video.console_height = 200;
    }
}

// Maps the window, and makes a GL context for it current.
static void video_context_create(XVisualInfo *visibility_info) {
    assert_true(visibility_info != nullptr);
    assert_true(x_display != nullptr && win != 0);
    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XMapWindow(x_display, win);

    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XMoveWindow(x_display, win, 0, 0);

    // Xlib's return value carries no information here; failures reach the X error handler.
    (void)XFlush(x_display);

    gl_context = glXCreateContext(x_display, visibility_info, NULL, True);

    if (!glXMakeCurrent(x_display, win, gl_context)) {
        system_error("Could not make the GL context current");
    }
}

// Opens the X display, creates and maps the window, and makes a GL context current.
static void video_window_create(int32_t width, int32_t height) {
    assert_true(width > 0 && height > 0);
    assert_true(x_display == nullptr);
    int32_t attribute[] = {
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
    XSetWindowAttributes window_attributes;

    x_display = XOpenDisplay(NULL);
    if (x_display == nullptr) {
        // a failed diagnostic print has no recovery: the terminal is gone.
        (void)fprintf(stderr, "Error couldn't open the X display\n");
        exit(1);
    }

    const int32_t screen_number = DefaultScreen(x_display);
    const Window root = RootWindow(x_display, screen_number);

    XVisualInfo *visibility_info = glXChooseVisual(x_display, screen_number, attribute);
    if (!visibility_info) {
        // a failed diagnostic print has no recovery: the terminal is gone.
        (void)fprintf(stderr, "qkHack: Error couldn't get an RGB, Double-buffered, Depth visual\n");
        exit(1);
    }
    /* window attributes */
    window_attributes.background_pixel = 0;
    window_attributes.border_pixel = 0;
    window_attributes.colormap =
        XCreateColormap(x_display, root, visibility_info->visual, AllocNone);
    window_attributes.event_mask = X_MASK;
    const uint32_t mask = CWBackPixel | CWBorderPixel | CWColormap | CWEventMask;

    win = XCreateWindow(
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
    video_context_create(visibility_info);
}

void video_initialize(uint8_t *palette) {
    assert_true(palette != nullptr);
    assert_true(command_line_argument_count >= 0);
    int32_t width = 640;
    int32_t height = 480;

    sound_initialize();

    console_variable_register(&video_mode);
    console_variable_register(&gl_z_trick);
    console_variable_register(&windowed_mouse);

    video.warp_width_max = WARP_WIDTH;
    video.warp_height_max = WARP_HEIGHT;
    video.color_map = host_color_map;
    video.fullbright =
        256 - endian_little_long(*(reinterpret_cast<int32_t *>(video.color_map) + 2048));

    video_command_line_parse(&width, &height);

    video_window_create(width, height);

    screen_width = width;
    screen_height = height;

    if (video.console_height > static_cast<uint32_t>(height)) {
        video.console_height = static_cast<uint32_t>(height);
    }
    if (video.console_width > static_cast<uint32_t>(width)) {
        video.console_width = static_cast<uint32_t>(width);
    }
    video.width = video.console_width;
    video.height = video.console_height;

    assert_true(video.width > 0 && video.height > 0);
    video.aspect = static_cast<float>(
        (static_cast<double>(static_cast<float>(video.height) / static_cast<float>(video.width))) *
        (320.0 / 240.0)
    );
    video.pages_count = 2;

    signal_handlers_initialize(); // trap evil signals

    gl_initialize();

    char gl_directory[OPERATING_SYSTEM_PATH_MAX];
    string_format(gl_directory, "%s/glquake", file_game_directory);
    system_directory_make(gl_directory);

    video_palette_set(palette);

    frame_capture_initialize(
        command_line_argument_count, command_line_argument_values, width, height
    );

    console_printf_safe("Video mode %dx%d initialized.\n", width, height);

    video.recalculate_refresh_definition = true; // force a surface cache flush
}

void system_key_events_send(void) {
    assert_true(x_display == nullptr || win != 0);
    assert_true(screen_width >= 0 && screen_height >= 0);
    simulator_input_pump();
    if (x_display) {
        for (int32_t iteration = 0;
             loop_iteration_check(XPending(x_display), iteration, X_EVENTS_PER_PASS_MAX);
             iteration++) {
            event_get();
        }
    }
}

void input_initialize(void) {
    assert_true(screen_width >= 0 && screen_height >= 0);
    assert_true(x_display == nullptr || win != 0);
}

void input_shutdown(void) {
    assert_true(screen_width >= 0 && screen_height >= 0);
    assert_true(x_display == nullptr || win != 0);
}

/*
===========
input_commands_process
===========
*/
void input_commands_process(void) {
    assert_true(screen_width >= 0 && screen_height >= 0);
    assert_true(x_display == nullptr || win != 0);
}

/*
===========
input_move
===========
*/
// Mouse movement supplied by the simulator.
void input_mouse_simulate(int32_t delta_x, int32_t delta_y) {
    assert_true(simulator_active);
    assert_true(x_display == nullptr || win != 0);
    mouse_x += static_cast<float>(delta_x);
    mouse_y += static_cast<float>(delta_y);
}

static void input_mouse_move(user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(x_display == nullptr || win != 0);
    if (static_cast<bool>(mouse_filter.value)) {
        mouse_x = static_cast<float>((static_cast<double>(mouse_x + mouse_x_old)) * 0.5);
        mouse_y = static_cast<float>((static_cast<double>(mouse_y + mouse_y_old)) * 0.5);
    }
    mouse_x_old = mouse_x;
    mouse_y_old = mouse_y;

    mouse_x *= sensitivity.value;
    mouse_y *= sensitivity.value;

    // add mouse X/Y movement to cmd
    if ((input_strafe.state & 1) ||
        (static_cast<bool>(look_strafe.value) && (input_mouse_look.state & 1))) {
        command->side_move = static_cast<int16_t>(
            static_cast<float>(command->side_move) + (mouse_side.value * mouse_x)
        );
    } else {
        client_state.view_angles[ANGLE_YAW] -= mouse_yaw.value * mouse_x;
    }

    if (input_mouse_look.state & 1) {
        view_pitch_drift_stop();
    }

    if ((input_mouse_look.state & 1) && !(input_strafe.state & 1)) {
        client_state.view_angles[ANGLE_PITCH] += mouse_pitch.value * mouse_y;
        if (client_state.view_angles[ANGLE_PITCH] > 80) {
            client_state.view_angles[ANGLE_PITCH] = 80;
        }
        if (client_state.view_angles[ANGLE_PITCH] < -70) {
            client_state.view_angles[ANGLE_PITCH] = -70;
        }
    } else {
        if ((input_strafe.state & 1) && noclip_angle_hack) {
            command->up_move = static_cast<int16_t>(
                static_cast<float>(command->up_move) - (mouse_forward.value * mouse_y)
            );
        } else {
            command->forward_move = static_cast<int16_t>(
                static_cast<float>(command->forward_move) - (mouse_forward.value * mouse_y)
            );
        }
    }
    mouse_x = mouse_y = 0.0;
}

void input_move(user_command_t *command) {
    assert_true(command != nullptr);
    assert_true(screen_width >= 0 && screen_height >= 0);
    input_mouse_move(command);
}

void video_buffer_unlock() {
    assert_true(screen_width >= 0 && screen_height >= 0);
    assert_true(x_display == nullptr || win != 0);
}

void video_buffer_lock() {
    assert_true(screen_width >= 0 && screen_height >= 0);
    assert_true(x_display == nullptr || win != 0);
}
