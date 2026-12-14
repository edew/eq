// fuzz.h -- simulation fuzzing: random scenarios from a seed, run under the
// simulator, checked by oracles. Every case is reproducible from its seed:
//
//   eqsim fuzz qw --seed 1234 --count 1
//
// Oracles: crash or sanitizer report, fatal error, hang, protocol error,
// liveness (calm cases must get every client in game), and determinism (a
// sample of cases is run twice and must give the same trace hash).
//
// Failures are deduplicated by signature. With --known FILE, only signatures
// not listed there count as new; --record appends new ones to it.

#ifndef SIMULATOR_FUZZ_H
#define SIMULATOR_FUZZ_H

#include "scenario.h"
#include "world.h"

// Simulated seconds per case: at most 267 actions a second (four players,
// an action and a key release every 30 ms) fit SCENARIO_ACTIONS_MAX.
constexpr double FUZZ_SECONDS_MAX = 120;
// Cases run in parallel, each with its own World.
constexpr int32_t FUZZ_JOBS_MAX = 64;
// Signatures in the --known file and found during a run.
constexpr uint32_t FUZZ_KNOWN_MAX = 4096;
constexpr uint32_t FUZZ_KNOWN_BYTES_MAX = 1024 * 1024;

enum class fuzz_target_t {
    qw,
    nq
};

struct fuzz_options_t {
    fuzz_target_t target;
    uint64_t first_seed;
    uint64_t count;
    double seconds; // simulated time per case
    path_string_t known_path;
    bool record;
    int32_t jobs;        // parallel cases; 0: half the CPUs
    int32_t rerun_every; // determinism check on every Nth case; 0: never

    void init();
};

void scenario_generate(scenario_t *scenario, fuzz_target_t target, uint64_t seed, double seconds);
// Runs the cases; returns the process exit status: 1 if a new signature was
// found, else 0.
[[nodiscard]] int32_t fuzz_run(const fuzz_options_t &fuzz, const world_options_t &options);

#endif // SIMULATOR_FUZZ_H
