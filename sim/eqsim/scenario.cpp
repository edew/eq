#include "scenario.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "util.h"

const char *ProgramName(Program p)
{
	switch (p) {
	case Program::kNQ:
		return "nq";
	case Program::kQWSV:
		return "qwsv";
	case Program::kQWCL:
		return "qwcl";
	}
	return "?";
}

int Scenario::FindProcess(const std::string &name) const
{
	for (size_t i = 0; i < processes.size(); i++)
		if (processes[i].name == name)
			return static_cast<int>(i);
	return -1;
}

struct KeyName {
	const char *name;
	int number;
};

static const KeyName kKeyNames[] = {
	{"tab", 9}, {"enter", 13}, {"escape", 27}, {"space", 32},
	{"backspace", 127}, {"uparrow", 128}, {"downarrow", 129},
	{"leftarrow", 130}, {"rightarrow", 131}, {"alt", 132}, {"ctrl", 133},
	{"shift", 134}, {"f1", 135}, {"f2", 136}, {"f3", 137}, {"f4", 138},
	{"f5", 139}, {"f6", 140}, {"f7", 141}, {"f8", 142}, {"f9", 143},
	{"f10", 144}, {"f11", 145}, {"f12", 146}, {"ins", 147}, {"del", 148},
	{"pgdn", 149}, {"pgup", 150}, {"home", 151}, {"end", 152},
	{"mouse1", 200}, {"mouse2", 201}, {"mouse3", 202}, {"pause", 255},
};

int KeyNumber(const std::string &name)
{
	if (name.size() == 1)
		return static_cast<unsigned char>(std::tolower(name[0]));
	for (const KeyName &k : kKeyNames)
		if (name == k.name)
			return k.number;
	char *end = nullptr;
	long n = std::strtol(name.c_str(), &end, 10);
	if (end && *end == 0 && n >= 0 && n < 256)
		return static_cast<int>(n);
	return -1;
}

static std::string KeyNameOf(int number)
{
	for (const KeyName &k : kKeyNames)
		if (number == k.number)
			return k.name;
	if (number > 32 && number < 127)
		return std::string(1, static_cast<char>(number));
	return std::to_string(number);
}

static uint64_t ParseTime(const std::string &s, const std::string &where)
{
	char *end = nullptr;
	double t = std::strtod(s.c_str(), &end);
	if (!end || *end || !(t >= 0) || t > 1e6)
		Die(where + ": bad time '" + s + "'");
	return static_cast<uint64_t>(std::llround(t * 1e6));
}

static double ParseNumber(const std::string &s, const std::string &where)
{
	char *end = nullptr;
	double v = std::strtod(s.c_str(), &end);
	if (!end || *end || !std::isfinite(v))
		Die(where + ": bad number '" + s + "'");
	return v;
}

static Expectation::Op ParseOp(const std::string &s, const std::string &where)
{
	if (s == "==") return Expectation::Op::kEq;
	if (s == "!=") return Expectation::Op::kNe;
	if (s == "<") return Expectation::Op::kLt;
	if (s == "<=") return Expectation::Op::kLe;
	if (s == ">") return Expectation::Op::kGt;
	if (s == ">=") return Expectation::Op::kGe;
	Die(where + ": bad operator '" + s + "'");
}

// The text after the first `skip` whitespace-separated words of line.
static std::string RestOfLine(const std::string &line, int skip)
{
	size_t pos = 0;
	for (int i = 0; i < skip; i++) {
		pos = line.find_first_not_of(" \t", pos);
		pos = line.find_first_of(" \t", pos);
		if (pos == std::string::npos)
			return "";
	}
	pos = line.find_first_not_of(" \t", pos);
	return pos == std::string::npos ? "" : line.substr(pos);
}

Scenario ParseScenario(const std::string &path)
{
	std::ifstream in(path);
	if (!in)
		Die("can't open scenario " + path);

	Scenario sc;
	std::string line;
	int line_number = 0;
	while (std::getline(in, line)) {
		line_number++;
		std::string where = Format("%s:%d", path.c_str(), line_number);
		size_t hash = line.find('#');
		std::string code = hash == std::string::npos ? line : line.substr(0, hash);
		std::istringstream words(code);
		std::vector<std::string> w;
		for (std::string word; words >> word;)
			w.push_back(word);
		if (w.empty())
			continue;

		if (w[0] == "seed" && w.size() == 2) {
			sc.seed = std::strtoull(w[1].c_str(), nullptr, 10);
		} else if (w[0] == "run" && w.size() == 2) {
			sc.duration_us = ParseTime(w[1], where);
		} else if (w[0] == "net") {
			for (size_t i = 1; i + 1 < w.size(); i += 2) {
				double v = ParseNumber(w[i + 1], where);
				if (w[i] == "latency") sc.net.latency_us = static_cast<uint32_t>(v * 1000);
				else if (w[i] == "jitter") sc.net.jitter_us = static_cast<uint32_t>(v * 1000);
				else if (w[i] == "loss") sc.net.loss = v;
				else if (w[i] == "dup") sc.net.dup = v;
				else if (w[i] == "corrupt") sc.net.corrupt = v;
				else if (w[i] == "truncate") sc.net.truncate = v;
				else Die(where + ": unknown net setting '" + w[i] + "'");
			}
		} else if (w[0] == "process" && w.size() >= 3) {
			ProcessSpec p;
			p.name = w[1];
			if (sc.FindProcess(p.name) >= 0)
				Die(where + ": duplicate process " + p.name);
			if (w[2] == "nq") p.program = Program::kNQ;
			else if (w[2] == "qwsv") p.program = Program::kQWSV;
			else if (w[2] == "qwcl") p.program = Program::kQWCL;
			else Die(where + ": unknown program '" + w[2] + "'");
			for (size_t i = 3; i < w.size(); i++) {
				if (w[i] == "@frames")
					p.frames = true;
				else if (w[i].rfind("@start=", 0) == 0)
					p.start_us = ParseTime(w[i].substr(7), where);
				else if (w[i][0] == '@')
					Die(where + ": unknown option " + w[i]);
				else
					p.args.push_back(w[i]);
			}
			sc.processes.push_back(p);
		} else if (w[0] == "at" && w.size() >= 4) {
			Action a;
			a.time_us = ParseTime(w[1], where);
			a.process = sc.FindProcess(w[2]);
			if (a.process < 0)
				Die(where + ": unknown process " + w[2]);
			const std::string &verb = w[3];
			if (verb == "key" && w.size() == 6) {
				a.kind = Action::Kind::kKey;
				a.a = KeyNumber(w[4]);
				if (a.a < 0)
					Die(where + ": unknown key " + w[4]);
				if (w[5] == "tap") {
					a.b = 1;
					sc.actions.push_back(a);
					a.time_us += 100'000;
					a.b = 0;
				} else if (w[5] == "down" || w[5] == "up") {
					a.b = w[5] == "down";
				} else {
					Die(where + ": key needs down, up or tap");
				}
			} else if (verb == "mouse" && w.size() == 6) {
				a.kind = Action::Kind::kMouse;
				a.a = static_cast<int>(ParseNumber(w[4], where));
				a.b = static_cast<int>(ParseNumber(w[5], where));
			} else if (verb == "console" && w.size() >= 5) {
				a.kind = Action::Kind::kText;
				a.text = RestOfLine(code, 4) + "\n";
			} else if (verb == "quit" && w.size() == 4) {
				a.kind = Action::Kind::kQuit;
			} else {
				Die(where + ": bad 'at' line");
			}
			sc.actions.push_back(a);
		} else if (w[0] == "expect" && w.size() == 7 && w[5] == "by") {
			Expectation e;
			e.process = sc.FindProcess(w[1]);
			if (e.process < 0)
				Die(where + ": unknown process " + w[1]);
			e.field = w[2];
			e.op = ParseOp(w[3], where);
			e.value = ParseNumber(w[4], where);
			e.by_us = ParseTime(w[6], where);
			e.text = RestOfLine(code, 1);
			sc.expectations.push_back(e);
		} else {
			Die(where + ": can't parse '" + line + "'");
		}
	}

	std::stable_sort(sc.actions.begin(), sc.actions.end(),
	                 [](const Action &x, const Action &y) { return x.time_us < y.time_us; });
	if (sc.processes.empty())
		Die(path + ": no processes");
	return sc;
}

static std::string Seconds(uint64_t us)
{
	return Format("%.6g", static_cast<double>(us) / 1e6);
}

std::string ScenarioToText(const Scenario &sc)
{
	std::string out;
	out += Format("seed %llu\n", static_cast<unsigned long long>(sc.seed));
	out += "run " + Seconds(sc.duration_us) + "\n";
	out += Format("net latency %g jitter %g loss %g dup %g corrupt %g truncate %g\n",
	              sc.net.latency_us / 1000.0, sc.net.jitter_us / 1000.0, sc.net.loss,
	              sc.net.dup, sc.net.corrupt, sc.net.truncate);
	for (const ProcessSpec &p : sc.processes) {
		out += "process " + p.name + " " + ProgramName(p.program);
		if (p.frames)
			out += " @frames";
		if (p.start_us)
			out += " @start=" + Seconds(p.start_us);
		for (const std::string &a : p.args)
			out += " " + a;
		out += "\n";
	}
	for (const Action &a : sc.actions) {
		out += "at " + Seconds(a.time_us) + " " + sc.processes[a.process].name;
		switch (a.kind) {
		case Action::Kind::kKey:
			out += " key " + KeyNameOf(a.a) + (a.b ? " down" : " up") + "\n";
			break;
		case Action::Kind::kMouse:
			out += Format(" mouse %d %d\n", a.a, a.b);
			break;
		case Action::Kind::kText: {
			std::string t = a.text;
			while (!t.empty() && t.back() == '\n')
				t.pop_back();
			// one console line per action; embedded newlines become ';'
			std::replace(t.begin(), t.end(), '\n', ';');
			std::replace(t.begin(), t.end(), '#', ' ');
			out += " console " + t + "\n";
			break;
		}
		case Action::Kind::kQuit:
			out += " quit\n";
			break;
		}
	}
	for (const Expectation &e : sc.expectations)
		out += "expect " + e.text + "\n";
	return out;
}
