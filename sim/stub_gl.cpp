/*
stub_gl.cpp -- a do-nothing OpenGL, GLX and Xlib for headless fuzzing.

Linked in place of -lGL -lX11 -lXext (make STUBGL=1): the engines' objects
are unchanged, so the code paths are the real ones up to the driver, but
nothing is drawn and no display is needed. Every function here is
deterministic. glReadPixels returns black, so frame hashes are constant.

Only the functions the engines call are implemented; the link fails if a
new one is used, which is the cue to add it here.

Every name and signature below is dictated by the system headers (Xlib, GLX,
GL): the C naming, the `int` and `unsigned long` parameter types and the
C linkage are the external interface being replaced, and are not ours to
change. Parameters the stubs ignore are unnamed. The block is exempt from the
naming check for that reason; everything else follows the style.
*/

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <GL/gl.h>
#include <GL/glx.h>

#include "simulator_link.h"

// External Xlib, GLX and GL names and signatures: not ours to change. The
// parameter names are the headers' own (glx.h, gl.h), which is what the
// declaration-name check wants; Xlib's are free.
// NOLINTBEGIN(readability-identifier-naming,readability-non-const-parameter,readability-identifier-length)
extern "C" {

/* The stub is a set of singletons: one display, one screen, one visual, one
window, one context. The handles it hands out are small constants, and every
later call must come back with exactly those, which the assertions check. The
state kept (display open, context current, inside glBegin) is what a real
driver would reject calls on. */

constexpr int32_t STUB_DISPLAY_WORDS = 1024;
constexpr int32_t STUB_SCREEN_WIDTH = 640;
constexpr int32_t STUB_SCREEN_HEIGHT = 480;
constexpr int32_t STUB_COLOUR_DEPTH = 24;
constexpr Colormap STUB_COLORMAP = 1;
constexpr Window STUB_WINDOW = 2;
constexpr Pixmap STUB_PIXMAP = 3;
constexpr Cursor STUB_CURSOR = 4;
constexpr GLenum STUB_SHARED_TEXTURE_PALETTE = 0x81FB; /* GL_SHARED_TEXTURE_PALETTE_EXT */
constexpr GLsizei STUB_TEXTURE_SIZE_MAX = 4096;
constexpr GLint STUB_TEXTURE_LEVEL_MAX = 16;
constexpr GLenum STUB_FUNCTION_FIRST = 0x200; /* GL_NEVER .. GL_ALWAYS */
constexpr GLenum STUB_FUNCTION_LAST = 0x207;

static Screen stub_screen;
static Visual stub_visual;
static XVisualInfo stub_visual_information;
static int stub_context;
static int stub_display_storage[STUB_DISPLAY_WORDS]; /* holds an _XPrivDisplay */
static bool display_open;
static bool context_current;
static bool inside_begin;

[[nodiscard]] static bool display_is_stub(const Display *display) {
    return display == reinterpret_cast<const Display *>(stub_display_storage);
}

[[nodiscard]] static bool window_is_stub(Window window) {
    return window == STUB_WINDOW;
}

[[nodiscard]] static bool function_valid(GLenum function) {
    return function >= STUB_FUNCTION_FIRST && function <= STUB_FUNCTION_LAST;
}

[[nodiscard]] static bool blend_factor_valid(GLenum factor) {
    return factor == GL_ZERO || factor == GL_ONE ||
           (factor >= GL_SRC_COLOR && factor <= GL_SRC_ALPHA_SATURATE);
}

[[nodiscard]] static bool environment_mode_valid(GLfloat mode) {
    const GLenum value = static_cast<GLenum>(mode);
    return value == GL_MODULATE || value == GL_REPLACE || value == GL_BLEND || value == GL_DECAL;
}

[[nodiscard]] static bool power_of_two(GLsizei value) {
    return value > 0 && (value & (value - 1)) == 0;
}

[[nodiscard]] static bool capability_valid(GLenum capability) {
    return capability == GL_ALPHA_TEST || capability == GL_BLEND || capability == GL_CULL_FACE ||
           capability == GL_DEPTH_TEST || capability == GL_FOG || capability == GL_TEXTURE_2D ||
           capability == STUB_SHARED_TEXTURE_PALETTE;
}

[[nodiscard]] static bool pixel_format_valid(GLenum format) {
    return format == GL_RGBA || format == GL_RGB || format == GL_LUMINANCE || format == GL_ALPHA ||
           format == GL_COLOR_INDEX;
}

/* ---------------------------------------------------------------- Xlib */

[[nodiscard]] Display *XOpenDisplay(const char * /* display_name */) {
    _XPrivDisplay display = reinterpret_cast<_XPrivDisplay>(stub_display_storage);

    simulator_assert(sizeof(*display) <= sizeof(stub_display_storage));
    simulator_assert(!display_open);
    memset(display, 0, sizeof(*display));
    memset(&stub_screen, 0, sizeof(stub_screen));
    stub_screen.display = reinterpret_cast<Display *>(display);
    stub_screen.root = 1;
    stub_screen.width = STUB_SCREEN_WIDTH;
    stub_screen.height = STUB_SCREEN_HEIGHT;
    stub_screen.root_depth = STUB_COLOUR_DEPTH;
    stub_screen.root_visual = &stub_visual;
    display->default_screen = 0;
    display->nscreens = 1;
    display->screens = &stub_screen;
    display_open = true;
    return reinterpret_cast<Display *>(display);
}

[[nodiscard]] int XCloseDisplay(Display *display) {
    simulator_assert(display_is_stub(display));
    simulator_assert(display_open);
    display_open = false;
    context_current = false;
    return 0;
}

[[nodiscard]] int XFlush(Display *display) {
    simulator_assert(display_is_stub(display));
    simulator_assert(display_open);
    return 0;
}

[[nodiscard]] int XPending(Display *display) {
    simulator_assert(display_is_stub(display));
    simulator_assert(display_open);
    return 0;
}

[[nodiscard]] int XNextEvent(Display *display, XEvent *event) {
    /* never called: XPending always says there is nothing */
    simulator_assert(display_is_stub(display));
    simulator_assert(event != nullptr);
    memset(event, 0, sizeof(*event));
    return 0;
}

[[nodiscard]] Colormap XCreateColormap(Display *display, Window window, Visual *visual, int alloc) {
    simulator_assert(display_is_stub(display));
    simulator_assert(visual == &stub_visual);
    simulator_assert(alloc == AllocNone || alloc == AllocAll);
    simulator_assert(window == stub_screen.root);
    return STUB_COLORMAP;
}

[[nodiscard]] Window XCreateWindow(
    Display *display,
    Window parent,
    int x,
    int y,
    unsigned int width,
    unsigned int height,
    unsigned int border_width,
    int depth,
    unsigned int window_class,
    Visual *visual,
    unsigned long valuemask,
    XSetWindowAttributes *attributes
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(parent == stub_screen.root);
    simulator_assert(width > 0 && height > 0);
    simulator_assert(visual == &stub_visual);
    simulator_assert(attributes != nullptr);
    simulator_assert(attributes->colormap == STUB_COLORMAP || (valuemask & CWColormap) == 0);
    (void)x;
    (void)y;
    (void)border_width;
    (void)depth;
    (void)window_class;
    return STUB_WINDOW;
}

[[nodiscard]] int XDestroyWindow(Display *display, Window w) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    return 0;
}

[[nodiscard]] int XMapWindow(Display *display, Window w) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    return 0;
}

[[nodiscard]] int XMoveWindow(Display *display, Window w, int x, int y) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    (void)x;
    (void)y;
    return 0;
}

[[nodiscard]] int XStoreName(Display *display, Window w, const char *window_name) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    simulator_assert(window_name != nullptr);
    return 0;
}

[[nodiscard]] int XSelectInput(Display *display, Window w, long event_mask) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    simulator_assert(event_mask >= 0);
    return 0;
}

[[nodiscard]] Atom XInternAtom(Display *display, const char *atom_name, Bool only_if_exists) {
    simulator_assert(display_is_stub(display));
    simulator_assert(atom_name != nullptr);
    simulator_assert(only_if_exists == True || only_if_exists == False);
    return 1;
}

[[nodiscard]] Status XSetWMProtocols(Display *display, Window w, Atom *protocols, int count) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    simulator_assert(protocols != nullptr);
    simulator_assert(count > 0);
    return 1;
}

[[nodiscard]] int XChangeProperty(
    Display *display,
    Window w,
    Atom property,
    Atom type,
    int format,
    int mode,
    const unsigned char *data,
    int nelements
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    simulator_assert(format == 8 || format == 16 || format == 32);
    simulator_assert(nelements == 0 || data != nullptr);
    simulator_assert(mode == PropModeReplace || mode == PropModePrepend || mode == PropModeAppend);
    (void)property;
    (void)type;
    return 0;
}

[[nodiscard]] XWMHints *XAllocWMHints(void) {
    simulator_assert(display_open);
    // Allocated and freed by the engine at video start-up and shutdown only.
    return static_cast<XWMHints *>(calloc(1, sizeof(XWMHints)));
}

[[nodiscard]] int XSetWMHints(Display *display, Window w, XWMHints *wm_hints) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    simulator_assert(wm_hints != nullptr);
    return 0;
}

[[nodiscard]] int XFree(void *data) {
    simulator_assert(data != nullptr);
    simulator_assert(display_open);
    free(data); // pairs with XAllocWMHints above
    return 0;
}

[[nodiscard]] int XGrabPointer(
    Display *display,
    Window grab_window,
    Bool owner_events,
    unsigned int event_mask,
    int pointer_mode,
    int keyboard_mode,
    Window confine_to,
    Cursor cursor,
    Time time
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(grab_window));
    simulator_assert(owner_events == True || owner_events == False);
    simulator_assert(pointer_mode == GrabModeSync || pointer_mode == GrabModeAsync);
    simulator_assert(keyboard_mode == GrabModeSync || keyboard_mode == GrabModeAsync);
    (void)event_mask;
    (void)confine_to;
    (void)cursor;
    (void)time;
    return GrabSuccess;
}

[[nodiscard]] int XGrabKeyboard(
    Display *display,
    Window grab_window,
    Bool owner_events,
    int pointer_mode,
    int keyboard_mode,
    Time time
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(grab_window));
    simulator_assert(owner_events == True || owner_events == False);
    simulator_assert(pointer_mode == GrabModeSync || pointer_mode == GrabModeAsync);
    simulator_assert(keyboard_mode == GrabModeSync || keyboard_mode == GrabModeAsync);
    (void)time;
    return GrabSuccess;
}

[[nodiscard]] int XUngrabPointer(Display *display, Time time) {
    simulator_assert(display_is_stub(display));
    simulator_assert(display_open);
    (void)time;
    return 0;
}

[[nodiscard]] int XUngrabKeyboard(Display *display, Time time) {
    simulator_assert(display_is_stub(display));
    simulator_assert(display_open);
    (void)time;
    return 0;
}

[[nodiscard]] int XWarpPointer(
    Display *display,
    Window src_w,
    Window dest_w,
    int src_x,
    int src_y,
    unsigned int src_width,
    unsigned int src_height,
    int dest_x,
    int dest_y
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(dest_w));
    simulator_assert(src_w == None || window_is_stub(src_w));
    simulator_assert(dest_x >= 0 && dest_y >= 0);
    (void)src_x;
    (void)src_y;
    (void)src_width;
    (void)src_height;
    return 0;
}

[[nodiscard]] Pixmap XCreatePixmap(
    Display *display, Drawable d, unsigned int width, unsigned int height, unsigned int depth
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(d == stub_screen.root);
    simulator_assert(width > 0 && height > 0);
    simulator_assert(depth > 0);
    return STUB_PIXMAP;
}

[[nodiscard]] int XFreePixmap(Display *display, Pixmap pixmap) {
    simulator_assert(display_is_stub(display));
    simulator_assert(pixmap == STUB_PIXMAP);
    return 0;
}

[[nodiscard]] GC
XCreateGC(Display *display, Drawable d, unsigned long valuemask, XGCValues *values) {
    static int fake_gc;

    simulator_assert(display_is_stub(display));
    simulator_assert(d == STUB_PIXMAP);
    simulator_assert(values != nullptr);
    (void)valuemask;
    return reinterpret_cast<GC>(&fake_gc);
}

[[nodiscard]] int XFreeGC(Display *display, GC gc) {
    simulator_assert(display_is_stub(display));
    simulator_assert(gc != nullptr);
    return 0;
}

[[nodiscard]] int XFillRectangle(
    Display *display, Drawable d, GC gc, int x, int y, unsigned int width, unsigned int height
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(d == STUB_PIXMAP);
    simulator_assert(gc != nullptr);
    simulator_assert(width > 0 && height > 0);
    (void)x;
    (void)y;
    return 0;
}

[[nodiscard]] Cursor XCreatePixmapCursor(
    Display *display,
    Pixmap source,
    Pixmap mask,
    XColor *foreground_color,
    XColor *background_color,
    unsigned int x,
    unsigned int y
) {
    simulator_assert(display_is_stub(display));
    simulator_assert(source == STUB_PIXMAP);
    simulator_assert(mask == STUB_PIXMAP || mask == None);
    simulator_assert(foreground_color != nullptr && background_color != nullptr);
    (void)x;
    (void)y;
    return STUB_CURSOR;
}

[[nodiscard]] int XDefineCursor(Display *display, Window w, Cursor cursor) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    simulator_assert(cursor == STUB_CURSOR);
    return 0;
}

[[nodiscard]] int XUndefineCursor(Display *display, Window w) {
    simulator_assert(display_is_stub(display));
    simulator_assert(window_is_stub(w));
    return 0;
}

[[nodiscard]] int XLookupString(
    XKeyEvent *event_struct,
    char *buffer_return,
    int bytes_buffer,
    KeySym *keysym_return,
    XComposeStatus *status_in_out
) {
    simulator_assert(event_struct != nullptr);
    simulator_assert(buffer_return != nullptr || bytes_buffer <= 0);
    simulator_assert(status_in_out == nullptr);
    if (bytes_buffer > 0) {
        buffer_return[0] = 0;
    }
    if (keysym_return != nullptr) {
        *keysym_return = 0;
    }
    return 0;
}

/* ---------------------------------------------------------------- GLX */

[[nodiscard]] XVisualInfo *glXChooseVisual(Display *dpy, int screen, int *attribList) {
    simulator_assert(display_is_stub(dpy));
    simulator_assert(screen == 0);
    simulator_assert(attribList != nullptr);
    memset(&stub_visual_information, 0, sizeof(stub_visual_information));
    stub_visual_information.visual = &stub_visual;
    stub_visual_information.depth = STUB_COLOUR_DEPTH;
    return &stub_visual_information;
}

[[nodiscard]] GLXContext
glXCreateContext(Display *dpy, XVisualInfo *vis, GLXContext shareList, Bool direct) {
    simulator_assert(display_is_stub(dpy));
    simulator_assert(vis == &stub_visual_information);
    simulator_assert(shareList == nullptr);
    simulator_assert(direct == True || direct == False);
    return reinterpret_cast<GLXContext>(&stub_context);
}

void glXDestroyContext(Display *dpy, GLXContext ctx) {
    simulator_assert(display_is_stub(dpy));
    simulator_assert(ctx == reinterpret_cast<GLXContext>(&stub_context));
    context_current = false;
}

[[nodiscard]] Bool glXMakeCurrent(Display *dpy, GLXDrawable drawable, GLXContext ctx) {
    simulator_assert(display_is_stub(dpy));
    simulator_assert(window_is_stub(drawable));
    simulator_assert(ctx == reinterpret_cast<GLXContext>(&stub_context));
    context_current = true;
    return True;
}

void glXSwapBuffers(Display *dpy, GLXDrawable drawable) {
    simulator_assert(display_is_stub(dpy));
    simulator_assert(window_is_stub(drawable));
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
}

/* ---------------------------------------------------------------- GL */

[[nodiscard]] const GLubyte *glGetString(GLenum name) {
    simulator_assert(context_current);
    simulator_assert(
        name == GL_VENDOR || name == GL_RENDERER || name == GL_VERSION || name == GL_EXTENSIONS
    );
    switch (name) {
        case GL_VENDOR:
            return reinterpret_cast<const GLubyte *>("eq");
        case GL_RENDERER:
            return reinterpret_cast<const GLubyte *>("stub");
        case GL_VERSION:
            return reinterpret_cast<const GLubyte *>("1.1 stub");
        case GL_EXTENSIONS:
        default:
            return reinterpret_cast<const GLubyte *>("");
    }
}

void glGetFloatv(GLenum pname, GLfloat *params) {
    /* only matrices are queried (16 floats): identity */
    simulator_assert(context_current);
    simulator_assert(pname == GL_MODELVIEW_MATRIX || pname == GL_PROJECTION_MATRIX);
    simulator_assert(params != nullptr);
    for (int32_t i = 0; i < 16; i++) {
        params[i] = (i % 5 == 0) ? 1.0F : 0.0F;
    }
}

void glReadPixels(
    GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid *pixels
) {
    const size_t bytes_per_pixel = format == GL_RGBA ? 4 : 3;

    simulator_assert(context_current);
    simulator_assert(format == GL_RGB || format == GL_RGBA);
    simulator_assert(type == GL_UNSIGNED_BYTE);
    simulator_assert(pixels != nullptr);
    simulator_assert(width >= 0 && height >= 0 && x >= 0 && y >= 0);
    if (width > 0 && height > 0) {
        memset(
            pixels, 0, static_cast<size_t>(width) * static_cast<size_t>(height) * bytes_per_pixel
        );
    }
}

[[nodiscard]] GLboolean glIsEnabled(GLenum cap) {
    simulator_assert(context_current);
    simulator_assert(capability_valid(cap));
    return GL_FALSE;
}

void glAlphaFunc(GLenum func, GLclampf ref) {
    simulator_assert(context_current);
    simulator_assert(function_valid(func));
    simulator_assert(ref >= 0.0F && ref <= 1.0F);
}

void glBegin(GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mode <= GL_POLYGON);
    inside_begin = true;
}

void glEnd(void) {
    simulator_assert(context_current);
    simulator_assert(inside_begin);
    inside_begin = false;
}

void glBindTexture(GLenum target, GLuint texture) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(target == GL_TEXTURE_2D);
    simulator_assert(texture < (1U << 20));
}

void glBlendFunc(GLenum sfactor, GLenum dfactor) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(blend_factor_valid(sfactor));
    simulator_assert(blend_factor_valid(dfactor));
}

void glClear(GLbitfield mask) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mask != 0);
    simulator_assert(
        (mask &
         ~static_cast<GLbitfield>(
             GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT
         )) == 0
    );
}

void glClearColor(GLclampf red, GLclampf green, GLclampf blue, GLclampf alpha) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(red >= 0.0F && red <= 1.0F && green >= 0.0F && green <= 1.0F);
    simulator_assert(blue >= 0.0F && blue <= 1.0F && alpha >= 0.0F && alpha <= 1.0F);
}

void glColor3f(GLfloat red, GLfloat green, GLfloat blue) {
    simulator_assert(context_current);
    (void)red;
    (void)green;
    (void)blue;
}

void glColor3ubv(const GLubyte *v) {
    simulator_assert(context_current);
    simulator_assert(v != nullptr);
}

void glColor4f(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    simulator_assert(context_current);
    (void)red;
    (void)green;
    (void)blue;
    (void)alpha;
}

void glColor4fv(const GLfloat *v) {
    simulator_assert(context_current);
    simulator_assert(v != nullptr);
}

void glColor4ub(GLubyte red, GLubyte green, GLubyte blue, GLubyte alpha) {
    simulator_assert(context_current);
    (void)alpha;
    (void)red;
    (void)green;
    (void)blue;
}

void glColor4ubv(const GLubyte *v) {
    simulator_assert(context_current);
    simulator_assert(v != nullptr);
}

void glCullFace(GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mode == GL_FRONT || mode == GL_BACK || mode == GL_FRONT_AND_BACK);
}

void glDepthFunc(GLenum func) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(function_valid(func));
}

void glDepthMask(GLboolean flag) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(flag == GL_FALSE || flag == GL_TRUE);
}

void glDepthRange(GLclampd near_val, GLclampd far_val) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(near_val >= 0.0 && near_val <= 1.0);
    simulator_assert(far_val >= 0.0 && far_val <= 1.0);
}

void glDisable(GLenum cap) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(capability_valid(cap));
}

void glDrawBuffer(GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mode == GL_FRONT || mode == GL_BACK);
}

void glEnable(GLenum cap) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(capability_valid(cap));
}

void glFinish(void) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
}

void glFlush(void) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
}

void glHint(GLenum target, GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(target == GL_PERSPECTIVE_CORRECTION_HINT);
    simulator_assert(mode == GL_DONT_CARE || mode == GL_FASTEST || mode == GL_NICEST);
}

void glLoadIdentity(void) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
}

void glLoadMatrixf(const GLfloat *m) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(m != nullptr);
}

void glMatrixMode(GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mode == GL_MODELVIEW || mode == GL_PROJECTION);
}

void glPixelStorei(GLenum pname, GLint param) {
    simulator_assert(context_current);
    simulator_assert(pname == GL_PACK_ALIGNMENT || pname == GL_UNPACK_ALIGNMENT);
    simulator_assert(param == 1 || param == 2 || param == 4 || param == 8);
}

void glPolygonMode(GLenum face, GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(face == GL_FRONT_AND_BACK);
    simulator_assert(mode == GL_POINT || mode == GL_LINE || mode == GL_FILL);
}

void glPopMatrix(void) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
}

void glPushMatrix(void) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
}

void glReadBuffer(GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mode == GL_FRONT || mode == GL_BACK);
}

void glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    (void)angle;
    (void)x;
    (void)y;
    (void)z;
}

void glScalef(GLfloat x, GLfloat y, GLfloat z) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    (void)x;
    (void)y;
    (void)z;
}

void glShadeModel(GLenum mode) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(mode == GL_FLAT || mode == GL_SMOOTH);
}

void glTexCoord2f(GLfloat s, GLfloat t) {
    simulator_assert(context_current);
    simulator_assert(inside_begin);
    (void)s;
    (void)t;
}

void glTexEnvf(GLenum target, GLenum pname, GLfloat param) {
    simulator_assert(context_current);
    simulator_assert(target == GL_TEXTURE_ENV);
    simulator_assert(pname == GL_TEXTURE_ENV_MODE);
    simulator_assert(environment_mode_valid(param));
}

void glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(target == GL_TEXTURE_2D);
    simulator_assert(
        pname == GL_TEXTURE_MIN_FILTER || pname == GL_TEXTURE_MAG_FILTER ||
        pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T
    );
    (void)param;
}

void glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    (void)x;
    (void)y;
    (void)z;
}

void glVertex2f(GLfloat x, GLfloat y) {
    simulator_assert(context_current);
    simulator_assert(inside_begin);
    (void)x;
    (void)y;
}

void glVertex3f(GLfloat x, GLfloat y, GLfloat z) {
    simulator_assert(context_current);
    simulator_assert(inside_begin);
    (void)x;
    (void)y;
    (void)z;
}

void glVertex3fv(const GLfloat *v) {
    simulator_assert(context_current);
    simulator_assert(inside_begin);
    simulator_assert(v != nullptr);
}

void glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(width >= 0 && height >= 0);
    (void)x;
    (void)y;
}

void glFrustum(
    GLdouble left,
    GLdouble right,
    GLdouble bottom,
    GLdouble top,
    GLdouble near_val,
    GLdouble far_val
) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(near_val > 0.0 && near_val < far_val);
    (void)left;
    (void)right;
    (void)bottom;
    (void)top;
}

void glOrtho(
    GLdouble left,
    GLdouble right,
    GLdouble bottom,
    GLdouble top,
    GLdouble near_val,
    GLdouble far_val
) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(near_val < far_val);
    (void)left;
    (void)right;
    (void)bottom;
    (void)top;
}

void glTexImage2D(
    GLenum target,
    GLint level,
    GLint internalFormat,
    GLsizei width,
    GLsizei height,
    GLint border,
    GLenum format,
    GLenum type,
    const GLvoid *pixels
) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(target == GL_TEXTURE_2D);
    simulator_assert(level >= 0 && level <= STUB_TEXTURE_LEVEL_MAX);
    simulator_assert(internalFormat > 0);
    simulator_assert(power_of_two(width) && width <= STUB_TEXTURE_SIZE_MAX);
    simulator_assert(power_of_two(height) && height <= STUB_TEXTURE_SIZE_MAX);
    simulator_assert(border == 0);
    simulator_assert(pixel_format_valid(format));
    simulator_assert(type == GL_UNSIGNED_BYTE);
    simulator_assert(pixels != nullptr);
}

void glTexSubImage2D(
    GLenum target,
    GLint level,
    GLint xoffset,
    GLint yoffset,
    GLsizei width,
    GLsizei height,
    GLenum format,
    GLenum type,
    const GLvoid *pixels
) {
    simulator_assert(context_current);
    simulator_assert(!inside_begin);
    simulator_assert(target == GL_TEXTURE_2D);
    simulator_assert(level >= 0 && level <= STUB_TEXTURE_LEVEL_MAX);
    simulator_assert(xoffset >= 0 && yoffset >= 0);
    simulator_assert(width > 0 && width <= STUB_TEXTURE_SIZE_MAX);
    simulator_assert(height > 0 && height <= STUB_TEXTURE_SIZE_MAX);
    simulator_assert(pixel_format_valid(format));
    simulator_assert(type == GL_UNSIGNED_BYTE);
    simulator_assert(pixels != nullptr);
}

} // extern "C"
// NOLINTEND(readability-identifier-naming,readability-non-const-parameter,readability-identifier-length)
