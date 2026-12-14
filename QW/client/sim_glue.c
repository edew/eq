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

static int	pumped_this_frame;
static int	in_main_loop;	// harnesses call Host_Frame without Sim_MainLoop

#ifndef SERVERONLY
void Sim_PumpInput (void)
{
	double dt;

	if (!sim_active || !in_main_loop)
		return;
	if (!pumped_this_frame) {
		pumped_this_frame = 1;	// the frame's own call: input already applied
		return;
	}
	// a modal loop inside this frame: yield to the simulator
	Sim_SendProbe ();
	Sim_SendReply ();
	dt = Sim_ReadFrame ();
	if (dt < 0)
		Sys_Quit ();
	sim_frames++;
	Sim_ApplyEvents ();
}
#endif

void Sim_MainLoop (void)
{
	double dt;

	in_main_loop = 1;

	Sim_SendReply ();	// everything printed during initialisation

	for (;;) {
		dt = Sim_ReadFrame ();
		if (dt < 0)
			Sys_Quit ();
		Sim_ApplyEvents ();
		pumped_this_frame = 0;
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
