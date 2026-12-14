/*
simulator_protocol.h -- the lockstep protocol between the simulator (eqsim) and an
engine process (glquake, qwsv, glqwcl) started with -simfd.

Shared by the engine (C++20, i386) and the simulator (C++20, native), so it
uses only fixed-width types and explicit little-endian layout; both ends run
on the same machine.

A message is a header followed by `length` payload bytes. The payload of
FRAME and REPLY is a sequence of records, each a record header followed by
`length` bytes. Every size is bounded below.

    engine                         simulator
      | ---- REPLY (startup) ---->  |   output of host_initialize / server_initialize
      | <--- FRAME --------------   |   time step, input, packets in
      | ---- REPLY -------------->  |   packets out, log, probe, frame hash
      |          ... repeat ...     |
      | <--- QUIT ---------------   |   clean shutdown
      | ---- EXIT --------------->  |   last message, on any exit path
*/

#ifndef SIMULATOR_PROTOCOL_H
#define SIMULATOR_PROTOCOL_H

#include <stdint.h>

constexpr int32_t SIMULATOR_PROTOCOL_VERSION = 1;

constexpr int32_t SIMULATOR_MESSAGE_MAX = (512 * 1024); // whole message, payload included
constexpr int32_t SIMULATOR_PACKET_MAX = 8192;          // >= MAX_MSGLEN + headers in both trees
constexpr int32_t SIMULATOR_PACKETS_MAX = 256;          // per direction per frame
constexpr int32_t SIMULATOR_EVENTS_MAX = 256;           // input events per frame
constexpr int32_t SIMULATOR_TEXT_MAX = 1024;            // one console text event
constexpr int32_t SIMULATOR_LOG_MAX = (256 * 1024);     // log text per reply

/* message types */
constexpr int32_t SIMULATOR_MESSAGE_FRAME = 1; /* sim -> engine: run one frame */
constexpr int32_t SIMULATOR_MESSAGE_QUIT = 2;  /* sim -> engine: shut down */
constexpr int32_t SIMULATOR_MESSAGE_REPLY = 3; /* engine -> sim: output of one frame */
constexpr int32_t SIMULATOR_MESSAGE_EXIT = 4;  /* engine -> sim: process is exiting */

typedef struct {
    uint32_t type;
    uint32_t length; /* payload bytes */
} simulator_message_header_t;

/* record kinds */
/* FRAME */
constexpr int32_t SIMULATOR_RECORD_STEP = 1;      /* simulator_step_t, always first */
constexpr int32_t SIMULATOR_RECORD_KEY = 2;       /* simulator_key_t */
constexpr int32_t SIMULATOR_RECORD_MOUSE = 3;     /* simulator_mouse_t */
constexpr int32_t SIMULATOR_RECORD_TEXT = 4;      /* console text, not terminated */
constexpr int32_t SIMULATOR_RECORD_PACKET_IN = 5; /* simulator_address_t + datagram */
/* REPLY */
constexpr int32_t SIMULATOR_RECORD_PACKET_OUT = 16; /* simulator_address_t + datagram */
constexpr int32_t SIMULATOR_RECORD_LOG = 17;        /* console/log text */
constexpr int32_t SIMULATOR_RECORD_PROBE = 18;      /* simulator_probe_t */
constexpr int32_t SIMULATOR_RECORD_FRAME_HASH = 19; /* simulator_frame_hash_t */
/* EXIT */
constexpr int32_t SIMULATOR_RECORD_EXIT = 32; /* simulator_exit_t + message text */

typedef struct {
    uint16_t kind;
    uint16_t reserved;
    uint32_t length; /* bytes after this header */
} simulator_record_header_t;

typedef struct {
    uint32_t delta_time_us; /* time step for this frame */
    uint32_t frame;         /* simulator's frame counter, for logs */
} simulator_step_t;

typedef struct {
    int32_t key; /* engine key number (keys.h K_*, ASCII) */
    int32_t down;
} simulator_key_t;

typedef struct {
    int32_t dx;
    int32_t dy;
} simulator_mouse_t;

typedef struct {
    uint8_t ip[4];
    uint16_t port; /* host byte order */
    uint16_t pad;
} simulator_address_t;

/* State sampled after every frame, for oracles and the trace hash. Fields
that do not apply to a program are zero. */
typedef struct {
    int32_t program;                 /* SIM_PROGRAM_* */
    int32_t host_frames;             /* frames the engine actually ran */
    int32_t client_connection_state; /* cls.state */
    int32_t client_signon;           /* NQ cls.signon / QW validsequence != 0 */
    float client_time;               /* cl.time (QW: realtime) */
    float origin[3];                 /* local player's predicted/view origin */
    float angles[3];                 /* local player's view angles */
    int32_t health;                  /* cl.stats[STAT_HEALTH] */
    int32_t server_active;           /* server running a map */
    int32_t server_clients;          /* connected clients */
    int32_t server_edicts_count;     /* sv.num_edicts */
    float server_time;               /* sv.time */
} simulator_probe_t;

constexpr int32_t SIMULATOR_PROGRAM_NQ = 1;
constexpr int32_t SIMULATOR_PROGRAM_QWSV = 2;
constexpr int32_t SIMULATOR_PROGRAM_QWCL = 3;

typedef struct {
    uint32_t frame; /* rendered frame number */
    uint32_t hash_low;
    uint32_t hash_high;
} simulator_frame_hash_t;

constexpr int32_t SIMULATOR_EXIT_QUIT = 0;         /* normal quit */
constexpr int32_t SIMULATOR_EXIT_SYSTEM_ERROR = 1; /* system_error / fatal host_error */
constexpr int32_t SIMULATOR_EXIT_PROTOCOL = 2;     /* engine could not parse a message */

typedef struct {
    int32_t reason; /* SIM_EXIT_* */
    int32_t code;   /* process exit status */
} simulator_exit_t;

#endif
