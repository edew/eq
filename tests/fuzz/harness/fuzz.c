/*
fuzz.c -- shared support for the libFuzzer harnesses (see fuzz.h).
*/

#include "fuzz.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "simlink.h"

#ifndef EQ_ROOT
#error EQ_ROOT must name the repository root
#endif

jmp_buf		fuzz_jmp;
volatile int	fuzz_armed;
int		fuzz_errors;
char		fuzz_last_error[256];

static char	basedir[512];

static void Die (const char *what)
{
	fprintf (stderr, "harness: %s: %s\n", what, strerror (errno));
	abort ();
}

static void MakeDirs (const char *path)
{
	char tmp[1024];
	char *p;

	snprintf (tmp, sizeof(tmp), "%s", path);
	for (p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			mkdir (tmp, 0755);
			*p = '/';
		}
	}
	mkdir (tmp, 0755);
}

static void Link (const char *target, const char *name)
{
	char path[1024];

	snprintf (path, sizeof(path), "%s/%s", basedir, name);
	if (symlink (target, path) != 0 && errno != EEXIST)
		Die (path);
}

const char *Fuzz_Basedir (void)
{
	const char *data = getenv ("EQ_DATA");	/* the directory with pak0.pak */
	const char *tmp = getenv ("TMPDIR");
	char path[1024];

	if (basedir[0])
		return basedir;
	if (!data)
		data = EQ_ROOT "/id1";
	if (!tmp)
		tmp = "/tmp";
	snprintf (basedir, sizeof(basedir), "%s/eqfuzz-XXXXXX", tmp);
	if (!mkdtemp (basedir))
		Die ("mkdtemp");
	MakeDirs (Fuzz_Basedir_Sub ("id1"));
	MakeDirs (Fuzz_Basedir_Sub ("qw"));
	snprintf (path, sizeof(path), "%s/pak0.pak", data);
	Link (path, "id1/pak0.pak");
	snprintf (path, sizeof(path), "%s/pak1.pak", data);
	if (access (path, R_OK) == 0)
		Link (path, "id1/pak1.pak");
	Link (EQ_ROOT "/qw-qc/qwprogs.dat", "qw/qwprogs.dat");
	return basedir;
}

const char *Fuzz_Basedir_Sub (const char *rel)
{
	static char path[1024];

	snprintf (path, sizeof(path), "%s/%s", basedir, rel);
	return path;
}

void Fuzz_Hook (int quit, const char *text)
{
	if (!fuzz_armed) {
		fprintf (stderr, "harness: engine %s outside Fuzz_Call: %s\n",
				quit ? "quit" : "error", text);
		abort ();
	}
	fuzz_errors++;
	snprintf (fuzz_last_error, sizeof(fuzz_last_error), "%s", text);
	fuzz_armed = 0;
	longjmp (fuzz_jmp, 1);
}

int Fuzz_Call (void (*fn) (void *), void *arg)
{
	fuzz_armed = 1;
	if (setjmp (fuzz_jmp) != 0)
		return 1;	/* Fuzz_Hook cleared fuzz_armed */
	fn (arg);
	fuzz_armed = 0;
	return 0;
}

static void Hook (int quit, const char *text)
{
	Fuzz_Hook (quit, text);
}

int Fuzz_Args (char ***argv_out, const char *simaddr, const char **extra)
{
	static char *argv[64];
	static char fdtext[16];
	int argc = 0;
	int fd;

	fd = open ("/dev/null", O_RDWR);
	if (fd < 0)
		Die ("/dev/null");
	snprintf (fdtext, sizeof(fdtext), "%d", fd);
	argv[argc++] = "eq-fuzz";
	argv[argc++] = "-basedir";
	argv[argc++] = (char *)Fuzz_Basedir ();
	argv[argc++] = "-simfd";
	argv[argc++] = fdtext;
	argv[argc++] = "-simaddr";
	argv[argc++] = (char *)simaddr;
	while (extra && *extra && argc < 63)
		argv[argc++] = (char *)*extra++;
	argv[argc] = NULL;
	Sim_ErrorHook = Hook;
	*argv_out = argv;
	return argc;
}

void Fuzz_WriteFile (const char *relpath, const uint8_t *data, size_t size)
{
	char path[1024];
	char *slash;
	FILE *f;

	snprintf (path, sizeof(path), "%s/%s", Fuzz_Basedir (), relpath);
	slash = strrchr (path, '/');
	*slash = 0;
	MakeDirs (path);
	*slash = '/';
	f = fopen (path, "wb");
	if (!f)
		Die (path);
	if (size && fwrite (data, 1, size, f) != size)
		Die (path);
	fclose (f);
}

void Fuzz_RemoveFile (const char *relpath)
{
	char path[1024];

	snprintf (path, sizeof(path), "%s/%s", Fuzz_Basedir (), relpath);
	unlink (path);
}

int Fuzz_ReadByte (fuzz_reader_t *r)
{
	if (r->pos >= r->size)
		return -1;
	return r->data[r->pos++];
}

int Fuzz_ReadShort (fuzz_reader_t *r)
{
	int lo, hi;

	lo = Fuzz_ReadByte (r);
	hi = Fuzz_ReadByte (r);
	if (lo < 0 || hi < 0)
		return -1;
	return lo | (hi << 8);
}
