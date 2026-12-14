/*
simulator_link.h -- engine side of the simulator protocol (see
simulator_protocol.h).

Linked into every engine binary. Inactive unless the process was started
with -simfd; then the engine's main loop, clock, network and input all come
from the simulator.

Every buffer behind this interface is static and has an explicit capacity; a
malformed or oversized message from the simulator is a protocol error and
ends the process.
*/

#ifndef SIMULATOR_LINK_H
#define SIMULATOR_LINK_H

#include <stdint.h>

#include "simulator_protocol.h"

constexpr int32_t SIMULATOR_EVENT_KEY = 1;
constexpr int32_t SIMULATOR_EVENT_MOUSE = 2;
constexpr int32_t SIMULATOR_EVENT_TEXT = 3;

typedef struct {
    int32_t kind;           /* simulator_event_* */
    int32_t operand_first;  /* key | dx */
    int32_t operand_second; /* down | dy */
    const char *text;       /* SIMULATOR_EVENT_TEXT: NUL-terminated */
} simulator_event_t;

extern bool simulator_active;                       /* started with -simfd */
extern simulator_address_t simulator_local_address; /* from -simaddr */

/* Reports a failed assertion and ends the process (see simulator_assert). */
[[noreturn]] void simulator_assertion_failed(const char *file, int32_t line);

/* An always-on assertion for the link code and the harnesses. A failure ends
the process through simulator_assertion_failed (the recovery action: report
and exit), naming the place. Not named assert_true: the engines have their
own, and the two must not meet at link time. Inline, so that the static
analyzer sees the condition hold afterwards. */
inline void simulator_assert(
    bool condition, const char *file = __builtin_FILE(), int32_t line = __builtin_LINE()
) {
    if (!condition) {
        simulator_assertion_failed(file, line);
    }
}

/* Called first by system_error (quit false) and system_quit (quit true). It
may end the calling thread; if it returns, the engine exits as usual. A weak
no-op in the engines; test harnesses (tests/fuzz/harness) link a strong
definition over it. */
void simulator_error_hook(bool quit, const char *text);

/* For test harnesses: queue an inbound packet as if it came in a FRAME, and
drop all queued packets. */
void simulator_packet_inject(const simulator_address_t *from, const void *data, int32_t length);
void simulator_packets_clear(void);

/* Parses -simfd / -simaddr. Call first thing in main; harmless without them. */
void simulator_initialize(int32_t argument_count, const char **argument_values);

/* The virtual clock in seconds: the frame's start time plus 100us per call
this frame, so busy-wait timeouts still expire; the call sequence is
deterministic. */
[[nodiscard]] double simulator_time(void);

/* Blocks for the next FRAME (returns its time step in seconds, after
advancing the clock) or QUIT (returns a negative number). */
[[nodiscard]] double simulator_frame_read(void);

/* Input events of the current frame, in order. */
[[nodiscard]] int32_t simulator_events_count(void);
[[nodiscard]] const simulator_event_t *simulator_event(int32_t index);

/* Pops the next inbound packet of the current frame into buffer. Returns its
length, or -1 when there are no more. */
[[nodiscard]] int32_t
simulator_packet_next(simulator_address_t *from, uint8_t *buffer, int32_t buffer_length);

void simulator_packet_send(const simulator_address_t *to, const void *data, int32_t length);
void simulator_log(const char *text);
void simulator_probe_add(const simulator_probe_t *probe);
void simulator_frame_hash_add(uint32_t frame, uint64_t hash);

/* Sends everything queued since the last reply. */
void simulator_reply_send(void);

/* Sends any pending output and an EXIT message. The caller then exits. */
void simulator_exit(int32_t reason, int32_t code, const char *text);

#ifdef ENGINE_MAIN_RENAMED
// The fuzz build renames each engine's main (see Makefile); the harness never
// calls it, but the definition needs a prototype. Unavoidable conditional:
// without the rename the engine's own main must stay the program entry.
int32_t engine_main(int32_t argument_count, char **argument_values);
#endif

#endif
