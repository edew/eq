/*
sim_glue.c -- NetQuake under the simulator (see sim/simproto.h).

The simulator owns time and input: each FRAME message is one Host_Frame with
the given time step, after its key, mouse and console events are applied.
*/

#include "quakedef.h"
#include "simlink.h"

static void Sim_ApplyEvents (void)
{
	int i;
	const sim_event_t *e;

	for (i = 0; i < Sim_NumEvents (); i++) {
		e = Sim_Event (i);
		switch (e->kind) {
		case SIM_EVENT_KEY:
			if (e->a >= 0 && e->a < 256)
				Key_Event (e->a, e->b != 0);
			break;
		case SIM_EVENT_MOUSE:
			IN_SimMouse (e->a, e->b);
			break;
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
	p.program = SIM_PROGRAM_NQ;
	p.host_frames = host_framecount;
	p.cl_state = cls.state;
	p.cl_signon = cls.signon;
	p.cl_time = cl.time;
	if (cl.viewentity > 0 && cl.viewentity < MAX_EDICTS) {
		for (i = 0; i < 3; i++)
			p.origin[i] = cl_entities[cl.viewentity].origin[i];
	}
	for (i = 0; i < 3; i++)
		p.angles[i] = cl.viewangles[i];
	p.health = cl.stats[STAT_HEALTH];
	p.sv_active = sv.active;
	if (sv.active) {
		for (i = 0; i < svs.maxclients; i++)
			if (svs.clients[i].active)
				p.sv_clients++;
		p.sv_edicts = sv.num_edicts;
		p.sv_time = sv.time;
	}
	Sim_Probe (&p);
}

void Sim_MainLoop (void)
{
	double dt;

	Sim_SendReply ();	// everything Host_Init printed

	for (;;) {
		dt = Sim_ReadFrame ();
		if (dt < 0)
			Sys_Quit ();
		Sim_ApplyEvents ();
		Host_Frame (dt);
		Sim_SendProbe ();
		Sim_SendReply ();
	}
}
