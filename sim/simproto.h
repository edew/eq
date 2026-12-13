/*
simproto.h -- the lockstep protocol between the simulator (eqsim) and an
engine process (glquake, qwsv, glqwcl) started with -simfd.

Shared by the engine (C, gnu89, i386) and the simulator (C++, native), so it
uses only fixed-width types and explicit little-endian layout; both ends run
on the same machine.

A message is a header followed by `length` payload bytes. The payload of
FRAME and REPLY is a sequence of records, each a record header followed by
`length` bytes. Every size is bounded below.

    engine                         simulator
      | ---- REPLY (startup) ---->  |   output of Host_Init / SV_Init
      | <--- FRAME --------------   |   time step, input, packets in
      | ---- REPLY -------------->  |   packets out, log, probe, frame hash
      |          ... repeat ...     |
      | <--- QUIT ---------------   |   clean shutdown
      | ---- EXIT --------------->  |   last message, on any exit path
*/

#ifndef SIMPROTO_H
#define SIMPROTO_H

#include <stdint.h>

#define SIM_PROTOCOL_VERSION	1

#define SIM_MESSAGE_MAX		(512 * 1024)	// whole message, payload included
#define SIM_PACKET_MAX		8192		// >= MAX_MSGLEN + headers in both trees
#define SIM_PACKETS_MAX		256		// per direction per frame
#define SIM_EVENTS_MAX		256		// input events per frame
#define SIM_TEXT_MAX		1024		// one console text event
#define SIM_LOG_MAX		(256 * 1024)	// log text per reply

/* message types */
enum {
	SIM_MSG_FRAME = 1,	/* sim -> engine: run one frame */
	SIM_MSG_QUIT = 2,	/* sim -> engine: shut down */
	SIM_MSG_REPLY = 3,	/* engine -> sim: output of one frame */
	SIM_MSG_EXIT = 4	/* engine -> sim: process is exiting */
};

typedef struct {
	uint32_t	type;
	uint32_t	length;		/* payload bytes */
} sim_msg_header_t;

/* record kinds */
enum {
	/* FRAME */
	SIM_REC_STEP = 1,	/* sim_step_t, always first */
	SIM_REC_KEY = 2,	/* sim_key_t */
	SIM_REC_MOUSE = 3,	/* sim_mouse_t */
	SIM_REC_TEXT = 4,	/* console text, not terminated */
	SIM_REC_PACKET_IN = 5,	/* sim_addr_t + datagram */
	/* REPLY */
	SIM_REC_PACKET_OUT = 16,	/* sim_addr_t + datagram */
	SIM_REC_LOG = 17,	/* console/log text */
	SIM_REC_PROBE = 18,	/* sim_probe_t */
	SIM_REC_FRAMEHASH = 19,	/* sim_framehash_t */
	/* EXIT */
	SIM_REC_EXIT = 32	/* sim_exit_t + message text */
};

typedef struct {
	uint16_t	kind;
	uint16_t	reserved;
	uint32_t	length;		/* bytes after this header */
} sim_rec_header_t;

typedef struct {
	uint32_t	dt_us;		/* time step for this frame */
	uint32_t	frame;		/* simulator's frame counter, for logs */
} sim_step_t;

typedef struct {
	int32_t		key;		/* engine key number (keys.h K_*, ASCII) */
	int32_t		down;
} sim_key_t;

typedef struct {
	int32_t		dx;
	int32_t		dy;
} sim_mouse_t;

typedef struct {
	uint8_t		ip[4];
	uint16_t	port;		/* host byte order */
	uint16_t	pad;
} sim_addr_t;

/* State sampled after every frame, for oracles and the trace hash. Fields
that do not apply to a program are zero. */
typedef struct {
	int32_t		program;	/* SIM_PROGRAM_* */
	int32_t		host_frames;	/* frames the engine actually ran */
	int32_t		cl_state;	/* cls.state */
	int32_t		cl_signon;	/* NQ cls.signon / QW validsequence != 0 */
	float		cl_time;	/* cl.time (QW: realtime) */
	float		origin[3];	/* local player's predicted/view origin */
	float		angles[3];	/* local player's view angles */
	int32_t		health;		/* cl.stats[STAT_HEALTH] */
	int32_t		sv_active;	/* server running a map */
	int32_t		sv_clients;	/* connected clients */
	int32_t		sv_edicts;	/* sv.num_edicts */
	float		sv_time;	/* sv.time */
} sim_probe_t;

enum {
	SIM_PROGRAM_NQ = 1,
	SIM_PROGRAM_QWSV = 2,
	SIM_PROGRAM_QWCL = 3
};

typedef struct {
	uint32_t	frame;		/* rendered frame number */
	uint32_t	hash_lo;
	uint32_t	hash_hi;
} sim_framehash_t;

enum {
	SIM_EXIT_QUIT = 0,		/* normal quit */
	SIM_EXIT_SYS_ERROR = 1,		/* Sys_Error / fatal Host_Error */
	SIM_EXIT_PROTOCOL = 2		/* engine could not parse a message */
};

typedef struct {
	int32_t		reason;		/* SIM_EXIT_* */
	int32_t		code;		/* process exit status */
} sim_exit_t;

#endif
