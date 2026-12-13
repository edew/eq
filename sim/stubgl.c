/*
stubgl.c -- a do-nothing OpenGL, GLX and Xlib for headless fuzzing.

Linked in place of -lGL -lX11 -lXext (make STUBGL=1): the engines' objects
are unchanged, so the code paths are the real ones up to the driver, but
nothing is drawn and no display is needed. Every function here is
deterministic. glReadPixels returns black, so frame hashes are constant.

Only the functions the engines call are implemented; the link fails if a
new one is used, which is the cue to add it here.
*/

#include <stdlib.h>
#include <string.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <GL/gl.h>
#include <GL/glx.h>

/* ---------------------------------------------------------------- Xlib */

static Screen	stub_screen;
static Visual	stub_visual;
static int	stub_display_storage[1024];	/* holds an _XPrivDisplay */

Display *XOpenDisplay (const char *name)
{
	_XPrivDisplay d = (_XPrivDisplay)stub_display_storage;

	(void)name;
	if (sizeof(*d) > sizeof(stub_display_storage))
		abort ();
	memset (d, 0, sizeof(*d));
	memset (&stub_screen, 0, sizeof(stub_screen));
	stub_screen.display = (Display *)d;
	stub_screen.root = 1;
	stub_screen.width = 640;
	stub_screen.height = 480;
	stub_screen.root_depth = 24;
	stub_screen.root_visual = &stub_visual;
	d->default_screen = 0;
	d->nscreens = 1;
	d->screens = &stub_screen;
	return (Display *)d;
}

int XCloseDisplay (Display *d) { (void)d; return 0; }
int XFlush (Display *d) { (void)d; return 0; }
int XPending (Display *d) { (void)d; return 0; }

int XNextEvent (Display *d, XEvent *e)
{
	/* never called: XPending always says there is nothing */
	(void)d;
	memset (e, 0, sizeof(*e));
	return 0;
}

Colormap XCreateColormap (Display *d, Window w, Visual *v, int alloc)
{
	(void)d; (void)w; (void)v; (void)alloc;
	return 1;
}

Window XCreateWindow (Display *d, Window parent, int x, int y, unsigned int w,
		unsigned int h, unsigned int border, int depth, unsigned int cls,
		Visual *v, unsigned long mask, XSetWindowAttributes *attr)
{
	(void)d; (void)parent; (void)x; (void)y; (void)w; (void)h; (void)border;
	(void)depth; (void)cls; (void)v; (void)mask; (void)attr;
	return 2;
}

int XDestroyWindow (Display *d, Window w) { (void)d; (void)w; return 0; }
int XMapWindow (Display *d, Window w) { (void)d; (void)w; return 0; }
int XMoveWindow (Display *d, Window w, int x, int y) { (void)d; (void)w; (void)x; (void)y; return 0; }
int XStoreName (Display *d, Window w, const char *n) { (void)d; (void)w; (void)n; return 0; }
int XSelectInput (Display *d, Window w, long m) { (void)d; (void)w; (void)m; return 0; }

Atom XInternAtom (Display *d, const char *name, Bool only_if_exists)
{
	(void)d; (void)name; (void)only_if_exists;
	return 1;
}

Status XSetWMProtocols (Display *d, Window w, Atom *p, int n)
{
	(void)d; (void)w; (void)p; (void)n;
	return 1;
}

int XChangeProperty (Display *d, Window w, Atom p, Atom t, int f, int mode,
		const unsigned char *data, int n)
{
	(void)d; (void)w; (void)p; (void)t; (void)f; (void)mode; (void)data; (void)n;
	return 0;
}

XWMHints *XAllocWMHints (void)
{
	return calloc (1, sizeof(XWMHints));
}

int XSetWMHints (Display *d, Window w, XWMHints *h) { (void)d; (void)w; (void)h; return 0; }
int XFree (void *p) { free (p); return 0; }

int XGrabPointer (Display *d, Window w, Bool oe, unsigned int m, int pm, int km,
		Window confine, Cursor c, Time t)
{
	(void)d; (void)w; (void)oe; (void)m; (void)pm; (void)km; (void)confine; (void)c; (void)t;
	return GrabSuccess;
}

int XGrabKeyboard (Display *d, Window w, Bool oe, int pm, int km, Time t)
{
	(void)d; (void)w; (void)oe; (void)pm; (void)km; (void)t;
	return GrabSuccess;
}

int XUngrabPointer (Display *d, Time t) { (void)d; (void)t; return 0; }
int XUngrabKeyboard (Display *d, Time t) { (void)d; (void)t; return 0; }

int XWarpPointer (Display *d, Window sw, Window dw, int sx, int sy, unsigned int swd,
		unsigned int sh, int dx, int dy)
{
	(void)d; (void)sw; (void)dw; (void)sx; (void)sy; (void)swd; (void)sh; (void)dx; (void)dy;
	return 0;
}

Pixmap XCreatePixmap (Display *d, Drawable dr, unsigned int w, unsigned int h, unsigned int depth)
{
	(void)d; (void)dr; (void)w; (void)h; (void)depth;
	return 3;
}

int XFreePixmap (Display *d, Pixmap p) { (void)d; (void)p; return 0; }

GC XCreateGC (Display *d, Drawable dr, unsigned long mask, XGCValues *v)
{
	static int fake_gc;
	(void)d; (void)dr; (void)mask; (void)v;
	return (GC)&fake_gc;
}

int XFreeGC (Display *d, GC gc) { (void)d; (void)gc; return 0; }

int XFillRectangle (Display *d, Drawable dr, GC gc, int x, int y, unsigned int w, unsigned int h)
{
	(void)d; (void)dr; (void)gc; (void)x; (void)y; (void)w; (void)h;
	return 0;
}

Cursor XCreatePixmapCursor (Display *d, Pixmap s, Pixmap m, XColor *fg, XColor *bg,
		unsigned int x, unsigned int y)
{
	(void)d; (void)s; (void)m; (void)fg; (void)bg; (void)x; (void)y;
	return 4;
}

int XDefineCursor (Display *d, Window w, Cursor c) { (void)d; (void)w; (void)c; return 0; }
int XUndefineCursor (Display *d, Window w) { (void)d; (void)w; return 0; }

int XLookupString (XKeyEvent *e, char *buf, int n, KeySym *ks, XComposeStatus *cs)
{
	(void)e; (void)cs;
	if (n > 0)
		buf[0] = 0;
	if (ks)
		*ks = 0;
	return 0;
}

/* ---------------------------------------------------------------- GLX */

static XVisualInfo	stub_visinfo;
static int		stub_context;

XVisualInfo *glXChooseVisual (Display *d, int screen, int *attribs)
{
	(void)d; (void)screen; (void)attribs;
	memset (&stub_visinfo, 0, sizeof(stub_visinfo));
	stub_visinfo.visual = &stub_visual;
	stub_visinfo.depth = 24;
	return &stub_visinfo;
}

GLXContext glXCreateContext (Display *d, XVisualInfo *v, GLXContext share, Bool direct)
{
	(void)d; (void)v; (void)share; (void)direct;
	return (GLXContext)&stub_context;
}

void glXDestroyContext (Display *d, GLXContext c) { (void)d; (void)c; }

Bool glXMakeCurrent (Display *d, GLXDrawable w, GLXContext c)
{
	(void)d; (void)w; (void)c;
	return True;
}

void glXSwapBuffers (Display *d, GLXDrawable w) { (void)d; (void)w; }

/* ---------------------------------------------------------------- GL */

const GLubyte *glGetString (GLenum name)
{
	switch (name) {
	case GL_VENDOR: return (const GLubyte *)"eq";
	case GL_RENDERER: return (const GLubyte *)"stub";
	case GL_VERSION: return (const GLubyte *)"1.1 stub";
	case GL_EXTENSIONS: return (const GLubyte *)"";
	default: return (const GLubyte *)"";
	}
}

void glGetFloatv (GLenum pname, GLfloat *params)
{
	/* only matrices are queried (16 floats): identity */
	int i;
	(void)pname;
	for (i = 0; i < 16; i++)
		params[i] = (i % 5 == 0) ? 1.0f : 0.0f;
}

void glReadPixels (GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
		GLvoid *pixels)
{
	int bpp = format == GL_RGBA ? 4 : 3;
	(void)x; (void)y; (void)type;
	if (w > 0 && h > 0)
		memset (pixels, 0, (size_t)w * h * bpp);
}

GLboolean glIsEnabled (GLenum cap) { (void)cap; return GL_FALSE; }

#define STUB0(name) void name (void) {}
#define STUB1(name, a) void name (a x1) { (void)x1; }
#define STUB2(name, a, b) void name (a x1, b x2) { (void)x1; (void)x2; }
#define STUB3(name, a, b, c) void name (a x1, b x2, c x3) { (void)x1; (void)x2; (void)x3; }
#define STUB4(name, a, b, c, d) \
	void name (a x1, b x2, c x3, d x4) { (void)x1; (void)x2; (void)x3; (void)x4; }

STUB2(glAlphaFunc, GLenum, GLclampf)
STUB1(glBegin, GLenum)
STUB2(glBindTexture, GLenum, GLuint)
STUB2(glBlendFunc, GLenum, GLenum)
STUB1(glClear, GLbitfield)
STUB4(glClearColor, GLclampf, GLclampf, GLclampf, GLclampf)
STUB3(glColor3f, GLfloat, GLfloat, GLfloat)
STUB1(glColor3ubv, const GLubyte *)
STUB4(glColor4f, GLfloat, GLfloat, GLfloat, GLfloat)
STUB1(glColor4fv, const GLfloat *)
STUB4(glColor4ub, GLubyte, GLubyte, GLubyte, GLubyte)
STUB1(glColor4ubv, const GLubyte *)
STUB1(glCullFace, GLenum)
STUB1(glDepthFunc, GLenum)
STUB1(glDepthMask, GLboolean)
STUB2(glDepthRange, GLclampd, GLclampd)
STUB1(glDisable, GLenum)
STUB1(glDrawBuffer, GLenum)
STUB1(glEnable, GLenum)
STUB0(glEnd)
STUB0(glFinish)
STUB0(glFlush)
STUB2(glHint, GLenum, GLenum)
STUB0(glLoadIdentity)
STUB1(glLoadMatrixf, const GLfloat *)
STUB1(glMatrixMode, GLenum)
STUB2(glPixelStorei, GLenum, GLint)
STUB2(glPolygonMode, GLenum, GLenum)
STUB0(glPopMatrix)
STUB0(glPushMatrix)
STUB1(glReadBuffer, GLenum)
STUB4(glRotatef, GLfloat, GLfloat, GLfloat, GLfloat)
STUB3(glScalef, GLfloat, GLfloat, GLfloat)
STUB1(glShadeModel, GLenum)
STUB2(glTexCoord2f, GLfloat, GLfloat)
STUB3(glTexEnvf, GLenum, GLenum, GLfloat)
STUB3(glTexParameterf, GLenum, GLenum, GLfloat)
STUB3(glTranslatef, GLfloat, GLfloat, GLfloat)
STUB2(glVertex2f, GLfloat, GLfloat)
STUB3(glVertex3f, GLfloat, GLfloat, GLfloat)
STUB1(glVertex3fv, const GLfloat *)
STUB4(glViewport, GLint, GLint, GLsizei, GLsizei)

void glFrustum (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	(void)l; (void)r; (void)b; (void)t; (void)n; (void)f;
}

void glOrtho (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	(void)l; (void)r; (void)b; (void)t; (void)n; (void)f;
}

void glTexImage2D (GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h,
		GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
	(void)target; (void)level; (void)internal; (void)w; (void)h; (void)border;
	(void)format; (void)type; (void)pixels;
}

void glTexSubImage2D (GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h,
		GLenum format, GLenum type, const GLvoid *pixels)
{
	(void)target; (void)level; (void)x; (void)y; (void)w; (void)h;
	(void)format; (void)type; (void)pixels;
}
