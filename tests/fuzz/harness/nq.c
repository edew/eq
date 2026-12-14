/*
nq.c -- libFuzzer harnesses on NetQuake (WinQuake/), one per HARNESS_* macro.

  nq_demo        a demo file, played with timedemo: the client's server
                 message parser (CL_ParseServerMessage), entity relinking
                 and the renderer, on stub GL
  nq_sv_message  client-to-server messages (u8 flags, u16 length, bytes)*
                 sent over the loopback connection of a local game on
                 start.bsp, a frame after each: SV_ReadClientMessage and
                 the commands clients may run
  nq_cmd         console text: Cbuf, Cmd, aliases, cvars, COM_Parse, most
                 commands (the slow or process-ending ones are refused)
  nq_model       a model file (.mdl, .spr or .bsp: the loader goes by its
                 magic number), loaded by Mod_ForName
  nq_wad         a WAD2 file, loaded by W_LoadWadFile, every lump looked up
  nq_pak         a pack file, loaded by COM_LoadPackFile, files read back
  nq_progs       a progs.dat: a server spawns on start.bsp with it, then
                 runs physics frames (QuakeC execution and the builtins)

See fuzz.h for how errors are handled.
*/

#include "quakedef.h"
#include "simlink.h"
#include "fuzz.h"

#include <ctype.h>
#include <unistd.h>

extern jmp_buf	host_abortserver;
extern sizebuf_t	cmd_text;
extern int	numgltextures;
extern int	wad_numlumps;
extern lumpinfo_t	*wad_lumps;
extern byte	*wad_base;
extern int	host_hunklevel;

/* private to common.c: copied (the layout must match) */
typedef struct
{
	char    name[MAX_QPATH];
	int             filepos, filelen;
} packfile_t;

typedef struct pack_s
{
	char    filename[MAX_OSPATH];
	int             handle;
	int             numfiles;
	packfile_t      *files;
} pack_t;

pack_t *COM_LoadPackFile (char *packfile);
model_t *Mod_FindName (char *name);

typedef struct searchpath_s
{
	char    filename[MAX_OSPATH];
	pack_t  *pack;
	struct searchpath_s *next;
} searchpath_t;
extern searchpath_t	*com_searchpaths;

static int	textures_at_init;

/* Fuzz_Call plus Host_Error, which longjmps to host_abortserver. Host_Frame
sets that itself, so each Host_Frame call needs its own Call. */
static int Call (void (*fn) (void *), void *arg)
{
	if (setjmp (host_abortserver))
		return 2;
	return Fuzz_Call (fn, arg);
}

static void Flush (void)
{
	Sim_SendReply ();	/* to /dev/null: empties the reply buffer */
}

static void DoFrame (void *arg)
{
	Host_Frame (*(float *)arg);
}

static int Frame (float dt)
{
	int r = Call (DoFrame, &dt);
	Flush ();
	return r;
}

static void DoExecute (void *arg)
{
	Cbuf_AddText ((char *)arg);
	Cbuf_Execute ();
}

static int Execute (const char *text)
{
	int r = Call (DoExecute, (void *)text);
	if (r)
		cmd_text.cursize = 0;	/* drop the rest of the failed text */
	Flush ();
	return r;
}

static void Init (void)
{
	static quakeparms_t parms;
	static const char *extra[] = {
		"-nosound", "-nocdaudio", "-nomouse", "-nojoy", "-noudp",
		"-width", "320", "-height", "240", NULL
	};
	char **argv;
	int argc;

	argc = Fuzz_Args (&argv, "10.0.0.1:26000", extra);
	Sim_Init (argc, argv);
	COM_InitArgv (argc, argv);
	parms.argc = com_argc;
	parms.argv = com_argv;
	parms.memsize = 32 * 1024 * 1024;
	parms.membase = malloc (parms.memsize);
	parms.basedir = (char *)Fuzz_Basedir ();
	Host_Init (&parms);
	Execute ("");		/* quake.rc */
	cls.demonum = -1;	/* no demo loop */
	CL_Disconnect ();
	cmd_text.cursize = 0;
	Flush ();
	textures_at_init = numgltextures;
}

/* A local game on start.bsp with the client fully signed on. */
static int StartGame (void)
{
	int i;

	if (sv.active && cls.state == ca_connected && cls.signon == SIGNONS)
		return 1;
	Execute ("map start\n");
	for (i = 0; i < 200 && cls.signon != SIGNONS; i++)
		Frame (0.05f);
	return cls.signon == SIGNONS;
}

#if defined(HARNESS_nq_demo)

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	int i;

	if (!ready) {
		Init ();
		ready = 1;
	}
	/* The first line is the CD track. CL_PlayDemo_f reads it with
	getc until '\n' and never stops at EOF: a known hang (see
	tests/fuzz/known/nq_demo.txt), so such inputs are refused. */
	if (!memchr (data, '\n', size < 16 ? size : 16))
		return -1;
	Fuzz_WriteFile ("id1/fuzz.dem", data, size);
	cls.demonum = -1;
	Execute ("timedemo fuzz\n");
	for (i = 0; i < 600 && cls.demoplayback; i++)
		Frame (0.02f);
	if (cls.demoplayback)
		CL_StopPlayback ();
	CL_Disconnect ();
	cls.timedemo = false;
	Flush ();
	return 0;
}

#elif defined(HARNESS_nq_sv_message)

static void DoSend (void *arg)
{
	sizebuf_t *m = arg;
	if (m->cursize == 0)
		return;
	if (cls.netcon && NET_CanSendMessage (cls.netcon))
		NET_SendMessage (cls.netcon, m);
}

static void DoSendUnreliable (void *arg)
{
	sizebuf_t *m = arg;
	if (m->cursize && cls.netcon)
		NET_SendUnreliableMessage (cls.netcon, m);
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	static byte buf[1024];
	sizebuf_t m;
	fuzz_reader_t r = { data, size, 0 };
	int n;

	if (!ready) {
		Init ();
		ready = 1;
	}
	if (!StartGame ())
		return 0;
	for (n = 0; n < FUZZ_MAX_PACKETS; n++) {
		int flags = Fuzz_ReadByte (&r);
		int len = Fuzz_ReadShort (&r);
		if (flags < 0 || len < 0)
			break;
		if (len > (int)sizeof(buf))
			len = sizeof(buf);
		if ((size_t)len > r.size - r.pos)
			len = r.size - r.pos;
		memset (&m, 0, sizeof(m));
		m.data = buf;
		m.maxsize = sizeof(buf);
		memcpy (buf, r.data + r.pos, len);
		m.cursize = len;
		r.pos += len;
		Call ((flags & 1) ? DoSend : DoSendUnreliable, &m);
		Frame (0.05f);
		if (!sv.active || cls.state != ca_connected)
			break;
	}
	Frame (0.05f);
	return 0;
}

#elif defined(HARNESS_nq_cmd)

/* Commands refused: they end the process, load maps or demos (slow, and
fuzzed elsewhere), or write files every time. */
static const char *refused[] = {
	"quit", "map", "changelevel", "restart", "load", "save", "playdemo",
	"timedemo", "record", "startdemos", "connect", "reconnect", "exec",
	"screenshot", "timerefresh", "demos", "stuffcmds", "listen",
	"maxplayers", "port", NULL
};

static int Refused (const char *text)
{
	char low[4096];
	int i;

	for (i = 0; text[i] && i < (int)sizeof(low) - 1; i++)
		low[i] = tolower ((unsigned char)text[i]);
	low[i] = 0;
	for (i = 0; refused[i]; i++)
		if (strstr (low, refused[i]))
			return 1;
	return 0;
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	char text[4096];

	if (!ready) {
		Init ();
		ready = 1;
	}
	if (size >= sizeof(text) - 1)
		return -1;
	memcpy (text, data, size);
	text[size] = '\n';
	text[size + 1] = 0;
	if (memchr (data, 0, size) || Refused (text))
		return -1;
	Execute (text);
	Frame (0.02f);	/* what the commands left to the next frame */
	cmd_text.cursize = 0;
	return 0;
}

#elif defined(HARNESS_nq_model)

static void DoLoad (void *arg)
{
	Mod_ForName ((char *)arg, true);
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	model_t *mod;
	int mark;

	if (!ready) {
		Init ();
		ready = 1;
	}
	Fuzz_WriteFile ("id1/progs/fuzz.mdl", data, size);
	mark = Hunk_LowMark ();
	Call (DoLoad, "progs/fuzz.mdl");
	mod = Mod_FindName ("progs/fuzz.mdl");
	/* alias models live in the cache; sprites keep a hunk pointer in
	cache.data, freed below with the hunk */
	if (mod->type == mod_alias && Cache_Check (&mod->cache))
		Cache_Free (&mod->cache);
	mod->cache.data = NULL;
	mod->needload = true;
	Hunk_FreeToLowMark (mark);
	numgltextures = textures_at_init;
	Fuzz_RemoveFile ("id1/glquake/fuzz.ms2");	/* alias mesh cache */
	Flush ();
	return 0;
}

#elif defined(HARNESS_nq_wad)

/* lumps the engine looks up in gfx.wad (W_GetLumpName is only ever
called with such literal names) */
static const char *lump_names[] = {
	"conchars", "backtile", "ibar", "sbar", "scorebar", "num_0", "anum_minus",
	"num_colon", "disc", "pause", "net", "turtle", "inv_shotgun", "sb_armor1",
	"face1", "face_invis", "complete", "inter", "ranking", "sb_quad", NULL
};

static void DoWad (void *arg)
{
	W_LoadWadFile ("fuzz.wad");
}

static void DoLump (void *arg)
{
	W_GetLumpName ((char *)arg);
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	int saved_numlumps;
	lumpinfo_t *saved_lumps;
	byte *saved_base;
	int mark;

	if (!ready) {
		Init ();
		ready = 1;
	}
	Fuzz_WriteFile ("id1/fuzz.wad", data, size);
	saved_numlumps = wad_numlumps;
	saved_lumps = wad_lumps;
	saved_base = wad_base;
	mark = Hunk_LowMark ();
	if (!Call (DoWad, NULL)) {
		int i;
		for (i = 0; lump_names[i]; i++)
			Call (DoLump, (void *)lump_names[i]);
	}
	Hunk_FreeToLowMark (mark);
	wad_numlumps = saved_numlumps;
	wad_lumps = saved_lumps;
	wad_base = saved_base;
	Flush ();
	return 0;
}

#elif defined(HARNESS_nq_pak)

static pack_t * volatile loaded;
static searchpath_t * volatile saved_paths;

static void DoPak (void *arg)
{
	static searchpath_t search;
	char name[MAX_QPATH];
	int i;

	loaded = COM_LoadPackFile ((char *)Fuzz_Basedir_Sub ("fuzz.pak"));
	if (!loaded)
		return;
	memset (&search, 0, sizeof(search));
	search.pack = loaded;
	search.next = com_searchpaths;
	saved_paths = com_searchpaths;
	com_searchpaths = &search;
	for (i = 0; i < loaded->numfiles && i < 16; i++) {
		int mark = Hunk_LowMark ();
		Q_strncpy (name, loaded->files[i].name, sizeof(name) - 1);
		name[sizeof(name) - 1] = 0;
		COM_LoadHunkFile (name);
		Hunk_FreeToLowMark (mark);
	}
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	int mark;

	if (!ready) {
		Init ();
		ready = 1;
	}
	Fuzz_WriteFile ("fuzz.pak", data, size);
	mark = Hunk_LowMark ();
	loaded = NULL;
	saved_paths = NULL;
	Call (DoPak, NULL);
	if (saved_paths)
		com_searchpaths = saved_paths;
	if (loaded)
		Sys_FileClose (loaded->handle);
	Hunk_FreeToLowMark (mark);
	Flush ();
	return 0;
}

#elif defined(HARNESS_nq_progs)

static void DoSpawn (void *arg)
{
	SV_SpawnServer ("start");
}

static void DoPhysics (void *arg)
{
	host_frametime = 0.1;
	SV_Physics ();
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	static searchpath_t search;
	searchpath_t *saved;
	int i, failed;

	if (!ready) {
		Init ();
		ready = 1;
	}
	/* progs.dat is looked up by name: a directory searched before the
	paks holds the fuzzed one */
	Fuzz_WriteFile ("fuzzprogs/progs.dat", data, size);
	memset (&search, 0, sizeof(search));
	Q_strcpy (search.filename, (char *)Fuzz_Basedir_Sub ("fuzzprogs"));
	saved = com_searchpaths;
	search.next = saved;
	com_searchpaths = &search;
	failed = Call (DoSpawn, NULL);
	com_searchpaths = saved;
	for (i = 0; !failed && sv.active && i < 10; i++)
		failed = Call (DoPhysics, NULL);
	Flush ();
	return 0;
}

#else
#error define one HARNESS_ macro
#endif
