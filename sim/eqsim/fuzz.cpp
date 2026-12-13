#include "fuzz.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "util.h"

namespace fs = std::filesystem;

static const char *const kQWMaps[] = {
	"start", "e1m1", "e1m2", "e1m3", "e1m4", "e1m5", "e1m6", "e1m7", "e1m8",
	"e2m1", "e2m2", "e2m3", "e2m4", "e2m5", "e2m6", "e2m7", "e3m1", "e3m2",
	"e3m3", "e3m4", "e3m5", "e3m6", "e3m7", "e4m1", "e4m2", "e4m3", "e4m4",
	"e4m5", "e4m6", "e4m7", "e4m8", "end", "dm1", "dm2", "dm3", "dm4", "dm5",
	"dm6",
};

// Keys a player would press: movement, fire, jump, weapons, menus, console.
static const char *const kPlayKeys[] = {
	"uparrow", "downarrow", "leftarrow", "rightarrow", "ctrl", "space",
	"mouse1", "mouse2", "alt", "shift", "1", "2", "3", "4", "5", "6", "7",
	"8", "a", "z", "c", "d", "tab", "enter", "escape", "`", "/", "f1", "f5",
	"end", "pgup", "pgdn", "del",
};

template <typename T, size_t N>
static const T &Pick(Prng &g, const T (&items)[N])
{
	return items[g.Below(N)];
}

// Printable junk with the characters Quake's parsers care about.
static std::string RandomWord(Prng &g, int max_len)
{
	static const char kChars[] =
		"abcdefghijklmnopqrstuvwxyz0123456789 _-.\"\\;$/%:{}()*+\t";
	int n = static_cast<int>(g.Range(0, max_len));
	std::string s;
	for (int i = 0; i < n; i++) {
		if (g.Chance(0.03))
			s += static_cast<char>(g.Range(1, 255));	// raw byte
		else
			s += kChars[g.Below(sizeof(kChars) - 1)];
	}
	return s;
}

static std::string RandomInt(Prng &g)
{
	switch (g.Below(4)) {
	case 0: return std::to_string(g.Range(0, 10));
	case 1: return std::to_string(g.Range(-1000, 100000));
	case 2: return std::to_string(static_cast<int64_t>(g.Next() % 4294967296ULL) - 2147483648LL);
	default: return Format("%g", (g.Unit() - 0.5) * 1e6);
	}
}

static std::string ClientCommand(Prng &g, bool qw, const std::string &server)
{
	switch (g.Below(qw ? 24 : 22)) {
	case 0: return "impulse " + RandomInt(g);
	case 1: return "say " + RandomWord(g, 60);
	case 2: return "name " + RandomWord(g, 40);
	case 3: return "kill";
	case 4: return "color " + RandomInt(g) + " " + RandomInt(g);
	case 5: return "+attack";
	case 6: return "-attack";
	case 7: return "+jump; wait; -jump";
	case 8: return "fov " + RandomInt(g);
	case 9: return "viewsize " + RandomInt(g);
	case 10: return "cl_rollangle " + RandomInt(g);
	case 11: return "god";
	case 12: return "noclip";
	case 13: return "give " + std::string(1, "snrcha"[g.Below(6)]) + " " + RandomInt(g);
	case 14: return "bind " + std::string(Pick(g, kPlayKeys)) + " \"" + RandomWord(g, 20) + "\"";
	case 15: return "alias " + RandomWord(g, 8) + " \"" + RandomWord(g, 30) + "\"";
	case 16: return "echo " + RandomWord(g, 80);
	case 17: return "fly";
	case 18: return "centerview";
	case 19: return "sensitivity " + RandomInt(g);
	case 20: return RandomWord(g, 40);	// unknown command or cvar
	case 21: return "cmd " + RandomWord(g, 60);
	// QW only
	case 22:
		switch (g.Below(10)) {
		case 0: return "team " + RandomWord(g, 20);
		case 1: return "skin " + RandomWord(g, 20);
		case 2: return "rate " + RandomInt(g);
		case 3: return "cl_maxfps " + RandomInt(g);
		case 4: return "setinfo " + RandomWord(g, 10) + " " + RandomWord(g, 20);
		case 5: return "spectator " + RandomInt(g);
		case 6: return "download " + RandomWord(g, 30);
		case 7: return "disconnect";
		case 8: return "reconnect";
		default: return "connect " + server;
		}
	default:
		return "pushlatency " + RandomInt(g);
	}
}

static std::string ServerCommand(Prng &g)
{
	switch (g.Below(16)) {
	case 0: return "map " + std::string(Pick(g, kQWMaps));
	case 1: return "kick " + RandomInt(g);
	case 2: return "fraglimit " + RandomInt(g);
	case 3: return "timelimit " + RandomInt(g);
	case 4: return "status";
	case 5: return "serverinfo " + RandomWord(g, 10) + " " + RandomWord(g, 20);
	case 6: return "localinfo " + RandomWord(g, 10) + " " + RandomWord(g, 20);
	case 7: return "sv_gravity " + RandomInt(g);
	case 8: return "deathmatch " + RandomInt(g);
	case 9: return "say " + RandomWord(g, 60);
	case 10: return "teamplay " + RandomInt(g);
	case 11: return "sv_maxspeed " + RandomInt(g);
	case 12: return "spawn_point " + RandomWord(g, 10);	// unknown
	case 13: return "user " + RandomInt(g);
	case 14: return "maxclients " + RandomInt(g);
	default: return RandomWord(g, 40);
	}
}

static std::string NQCommand(Prng &g)
{
	switch (g.Below(10)) {
	case 0: return "map " + std::string(Pick(g, kQWMaps));
	case 1: return "changelevel " + std::string(Pick(g, kQWMaps));
	case 2: return "skill " + RandomInt(g);
	case 3: return "save s" + std::to_string(g.Below(3));
	case 4: return "load s" + std::to_string(g.Below(3));
	case 5: return "restart";
	case 6: return "coop " + RandomInt(g);
	case 7: return "deathmatch " + RandomInt(g);
	case 8: return "sv_gravity " + RandomInt(g);
	default: return "notarget";
	}
}

// Random input for one player between start and end.
static void AddPlayerInput(Prng &g, Scenario *sc, int proc, uint64_t start, uint64_t end,
                           bool calm, bool qw, const std::string &server, bool nq)
{
	// about 6 actions a second
	uint64_t t = start + g.Below(500'000);
	int budget = 20000;
	while (t < end && budget-- > 0) {
		Action a;
		a.process = proc;
		a.time_us = t;
		uint64_t r = g.Below(100);
		if (r < 55) {
			a.kind = Action::Kind::kKey;
			a.a = calm || g.Chance(0.9) ? KeyNumber(Pick(g, kPlayKeys))
			                            : static_cast<int>(g.Below(256));
			if (calm && (a.a == 27 || a.a == '`' || a.a == 13 || a.a == '/'))
				a.a = 128;	// no menus or console in calm cases
			a.b = 1;
			sc->actions.push_back(a);
			a.time_us += g.Range(10'000, 1'500'000);
			a.b = 0;
		} else if (r < 85) {
			a.kind = Action::Kind::kMouse;
			a.a = static_cast<int>(g.Range(-300, 300));
			a.b = static_cast<int>(g.Range(-100, 100));
		} else if (!calm) {
			a.kind = Action::Kind::kText;
			if (nq && g.Chance(0.3))
				a.text = NQCommand(g) + "\n";
			else if (qw && g.Chance(0.3))	// a command for the server's QuakeC
				a.text = "cmd " + ClientCommand(g, qw, server) + "\n";
			else
				a.text = ClientCommand(g, qw, server) + "\n";
		} else {
			t += g.Range(30'000, 300'000);
			continue;
		}
		sc->actions.push_back(a);
		t += g.Range(30'000, 300'000);
	}
}

Scenario GenerateScenario(FuzzTarget target, uint64_t seed, double seconds)
{
	Prng g(seed * 0x9e3779b97f4a7c15ULL + 17);
	Scenario sc;
	sc.seed = seed;
	sc.duration_us = static_cast<uint64_t>(seconds * 1e6);
	// a fifth of the cases are calm: no faults, plain play, and liveness checked
	bool calm = g.Chance(0.2);

	if (target == FuzzTarget::kNQ) {
		ProcessSpec p;
		p.name = "nq";
		p.program = Program::kNQ;
		p.args = {"+skill", std::to_string(g.Below(4)), "+map", Pick(g, kQWMaps)};
		sc.processes.push_back(p);
		AddPlayerInput(g, &sc, 0, 1'000'000, sc.duration_us, calm, false, "", true);
		if (calm) {
			Expectation e{0, "cl_signon", Expectation::Op::kEq, 4,
			              std::min<uint64_t>(sc.duration_us, 8'000'000),
			              "nq cl_signon == 4 by 8"};
			sc.expectations.push_back(e);
		}
	} else {
		if (!calm && g.Chance(0.6)) {
			sc.net.latency_us = static_cast<uint32_t>(g.Below(200'000));
			sc.net.jitter_us = static_cast<uint32_t>(g.Below(50'000));
			sc.net.loss = g.Unit() * 0.3;
			sc.net.dup = g.Unit() * 0.1;
			sc.net.corrupt = g.Chance(0.5) ? g.Unit() * 0.05 : 0;
			sc.net.truncate = g.Chance(0.5) ? g.Unit() * 0.05 : 0;
		}
		ProcessSpec sv;
		sv.name = "sv";
		sv.program = Program::kQWSV;
		sv.args = {"+deathmatch", std::to_string(g.Below(4)), "+map", Pick(g, kQWMaps)};
		if (g.Chance(0.3))
			sv.args.insert(sv.args.begin(), {"+teamplay", std::to_string(g.Below(3))});
		sc.processes.push_back(sv);

		int clients = static_cast<int>(g.Range(1, 4));
		for (int c = 0; c < clients; c++) {
			ProcessSpec cl;
			cl.name = Format("c%d", c + 1);
			cl.program = Program::kQWCL;
			cl.start_us = g.Below(3'000'000);
			cl.args = {"+name", Format("fuzz%d", c + 1), "+connect", "{sv}"};
			sc.processes.push_back(cl);
			AddPlayerInput(g, &sc, c + 1, cl.start_us + 2'000'000, sc.duration_us, calm, true,
			               "10.0.0.1:27500", false);
			if (calm) {
				uint64_t by = std::min<uint64_t>(sc.duration_us, cl.start_us + 8'000'000);
				Expectation e{c + 1, "cl_state", Expectation::Op::kEq, 4, by,
				              Format("c%d cl_state == 4 by %g", c + 1, by / 1e6)};
				sc.expectations.push_back(e);
			}
		}
		if (!calm) {
			int n = static_cast<int>(g.Below(8));
			for (int i = 0; i < n; i++) {
				Action a;
				a.process = 0;
				a.time_us = g.Below(sc.duration_us);
				a.kind = Action::Kind::kText;
				a.text = ServerCommand(g) + "\n";
				sc.actions.push_back(a);
			}
			// a client that leaves for good
			if (clients > 1 && g.Chance(0.3)) {
				Action a;
				a.process = static_cast<int>(g.Range(1, clients));
				a.time_us = g.Below(sc.duration_us);
				a.kind = Action::Kind::kQuit;
				sc.actions.push_back(a);
			}
		}
	}

	// never ask an engine to quit through the console: that is not a bug
	for (Action &a : sc.actions)
		if (a.kind == Action::Kind::kText &&
		    (a.text.find("quit") != std::string::npos || a.text.find("exit") != std::string::npos))
			a.text = "echo\n";
	std::stable_sort(sc.actions.begin(), sc.actions.end(),
	                 [](const Action &x, const Action &y) { return x.time_us < y.time_us; });
	return sc;
}

namespace {

struct CaseResult {
	uint64_t seed = 0;
	std::vector<Failure> failures;
};

class KnownSet {
public:
	explicit KnownSet(const std::string &path) : path_(path)
	{
		if (path.empty())
			return;
		std::ifstream in(path);
		for (std::string line; std::getline(in, line);) {
			if (line.empty() || line[0] == '#')
				continue;
			known_.insert(line.substr(0, line.find('\t')));
		}
	}
	bool Contains(const std::string &sig) const { return known_.count(sig) != 0; }
	void Add(const std::string &sig, const std::string &note, bool record)
	{
		known_.insert(sig);
		if (record && !path_.empty()) {
			std::ofstream out(path_, std::ios::app);
			out << sig << "\t" << note << "\n";
		}
	}

private:
	std::string path_;
	std::set<std::string> known_;
};

}  // namespace

static CaseResult RunCase(const FuzzOptions &fuzz, const WorldOptions &base, uint64_t seed,
                          bool rerun)
{
	CaseResult result;
	result.seed = seed;
	Scenario sc = GenerateScenario(fuzz.target, seed, fuzz.seconds);
	WorldOptions options = base;
	options.engine.out_dir = Format("%s/%llu", base.engine.out_dir.c_str(),
	                                static_cast<unsigned long long>(seed));

	uint64_t first_hash;
	{
		World world(sc, options);
		WorldResult r = world.Run();
		result.failures = r.failures;
		first_hash = r.trace_hash;
	}
	if (result.failures.empty() && rerun) {
		WorldOptions again = options;
		again.engine.out_dir += "-rerun";
		World world(sc, again);
		WorldResult r = world.Run();
		if (!r.failures.empty() || r.trace_hash != first_hash) {
			Failure f;
			f.kind = "nondeterminism";
			f.detail = Format("trace %016llx then %016llx",
			                  static_cast<unsigned long long>(first_hash),
			                  static_cast<unsigned long long>(r.trace_hash));
			f.signature = "nondeterminism";
			result.failures.push_back(f);
		}
		fs::remove_all(again.engine.out_dir);
	}

	if (result.failures.empty()) {
		fs::remove_all(options.engine.out_dir);
	} else {
		std::ofstream(options.engine.out_dir + "/scenario.txt") << ScenarioToText(sc);
	}
	return result;
}

int RunFuzz(const FuzzOptions &fuzz, const WorldOptions &options)
{
	int jobs = fuzz.jobs > 0 ? fuzz.jobs : std::max(1L, sysconf(_SC_NPROCESSORS_ONLN) / 2);
	KnownSet known(fuzz.known_path);
	std::mutex mutex;
	std::atomic<uint64_t> next{0};
	uint64_t done = 0, failed = 0, fresh = 0;
	const char *target = fuzz.target == FuzzTarget::kQW ? "qw" : "nq";

	auto worker = [&]() {
		for (;;) {
			uint64_t i = next++;
			if (i >= fuzz.count)
				return;
			uint64_t seed = fuzz.first_seed + i;
			bool rerun = fuzz.rerun_every > 0 && i % fuzz.rerun_every == 0;
			CaseResult r = RunCase(fuzz, options, seed, rerun);

			std::lock_guard<std::mutex> lock(mutex);
			done++;
			if (!r.failures.empty())
				failed++;
			for (const Failure &f : r.failures) {
				bool is_new = !known.Contains(f.signature);
				if (is_new) {
					fresh++;
					known.Add(f.signature, Format("eqsim fuzz %s --seed %llu --count 1", target,
					                              static_cast<unsigned long long>(seed)),
					          fuzz.record);
				}
				std::printf("%s seed %llu: %s %s [%s]\n", is_new ? "NEW " : "known",
				            static_cast<unsigned long long>(seed), f.process.c_str(),
				            f.kind.c_str(), f.signature.c_str());
				if (is_new) {
					std::string d = f.detail.substr(0, 3000);
					std::printf("    repro: eqsim fuzz %s --seed %llu --count 1\n    %s\n", target,
					            static_cast<unsigned long long>(seed), d.c_str());
				}
			}
			std::fflush(stdout);
		}
	};

	std::vector<std::thread> threads;
	for (int j = 0; j < jobs; j++)
		threads.emplace_back(worker);
	for (std::thread &t : threads)
		t.join();

	std::printf("fuzz %s: %llu cases from seed %llu, %llu failed, %llu new signature(s)\n",
	            target, static_cast<unsigned long long>(done),
	            static_cast<unsigned long long>(fuzz.first_seed),
	            static_cast<unsigned long long>(failed), static_cast<unsigned long long>(fresh));
	return fresh ? 1 : 0;
}
