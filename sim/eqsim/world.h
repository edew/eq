// world.h -- runs a scenario: a global clock, a virtual network between the
// engine processes, scripted input, recording and oracles.

#ifndef WORLD_H
#define WORLD_H

#include <stdio.h>

#include "engine.h"
#include "scenario.h"
#include "util.h"

// Packets in flight on the virtual network; more are dropped, like a full
// router queue. Their bytes are kept in chunks: 16 MiB in all, enough for
// every packet of the whole queue at the engines' usual sizes (QW's
// datagrams are at most 1458 bytes), and when the chunks run out a packet is
// dropped as when the queue is full.
constexpr uint32_t WORLD_IN_FLIGHT_MAX = 1 << 16;
constexpr uint32_t WORLD_PACKET_CHUNK_BYTES = 256;
constexpr uint32_t WORLD_PACKET_CHUNKS_MAX = 1 << 16;
// Every process can fail once, and every expectation.
constexpr uint32_t WORLD_FAILURES_MAX = SCENARIO_PROCESSES_MAX + SCENARIO_EXPECTATIONS_MAX;
constexpr uint32_t WORLD_FAILURE_DETAIL_MAX = 32 * 1024;
constexpr uint32_t WORLD_FAILURE_SIGNATURE_MAX = 8 * 1024;
// Packets saved with --dump-packets per world.
constexpr uint64_t WORLD_DUMPED_MAX = 20000;

using kind_string_t = bounded_string_t<32>;
using detail_string_t = bounded_string_t<WORLD_FAILURE_DETAIL_MAX>;
using signature_string_t = bounded_string_t<WORLD_FAILURE_SIGNATURE_MAX>;

struct world_options_t {
    engine_configuration_t engine;
    bool record;                // write per-process files in engine.output_directory
    path_string_t dump_packets; // directory for fuzz seed corpora, or empty
    bool verbose;

    void init();
};

struct failure_t {
    word_string_t process;
    kind_string_t kind;           // crash, hang, fatal-error, expectation, protocol
    detail_string_t detail;       // error text, ASan report, ...
    signature_string_t signature; // for deduplication
};

struct world_result_t {
    uint64_t trace_hash;
    uint64_t end_us;
    uint32_t failures_count;
    failure_t failures[WORLD_FAILURES_MAX];
    simulator_probe_t last_probe[SCENARIO_PROCESSES_MAX]; // per process
};

struct in_flight_t {
    uint64_t deliver_us;
    uint64_t sequence;
    uint32_t to;
    uint32_t length;
    uint32_t chunk_first;
    simulator_address_t from;
};

// A binary min-heap ordered by deliver_us, then sequence.
struct in_flight_heap_t {
    uint32_t count;
    in_flight_t items[WORLD_IN_FLIGHT_MAX];

    void push(const in_flight_t &item);
    [[nodiscard]] in_flight_t pop();

    [[nodiscard]] const in_flight_t &top() const {
        assert_true(count > 0);
        assert_true(count <= WORLD_IN_FLIGHT_MAX);
        return items[0];
    }
};

// Packet bytes in flight, as chains of fixed-size chunks.
struct packet_pool_t {
    uint32_t free_first;
    uint32_t free_count;
    uint32_t chunk_next[WORLD_PACKET_CHUNKS_MAX];
    uint8_t chunks[WORLD_PACKET_CHUNKS_MAX][WORLD_PACKET_CHUNK_BYTES];

    void init();
    // False, storing nothing, if too few chunks are free.
    [[nodiscard]] bool store(const uint8_t *data, uint32_t length, uint32_t *first);
    void load(uint32_t first, uint32_t length, uint8_t *data) const;
    void release(uint32_t first, uint32_t length);
};

struct world_process_t {
    engine_t engine;
    uint64_t next_frame_us;
    uint32_t frames;
    bool started;
    bool done; // exited, crashed or quit
    FILE *log;
    FILE *frames_file;
    FILE *probe_file;
    simulator_probe_t probe;
    uint32_t next_action; // index into the scenario's actions
};

// Large (tens of MiB): allocate once, statically or at startup, and reuse
// with init / run / deinit for every scenario.
struct world_t {
    const scenario_t *scenario;
    world_options_t options;
    random_generator_t random_generator;
    fnv64_t trace;
    uint32_t processes_count;
    world_process_t processes[SCENARIO_PROCESSES_MAX];
    in_flight_heap_t network;
    in_flight_t later[WORLD_IN_FLIGHT_MAX];
    packet_pool_t pool;
    uint64_t sequence;
    uint64_t now_us;
    bool expectation_met[SCENARIO_EXPECTATIONS_MAX];
    world_result_t result;
    uint64_t dumped;
    engine_buffers_t buffers;
    reply_t reply;
    uint8_t packet[SIMULATOR_PACKET_MAX];
    // scratch for building engines and failures
    process_specification_t specification_scratch;
    tail_string_t tail;
    detail_string_t detail;
    signature_string_t signature;
    signature_string_t signature_prefixed;

    void init(const scenario_t *scenario_new, const world_options_t &options_new);
    // Runs the scenario to its end or its first failure; see result.
    void run();
    // Closes files and kills processes still running.
    void deinit();

  private:
    void processes_init(const simulator_address_t *addresses, const address_string_t *texts);
    void process_start(uint32_t process_index);
    void process_step(uint32_t process_index);
    void process_record(uint32_t process_index, reply_t *process_reply);
    void process_files_open(uint32_t process_index);
    void processes_quit();
    void packets_route(uint32_t from, const reply_t &from_reply);
    void packet_route(uint32_t from, uint32_t to, const uint8_t *data, uint32_t length);
    void packets_deliver(uint32_t process_index);
    void events_send(uint32_t process_index, const uint32_t *events, uint32_t events_count);
    [[nodiscard]] bool
    actions_due(uint32_t process_index, uint32_t *events, uint32_t *events_count);
    void expectations_check(uint32_t process_index);
    void deadlines_check();
    [[nodiscard]] bool run_step(uint64_t end_us);
    [[nodiscard]] bool moment_next(uint64_t end_us, uint64_t *next_us) const;
    void process_end_report(uint32_t process_index);
    void failure_exited(uint32_t process_index);
    void failure_hung(uint32_t process_index);
    void failure_add(
        uint32_t process_index,
        const char *kind,
        const detail_string_t &failure_detail,
        const char *failure_signature_text
    );
    [[nodiscard]] int32_t process_find(const simulator_address_t &address) const;
    void packet_dump(uint32_t to, const uint8_t *data, uint32_t length);
};

// Signature of a failure for deduplication: the top frames of a sanitizer
// report, or the error text with numbers removed.
void failure_signature(
    signature_string_t *out, const char *kind, const char *detail, uint32_t length
);

// Removes text that differs between builds of identical behaviour, in place.
void log_normalise(log_string_t *text);

// probe field by name, as used by `expect`; false if unknown.
[[nodiscard]] bool
probe_field(const simulator_probe_t &probe, const char *name, uint32_t length, double *value);

#endif
