/*
simulator_link.cpp -- engine side of the simulator protocol (see
simulator_protocol.h).

All buffers are static and bounded; a malformed or oversized message from
the simulator is a protocol error and ends the process. Nothing is allocated:
the buffers below are the whole memory of the link.
*/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "simulator_link.h"

bool simulator_active;
simulator_address_t simulator_local_address;

__attribute__((weak)) void simulator_error_hook(bool /* quit */, const char * /* text */) {
}

static int32_t link_descriptor = -1;

/*
The clock: each frame starts at frame_base (the previous base plus the
frame's time step). Within a frame every call advances it by
SIMULATOR_CALL_STEP, so busy-wait loops (host_shutdown_server waits up to
three seconds for clients) finish after a bounded number of calls. If a
frame's calls ran past the next base, the next base starts after them: the
clock never goes backwards.
*/
constexpr double SIMULATOR_CALL_STEP = 1.0e-4;
static double frame_base;
static double frame_offset;

static uint8_t inbound_buffer[SIMULATOR_MESSAGE_MAX];
static uint8_t outbound_buffer[SIMULATOR_MESSAGE_MAX];
static int32_t outbound_length; /* bytes after the message header */
static char log_buffer[SIMULATOR_LOG_MAX];
static int32_t log_length;
static bool log_truncated;

static simulator_event_t events[SIMULATOR_EVENTS_MAX];
static int32_t events_count;
static char text_buffer[SIMULATOR_EVENTS_MAX][SIMULATOR_TEXT_MAX + 1];

/* Retries of an interrupted or partial read or write: a message is at most
SIMULATOR_MESSAGE_MAX bytes and each attempt moves at least one, apart from
signal interruptions, for which a generous allowance is made. */
constexpr int32_t IO_ATTEMPTS_MAX = SIMULATOR_MESSAGE_MAX + 1024;

/*
Inbound packets wait in a receive queue until the engine reads them, like a
socket buffer: an engine that skips a frame (QW's client caps its frame rate)
still gets them on its next one. The queue is bounded; when full, new packets
are dropped, as a full socket buffer would.
*/
constexpr int32_t SIMULATOR_QUEUE_MAX = SIMULATOR_PACKETS_MAX * 2;

typedef struct {
    simulator_address_t from;
    int32_t offset; /* into queue_store[queue_current] */
    int32_t length;
} simulator_packet_t;

static uint8_t queue_store[2][SIMULATOR_MESSAGE_MAX];
static int32_t queue_current;
static int32_t queue_used; /* bytes of the current store */
static simulator_packet_t queue[SIMULATOR_QUEUE_MAX];
static int32_t queue_head;  /* next to read */
static int32_t queue_count; /* entries from queue_head */

/* Set once the EXIT message has gone out, by simulator_exit or simulator_fatal. */
static bool exit_sent;

/* The last words of a failing process: an EXIT message built and written
here, without the machinery above (which asserts, and would end up back
here). Best effort: nothing is left to do if the write fails. */
static void exit_message_write(int32_t reason, const char *text) {
    static uint8_t message
        [sizeof(simulator_message_header_t) + sizeof(simulator_record_header_t) +
         sizeof(simulator_exit_t) + SIMULATOR_TEXT_MAX];
    const size_t text_length = strnlen(text, SIMULATOR_TEXT_MAX);
    const simulator_exit_t exit_record = {reason, 3};
    const simulator_record_header_t record = {
        SIMULATOR_RECORD_EXIT, 0, static_cast<uint32_t>(sizeof(exit_record) + text_length)
    };
    const simulator_message_header_t header = {
        SIMULATOR_MESSAGE_EXIT, static_cast<uint32_t>(sizeof(record) + record.length)
    };
    size_t length = 0;

    memcpy(message, &header, sizeof(header));
    length += sizeof(header);
    memcpy(message + length, &record, sizeof(record));
    length += sizeof(record);
    memcpy(message + length, &exit_record, sizeof(exit_record));
    length += sizeof(exit_record);
    memcpy(message + length, text, text_length);
    length += text_length;
    for (size_t done = 0; done < length;) {
        const ssize_t written = write(link_descriptor, message + done, length - done);
        if (written <= 0) {
            return;
        }
        done += static_cast<size_t>(written);
    }
}

[[noreturn]] static void simulator_fatal(const char *what) {
    // Best effort: stderr is the only place left to say what went wrong.
    (void)fprintf(stderr, "simlink: %s\n", what);
    if (link_descriptor >= 0 && !exit_sent) {
        exit_sent = true;
        exit_message_write(SIMULATOR_EXIT_PROTOCOL, what);
    }
    exit(3);
}

void simulator_assertion_failed(const char *file, int32_t line) {
    char text[256];

    if (snprintf(text, sizeof(text), "assertion failed (%s:%d)", file, line) < 0) {
        text[0] = 0; // nothing sensible to add to the report
    }
    simulator_fatal(text);
}

static void simulator_queue_compact(void) {
    const int32_t other = 1 - queue_current;
    int32_t used = 0;

    simulator_assert(queue_current == 0 || queue_current == 1);
    simulator_assert(queue_head + queue_count <= SIMULATOR_QUEUE_MAX);
    for (int32_t i = 0; i < queue_count; i++) {
        const simulator_packet_t packet = queue[queue_head + i];
        simulator_assert(used + packet.length <= SIMULATOR_MESSAGE_MAX);
        memcpy(
            queue_store[other] + used,
            queue_store[queue_current] + packet.offset,
            static_cast<size_t>(packet.length)
        );
        queue[i].from = packet.from;
        queue[i].offset = used;
        queue[i].length = packet.length;
        used += packet.length;
    }
    queue_current = other;
    queue_used = used;
    queue_head = 0;
}

static void simulator_queue_packet(const uint8_t *record, int32_t length) {
    const int32_t data_length = length - static_cast<int32_t>(sizeof(simulator_address_t));

    simulator_assert(record != nullptr);
    simulator_assert(data_length >= 0 && data_length <= SIMULATOR_PACKET_MAX);
    if (queue_head + queue_count == SIMULATOR_QUEUE_MAX ||
        queue_used + data_length > SIMULATOR_MESSAGE_MAX) {
        return; // receive buffer full: dropped
    }
    simulator_packet_t *packet = &queue[queue_head + queue_count];
    memcpy(&packet->from, record, sizeof(simulator_address_t));
    memcpy(
        queue_store[queue_current] + queue_used,
        record + sizeof(simulator_address_t),
        static_cast<size_t>(data_length)
    );
    packet->offset = queue_used;
    packet->length = data_length;
    queue_used += data_length;
    queue_count++;
}

/* Reads a decimal number at text[*position], advancing past it; false if
there is none or it is above maximum. */
[[nodiscard]] static bool
number_parse(const char *text, size_t *position, uint32_t maximum, uint32_t *value) {
    uint32_t result = 0;
    size_t digits = 0;

    simulator_assert(text != nullptr);
    simulator_assert(value != nullptr);
    for (; text[*position] >= '0' && text[*position] <= '9' && digits < 10; digits++) {
        result = result * 10 + static_cast<uint32_t>(text[*position] - '0');
        (*position)++;
        if (result > maximum) {
            return false;
        }
    }
    *value = result;
    return digits > 0;
}

/* "a.b.c.d:port", all decimal. */
[[nodiscard]] static bool address_parse(const char *text, simulator_address_t *address) {
    size_t position = 0;
    uint32_t octet = 0;
    uint32_t port = 0;

    simulator_assert(text != nullptr);
    simulator_assert(address != nullptr);
    for (int32_t i = 0; i < 4; i++) {
        if (!number_parse(text, &position, 255, &octet)) {
            return false;
        }
        address->ip[i] = static_cast<uint8_t>(octet);
        const char separator = i < 3 ? '.' : ':';
        if (text[position] != separator) {
            return false;
        }
        position++;
    }
    if (!number_parse(text, &position, 65535, &port) || text[position] != 0) {
        return false;
    }
    address->port = static_cast<uint16_t>(port);
    address->pad = 0;
    return true;
}

void simulator_initialize(int32_t argument_count, const char **argument_values) {
    simulator_assert(argument_count >= 0);
    simulator_assert(argument_values != nullptr);
    for (int32_t i = 1; i + 1 < argument_count; i++) {
        if (strcmp(argument_values[i], "-simfd") == 0) {
            link_descriptor = static_cast<int32_t>(strtol(argument_values[i + 1], nullptr, 10));
            simulator_active = true;
        } else if (strcmp(argument_values[i], "-simaddr") == 0) {
            if (!address_parse(argument_values[i + 1], &simulator_local_address)) {
                // Best effort: stderr is the only place to say so.
                (void)fprintf(stderr, "simlink: bad -simaddr %s\n", argument_values[i + 1]);
                exit(3);
            }
        }
    }
    if (simulator_active && link_descriptor < 0) {
        simulator_fatal("bad -simfd");
    }
}

double simulator_time(void) {
    simulator_assert(simulator_active);
    simulator_assert(frame_offset >= 0);
    frame_offset += SIMULATOR_CALL_STEP;
    return frame_base + frame_offset;
}

static void write_all(const uint8_t *data, int32_t length) {
    int32_t done = 0;

    simulator_assert(data != nullptr);
    simulator_assert(length >= 0 && length <= SIMULATOR_MESSAGE_MAX);
    simulator_assert(link_descriptor >= 0);
    for (int32_t attempt = 0; attempt < IO_ATTEMPTS_MAX && done < length; attempt++) {
        const ssize_t written =
            write(link_descriptor, data + done, static_cast<size_t>(length - done));
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            // The simulator is gone; nothing useful is left to do.
            _exit(3);
        }
        done += static_cast<int32_t>(written);
    }
    simulator_assert(done == length);
}

[[nodiscard]] static bool read_all(uint8_t *data, int32_t length) {
    int32_t done = 0;

    simulator_assert(data != nullptr);
    simulator_assert(length >= 0 && length <= SIMULATOR_MESSAGE_MAX);
    simulator_assert(link_descriptor >= 0);
    for (int32_t attempt = 0; attempt < IO_ATTEMPTS_MAX && done < length; attempt++) {
        const ssize_t got = read(link_descriptor, data + done, static_cast<size_t>(length - done));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            return false;
        }
        done += static_cast<int32_t>(got);
    }
    return done == length;
}

static void record_add(
    int32_t kind, const void *first, int32_t first_length, const void *second, int32_t second_length
) {
    simulator_record_header_t header;
    const int32_t needed = static_cast<int32_t>(sizeof(header)) + first_length + second_length;
    const int32_t message_header = static_cast<int32_t>(sizeof(simulator_message_header_t));

    simulator_assert(first_length >= 0 && second_length >= 0);
    simulator_assert(first_length == 0 || first != nullptr);
    simulator_assert(second_length == 0 || second != nullptr);
    if (outbound_length + needed > SIMULATOR_MESSAGE_MAX - message_header) {
        simulator_fatal("reply overflow");
    }
    header.kind = static_cast<uint16_t>(kind);
    header.reserved = 0;
    header.length = static_cast<uint32_t>(first_length + second_length);
    uint8_t *end = outbound_buffer + message_header + outbound_length;
    memcpy(end, &header, sizeof(header));
    end += sizeof(header);
    if (first_length > 0) {
        memcpy(end, first, static_cast<size_t>(first_length));
        end += first_length;
    }
    if (second_length > 0) {
        memcpy(end, second, static_cast<size_t>(second_length));
    }
    outbound_length += needed;
}

static void log_flush(void) {
    static const char marker[] = "\n[simlink: log truncated]\n";
    constexpr int32_t MARKER_LENGTH = static_cast<int32_t>(sizeof(marker)) - 1;

    simulator_assert(log_length >= 0 && log_length <= SIMULATOR_LOG_MAX);
    simulator_assert(link_descriptor >= 0);
    if (log_truncated) {
        if (log_length + MARKER_LENGTH + 1 > SIMULATOR_LOG_MAX) {
            log_length = SIMULATOR_LOG_MAX - MARKER_LENGTH - 1;
        }
        memcpy(log_buffer + log_length, marker, static_cast<size_t>(MARKER_LENGTH));
        log_length += MARKER_LENGTH;
    }
    if (log_length > 0) {
        record_add(SIMULATOR_RECORD_LOG, log_buffer, log_length, nullptr, 0);
    }
    log_length = 0;
    log_truncated = false;
}

static void message_send(uint32_t type) {
    simulator_message_header_t header;

    simulator_assert(outbound_length >= 0);
    simulator_assert(
        outbound_length <= SIMULATOR_MESSAGE_MAX - static_cast<int32_t>(sizeof(header))
    );
    simulator_assert(type == SIMULATOR_MESSAGE_REPLY || type == SIMULATOR_MESSAGE_EXIT);
    header.type = type;
    header.length = static_cast<uint32_t>(outbound_length);
    memcpy(outbound_buffer, &header, sizeof(header));
    write_all(outbound_buffer, static_cast<int32_t>(sizeof(header)) + outbound_length);
    outbound_length = 0;
}

static void event_add_input(uint32_t kind, const uint8_t *data, uint32_t length) {
    simulator_assert(data != nullptr);
    simulator_assert(kind == SIMULATOR_RECORD_KEY || kind == SIMULATOR_RECORD_MOUSE);
    if (length != 8) {
        simulator_fatal("bad input record");
    }
    if (events_count == SIMULATOR_EVENTS_MAX) {
        simulator_fatal("too many events");
    }
    simulator_event_t *event = &events[events_count];
    event->kind = kind == SIMULATOR_RECORD_KEY ? SIMULATOR_EVENT_KEY : SIMULATOR_EVENT_MOUSE;
    memcpy(&event->operand_first, data, 4);
    memcpy(&event->operand_second, data + 4, 4);
    event->text = nullptr;
    events_count++;
}

static void event_add_text(const uint8_t *data, uint32_t length) {
    simulator_assert(data != nullptr);
    simulator_assert(events_count >= 0);
    if (length > static_cast<uint32_t>(SIMULATOR_TEXT_MAX)) {
        simulator_fatal("text event too long");
    }
    if (events_count == SIMULATOR_EVENTS_MAX) {
        simulator_fatal("too many events");
    }
    memcpy(text_buffer[events_count], data, length);
    text_buffer[events_count][length] = 0;
    simulator_event_t *event = &events[events_count];
    event->kind = SIMULATOR_EVENT_TEXT;
    event->operand_first = 0;
    event->operand_second = 0;
    event->text = text_buffer[events_count];
    events_count++;
}

/* Handles one FRAME record; returns true if it was the step record. */
[[nodiscard]] static bool
record_handle(uint32_t kind, const uint8_t *data, uint32_t length, simulator_step_t *step) {
    simulator_assert(data != nullptr);
    simulator_assert(step != nullptr);
    switch (kind) {
        case SIMULATOR_RECORD_STEP:
            if (length != sizeof(*step)) {
                simulator_fatal("bad step record");
            }
            memcpy(step, data, sizeof(*step));
            return true;
        case SIMULATOR_RECORD_KEY:
        case SIMULATOR_RECORD_MOUSE:
            event_add_input(kind, data, length);
            return false;
        case SIMULATOR_RECORD_TEXT:
            event_add_text(data, length);
            return false;
        case SIMULATOR_RECORD_PACKET_IN:
            if (length < sizeof(simulator_address_t) ||
                length - sizeof(simulator_address_t) >
                    static_cast<uint32_t>(SIMULATOR_PACKET_MAX)) {
                simulator_fatal("bad packet record");
            }
            simulator_queue_packet(data, static_cast<int32_t>(length));
            return false;
        default:
            simulator_fatal("unknown record kind");
    }
}

/* Reads one whole message into inbound_buffer; returns its header. */
static simulator_message_header_t message_read(void) {
    simulator_message_header_t header;

    simulator_assert(link_descriptor >= 0);
    simulator_assert(events_count == 0);
    if (!read_all(reinterpret_cast<uint8_t *>(&header), static_cast<int32_t>(sizeof(header)))) {
        simulator_fatal("simulator closed the link");
    }
    if (header.length > static_cast<uint32_t>(SIMULATOR_MESSAGE_MAX)) {
        simulator_fatal("message too large");
    }
    if (!read_all(inbound_buffer, static_cast<int32_t>(header.length))) {
        simulator_fatal("short message");
    }
    return header;
}

/* Walks the records of a FRAME payload; returns its step. */
static simulator_step_t frame_records_handle(uint32_t payload_length) {
    simulator_step_t step = {};
    bool have_step = false;
    uint32_t position = 0;

    simulator_assert(payload_length <= static_cast<uint32_t>(SIMULATOR_MESSAGE_MAX));
    simulator_assert(events_count == 0);
    for (int32_t record_index = 0;
         record_index < SIMULATOR_MESSAGE_MAX && position < payload_length;
         record_index++) {
        simulator_record_header_t record;
        if (position + sizeof(record) > payload_length) {
            simulator_fatal("truncated record header");
        }
        memcpy(&record, inbound_buffer + position, sizeof(record));
        position += sizeof(record);
        if (record.length > payload_length - position) {
            simulator_fatal("truncated record");
        }
        have_step = record_handle(record.kind, inbound_buffer + position, record.length, &step) ||
                    have_step;
        position += record.length;
    }
    if (!have_step) {
        simulator_fatal("frame without step");
    }
    return step;
}

double simulator_frame_read(void) {
    simulator_assert(simulator_active);
    simulator_assert(frame_offset >= 0);
    events_count = 0;
    simulator_queue_compact();

    const simulator_message_header_t header = message_read();
    if (header.type == SIMULATOR_MESSAGE_QUIT) {
        return -1;
    }
    if (header.type != SIMULATOR_MESSAGE_FRAME) {
        simulator_fatal("unexpected message type");
    }
    const simulator_step_t step = frame_records_handle(header.length);
    const double delta_time = step.delta_time_us / 1000000.0;
    if (frame_offset > delta_time) {
        frame_base += frame_offset;
    } else {
        frame_base += delta_time;
    }
    frame_offset = 0;
    return delta_time;
}

int32_t simulator_events_count(void) {
    simulator_assert(simulator_active);
    simulator_assert(events_count >= 0 && events_count <= SIMULATOR_EVENTS_MAX);
    return events_count;
}

const simulator_event_t *simulator_event(int32_t index) {
    simulator_assert(simulator_active);
    simulator_assert(events_count <= SIMULATOR_EVENTS_MAX);
    if (index < 0 || index >= events_count) {
        simulator_fatal("event index out of range");
    }
    return &events[index];
}

int32_t simulator_packet_next(simulator_address_t *from, uint8_t *buffer, int32_t buffer_length) {
    simulator_assert(from != nullptr);
    simulator_assert(buffer != nullptr);
    simulator_assert(buffer_length > 0);
    // At most the queued packets are looked at; one that is too big for the
    // engine is dropped, as by a real network.
    for (int32_t remaining = queue_count; remaining > 0; remaining--) {
        const simulator_packet_t *packet = &queue[queue_head];
        queue_head++;
        queue_count--;
        if (packet->length <= buffer_length) {
            *from = packet->from;
            memcpy(
                buffer,
                queue_store[queue_current] + packet->offset,
                static_cast<size_t>(packet->length)
            );
            return packet->length;
        }
    }
    return -1;
}

void simulator_packet_inject(const simulator_address_t *from, const void *data, int32_t length) {
    uint8_t record[sizeof(simulator_address_t) + SIMULATOR_PACKET_MAX];

    simulator_assert(from != nullptr);
    simulator_assert(data != nullptr);
    if (length < 0 || length > SIMULATOR_PACKET_MAX) {
        return;
    }
    if (queue_head > 0) {
        simulator_queue_compact();
    }
    memcpy(record, from, sizeof(*from));
    memcpy(record + sizeof(*from), data, static_cast<size_t>(length));
    simulator_queue_packet(record, static_cast<int32_t>(sizeof(*from)) + length);
}

void simulator_packets_clear(void) {
    simulator_assert(queue_head >= 0 && queue_count >= 0);
    simulator_assert(queue_head + queue_count <= SIMULATOR_QUEUE_MAX);
    queue_head = 0;
    queue_count = 0;
    queue_used = 0;
}

void simulator_packet_send(const simulator_address_t *to, const void *data, int32_t length) {
    simulator_assert(to != nullptr);
    simulator_assert(data != nullptr || length == 0);
    simulator_assert(simulator_active);
    if (length < 0 || length > SIMULATOR_PACKET_MAX) {
        simulator_fatal("outbound packet too large");
    }
    record_add(SIMULATOR_RECORD_PACKET_OUT, to, static_cast<int32_t>(sizeof(*to)), data, length);
}

void simulator_log(const char *text) {
    simulator_assert(text != nullptr);
    simulator_assert(log_length >= 0 && log_length <= SIMULATOR_LOG_MAX);
    simulator_assert(simulator_active);
    int32_t length = static_cast<int32_t>(strlen(text));
    if (log_length + length > SIMULATOR_LOG_MAX - 64) {
        length = SIMULATOR_LOG_MAX - 64 - log_length;
        if (length < 0) {
            length = 0;
        }
        log_truncated = true;
    }
    memcpy(log_buffer + log_length, text, static_cast<size_t>(length));
    log_length += length;
}

void simulator_probe_add(const simulator_probe_t *probe) {
    simulator_assert(probe != nullptr);
    simulator_assert(outbound_length >= 0);
    simulator_assert(
        probe->program >= SIMULATOR_PROGRAM_NQ && probe->program <= SIMULATOR_PROGRAM_QWCL
    );
    record_add(SIMULATOR_RECORD_PROBE, probe, static_cast<int32_t>(sizeof(*probe)), nullptr, 0);
}

void simulator_frame_hash_add(uint32_t frame, uint64_t hash) {
    simulator_frame_hash_t record;

    simulator_assert(outbound_length >= 0);
    simulator_assert(simulator_active);
    record.frame = frame;
    record.hash_low = static_cast<uint32_t>(hash);
    record.hash_high = static_cast<uint32_t>(hash >> 32);
    record_add(
        SIMULATOR_RECORD_FRAME_HASH, &record, static_cast<int32_t>(sizeof(record)), nullptr, 0
    );
}

void simulator_reply_send(void) {
    simulator_assert(link_descriptor >= 0);
    simulator_assert(outbound_length >= 0);
    log_flush();
    message_send(SIMULATOR_MESSAGE_REPLY);
}

void simulator_exit(int32_t reason, int32_t code, const char *text) {
    simulator_exit_t exit_record;

    simulator_assert(text != nullptr);
    simulator_assert(reason >= 0);
    simulator_assert(code >= 0);
    if (exit_sent) {
        return; // an error while reporting an error
    }
    exit_sent = true;

    // whatever the engine queued this frame goes first, as a reply
    log_flush();
    if (outbound_length > 0) {
        message_send(SIMULATOR_MESSAGE_REPLY);
    }

    exit_record.reason = reason;
    exit_record.code = code;
    record_add(
        SIMULATOR_RECORD_EXIT,
        &exit_record,
        static_cast<int32_t>(sizeof(exit_record)),
        text,
        static_cast<int32_t>(strlen(text))
    );
    message_send(SIMULATOR_MESSAGE_EXIT);
}
