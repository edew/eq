/*
simlink.h -- engine side of the simulator protocol (see simproto.h).

Linked into every engine binary. Inactive unless the process was started
with -simfd; then the engine's main loop, clock, network and input all come
from the simulator.
*/

#ifndef SIMLINK_H
#define SIMLINK_H

#include "simproto.h"

enum {
	SIM_EVENT_KEY = 1,
	SIM_EVENT_MOUSE = 2,
	SIM_EVENT_TEXT = 3
};

typedef struct {
	int		kind;		/* SIM_EVENT_* */
	int		a, b;		/* key, down | dx, dy */
	const char	*text;		/* SIM_EVENT_TEXT: NUL-terminated */
} sim_event_t;

extern int	sim_active;		/* started with -simfd */
extern sim_addr_t	sim_local_addr;	/* from -simaddr */

/* Set by test harnesses (tests/fuzz/harness): called first by Sys_Error
(quit 0) and Sys_Quit (quit 1). It may longjmp; if it returns, the engine
exits as usual. NULL in the engines. */
extern void (*Sim_ErrorHook) (int quit, const char *text);

/* For test harnesses: queue an inbound packet as if it came in a FRAME, and
drop all queued packets. */
void Sim_InjectPacket (const sim_addr_t *from, const void *data, int length);
void Sim_ClearPackets (void);

/* Parses -simfd / -simaddr. Call first thing in main; harmless without them. */
void Sim_Init (int argc, char **argv);

/* The virtual clock in seconds: the frame's start time plus 100us per call
this frame, so busy-wait timeouts still expire; the call sequence is
deterministic. */
double Sim_Time (void);

/* Blocks for the next FRAME (returns its time step in seconds, after
advancing the clock) or QUIT (returns a negative number). */
double Sim_ReadFrame (void);

/* Input events of the current frame, in order. */
int Sim_NumEvents (void);
const sim_event_t *Sim_Event (int i);

/* Pops the next inbound packet of the current frame into buf. Returns its
length, or -1 when there are no more. */
int Sim_NextPacket (sim_addr_t *from, unsigned char *buf, int max);

void Sim_SendPacket (const sim_addr_t *to, const void *data, int length);
void Sim_Log (const char *text);
void Sim_Probe (const sim_probe_t *probe);
void Sim_FrameHash (unsigned int frame, unsigned long long hash);

/* Sends everything queued since the last reply. */
void Sim_SendReply (void);

/* Sends any pending output and an EXIT message. The caller then exits. */
void Sim_Exit (int reason, int code, const char *text);

#endif
