// eqsim -- deterministic simulator for the eq engines.
//
//   eqsim run SCENARIO [options]     run a scenario file
//   eqsim fuzz qw|nq [options]       generate and run random scenarios
//   eqsim gen qw|nq --seed N         print the scenario a fuzz seed runs
//
// Common options:
//   --bin-dir DIR      engine binaries (default build)
//   --data DIR         directory with pak0.pak (default id1)
//   --qwprogs FILE     qwprogs.dat for qwsv (default qw-qc/qwprogs.dat)
//   --out DIR          per-process logs, probes, frames (default build/eqsim-out)
//   --display :N       X display for GL clients (default: $DISPLAY)
//   --seed N           override the scenario's seed / first fuzz seed
//   --no-setarch       keep address-space randomisation
//   --dump-packets DIR save every delivered packet (fuzz seed corpora)
//   --timeout SECS     an engine silent this long has hung (default 120)
//   --wrap "CMD ARGS"  run each engine under CMD (absolute path), e.g.
//                      "/usr/bin/gdb -batch -ex run -ex bt --args"
//   -v                 log process starts and ends
//
// Fuzz options:
//   --count N          cases to run (default 100), seeds first..first+N-1
//   --time SECS        simulated seconds per case (default 20)
//   --jobs N           cases in parallel (default half the CPUs)
//   --known FILE       signatures already known; only new ones fail
//   --record           append new signatures to the --known file
//   --no-rerun         skip the determinism reruns (every 10th case)
//
// Exit status: 0 ok, 1 failure found, 2 usage or setup error.

#include <cstring>
#include <string>
#include <vector>

#include "fuzz.h"
#include "scenario.h"
#include "util.h"
#include "world.h"

static void Usage()
{
	std::fprintf(stderr,
	             "usage: eqsim run SCENARIO [options]\n"
	             "       eqsim fuzz qw|nq [--count N] [--time SECS] [--known FILE] [options]\n"
	             "see the comment at the top of sim/eqsim/main.cpp\n");
	std::exit(2);
}

void PrintResult(const Scenario &sc, const WorldResult &r)
{
	std::printf("trace %016llx  end %.3fs\n", static_cast<unsigned long long>(r.trace_hash),
	            r.end_us / 1e6);
	for (size_t i = 0; i < sc.processes.size(); i++) {
		const sim_probe_t &p = r.last_probe[i];
		std::printf("  %-8s %-4s frames %-6d cl_state %d sv_clients %d\n",
		            sc.processes[i].name.c_str(), ProgramName(sc.processes[i].program),
		            p.host_frames, p.cl_state, p.sv_clients);
	}
	for (const Failure &f : r.failures) {
		std::printf("FAIL %s: %s [%s]\n%s\n", f.process.c_str(), f.kind.c_str(),
		            f.signature.c_str(), f.detail.c_str());
	}
}

int main(int argc, char **argv)
{
	if (argc < 3)
		Usage();
	std::string mode = argv[1];
	std::string target = argv[2];

	WorldOptions options;
	options.engine.bin_dir = "build";
	options.engine.data_dir = "id1";
	options.engine.qwprogs = "qw-qc/qwprogs.dat";
	options.engine.out_dir = "build/eqsim-out";
	if (const char *d = std::getenv("DISPLAY"))
		options.engine.display = d;
	FuzzOptions fuzz;
	bool have_seed = false;
	uint64_t seed = 0;

	for (int i = 3; i < argc; i++) {
		std::string a = argv[i];
		auto value = [&]() -> std::string {
			if (i + 1 >= argc)
				Usage();
			return argv[++i];
		};
		if (a == "--bin-dir") options.engine.bin_dir = value();
		else if (a == "--data") options.engine.data_dir = value();
		else if (a == "--qwprogs") options.engine.qwprogs = value();
		else if (a == "--out") options.engine.out_dir = value();
		else if (a == "--display") options.engine.display = value();
		else if (a == "--seed") { seed = std::strtoull(value().c_str(), nullptr, 10); have_seed = true; }
		else if (a == "--no-setarch") options.engine.setarch = false;
		else if (a == "--dump-packets") options.dump_packets = value();
		else if (a == "--count") fuzz.count = std::strtoull(value().c_str(), nullptr, 10);
		else if (a == "--time") fuzz.seconds = std::strtod(value().c_str(), nullptr);
		else if (a == "--known") fuzz.known_path = value();
		else if (a == "--jobs") fuzz.jobs = std::atoi(value().c_str());
		else if (a == "--no-rerun") fuzz.rerun_every = 0;
		else if (a == "--timeout") options.engine.reply_timeout_ms = std::atoi(value().c_str()) * 1000;
		else if (a == "--record") fuzz.record = true;
		else if (a == "--wrap") {
			// e.g. --wrap "/usr/bin/gdb -batch -ex run -ex bt --args"
			std::string w = value();
			for (size_t p = 0; p < w.size();) {
				size_t q = w.find(' ', p);
				if (q == std::string::npos) q = w.size();
				if (q > p) options.engine.wrap.push_back(w.substr(p, q - p));
				p = q + 1;
			}
		}
		else if (a == "-v") options.verbose = true;
		else Usage();
	}

	if (mode == "run") {
		Scenario sc = ParseScenario(target);
		if (have_seed)
			sc.seed = seed;
		World world(sc, options);
		WorldResult r = world.Run();
		PrintResult(sc, r);
		return r.failures.empty() ? 0 : 1;
	}
	if (mode == "gen") {
		FuzzTarget t = target == "nq" ? FuzzTarget::kNQ : FuzzTarget::kQW;
		std::fputs(ScenarioToText(GenerateScenario(t, have_seed ? seed : 1, fuzz.seconds)).c_str(),
		           stdout);
		return 0;
	}
	if (mode == "fuzz") {
		if (target == "qw") fuzz.target = FuzzTarget::kQW;
		else if (target == "nq") fuzz.target = FuzzTarget::kNQ;
		else Usage();
		fuzz.first_seed = have_seed ? seed : 1;
		return RunFuzz(fuzz, options);
	}
	Usage();
}
