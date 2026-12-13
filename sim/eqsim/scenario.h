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
//   process sv qwsv +map dm1        name, program (qwsv|qwcl|nq), engine args
//   process c1 qwcl @frames @start=0.5 +connect {sv}
//                                   @frames: report rendered frame hashes
//                                   @start=T: start the process at time T
//                                   {name}: replaced by that process's address
//   at 2.0 c1 key uparrow down      key name or number; down|up|tap
//   at 2.5 c1 mouse 40 0
//   at 3.0 c1 console say hello     rest of the line, sent as a command
//   at 9.0 c1 quit
//   expect c1 cl_state == 4 by 5    probe field, op (== != < <= > >=), value

#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class Program { kNQ, kQWSV, kQWCL };

const char *ProgramName(Program p);

struct ProcessSpec {
	std::string name;
	Program program = Program::kQWSV;
	std::vector<std::string> args;
	bool frames = false;
	uint64_t start_us = 0;
};

struct Action {
	enum class Kind { kKey, kMouse, kText, kQuit };
	uint64_t time_us = 0;
	int process = 0;
	Kind kind = Kind::kText;
	int a = 0, b = 0;	// key, down | dx, dy
	std::string text;
};

struct NetSpec {
	uint32_t latency_us = 0;
	uint32_t jitter_us = 0;
	double loss = 0;
	double dup = 0;
	double corrupt = 0;
	double truncate = 0;
};

struct Expectation {
	enum class Op { kEq, kNe, kLt, kLe, kGt, kGe };
	int process = 0;
	std::string field;
	Op op = Op::kEq;
	double value = 0;
	uint64_t by_us = 0;
	std::string text;	// as written, for reports
};

struct Scenario {
	uint64_t seed = 1;
	uint64_t duration_us = 10'000'000;
	uint32_t frame_us = 13'889;	// every process runs at 72 Hz
	NetSpec net;
	std::vector<ProcessSpec> processes;
	std::vector<Action> actions;	// sorted by time, stable
	std::vector<Expectation> expectations;

	int FindProcess(const std::string &name) const;	// -1 if absent
};

Scenario ParseScenario(const std::string &path);

// Key names as in Quake's bind command ("uparrow", "mouse1", "a", ...), or a
// number. Returns -1 for an unknown name.
int KeyNumber(const std::string &name);

// The scenario, written back in the file format (used to save fuzz cases).
std::string ScenarioToText(const Scenario &scenario);
