/*
sim_glue.c -- QuakeWorld under the simulator (see sim/simproto.h).

Built into both qwsv (SERVERONLY) and glqwcl. Each FRAME message is one
SV_Frame / Host_Frame with the given time step, after its events (console
text; for the client also keys and mouse) are applied. Packets are
exchanged through net_udp.c.
*/

#ifdef SERVERONLY
#include "qwsvdef.h"
#else
#include "quakedef.h"
#endif
#include "simlink.h"

static int	sim_frames;

static void Sim_ApplyEvents (void)
{
	int i;
	const sim_event_t *e;

	for (i = 0; i < Sim_NumEvents (); i++) {
		e = Sim_Event (i);
		switch (e->kind) {
#ifndef SERVERONLY
		case SIM_EVENT_KEY:
			if (e->a >= 0 && e->a < 256)
				Key_Event (e->a, e->b != 0);
			break;
		case SIM_EVENT_MOUSE:
			IN_SimMouse (e->a, e->b);
			break;
#endif
		case SIM_EVENT_TEXT:
			Cbuf_AddText ((char *)e->text);
			break;
		}
	}
}

static void Sim_SendProbe (void)
{
	sim_probe_t p;
	int i;

	memset (&p, 0, sizeof(p));
	p.host_frames = sim_frames;
#ifdef SERVERONLY
	p.program = SIM_PROGRAM_QWSV;
	p.sv_active = sv.state != ss_dead;
	for (i = 0; i < MAX_CLIENTS; i++)
		if (svs.clients[i].state != cs_free)
			p.sv_clients++;
	p.sv_edicts = sv.num_edicts;
	p.sv_time = sv.time;
#else
	p.program = SIM_PROGRAM_QWCL;
	p.host_frames = host_framecount;
	p.cl_state = cls.state;
	p.cl_signon = cl.validsequence != 0;
	p.cl_time = realtime;
	for (i = 0; i < 3; i++) {
		p.origin[i] = cl.simorg[i];
		p.angles[i] = cl.viewangles[i];
	}
	p.health = cl.stats[STAT_HEALTH];
#endif
	Sim_Probe (&p);
}

void Sim_MainLoop (void)
{
	double dt;

	Sim_SendReply ();	// everything printed during initialisation

	for (;;) {
		dt = Sim_ReadFrame ();
		if (dt < 0)
			Sys_Quit ();
		Sim_ApplyEvents ();
#ifdef SERVERONLY
		SV_Frame (dt);
#else
		Host_Frame (dt);
#endif
		sim_frames++;
		Sim_SendProbe ();
		Sim_SendReply ();
	}
}
