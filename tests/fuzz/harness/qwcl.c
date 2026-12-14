/*
qwcl.c -- libFuzzer harnesses on the QuakeWorld client (QW/client).

  qw_demo   a .qwd demo, played with timedemo: CL_GetDemoMessage, the
            server message parser (CL_ParseServerMessage), delta-compressed
            entities and players, prediction and the renderer on stub GL
  qw_skin   a PCX file, loaded as a player skin by Skin_Cache

See fuzz.h for how errors are handled.
*/

#include "quakedef.h"
#include "simlink.h"
#include "fuzz.h"

extern jmp_buf	host_abort;
extern sizebuf_t	cmd_text;

static int Call (void (*fn) (void *), void *arg)
{
	if (setjmp (host_abort))
		return 2;
	return Fuzz_Call (fn, arg);
}

static void Flush (void)
{
	Sim_SendReply ();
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
		cmd_text.cursize = 0;
	Flush ();
	return r;
}

static void Init (void)
{
	static quakeparms_t parms;
	static const char *extra[] = {
		"-nosound", "-nocdaudio", "-nomouse", "-nojoy",
		"-width", "320", "-height", "240", NULL
	};
	char **argv;
	int argc;

	argc = Fuzz_Args (&argv, "10.0.0.2:27001", extra);
	Sim_Init (argc, argv);
	COM_InitArgv (argc, argv);
	parms.argc = com_argc;
	parms.argv = com_argv;
	parms.memsize = 32 * 1024 * 1024;
	parms.membase = malloc (parms.memsize);
	parms.basedir = (char *)Fuzz_Basedir ();
	Host_Init (&parms);
	Execute ("");
	cmd_text.cursize = 0;
	Flush ();
}

#if defined(HARNESS_qw_demo)

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	int i;

	if (!ready) {
		Init ();
		ready = 1;
	}
	Fuzz_WriteFile ("qw/fuzz.qwd", data, size);
	Execute ("timedemo fuzz\n");
	for (i = 0; i < 600 && cls.demoplayback; i++)
		Frame (0.02f);
	if (cls.demoplayback)
		CL_StopPlayback ();
	CL_Disconnect ();
	cls.timedemo = false;
	cmd_text.cursize = 0;
	Flush ();
	return 0;
}

#elif defined(HARNESS_qw_skin)

static void DoSkin (void *arg)
{
	Skin_Cache ((skin_t *)arg);
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	static skin_t skin;

	if (!ready) {
		Init ();
		ready = 1;
	}
	Fuzz_WriteFile ("qw/skins/fuzz.pcx", data, size);
	memset (&skin, 0, sizeof(skin));
	strcpy (skin.name, "fuzz");
	Call (DoSkin, &skin);
	if (Cache_Check (&skin.cache))
		Cache_Free (&skin.cache);
	Flush ();
	return 0;
}

#else
#error define one HARNESS_ macro
#endif
