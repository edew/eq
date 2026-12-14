// engine.h -- one engine process (glquake, qwsv, glqwcl) driven over the
// simulator_protocol lockstep link.

#ifndef ENGINE_H
#define ENGINE_H

#include "../simulator_protocol.h"
#include "scenario.h"
#include "util.h"

// The protocol's size limits as typed constants: the macros are int
// expressions, and mixing them with sizeof widens them implicitly.
constexpr uint32_t ENGINE_MESSAGE_MAX = SIMULATOR_MESSAGE_MAX;
constexpr uint32_t ENGINE_PACKET_MAX = SIMULATOR_PACKET_MAX;

// Words of --wrap, the command engines run under.
constexpr uint32_t ENGINE_WRAP_MAX = 16;
// Text an engine sends with SIMULATOR_MESSAGE_EXIT (system errors are ~1 KiB).
constexpr uint32_t ENGINE_EXIT_TEXT_MAX = 16 * 1024;
// Log text gathered from one reply, or from every reply while quitting: a
// message's log fits in the message, and quitting reads at most
// ENGINE_QUIT_MESSAGES_MAX messages of which only the first has a log.
constexpr uint32_t ENGINE_LOG_MAX = 2 * ENGINE_MESSAGE_MAX;
constexpr uint32_t ENGINE_QUIT_MESSAGES_MAX = 64;
// The end of an engine's stderr reported with a failure: "...\n" + 8000.
constexpr uint32_t ENGINE_STDERR_TAIL_MAX = 8000;
// Arguments and environment of an engine process.
constexpr uint32_t ENGINE_ARGUMENTS_MAX = 96;
constexpr uint32_t ENGINE_ENVIRONMENT_MAX = 16;
constexpr uint32_t ENGINE_EXECUTE_TEXT_MAX = 64 * 1024;

using address_string_t = bounded_string_t<32>;
using log_string_t = bounded_string_t<ENGINE_LOG_MAX>;
using exit_string_t = bounded_string_t<ENGINE_EXIT_TEXT_MAX>;
using tail_string_t = bounded_string_t<ENGINE_STDERR_TAIL_MAX + 4>;

struct engine_configuration_t {
    path_string_t binary_directory; // holds glquake.glx, glqwcl.glx, qwsv
    path_string_t data_directory;   // holds pak0.pak (and pak1.pak)
    path_string_t qwprogs;          // qwprogs.dat for qwsv
    path_string_t output_directory; // per-process files go in output_directory/<name>/
    path_string_t display;          // DISPLAY for clients; empty: inherit none
    int32_t reply_timeout_ms;       // a hung engine is a failure
    bool setarch;                   // disable ASLR
    uint32_t wrap_count;            // command to run the engine under (gdb, rr, ...)
    word_string_t wrap[ENGINE_WRAP_MAX];

    void init();
};

// Message buffers, shared by the engines of one world (they run in turn).
struct engine_buffers_t {
    uint8_t outbound[sizeof(simulator_message_header_t) + ENGINE_MESSAGE_MAX];
    uint32_t outbound_length; // payload bytes after the header
    uint32_t outbound_events;
    uint32_t outbound_packets;
    uint8_t inbound[ENGINE_MESSAGE_MAX];
    char execute_text[ENGINE_EXECUTE_TEXT_MAX];
    // Pointer arrays in the shape execve takes, null terminated.
    char *arguments[ENGINE_ARGUMENTS_MAX + 1];
    char *environment[ENGINE_ENVIRONMENT_MAX + 1];
};

// What the engine sent back for one frame. The records (packets, frame
// hashes) stay in engine_buffers_t::inbound until the next message is read.
struct reply_t {
    const uint8_t *payload;
    uint32_t payload_length;
    log_string_t log;
    bool has_probe;
    simulator_probe_t probe;

    void reset();
};

struct reply_record_t {
    uint16_t kind;
    const uint8_t *data;
    uint32_t length;
};

// The record at *position in reply's payload, advancing *position; false
// after the last one.
[[nodiscard]] bool
reply_record_next(const reply_t &reply, uint32_t *position, reply_record_t *record);

enum class engine_state_t {
    not_started,
    running,
    exited,
    crashed,
    hung
};

struct engine_t {
    process_specification_t specification;
    simulator_address_t address;
    const engine_configuration_t *configuration;
    engine_buffers_t *buffers;
    int32_t process_id;
    int32_t descriptor;
    engine_state_t state;
    int32_t exit_reason; // simulator_exit_* if exited
    int32_t exit_status; // waitpid status
    exit_string_t exit_text;

    void init(
        const process_specification_t &specification_new,
        const simulator_address_t &address_new,
        const engine_configuration_t *configuration_new,
        engine_buffers_t *buffers_new
    );
    // Kills the process if it is still running.
    void deinit();

    // Starts the process and reads its startup reply.
    [[nodiscard]] bool start(reply_t *startup);
    // Runs one frame: frame_begin, then input and packets, then frame_end.
    // frame_end is false if the process exited, crashed or hung; then state
    // and exit_text say why. `reply` holds what arrived anyway.
    void frame_begin(uint32_t delta_time_us, uint32_t frame);
    // kind is SIMULATOR_RECORD_KEY or SIMULATOR_RECORD_MOUSE.
    void frame_input(uint16_t kind, int32_t operand_first, int32_t operand_second);
    void frame_text(const char *text, uint32_t length);
    void frame_packet(const simulator_address_t &from, const uint8_t *data, uint32_t length);
    [[nodiscard]] bool frame_end(reply_t *reply);
    // Asks the process to quit and reaps it.
    void quit(reply_t *last);

    void address_string(address_string_t *out) const;
    void stderr_path(path_string_t *out) const;
    void stderr_tail(tail_string_t *out) const;

  private:
    [[nodiscard]] bool message_read(simulator_message_header_t *header);
    [[nodiscard]] bool reply_read(reply_t *reply); // reads REPLY or EXIT
    void reply_record_handle(reply_t *reply, const reply_record_t &record);
    void message_send(uint32_t type) const;
    void record_append(
        uint16_t kind,
        const void *data_first,
        uint32_t length_first,
        const void *data_second,
        uint32_t length_second
    ) const;
    void reap(engine_state_t state_new);
    void process_wait_hung();
    void base_directory_make(const char *base) const;
    void execute_prepare(const char *binary, const char *base);
    void binary_path_resolve(path_string_t *out) const;
};

void address_to_string(const simulator_address_t &address, address_string_t *out);

#endif
