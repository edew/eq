/*
framecap.c -- capture of rendered GL frames for golden tests (see framecap.h).
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "framecap.h"
#include "simlink.h"

static FILE		*framelog_file;
static const char	*framedump_dir;
static int		framedump_first, framedump_last;
static int		sim_frames;
static int		frame_number;
static unsigned char	*frame_pixels;
static int		frame_width, frame_height;

static void FrameCap_Fatal (const char *what, const char *arg)
{
	char text[512];

	snprintf (text, sizeof(text), "framecap: %s %s", what, arg);
	fprintf (stderr, "%s\n", text);
	if (sim_active)
		Sim_Exit (SIM_EXIT_SYS_ERROR, 1, text);
	exit (1);
}

void FrameCap_Init (int argc, char **argv, int width, int height)
{
	int i;

	for (i = 1; i < argc; i++) {
		if (!strcmp (argv[i], "-framelog") && i + 1 < argc) {
			framelog_file = fopen (argv[i + 1], "w");
			if (!framelog_file)
				FrameCap_Fatal ("couldn't open -framelog file", argv[i + 1]);
		} else if (!strcmp (argv[i], "-framedump") && i + 3 < argc) {
			framedump_dir = argv[i + 1];
			framedump_first = atoi (argv[i + 2]);
			framedump_last = atoi (argv[i + 3]);
		} else if (!strcmp (argv[i], "-simframes")) {
			sim_frames = sim_active;
		}
	}

	if (!framelog_file && !framedump_dir && !sim_frames)
		return;
	frame_width = width;
	frame_height = height;
	frame_pixels = malloc (width * height * 3);
	if (!frame_pixels)
		FrameCap_Fatal ("couldn't allocate the capture buffer", "");
}

// Optimised even in debug builds: it runs over every pixel of every frame.
__attribute__((optimize("O2")))
static unsigned long long FrameCap_Hash (const unsigned char *data, int size)
{
	unsigned long long hash = 0xcbf29ce484222325ULL;
	unsigned int word;
	int i;

	for (i = 0; i + 4 <= size; i += 4) {
		memcpy (&word, data + i, 4);
		hash ^= word;
		hash *= 0x100000001b3ULL;
	}
	for ( ; i < size; i++) {
		hash ^= data[i];
		hash *= 0x100000001b3ULL;
	}
	return hash;
}

static void FrameCap_Dump (void)
{
	char name[1024];
	FILE *f;
	int row;

	snprintf (name, sizeof(name), "%s/%06d.ppm", framedump_dir, frame_number);
	f = fopen (name, "wb");
	if (!f)
		FrameCap_Fatal ("couldn't write", name);
	fprintf (f, "P6\n%d %d\n255\n", frame_width, frame_height);
	// GL rows are bottom-up
	for (row = frame_height - 1; row >= 0; row--)
		fwrite (frame_pixels + row * frame_width * 3, 1, frame_width * 3, f);
	fclose (f);
}

void FrameCap_Capture (int host_framecount)
{
	unsigned long long hash;

	if (!frame_pixels)
		return;

	glPixelStorei (GL_PACK_ALIGNMENT, 1);
	glReadBuffer (GL_BACK);
	glReadPixels (0, 0, frame_width, frame_height, GL_RGB, GL_UNSIGNED_BYTE,
				  frame_pixels);

	if (framelog_file || sim_frames) {
		hash = FrameCap_Hash (frame_pixels, frame_width * frame_height * 3);
		if (framelog_file)
			fprintf (framelog_file, "%d %d %016llx\n", frame_number,
					 host_framecount, hash);
		if (sim_frames)
			Sim_FrameHash (frame_number, hash);
	}

	if (framedump_dir && frame_number >= framedump_first &&
			frame_number <= framedump_last)
		FrameCap_Dump ();

	frame_number++;
}

void FrameCap_Shutdown (void)
{
	if (framelog_file) {
		fclose (framelog_file);
		framelog_file = NULL;
	}
}
