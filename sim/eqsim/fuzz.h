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

#pragma once

#include <cstdint>
#include <string>

#include "scenario.h"
#include "world.h"

enum class FuzzTarget { kQW, kNQ };

struct FuzzOptions {
	FuzzTarget target = FuzzTarget::kQW;
	uint64_t first_seed = 1;
	uint64_t count = 100;
	double seconds = 20;	// simulated time per case
	std::string known_path;
	bool record = false;
	int jobs = 0;	// parallel cases; 0: half the CPUs
	int rerun_every = 10;	// determinism check on every Nth case; 0: never
};

Scenario GenerateScenario(FuzzTarget target, uint64_t seed, double seconds);
int RunFuzz(const FuzzOptions &fuzz, const WorldOptions &options);
