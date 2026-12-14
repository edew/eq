// scenario.h -- what a simulation runs: processes, scripted input, network
// conditions and expectations. Parsed from a text file or built by the fuzzer.
//
// Scenario files are line based; '#' starts a comment. Times are seconds of
// simulated time.
//
//   seed 1                          PRNG seed for network faults
//   run 10                          simulated duration
//   net latency 20 jitter 5 loss 0.01 dup 0 corrupt 0 truncate 0
//                                   ms, ms, probabilities per packet
//   process sv qwsv +map dm1        name, program (qwsv|qwcl|nq), engine arguments
//   process c1 qwcl @frames @start=0.5 +connect {sv}
//                                   @frames: report rendered frame hashes
//                                   @start=T: start the process at time T
//                                   {name}: replaced by that process's address
//   at 2.0 c1 key uparrow down      key name or number; down|up|tap
//   at 2.5 c1 mouse 40 0
//   at 3.0 c1 console say hello     rest of the line, sent as a command
//   at 9.0 c1 quit
//   expect c1 client_connection_state == 4 by 5    probe field, comparison (== != < <= > >=), value
//
// Limits: a line is at most 4096 bytes, a word (process name, engine
// argument) 256; at most 32 processes of 32 arguments each, 32768 actions
// with 2 MiB of console text between them, and 64 expectations. The fuzz
// generator stays within them for cases of up to FUZZ_SECONDS_MAX.

#ifndef SCENARIO_H
#define SCENARIO_H

#include <stdio.h>

#include "util.h"

constexpr uint32_t SCENARIO_LINE_LENGTH_MAX = 4096;
constexpr uint32_t SCENARIO_WORD_LENGTH_MAX = 256;
constexpr uint32_t SCENARIO_PROCESSES_MAX = 32;
constexpr uint32_t SCENARIO_PROCESS_ARGUMENTS_MAX = 32;
constexpr uint32_t SCENARIO_ACTIONS_MAX = 32768;
constexpr uint32_t SCENARIO_TEXT_BYTES_MAX = 2 * 1024 * 1024;
constexpr uint32_t SCENARIO_EXPECTATIONS_MAX = 64;

using word_string_t = bounded_string_t<SCENARIO_WORD_LENGTH_MAX>;
using line_string_t = bounded_string_t<SCENARIO_LINE_LENGTH_MAX>;

enum class program_t {
    nq,
    qwsv,
    qwcl
};

[[nodiscard]] const char *program_name(program_t program);

struct process_specification_t {
    word_string_t name;
    program_t program;
    uint32_t arguments_count;
    word_string_t arguments[SCENARIO_PROCESS_ARGUMENTS_MAX];
    bool frames;
    uint64_t start_us;

    void init();
    void argument_push(const char *text);
};

enum class action_kind_t {
    key,
    mouse,
    text,
    quit
};

struct action_t {
    uint64_t time_us;
    uint32_t process;
    action_kind_t kind;
    int32_t operand_first;  // key | dx
    int32_t operand_second; // down | dy
    // kind text: text_length bytes at text_offset in scenario_t::text
    uint32_t text_offset;
    uint32_t text_length;
};

struct network_specification_t {
    uint32_t latency_us;
    uint32_t jitter_us;
    double loss;
    double duplicate;
    double corrupt;
    double truncate;
};

enum class expectation_comparison_t {
    equal,
    not_equal,
    less,
    less_equal,
    greater,
    greater_equal
};

struct expectation_t {
    uint32_t process;
    word_string_t field;
    expectation_comparison_t comparison;
    double value;
    uint64_t by_us;
    line_string_t text; // as written, for reports
};

// Large (a few MiB): allocate once, statically or at startup, and reuse.
struct scenario_t {
    uint64_t seed;
    uint64_t duration_us;
    uint32_t frame_us;
    network_specification_t network;
    uint32_t processes_count;
    process_specification_t processes[SCENARIO_PROCESSES_MAX];
    uint32_t actions_count;
    action_t actions[SCENARIO_ACTIONS_MAX]; // sorted by time, stable
    uint32_t expectations_count;
    expectation_t expectations[SCENARIO_EXPECTATIONS_MAX];
    uint32_t text_length;
    char text[SCENARIO_TEXT_BYTES_MAX]; // console text of the actions
    action_t actions_scratch[SCENARIO_ACTIONS_MAX];

    // Empties the scenario and sets the defaults.
    void init();
    [[nodiscard]] int32_t process_find(const char *name, uint32_t length) const; // -1 if absent
    [[nodiscard]] process_specification_t *process_push();
    [[nodiscard]] action_t *action_push();
    [[nodiscard]] expectation_t *expectation_push();
    // Stores console text for an action.
    void action_text_set(action_t *action, const char *data, uint32_t length);

    [[nodiscard]] const char *action_text(const action_t &action) const {
        assert_true(text_length <= SCENARIO_TEXT_BYTES_MAX);
        assert_true(action.text_offset + action.text_length <= text_length);
        return text + action.text_offset;
    }

    // Sorts actions by time, keeping the order of actions at the same time.
    void actions_sort();
};

// Reads the scenario file at path into scenario; dies on errors.
void scenario_parse(scenario_t *scenario, const char *path);

// Key names as in Quake's bind command ("uparrow", "mouse1", "a", ...), or a
// number. Returns -1 for an unknown name.
[[nodiscard]] int32_t key_number(const char *name, uint32_t length);

// The scenario, written in the file format (used to save fuzz cases).
void scenario_write(const scenario_t &scenario, FILE *file);

#endif // SCENARIO_H
