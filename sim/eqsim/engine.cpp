#include "engine.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "util.h"

namespace fs = std::filesystem;

std::string AddrToString(const sim_addr_t &a)
{
	return Format("%d.%d.%d.%d:%d", a.ip[0], a.ip[1], a.ip[2], a.ip[3], a.port);
}

Engine::Engine(const ProcessSpec &spec, const sim_addr_t &addr, const EngineConfig &config)
	: spec_(spec), addr_(addr), config_(config)
{
}

Engine::~Engine()
{
	if (pid_ > 0) {
		kill(pid_, SIGKILL);
		waitpid(pid_, nullptr, 0);
	}
	if (fd_ >= 0)
		close(fd_);
}

std::string Engine::AddrString() const
{
	return AddrToString(addr_);
}

std::string Engine::StderrPath() const
{
	return config_.out_dir + "/" + spec_.name + ".stderr";
}

std::string Engine::StderrTail(size_t max_bytes) const
{
	std::ifstream in(StderrPath(), std::ios::binary);
	std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	if (all.size() > max_bytes)
		all = "...\n" + all.substr(all.size() - max_bytes);
	return all;
}

// A private game tree per process: the paks (and qwprogs.dat) as symlinks,
// so processes never share generated files such as the mesh cache or
// config.cfg, and nothing from the user's own game directory leaks in.
void Engine::MakeBasedir(const std::string &base) const
{
	fs::remove_all(base);
	fs::create_directories(base + "/id1");
	fs::create_directories(base + "/qw");
	for (const auto &entry : fs::directory_iterator(config_.data_dir)) {
		std::string name = entry.path().filename().string();
		std::string lower = name;
		for (char &c : lower)
			c = static_cast<char>(std::tolower(c));
		if (lower.size() > 4 && lower.substr(lower.size() - 4) == ".pak")
			fs::create_symlink(fs::absolute(entry.path()), base + "/id1/" + name);
	}
	if (spec_.program == Program::kQWSV)
		fs::create_symlink(fs::absolute(config_.qwprogs), base + "/qw/qwprogs.dat");
}

bool Engine::Start(Reply *startup)
{
	SIM_ASSERT(state_ == EngineState::kNotStarted);
	const char *binary = spec_.program == Program::kNQ ? "glquake.glx"
	                   : spec_.program == Program::kQWCL ? "glqwcl.glx" : "qwsv";
	std::string bin = fs::absolute(config_.bin_dir + "/" + binary).string();
	if (!fs::exists(bin))
		Die("engine binary not found: " + bin);

	std::string base = config_.out_dir + "/" + spec_.name;
	MakeBasedir(base);

	std::vector<std::string> args;
	if (config_.setarch) {
		args = {"/usr/bin/setarch", "-R"};
	}
	args.insert(args.end(), config_.wrap.begin(), config_.wrap.end());
	args.push_back(bin);
	args.insert(args.end(), {"-simfd", "3", "-simaddr", AddrString(), "-basedir", "."});
	if (spec_.program != Program::kQWSV)
		args.insert(args.end(), {"-nosound", "-nocdaudio", "-nomouse", "-nojoy",
		                         "-width", "320", "-height", "240"});
	if (spec_.frames)
		args.push_back("-simframes");
	args.insert(args.end(), spec_.args.begin(), spec_.args.end());

	std::vector<std::string> env = {
		"PATH=/usr/bin:/bin",
		"HOME=" + fs::absolute(base).string(),
		"XDG_CACHE_HOME=" + fs::absolute(base).string(),
		"LC_ALL=C",
		"LIBGL_ALWAYS_SOFTWARE=1",
		"GALLIUM_DRIVER=llvmpipe",
		"__GLX_VENDOR_LIBRARY_NAME=mesa",
		"MESA_SHADER_CACHE_DISABLE=true",
		"ASAN_OPTIONS=detect_leaks=0:abort_on_error=0:exitcode=99:handle_abort=1:"
		"detect_stack_use_after_return=1:strict_string_checks=1:"
		"check_initialization_order=1",
		"UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1:exitcode=98",
	};
	if (!config_.display.empty())
		env.push_back("DISPLAY=" + config_.display);

	int sv[2];
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0)
		Die(std::string("socketpair: ") + std::strerror(errno));

	// Everything the child needs is prepared before fork: the fuzzer runs
	// engines from several threads, and only async-signal-safe calls are
	// allowed between fork and exec.
	std::string stderr_path = StderrPath();
	std::vector<char *> argv, envp;
	for (std::string &a : args)
		argv.push_back(a.data());
	argv.push_back(nullptr);
	for (std::string &e : env)
		envp.push_back(e.data());
	envp.push_back(nullptr);

	pid_ = fork();
	if (pid_ < 0)
		Die(std::string("fork: ") + std::strerror(errno));
	if (pid_ == 0) {
		// child: the link on fd 3, stdout and stderr to a file
		int out = open(stderr_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
		int null = open("/dev/null", O_RDONLY);
		if (out < 0 || null < 0 || dup2(sv[1], 3) < 0 || dup2(out, 1) < 0 ||
		    dup2(out, 2) < 0 || dup2(null, 0) < 0 || chdir(base.c_str()) != 0)
			_exit(127);
		execve(argv[0], argv.data(), envp.data());
		_exit(127);
	}
	close(sv[1]);
	fd_ = sv[0];
	state_ = EngineState::kRunning;
	return ReadReply(startup);
}

bool Engine::ReadMessage(sim_msg_header_t *header, std::vector<uint8_t> *payload)
{
	auto read_all = [&](void *data, size_t length) -> int {
		auto *p = static_cast<uint8_t *>(data);
		size_t done = 0;
		while (done < length) {
			pollfd pfd = {fd_, POLLIN, 0};
			int r = poll(&pfd, 1, config_.reply_timeout_ms);
			if (r < 0 && errno == EINTR)
				continue;
			if (r == 0)
				return -1;	// hung
			ssize_t n = read(fd_, p + done, length - done);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				return 0;	// closed
			done += static_cast<size_t>(n);
		}
		return 1;
	};

	int r = read_all(header, sizeof(*header));
	if (r == 1) {
		if (header->length > SIM_MESSAGE_MAX)
			Die(spec_.name + ": oversized message from engine");
		payload->resize(header->length);
		r = read_all(payload->data(), header->length);
	}
	if (r == -1) {
		Reap(EngineState::kHung);
		return false;
	}
	if (r == 0) {
		Reap(EngineState::kCrashed);
		return false;
	}
	return true;
}

// Reads one REPLY into reply, or an EXIT (after which the process is reaped).
bool Engine::ReadReply(Reply *reply)
{
	sim_msg_header_t h;
	std::vector<uint8_t> payload;

	*reply = Reply();
	for (int message = 0; message < 2; message++) {
		if (!ReadMessage(&h, &payload))
			return false;

		size_t pos = 0;
		while (pos < payload.size()) {
			sim_rec_header_t r;
			SIM_ASSERT(pos + sizeof(r) <= payload.size());
			std::memcpy(&r, payload.data() + pos, sizeof(r));
			pos += sizeof(r);
			SIM_ASSERT(r.length <= payload.size() - pos);
			const uint8_t *p = payload.data() + pos;
			switch (r.kind) {
			case SIM_REC_PACKET_OUT: {
				SIM_ASSERT(r.length >= sizeof(sim_addr_t));
				Packet pk;
				std::memcpy(&pk.addr, p, sizeof(sim_addr_t));
				pk.data.assign(p + sizeof(sim_addr_t), p + r.length);
				reply->packets.push_back(std::move(pk));
				break;
			}
			case SIM_REC_LOG:
				reply->log.append(reinterpret_cast<const char *>(p), r.length);
				break;
			case SIM_REC_PROBE:
				SIM_ASSERT(r.length == sizeof(sim_probe_t));
				std::memcpy(&reply->probe, p, sizeof(sim_probe_t));
				reply->has_probe = true;
				break;
			case SIM_REC_FRAMEHASH: {
				SIM_ASSERT(r.length == sizeof(sim_framehash_t));
				sim_framehash_t f;
				std::memcpy(&f, p, sizeof(f));
				reply->frames.push_back(f);
				break;
			}
			case SIM_REC_EXIT: {
				SIM_ASSERT(r.length >= sizeof(sim_exit_t));
				sim_exit_t e;
				std::memcpy(&e, p, sizeof(e));
				exit_reason_ = e.reason;
				exit_text_.assign(reinterpret_cast<const char *>(p) + sizeof(e),
				                  r.length - sizeof(e));
				break;
			}
			default:
				Die(Format("%s: unknown record kind %d", spec_.name.c_str(), r.kind));
			}
			pos += r.length;
		}

		if (h.type == SIM_MSG_REPLY)
			return true;
		if (h.type == SIM_MSG_EXIT) {
			Reap(EngineState::kExited);
			return false;
		}
		Die(Format("%s: unexpected message type %u", spec_.name.c_str(), h.type));
	}
	return false;
}

void Engine::SendMessage(uint32_t type, const std::vector<uint8_t> &payload)
{
	sim_msg_header_t h = {type, static_cast<uint32_t>(payload.size())};
	std::vector<uint8_t> all(sizeof(h) + payload.size());
	std::memcpy(all.data(), &h, sizeof(h));
	if (!payload.empty())
		std::memcpy(all.data() + sizeof(h), payload.data(), payload.size());
	size_t done = 0;
	while (done < all.size()) {
		ssize_t n = send(fd_, all.data() + done, all.size() - done, MSG_NOSIGNAL);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return;	// it died; the following read reports how
		done += static_cast<size_t>(n);
	}
}

static void AppendRecord(std::vector<uint8_t> *out, uint16_t kind, const void *a, size_t alen,
                         const void *b = nullptr, size_t blen = 0)
{
	sim_rec_header_t r = {kind, 0, static_cast<uint32_t>(alen + blen)};
	const auto *rp = reinterpret_cast<const uint8_t *>(&r);
	out->insert(out->end(), rp, rp + sizeof(r));
	if (alen)
		out->insert(out->end(), static_cast<const uint8_t *>(a),
		            static_cast<const uint8_t *>(a) + alen);
	if (blen)
		out->insert(out->end(), static_cast<const uint8_t *>(b),
		            static_cast<const uint8_t *>(b) + blen);
}

bool Engine::Frame(uint32_t dt_us, uint32_t frame, const std::vector<InputEvent> &events,
                   const std::vector<Packet> &packets, Reply *reply)
{
	SIM_ASSERT(state_ == EngineState::kRunning);
	SIM_ASSERT(events.size() <= SIM_EVENTS_MAX);
	SIM_ASSERT(packets.size() <= SIM_PACKETS_MAX);

	std::vector<uint8_t> payload;
	sim_step_t step = {dt_us, frame};
	AppendRecord(&payload, SIM_REC_STEP, &step, sizeof(step));
	for (const InputEvent &e : events) {
		if (e.kind == InputEvent::Kind::kText) {
			SIM_ASSERT(e.text.size() <= SIM_TEXT_MAX);
			AppendRecord(&payload, SIM_REC_TEXT, e.text.data(), e.text.size());
		} else {
			int32_t ab[2] = {e.a, e.b};
			AppendRecord(&payload, e.kind == InputEvent::Kind::kKey ? SIM_REC_KEY : SIM_REC_MOUSE,
			             ab, sizeof(ab));
		}
	}
	for (const Packet &p : packets) {
		SIM_ASSERT(p.data.size() <= SIM_PACKET_MAX);
		AppendRecord(&payload, SIM_REC_PACKET_IN, &p.addr, sizeof(p.addr), p.data.data(),
		             p.data.size());
	}
	SIM_ASSERT(payload.size() <= SIM_MESSAGE_MAX);
	SendMessage(SIM_MSG_FRAME, payload);
	return ReadReply(reply);
}

void Engine::Quit(Reply *last)
{
	*last = Reply();
	if (state_ != EngineState::kRunning)
		return;
	SendMessage(SIM_MSG_QUIT, {});
	while (state_ == EngineState::kRunning) {
		Reply r;
		ReadReply(&r);	// shutdown output, then EXIT
		last->log += r.log;
	}
}

void Engine::Reap(EngineState state)
{
	if (fd_ >= 0) {
		close(fd_);
		fd_ = -1;
	}
	if (pid_ > 0) {
		if (state == EngineState::kHung) {
			// SIGABRT first: sanitizer builds (handle_abort=1) print where
			// the engine is stuck, which becomes the failure's signature
			kill(pid_, SIGABRT);
			for (int i = 0; i < 50; i++) {
				if (waitpid(pid_, &exit_status_, WNOHANG) == pid_) {
					pid_ = -1;
					break;
				}
				usleep(100'000);
			}
			if (pid_ > 0)
				kill(pid_, SIGKILL);
		}
		int status = exit_status_;
		// an engine that sent EXIT is about to exit; one that closed the
		// link without EXIT has crashed or been killed
		if (pid_ > 0) {
			while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
			}
		}
		exit_status_ = status;
		pid_ = -1;
	}
	if (state == EngineState::kExited && WIFEXITED(exit_status_) &&
	    WEXITSTATUS(exit_status_) != 0 && exit_reason_ == SIM_EXIT_QUIT)
		state = EngineState::kCrashed;	// e.g. ASan at exit
	state_ = state;
}
