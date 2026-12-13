// engine.h -- one engine process (glquake, qwsv, glqwcl) driven over the
// simproto lockstep link.

#pragma once

#include <sys/types.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../simproto.h"
#include "scenario.h"

struct EngineConfig {
	std::string bin_dir;	// holds glquake.glx, glqwcl.glx, qwsv
	std::string data_dir;	// holds pak0.pak (and pak1.pak)
	std::string qwprogs;	// qwprogs.dat for qwsv
	std::string out_dir;	// per-process files go in out_dir/<name>/
	std::string display;	// DISPLAY for clients; empty: inherit none
	int reply_timeout_ms = 120'000;	// a hung engine is a failure
	bool setarch = true;	// disable ASLR
	std::vector<std::string> wrap;	// command to run the engine under (gdb, rr, ...)
};

struct Packet {
	sim_addr_t addr;	// from (inbound) or to (outbound)
	std::vector<uint8_t> data;
};

struct InputEvent {
	enum class Kind { kKey, kMouse, kText };
	Kind kind;
	int a = 0, b = 0;
	std::string text;
};

// What the engine sent back for one frame.
struct Reply {
	std::vector<Packet> packets;
	std::string log;
	bool has_probe = false;
	sim_probe_t probe{};
	std::vector<sim_framehash_t> frames;
};

enum class EngineState { kNotStarted, kRunning, kExited, kCrashed, kHung };

class Engine {
public:
	Engine(const ProcessSpec &spec, const sim_addr_t &addr, const EngineConfig &config);
	~Engine();
	Engine(const Engine &) = delete;
	Engine &operator=(const Engine &) = delete;

	// Starts the process and reads its startup reply.
	bool Start(Reply *startup);
	// Runs one frame. False if the process exited, crashed or hung; then
	// state() and exit_text() say why. `reply` holds what arrived anyway.
	bool Frame(uint32_t dt_us, uint32_t frame, const std::vector<InputEvent> &events,
	           const std::vector<Packet> &packets, Reply *reply);
	// Asks the process to quit and reaps it.
	void Quit(Reply *last);

	EngineState state() const { return state_; }
	int exit_reason() const { return exit_reason_; }	// SIM_EXIT_* if kExited
	int exit_status() const { return exit_status_; }	// waitpid status
	const std::string &exit_text() const { return exit_text_; }
	const ProcessSpec &spec() const { return spec_; }
	const sim_addr_t &addr() const { return addr_; }
	std::string AddrString() const;
	std::string StderrPath() const;
	std::string StderrTail(size_t max_bytes) const;

private:
	bool ReadMessage(sim_msg_header_t *header, std::vector<uint8_t> *payload);
	bool ReadReply(Reply *reply);	// reads REPLY or EXIT
	void SendMessage(uint32_t type, const std::vector<uint8_t> &payload);
	void Reap(EngineState state);
	void MakeBasedir(const std::string &base) const;

	ProcessSpec spec_;
	sim_addr_t addr_;
	EngineConfig config_;
	pid_t pid_ = -1;
	int fd_ = -1;
	EngineState state_ = EngineState::kNotStarted;
	int exit_reason_ = -1;
	int exit_status_ = 0;
	std::string exit_text_;
};

std::string AddrToString(const sim_addr_t &a);
