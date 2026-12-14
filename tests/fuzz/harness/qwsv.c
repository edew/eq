/*
qwsv.c -- libFuzzer harness on the QuakeWorld server (QW/server).

  qw_sv_packet   UDP packets to qwsv on start.bsp: (u8 source, u16 length,
                 bytes)*, from one of four client addresses, a server frame
                 after each. Connectionless packets (getchallenge, connect,
                 status, rcon, ...), netchan and SV_ExecuteClientMessage.

The challenge for each of the four addresses is fixed at 1000 + index, so
a connect packet in the corpus stays valid (tests/fuzz/make_corpus.py).
Clients are dropped after each input. See fuzz.h for how errors are
handled.
*/

#include "qwsvdef.h"
#include "simlink.h"
#include "fuzz.h"

#define CLIENT_ADDRS	4

static void Flush (void)
{
	Sim_SendReply ();
}

static void ClientAddr (int index, sim_addr_t *a)
{
	memset (a, 0, sizeof(*a));
	a->ip[0] = 10;
	a->ip[1] = 0;
	a->ip[2] = 0;
	a->ip[3] = 2 + index;
	a->port = 27001;
}

static void DoFrame (void *arg)
{
	SV_Frame (*(float *)arg);
}

static int Frame (float dt)
{
	int r = Fuzz_Call (DoFrame, &dt);
	Flush ();
	return r;
}

static void DoMap (void *arg)
{
	Cmd_ExecuteString ("map start");
}

/* One challenge per client address, with known values. */
static void FixChallenges (void)
{
	static const char get[] = "\xff\xff\xff\xffgetchallenge\n";
	sim_addr_t a;
	int i, j;

	/* a frame each, a second apart: SVC_GetChallenge replaces the
	oldest slot, and slots made in the same second (challenge_t.time is
	an int) are equally old */
	for (i = 0; i < CLIENT_ADDRS; i++) {
		ClientAddr (i, &a);
		Sim_InjectPacket (&a, get, sizeof(get) - 1);
		Frame (1.0f);
	}
	for (j = 0; j < MAX_CHALLENGES; j++) {
		for (i = 0; i < CLIENT_ADDRS; i++) {
			netadr_t *n = &svs.challenges[j].adr;
			if (n->ip[0] == 10 && n->ip[3] == 2 + i)
				svs.challenges[j].challenge = 1000 + i;
		}
	}
}

static void Init (void)
{
	static quakeparms_t parms;
	char **argv;
	int argc;

	argc = Fuzz_Args (&argv, "10.0.0.1:27500", NULL);
	Sim_Init (argc, argv);
	COM_InitArgv (argc, argv);
	parms.argc = com_argc;
	parms.argv = com_argv;
	parms.memsize = 32 * 1024 * 1024;
	parms.membase = malloc (parms.memsize);
	parms.basedir = (char *)Fuzz_Basedir ();
	SV_Init (&parms);
	Frame (0.1f);
	FixChallenges ();
}

static void DoDrop (void *arg)
{
	client_t *cl = arg;
	SV_DropClient (cl);
}

int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	static int ready;
	fuzz_reader_t r = { data, size, 0 };
	sim_addr_t a;
	int n, i;

	if (!ready) {
		Init ();
		ready = 1;
	}
	if (sv.state != ss_active) {
		Fuzz_Call (DoMap, NULL);
		Flush ();
		if (sv.state != ss_active)
			return 0;
	}
	for (n = 0; n < FUZZ_MAX_PACKETS; n++) {
		int source = Fuzz_ReadByte (&r);
		int len = Fuzz_ReadShort (&r);
		if (source < 0 || len < 0)
			break;
		if ((size_t)len > r.size - r.pos)
			len = r.size - r.pos;
		if (len > MAX_MSGLEN)
			len = MAX_MSGLEN;
		ClientAddr (source % CLIENT_ADDRS, &a);
		Sim_InjectPacket (&a, r.data + r.pos, len);
		r.pos += len;
		if (Frame (0.02f))
			break;		/* SV_Error: the server would have exited */
	}
	for (i = 0; i < 3 && sv.state == ss_active; i++)
		Frame (0.02f);
	Sim_ClearPackets ();
	for (i = 0; i < MAX_CLIENTS; i++)
		if (svs.clients[i].state != cs_free && svs.clients[i].state != cs_zombie)
			Fuzz_Call (DoDrop, &svs.clients[i]);
	for (i = 0; i < MAX_CLIENTS; i++)
		svs.clients[i].state = cs_free;
	Flush ();
	if (fuzz_errors) {
		/* after SV_Error the server state is not to be trusted:
		start again */
		fuzz_errors = 0;
		sv.state = ss_dead;
	}
	return 0;
}
