// world.h -- runs a Scenario: a global clock, a virtual network between the
// engine processes, scripted input, recording and oracles.

#pragma once

#include <cstdint>
#include <cstdio>
#include <memory>
#include <queue>
#include <string>
#include <vector>

#include "engine.h"
#include "scenario.h"
#include "util.h"

struct WorldOptions {
	EngineConfig engine;
	bool record = true;	// write per-process files in engine.out_dir
	std::string dump_packets;	// directory for fuzz seed corpora, or empty
	bool verbose = false;
};

struct Failure {
	std::string process;
	std::string kind;	// crash, hang, fatal-error, expectation, protocol
	std::string detail;	// error text, ASan report, ...
	std::string signature;	// for deduplication
};

struct WorldResult {
	uint64_t trace_hash = 0;
	uint64_t end_us = 0;
	std::vector<Failure> failures;
	std::vector<sim_probe_t> last_probe;	// per process
};

class World {
public:
	World(const Scenario &scenario, const WorldOptions &options);
	~World();
	WorldResult Run();

private:
	struct InFlight {
		uint64_t deliver_us;
		uint64_t sequence;
		int to;
		Packet packet;
		bool operator>(const InFlight &o) const
		{
			return deliver_us != o.deliver_us ? deliver_us > o.deliver_us
			                                  : sequence > o.sequence;
		}
	};

	struct Proc {
		std::unique_ptr<Engine> engine;
		uint64_t next_frame_us = 0;
		uint32_t frames = 0;
		bool started = false;
		bool done = false;	// exited, crashed or quit
		FILE *log = nullptr;
		FILE *frames_file = nullptr;
		FILE *probe_file = nullptr;
		sim_probe_t probe{};
		std::vector<const Action *> actions;	// this process's, by time
		size_t next_action = 0;
	};

	void StartProcess(int i);
	void StepProcess(int i);
	void Record(int i, const Reply &reply);
	void Route(int from, const Reply &reply);
	void CheckExpectations(int i);
	void CheckDeadlines();
	void ReportEngineEnd(int i);
	void Fail(int i, const std::string &kind, const std::string &detail,
	          const std::string &signature);
	int FindByAddr(const sim_addr_t &a) const;
	void DumpPacket(int to, const Packet &p);

	Scenario scenario_;
	WorldOptions options_;
	Prng prng_;
	Fnv64 trace_;
	std::vector<Proc> procs_;
	std::priority_queue<InFlight, std::vector<InFlight>, std::greater<InFlight>> network_;
	uint64_t sequence_ = 0;
	uint64_t now_us_ = 0;
	std::vector<bool> expectation_met_;
	WorldResult result_;
	uint64_t dumped_ = 0;
};

// Signature of a failure for deduplication: the top frames of a sanitizer
// report, or the error text with numbers removed.
std::string FailureSignature(const std::string &kind, const std::string &detail);

// probe field by name, as used by `expect`; false if unknown.
bool ProbeField(const sim_probe_t &p, const std::string &name, double *value);
