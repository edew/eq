#include "world.h"

#include <sys/wait.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <regex>

namespace fs = std::filesystem;

static constexpr size_t kMaxInFlight = 1 << 16;
static constexpr int kMaxProcesses = 32;

bool ProbeField(const sim_probe_t &p, const std::string &name, double *value)
{
	struct Field {
		const char *name;
		double v;
	};
	const Field fields[] = {
		{"host_frames", static_cast<double>(p.host_frames)},
		{"cl_state", static_cast<double>(p.cl_state)},
		{"cl_signon", static_cast<double>(p.cl_signon)},
		{"cl_time", p.cl_time},
		{"origin_x", p.origin[0]},
		{"origin_y", p.origin[1]},
		{"origin_z", p.origin[2]},
		{"health", static_cast<double>(p.health)},
		{"sv_active", static_cast<double>(p.sv_active)},
		{"sv_clients", static_cast<double>(p.sv_clients)},
		{"sv_edicts", static_cast<double>(p.sv_edicts)},
		{"sv_time", p.sv_time},
	};
	for (const Field &f : fields) {
		if (name == f.name) {
			*value = f.v;
			return true;
		}
	}
	return false;
}

std::string FailureSignature(const std::string &kind, const std::string &detail)
{
	// sanitizer report: kind of error plus the first three in-engine frames
	std::smatch m;
	static const std::regex sanitizer(R"((AddressSanitizer|UndefinedBehaviorSanitizer|runtime error)[: ]+([\w-]+))");
	static const std::regex frame(R"(#\d+ 0x[0-9a-f]+ in (\w+) ([^\s]+))");
	if (std::regex_search(detail, m, sanitizer)) {
		std::string sig = kind + ":" + m[2].str();
		std::string rest = m.suffix();
		int n = 0;
		for (std::sregex_iterator it(rest.begin(), rest.end(), frame), end; it != end && n < 3;
		     ++it) {
			std::string fn = (*it)[1].str();
			if (fn.rfind("__asan", 0) == 0 || fn.rfind("__interceptor", 0) == 0 ||
			    fn.rfind("__sanitizer", 0) == 0 || fn == "memcpy" || fn == "strcpy")
				continue;
			// file:line without the column, so the signature survives
			// small edits elsewhere in the function only loosely
			std::string where = (*it)[2].str();
			where = where.substr(where.find_last_of('/') + 1);
			sig += " " + fn + "@" + where.substr(0, where.find(':'));
			n++;
		}
		return sig;
	}
	// error text: digits and quoted names vary run to run, the message does not
	std::string first = detail.substr(0, detail.find('\n'));
	first = std::regex_replace(first, std::regex(R"(\d+)"), "N");
	first = std::regex_replace(first, std::regex(R"("[^"]*")"), "\"S\"");
	return kind + ":" + first.substr(0, 160);
}

World::World(const Scenario &scenario, const WorldOptions &options)
	: scenario_(scenario), options_(options), prng_(scenario.seed)
{
	if (scenario_.processes.size() > kMaxProcesses)
		Die("too many processes");
	fs::create_directories(options_.engine.out_dir);
	if (!options_.dump_packets.empty()) {
		fs::create_directories(options_.dump_packets + "/to-qwsv");
		fs::create_directories(options_.dump_packets + "/to-qwcl");
	}

	procs_.resize(scenario_.processes.size());
	for (size_t i = 0; i < procs_.size(); i++) {
		const ProcessSpec &spec = scenario_.processes[i];
		sim_addr_t addr{};
		addr.ip[0] = 10;
		addr.ip[1] = 0;
		addr.ip[2] = 0;
		addr.ip[3] = static_cast<uint8_t>(i + 1);
		addr.port = spec.program == Program::kQWSV ? 27500 : 27001;
		procs_[i].engine = std::make_unique<Engine>(spec, addr, options_.engine);
	}
	// {name} in arguments becomes that process's address
	for (size_t i = 0; i < procs_.size(); i++) {
		ProcessSpec spec = scenario_.processes[i];
		for (std::string &a : spec.args) {
			for (size_t j = 0; j < procs_.size(); j++) {
				std::string token = "{" + scenario_.processes[j].name + "}";
				size_t pos;
				while ((pos = a.find(token)) != std::string::npos)
					a.replace(pos, token.size(), procs_[j].engine->AddrString());
			}
		}
		procs_[i].engine = std::make_unique<Engine>(spec, procs_[i].engine->addr(),
		                                            options_.engine);
	}
	for (const Action &a : scenario_.actions)
		procs_[a.process].actions.push_back(&a);	// scenario_.actions is sorted
	expectation_met_.assign(scenario_.expectations.size(), false);
	result_.last_probe.resize(procs_.size());
}

World::~World()
{
	for (Proc &p : procs_) {
		if (p.log) std::fclose(p.log);
		if (p.frames_file) std::fclose(p.frames_file);
		if (p.probe_file) std::fclose(p.probe_file);
	}
}

void World::Fail(int i, const std::string &kind, const std::string &detail,
                 const std::string &signature)
{
	Failure f;
	f.process = i >= 0 ? scenario_.processes[i].name : "";
	f.kind = kind;
	f.detail = detail;
	f.signature = signature.empty() ? FailureSignature(kind, detail) : signature;
	result_.failures.push_back(f);
}

int World::FindByAddr(const sim_addr_t &a) const
{
	for (size_t i = 0; i < procs_.size(); i++) {
		const sim_addr_t &b = procs_[i].engine->addr();
		if (std::memcmp(a.ip, b.ip, 4) == 0 && a.port == b.port)
			return static_cast<int>(i);
	}
	return -1;
}

void World::StartProcess(int i)
{
	Proc &p = procs_[i];
	p.started = true;
	p.next_frame_us = now_us_;
	const std::string &name = scenario_.processes[i].name;
	if (options_.record) {
		std::string base = options_.engine.out_dir + "/" + name;
		p.log = std::fopen((base + ".log").c_str(), "w");
		p.probe_file = std::fopen((base + ".probe").c_str(), "w");
		if (scenario_.processes[i].frames)
			p.frames_file = std::fopen((base + ".frames").c_str(), "w");
		if (!p.log || !p.probe_file)
			Die("can't write to " + options_.engine.out_dir);
	}
	if (options_.verbose)
		std::fprintf(stderr, "eqsim: %.3fs start %s at %s\n", now_us_ / 1e6, name.c_str(),
		             p.engine->AddrString().c_str());
	Reply startup;
	bool ok = p.engine->Start(&startup);
	Record(i, startup);
	Route(i, startup);
	if (!ok)
		ReportEngineEnd(i);
}

// Log text that differs between builds of identical behaviour: the build
// date and time (NQ and qwsv print "Exe: ...", QW derives a build number from
// __DATE__). Normalised so logs and the trace hash compare across builds.
static std::string NormaliseLog(const std::string &text)
{
	static const std::regex exe(R"((^|\n)Exe: [^\n]*\n)");
	static const std::regex build(R"(\(Build \d+\))");
	if (text.find("Exe: ") == std::string::npos && text.find("(Build ") == std::string::npos)
		return text;
	std::string out = std::regex_replace(text, exe, "$1");
	return std::regex_replace(out, build, "(Build N)");
}

void World::Record(int i, const Reply &raw)
{
	Reply reply = raw;
	reply.log = NormaliseLog(raw.log);
	Proc &p = procs_[i];
	uint32_t index = static_cast<uint32_t>(i);
	trace_.Add(&index, sizeof(index));
	trace_.Add(reply.log.data(), reply.log.size());
	for (const Packet &pk : reply.packets) {
		trace_.Add(&pk.addr, sizeof(pk.addr));
		trace_.Add(pk.data.data(), pk.data.size());
	}
	for (const sim_framehash_t &f : reply.frames)
		trace_.Add(&f, sizeof(f));
	if (reply.has_probe) {
		trace_.Add(&reply.probe, sizeof(reply.probe));
		p.probe = reply.probe;
		result_.last_probe[i] = reply.probe;
	}

	if (!options_.record)
		return;
	if (p.log && !reply.log.empty())
		std::fwrite(reply.log.data(), 1, reply.log.size(), p.log);
	if (p.frames_file)
		for (const sim_framehash_t &f : reply.frames)
			std::fprintf(p.frames_file, "%u %d %08x%08x\n", f.frame, reply.probe.host_frames,
			             f.hash_hi, f.hash_lo);
	if (p.probe_file && reply.has_probe) {
		const sim_probe_t &q = reply.probe;
		std::fprintf(p.probe_file,
		             "%u t=%.6f frames=%d cl=%d/%d time=%.4f org=%.3f,%.3f,%.3f "
		             "ang=%.3f,%.3f,%.3f hp=%d sv=%d/%d/%d svtime=%.4f\n",
		             p.frames, now_us_ / 1e6, q.host_frames, q.cl_state, q.cl_signon,
		             q.cl_time, q.origin[0], q.origin[1], q.origin[2], q.angles[0],
		             q.angles[1], q.angles[2], q.health, q.sv_active, q.sv_clients,
		             q.sv_edicts, q.sv_time);
	}
}

void World::DumpPacket(int to, const Packet &p)
{
	if (options_.dump_packets.empty() || dumped_ >= 20000)
		return;
	const char *dir = scenario_.processes[to].program == Program::kQWSV ? "to-qwsv" : "to-qwcl";
	std::string path = Format("%s/%s/%06llu", options_.dump_packets.c_str(), dir,
	                          static_cast<unsigned long long>(dumped_++));
	FILE *f = std::fopen(path.c_str(), "wb");
	if (f) {
		std::fwrite(p.data.data(), 1, p.data.size(), f);
		std::fclose(f);
	}
}

// Sends a process's outbound packets into the network, applying the
// scenario's faults. Packets to unknown addresses (master servers) vanish.
void World::Route(int from, const Reply &reply)
{
	const NetSpec &net = scenario_.net;
	for (const Packet &out : reply.packets) {
		int to = FindByAddr(out.addr);
		if (to < 0 || to == from)
			continue;
		if (prng_.Chance(net.loss))
			continue;
		int copies = prng_.Chance(net.dup) ? 2 : 1;
		for (int c = 0; c < copies; c++) {
			InFlight f;
			f.to = to;
			f.packet.addr = procs_[from].engine->addr();	// receiver sees the sender
			f.packet.data = out.data;
			if (!f.packet.data.empty() && prng_.Chance(net.corrupt)) {
				size_t byte = prng_.Below(f.packet.data.size());
				f.packet.data[byte] ^= static_cast<uint8_t>(1u << prng_.Below(8));
			}
			if (!f.packet.data.empty() && prng_.Chance(net.truncate))
				f.packet.data.resize(prng_.Below(f.packet.data.size()));
			uint64_t delay = net.latency_us;
			if (net.jitter_us)
				delay += prng_.Below(net.jitter_us + 1);
			if (c == 1)
				delay += prng_.Below(50'000);
			f.deliver_us = now_us_ + delay;
			f.sequence = sequence_++;
			if (network_.size() >= kMaxInFlight)
				continue;	// a flood: drop, like a full router queue
			network_.push(std::move(f));
		}
	}
}

void World::ReportEngineEnd(int i)
{
	Proc &p = procs_[i];
	Engine &e = *p.engine;
	p.done = true;
	const std::string &name = scenario_.processes[i].name;
	std::string tail = e.StderrTail(8000);
	int status = e.exit_status();
	std::string how = WIFSIGNALED(status) ? Format("killed by signal %d", WTERMSIG(status))
	                                      : Format("exit status %d", WEXITSTATUS(status));
	if (options_.verbose)
		std::fprintf(stderr, "eqsim: %.3fs %s ended: %s\n", now_us_ / 1e6, name.c_str(),
		             how.c_str());
	switch (e.state()) {
	case EngineState::kExited:
		if (e.exit_reason() == SIM_EXIT_QUIT)
			return;	// a normal quit is not a failure
		if (e.exit_reason() == SIM_EXIT_PROTOCOL)
			Fail(i, "protocol", e.exit_text(), "");
		else
			Fail(i, "fatal-error", e.exit_text() + "\n" + tail, "fatal-error:" +
			     FailureSignature("", e.exit_text()).substr(1));
		return;
	case EngineState::kCrashed:
		Fail(i, "crash", how + "\n" + tail, "");
		return;
	case EngineState::kHung:
		Fail(i, "hang", "no reply within the timeout\n" + tail,
		     tail.find("AddressSanitizer") != std::string::npos
		         ? "hang:" + FailureSignature("hang", tail).substr(5)
		         : "hang:" + std::string(ProgramName(scenario_.processes[i].program)));
		return;
	default:
		SIM_ASSERT(false);
	}
}

void World::StepProcess(int i)
{
	Proc &p = procs_[i];
	SIM_ASSERT(p.started && !p.done);

	std::vector<InputEvent> events;
	bool quit = false;
	// this process's actions due by now, in time order
	while (p.next_action < p.actions.size() && p.actions[p.next_action]->time_us <= now_us_) {
		const Action &act = *p.actions[p.next_action++];
		if (act.kind == Action::Kind::kQuit) {
			quit = true;
			continue;
		}
		if (events.size() == SIM_EVENTS_MAX)
			continue;	// excess input this frame is dropped
		InputEvent e;
		e.kind = act.kind == Action::Kind::kKey ? InputEvent::Kind::kKey
		       : act.kind == Action::Kind::kMouse ? InputEvent::Kind::kMouse
		       : InputEvent::Kind::kText;
		e.a = act.a;
		e.b = act.b;
		e.text = act.text.substr(0, SIM_TEXT_MAX);
		events.push_back(e);
	}

	if (quit) {
		Reply last;
		p.engine->Quit(&last);
		Record(i, last);
		ReportEngineEnd(i);
		return;
	}

	// packets due for this process
	std::vector<Packet> packets;
	std::vector<InFlight> later;
	while (!network_.empty() && network_.top().deliver_us <= now_us_) {
		InFlight f = network_.top();
		network_.pop();
		if (f.to == i && packets.size() < SIM_PACKETS_MAX) {
			DumpPacket(i, f.packet);
			packets.push_back(std::move(f.packet));
		} else {
			later.push_back(std::move(f));
		}
	}
	for (InFlight &f : later)
		network_.push(std::move(f));

	Reply reply;
	bool ok = p.engine->Frame(scenario_.frame_us, p.frames, events, packets, &reply);
	p.frames++;
	Record(i, reply);
	Route(i, reply);
	if (!ok) {
		ReportEngineEnd(i);
		return;
	}
	CheckExpectations(i);
	p.next_frame_us += scenario_.frame_us;
}

void World::CheckExpectations(int i)
{
	for (size_t k = 0; k < scenario_.expectations.size(); k++) {
		const Expectation &e = scenario_.expectations[k];
		if (e.process != i || expectation_met_[k])
			continue;
		double v;
		if (!ProbeField(procs_[i].probe, e.field, &v))
			Die("unknown probe field '" + e.field + "'");
		bool met = false;
		switch (e.op) {
		case Expectation::Op::kEq: met = v == e.value; break;
		case Expectation::Op::kNe: met = v != e.value; break;
		case Expectation::Op::kLt: met = v < e.value; break;
		case Expectation::Op::kLe: met = v <= e.value; break;
		case Expectation::Op::kGt: met = v > e.value; break;
		case Expectation::Op::kGe: met = v >= e.value; break;
		}
		if (met)
			expectation_met_[k] = true;
	}
}

void World::CheckDeadlines()
{
	for (size_t k = 0; k < scenario_.expectations.size(); k++) {
		const Expectation &e = scenario_.expectations[k];
		if (expectation_met_[k] || e.by_us > now_us_)
			continue;
		expectation_met_[k] = true;	// report once
		double v = 0;
		ProbeField(procs_[e.process].probe, e.field, &v);
		Fail(e.process, "expectation",
		     Format("expect %s (actual %g at %.3fs)", e.text.c_str(), v, now_us_ / 1e6),
		     "expectation:" + e.text);
	}
}

WorldResult World::Run()
{
	const uint64_t end = scenario_.duration_us;
	// every process steps once per frame_us; bounded by duration
	const uint64_t max_steps = (end / scenario_.frame_us + 2) * procs_.size() + 16;
	uint64_t steps = 0;

	for (;;) {
		SIM_ASSERT(steps++ <= max_steps);
		for (size_t i = 0; i < procs_.size(); i++) {
			Proc &p = procs_[i];
			if (!p.started && scenario_.processes[i].start_us <= now_us_)
				StartProcess(static_cast<int>(i));
		}
		for (size_t i = 0; i < procs_.size(); i++) {
			Proc &p = procs_[i];
			if (p.started && !p.done && p.next_frame_us <= now_us_)
				StepProcess(static_cast<int>(i));
		}
		CheckDeadlines();
		if (!result_.failures.empty())
			break;	// first failure ends the run: it is the interesting state

		// next moment something happens
		uint64_t next = end;
		bool any = false;
		for (size_t i = 0; i < procs_.size(); i++) {
			const Proc &p = procs_[i];
			if (!p.started)
				next = std::min(next, scenario_.processes[i].start_us), any = true;
			else if (!p.done)
				next = std::min(next, p.next_frame_us), any = true;
		}
		if (!any || next >= end)
			break;
		SIM_ASSERT(next > now_us_ || next == now_us_);
		now_us_ = std::max(next, now_us_ + 1);
	}

	result_.end_us = now_us_;
	// shut everything down; failures at shutdown (ASan at exit) count too
	for (size_t i = 0; i < procs_.size(); i++) {
		Proc &p = procs_[i];
		if (!p.started || p.done)
			continue;
		Reply last;
		p.engine->Quit(&last);
		Record(static_cast<int>(i), last);
		ReportEngineEnd(static_cast<int>(i));
	}
	if (result_.failures.empty())
		CheckDeadlines();
	result_.trace_hash = trace_.Value();
	return result_;
}
