#include "engine.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

void engine_configuration_t::init() {
    binary_directory.clear();
    data_directory.clear();
    qwprogs.clear();
    output_directory.clear();
    display.clear();
    reply_timeout_ms = 120'000;
    setarch = true;
    wrap_count = 0;
}

void reply_t::reset() {
    payload = nullptr;
    payload_length = 0;
    log.clear();
    has_probe = false;
    memset(&probe, 0, sizeof(probe));
}

bool reply_record_next(const reply_t &reply, uint32_t *position, reply_record_t *record) {
    assert_true(position != nullptr && record != nullptr);
    assert_true(*position <= reply.payload_length);
    if (*position == reply.payload_length) {
        return false;
    }
    simulator_record_header_t header;
    assert_true(sizeof(header) <= reply.payload_length - *position);
    memcpy(&header, reply.payload + *position, sizeof(header));
    *position += sizeof(header);
    assert_true(header.length <= reply.payload_length - *position);
    record->kind = header.kind;
    record->data = reply.payload + *position;
    record->length = header.length;
    *position += header.length;
    return true;
}

void address_to_string(const simulator_address_t &address, address_string_t *out) {
    assert_true(out != nullptr);
    assert_true(address.port != 0);
    out->clear();
    out->append_format(
        "%d.%d.%d.%d:%d", address.ip[0], address.ip[1], address.ip[2], address.ip[3], address.port
    );
}

void engine_t::init(
    const process_specification_t &specification_new,
    const simulator_address_t &address_new,
    const engine_configuration_t *configuration_new,
    engine_buffers_t *buffers_new
) {
    assert_true(configuration_new != nullptr && buffers_new != nullptr);
    assert_true(!specification_new.name.empty());
    assert_true(specification_new.arguments_count <= SCENARIO_PROCESS_ARGUMENTS_MAX);
    specification = specification_new;
    address = address_new;
    configuration = configuration_new;
    buffers = buffers_new;
    process_id = -1;
    descriptor = -1;
    state = engine_state_t::not_started;
    exit_reason = -1;
    exit_status = 0;
    exit_text.clear();
}

void engine_t::deinit() {
    assert_true(state != engine_state_t::exited || process_id < 0);
    assert_true(process_id != 0);
    if (process_id > 0) {
        // Best effort: the process may be gone already (ESRCH), and there is
        // no status worth keeping for a process killed on purpose.
        (void)kill(process_id, SIGKILL);
        (void)waitpid(process_id, nullptr, 0);
        process_id = -1;
    }
    if (descriptor >= 0) {
        descriptor_close(descriptor);
        descriptor = -1;
    }
}

void engine_t::address_string(address_string_t *out) const {
    assert_true(out != nullptr);
    assert_true(address.ip[0] != 0);
    address_to_string(address, out);
}

void engine_t::stderr_path(path_string_t *out) const {
    assert_true(out != nullptr);
    assert_true(configuration != nullptr);
    out->clear();
    out->append(configuration->output_directory.bytes, configuration->output_directory.length);
    out->append_char('/');
    out->append(specification.name.bytes, specification.name.length);
    out->append_text(".stderr");
}

// Reads of at most 4096 bytes: a tail is at most ENGINE_STDERR_TAIL_MAX
// bytes, which takes two reads; the rest of the allowance absorbs EINTR.
constexpr uint32_t STDERR_READS_MAX = 64;

// The whole of a short stderr file, or "...\n" and its last bytes.
void engine_t::stderr_tail(tail_string_t *out) const {
    assert_true(out != nullptr);
    assert_true(configuration != nullptr);
    out->clear();
    path_string_t path;
    stderr_path(&path);
    int32_t file = open(path.chars(), O_RDONLY | O_CLOEXEC);
    if (file < 0) {
        return;
    }
    off_t size = lseek(file, 0, SEEK_END);
    off_t from = 0;
    if (size > static_cast<off_t>(ENGINE_STDERR_TAIL_MAX)) {
        out->append_text("...\n");
        from = size - ENGINE_STDERR_TAIL_MAX;
    }
    char chunk[4096];
    for (uint32_t read_count = 0; read_count < STDERR_READS_MAX && size > from; read_count++) {
        uint64_t wanted = static_cast<uint64_t>(size - from);
        ssize_t count = pread(file, chunk, wanted < sizeof(chunk) ? wanted : sizeof(chunk), from);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        out->append(chunk, static_cast<uint32_t>(count));
        from += count;
    }
    descriptor_close(file);
}

static void path_join(path_string_t *out, const char *directory, const char *name) {
    assert_true(out != nullptr && directory != nullptr);
    assert_true(name != nullptr);
    out->assign_text(directory);
    // like std::filesystem's operator/: one separator between the parts
    if (out->length > 0 && out->bytes[out->length - 1] != '/') {
        out->append_char('/');
    }
    out->append_text(name);
}

[[nodiscard]] static bool name_is_pak(const char *name) {
    assert_true(name != nullptr);
    uint32_t length = static_cast<uint32_t>(strlen(name));
    assert_true(length < PATH_LENGTH_MAX);
    if (length <= 4) {
        return false;
    }
    const char *suffix = name + length - 4;
    return suffix[0] == '.' && tolower(suffix[1]) == 'p' && tolower(suffix[2]) == 'a' &&
           tolower(suffix[3]) == 'k';
}

static void symlink_create(const char *target, const char *link) {
    assert_true(target != nullptr && target[0] != 0);
    assert_true(link != nullptr && link[0] != 0);
    if (symlink(target, link) != 0) {
        die("can't create symbolic link %s: %s", link, strerror(errno));
    }
}

constexpr uint32_t DATA_DIRECTORY_ENTRIES_MAX = 1 << 16;

// Links every pak of data_directory into base/id1.
static void paks_link(const path_string_t &data_directory, const char *base) {
    assert_true(!data_directory.empty());
    assert_true(base != nullptr && base[0] != 0);
    DIR *directory = opendir(data_directory.chars());
    if (directory == nullptr) {
        die("can't read directory %s: %s", data_directory.chars(), strerror(errno));
    }
    for (uint32_t i = 0; i < DATA_DIRECTORY_ENTRIES_MAX; i++) {
        const struct dirent *entry = readdir(directory);
        if (entry == nullptr) {
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (!name_is_pak(entry->d_name)) {
            continue;
        }
        path_string_t source;
        path_join(&source, data_directory.chars(), entry->d_name);
        path_string_t target;
        path_absolute(&target, source.chars());
        path_string_t link;
        path_join(&link, base, "id1");
        link.append_char('/');
        link.append_text(entry->d_name);
        symlink_create(target.chars(), link.chars());
    }
    if (closedir(directory) != 0) {
        die("can't close directory %s: %s", data_directory.chars(), strerror(errno));
    }
}

// A private game tree per process: the paks (and qwprogs.dat) as symlinks,
// so processes never share generated files such as the mesh cache or
// config.cfg, and nothing from the user's own game directory leaks in.
void engine_t::base_directory_make(const char *base) const {
    assert_true(base != nullptr && base[0] != 0);
    assert_true(configuration != nullptr);
    tree_remove(base);
    path_string_t path;
    path_join(&path, base, "id1");
    directories_create(path.chars());
    path_join(&path, base, "qw");
    directories_create(path.chars());
    paks_link(configuration->data_directory, base);
    if (specification.program == program_t::qwsv) {
        path_string_t target;
        path_absolute(&target, configuration->qwprogs.chars());
        path_join(&path, base, "qw/qwprogs.dat");
        symlink_create(target.chars(), path.chars());
    }
}

// Copies the strings into execute_text and points the argument and
// environment arrays at them.
struct execute_builder_t {
    engine_buffers_t *buffers;
    uint32_t text_used;
    uint32_t arguments_count;
    uint32_t environment_count;

    [[nodiscard]] char *text_store(const char *text_first, const char *text_second) {
        assert_true(text_first != nullptr && text_second != nullptr);
        uint32_t length_first = static_cast<uint32_t>(strlen(text_first));
        uint32_t length_second = static_cast<uint32_t>(strlen(text_second));
        assert_true(length_first + length_second + 1 <= ENGINE_EXECUTE_TEXT_MAX - text_used);
        char *stored = buffers->execute_text + text_used;
        memcpy(stored, text_first, length_first);
        memcpy(stored + length_first, text_second, length_second);
        stored[length_first + length_second] = 0;
        text_used += length_first + length_second + 1;
        return stored;
    }

    void argument_add(const char *text) {
        assert_true(text != nullptr);
        assert_true(arguments_count < ENGINE_ARGUMENTS_MAX);
        buffers->arguments[arguments_count++] = text_store(text, "");
        buffers->arguments[arguments_count] = nullptr;
    }

    void environment_add(const char *text_first, const char *text_second) {
        assert_true(text_first != nullptr && text_second != nullptr);
        assert_true(environment_count < ENGINE_ENVIRONMENT_MAX);
        buffers->environment[environment_count++] = text_store(text_first, text_second);
        buffers->environment[environment_count] = nullptr;
    }
};

// The engine's own flags: the link, then what each kind of program needs.
static void arguments_add(execute_builder_t *builder, const engine_t &engine, const char *binary) {
    assert_true(builder != nullptr && binary != nullptr);
    assert_true(engine.configuration != nullptr);
    const engine_configuration_t &configuration = *engine.configuration;
    if (configuration.setarch) {
        builder->argument_add("/usr/bin/setarch");
        builder->argument_add("-R");
    }
    for (uint32_t i = 0; i < configuration.wrap_count; i++) {
        builder->argument_add(configuration.wrap[i].chars());
    }
    builder->argument_add(binary);
    address_string_t address_text;
    engine.address_string(&address_text);
    const char *link_arguments[] = {
        "-simfd", "3", "-simaddr", address_text.chars(), "-basedir", "."
    };
    for (const char *argument : link_arguments) {
        builder->argument_add(argument);
    }
    if (engine.specification.program != program_t::qwsv) {
        const char *client_arguments[] = {
            "-nosound", "-nocdaudio", "-nomouse", "-nojoy", "-width", "320", "-height", "240"
        };
        for (const char *argument : client_arguments) {
            builder->argument_add(argument);
        }
    }
    if (engine.specification.frames) {
        builder->argument_add("-simframes");
    }
    for (uint32_t i = 0; i < engine.specification.arguments_count; i++) {
        builder->argument_add(engine.specification.arguments[i].chars());
    }
}

// A fixed, clean environment: nothing of the user's leaks in.
static void environment_add(
    execute_builder_t *builder, const engine_configuration_t &configuration, const char *base
) {
    assert_true(builder != nullptr && base != nullptr);
    assert_true(builder->environment_count == 0);
    path_string_t home;
    path_absolute(&home, base);
    builder->environment_add("PATH=/usr/bin:/bin", "");
    builder->environment_add("HOME=", home.chars());
    builder->environment_add("XDG_CACHE_HOME=", home.chars());
    builder->environment_add("LC_ALL=C", "");
    builder->environment_add("LIBGL_ALWAYS_SOFTWARE=1", "");
    builder->environment_add("GALLIUM_DRIVER=llvmpipe", "");
    builder->environment_add("__GLX_VENDOR_LIBRARY_NAME=mesa", "");
    builder->environment_add("MESA_SHADER_CACHE_DISABLE=true", "");
    builder->environment_add(
        "ASAN_OPTIONS=detect_leaks=0:abort_on_error=0:exitcode=99:handle_abort=1:"
        "detect_stack_use_after_return=1:strict_string_checks=1:"
        "check_initialization_order=1",
        ""
    );
    builder->environment_add("UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1:exitcode=98", "");
    if (!configuration.display.empty()) {
        builder->environment_add("DISPLAY=", configuration.display.chars());
    }
}

void engine_t::execute_prepare(const char *binary, const char *base) {
    assert_true(binary != nullptr && binary[0] != 0);
    assert_true(base != nullptr && base[0] != 0);
    execute_builder_t builder = {buffers, 0, 0, 0};
    buffers->arguments[0] = nullptr;
    buffers->environment[0] = nullptr;
    arguments_add(&builder, *this, binary);
    environment_add(&builder, *configuration, base);
    assert_true(buffers->arguments[builder.arguments_count] == nullptr);
    assert_true(buffers->environment[builder.environment_count] == nullptr);
}

void engine_t::binary_path_resolve(path_string_t *out) const {
    assert_true(out != nullptr);
    assert_true(configuration != nullptr);
    const char *name = "qwsv";
    if (specification.program == program_t::nq) {
        name = "glquake.glx";
    } else if (specification.program == program_t::qwcl) {
        name = "glqwcl.glx";
    }
    path_string_t relative;
    relative.assign(configuration->binary_directory.bytes, configuration->binary_directory.length);
    relative.append_char('/');
    relative.append_text(name);
    path_absolute(out, relative.chars());
    if (!path_exists(out->chars())) {
        die("engine binary not found: %s", out->chars());
    }
}

// The child between fork and exec: the link on descriptor 3, stdout and
// stderr to a file. Only async-signal-safe calls are made here.
[[noreturn]] static void child_execute(
    const engine_buffers_t &buffers, int32_t link, const char *stderr_file, const char *base
) {
    assert_true(link >= 0);
    assert_true(stderr_file != nullptr && base != nullptr);
    int32_t output = open(stderr_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    int32_t null = open("/dev/null", O_RDONLY);
    if (output < 0 || null < 0 || dup2(link, 3) < 0 || dup2(output, 1) < 0 || dup2(output, 2) < 0 ||
        dup2(null, 0) < 0 || chdir(base) != 0) {
        _exit(127);
    }
    // execve takes the null-terminated pointer arrays themselves: a libc
    // boundary where a pointer to pointers cannot be avoided.
    (void)execve(buffers.arguments[0], buffers.arguments, buffers.environment);
    _exit(127); // execve only returns on failure
}

bool engine_t::start(reply_t *startup) {
    assert_true(startup != nullptr);
    assert_true(state == engine_state_t::not_started);
    path_string_t binary;
    binary_path_resolve(&binary);

    path_string_t base;
    base.assign(configuration->output_directory.bytes, configuration->output_directory.length);
    base.append_char('/');
    base.append(specification.name.bytes, specification.name.length);
    base_directory_make(base.chars());

    // Everything the child needs is prepared before fork: the fuzzer runs
    // engines from several threads, and only async-signal-safe calls are
    // allowed between fork and exec.
    execute_prepare(binary.chars(), base.chars());
    path_string_t stderr_file;
    stderr_path(&stderr_file);

    int32_t sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0) {
        die("socketpair: %s", strerror(errno));
    }
    process_id = fork();
    if (process_id < 0) {
        die("fork: %s", strerror(errno));
    }
    if (process_id == 0) {
        child_execute(*buffers, sockets[1], stderr_file.chars(), base.chars());
    }
    descriptor_close(sockets[1]);
    descriptor = sockets[0];
    state = engine_state_t::running;
    startup->reset();
    return reply_read(startup);
}

enum class read_result_t {
    done,
    closed,
    hung
};

// Polls before every read so that a silent engine counts as hung. Each
// iteration reads at least a byte or is interrupted by a signal.
[[nodiscard]] static read_result_t
read_all(int32_t descriptor, int32_t timeout_ms, uint8_t *data, uint32_t length) {
    assert_true(descriptor >= 0);
    assert_true(data != nullptr || length == 0);
    constexpr uint32_t INTERRUPTIONS_MAX = 1 << 20;
    uint32_t done = 0;
    for (uint32_t i = 0; i < length + INTERRUPTIONS_MAX && done < length; i++) {
        pollfd poll_descriptor = {descriptor, POLLIN, 0};
        int32_t ready = poll(&poll_descriptor, 1, timeout_ms);
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready == 0) {
            return read_result_t::hung;
        }
        ssize_t count = read(descriptor, data + done, length - done);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return read_result_t::closed;
        }
        done += static_cast<uint32_t>(count);
    }
    assert_true(done == length);
    return read_result_t::done;
}

bool engine_t::message_read(simulator_message_header_t *header) {
    assert_true(header != nullptr);
    assert_true(descriptor >= 0);
    read_result_t result = read_all(
        descriptor,
        configuration->reply_timeout_ms,
        reinterpret_cast<uint8_t *>(header),
        sizeof(*header)
    );
    if (result == read_result_t::done) {
        if (header->length > ENGINE_MESSAGE_MAX) {
            die("%s: oversized message from engine", specification.name.chars());
        }
        result =
            read_all(descriptor, configuration->reply_timeout_ms, buffers->inbound, header->length);
    }
    if (result == read_result_t::hung) {
        reap(engine_state_t::hung);
        return false;
    }
    if (result == read_result_t::closed) {
        reap(engine_state_t::crashed);
        return false;
    }
    return true;
}

// Takes in one record of a reply: its log text or probe, and the exit
// record's reason and text.
void engine_t::reply_record_handle(reply_t *reply, const reply_record_t &record) {
    assert_true(reply != nullptr);
    assert_true(record.length <= ENGINE_MESSAGE_MAX);
    switch (record.kind) {
        case SIMULATOR_RECORD_PACKET_OUT:
            assert_true(record.length >= sizeof(simulator_address_t));
            break;
        case SIMULATOR_RECORD_LOG:
            reply->log.append(reinterpret_cast<const char *>(record.data), record.length);
            break;
        case SIMULATOR_RECORD_PROBE:
            assert_true(record.length == sizeof(simulator_probe_t));
            memcpy(&reply->probe, record.data, sizeof(simulator_probe_t));
            reply->has_probe = true;
            break;
        case SIMULATOR_RECORD_FRAME_HASH:
            assert_true(record.length == sizeof(simulator_frame_hash_t));
            break;
        case SIMULATOR_RECORD_EXIT: {
            assert_true(record.length >= sizeof(simulator_exit_t));
            simulator_exit_t exit_record;
            memcpy(&exit_record, record.data, sizeof(exit_record));
            exit_reason = exit_record.reason;
            if (record.length - sizeof(exit_record) > ENGINE_EXIT_TEXT_MAX) {
                die("%s: exit text too long", specification.name.chars());
            }
            exit_text.assign(
                reinterpret_cast<const char *>(record.data) + sizeof(exit_record),
                record.length - static_cast<uint32_t>(sizeof(exit_record))
            );
            break;
        }
        default:
            die("%s: unknown record kind %d", specification.name.chars(), record.kind);
    }
}

// Reads one REPLY into reply (appending to its log), or an EXIT (after which
// the process is reaped).
bool engine_t::reply_read(reply_t *reply) {
    assert_true(reply != nullptr);
    simulator_message_header_t header;
    if (!message_read(&header)) {
        return false;
    }
    reply->payload = buffers->inbound;
    reply->payload_length = header.length;

    uint32_t position = 0;
    reply_record_t record;
    for (uint32_t i = 0; i <= ENGINE_MESSAGE_MAX / sizeof(simulator_record_header_t); i++) {
        if (!reply_record_next(*reply, &position, &record)) {
            break;
        }
        reply_record_handle(reply, record);
    }
    assert_true(position == reply->payload_length);

    if (header.type == SIMULATOR_MESSAGE_REPLY) {
        return true;
    }
    if (header.type == SIMULATOR_MESSAGE_EXIT) {
        reap(engine_state_t::exited);
        return false;
    }
    die("%s: unexpected message type %u", specification.name.chars(), header.type);
}

void engine_t::message_send(uint32_t type) const {
    assert_true(descriptor >= 0);
    assert_true(buffers->outbound_length <= ENGINE_MESSAGE_MAX);
    simulator_message_header_t header = {type, buffers->outbound_length};
    memcpy(buffers->outbound, &header, sizeof(header));
    uint32_t total = sizeof(header) + buffers->outbound_length;
    uint32_t done = 0;
    constexpr uint32_t INTERRUPTIONS_MAX = 1 << 20;
    for (uint32_t i = 0; done < total && i < total + INTERRUPTIONS_MAX; i++) {
        ssize_t count = send(descriptor, buffers->outbound + done, total - done, MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break; // it died; the following read reports how
        }
        done += static_cast<uint32_t>(count);
    }
    assert_true(done <= total);
    buffers->outbound_length = 0;
}

void engine_t::record_append(
    uint16_t kind,
    const void *data_first,
    uint32_t length_first,
    const void *data_second,
    uint32_t length_second
) const {
    assert_true(data_first != nullptr || length_first == 0);
    assert_true(data_second != nullptr || length_second == 0);
    simulator_record_header_t header = {kind, 0, length_first + length_second};
    uint32_t needed = sizeof(header) + length_first + length_second;
    assert_true(needed <= ENGINE_MESSAGE_MAX - buffers->outbound_length);
    uint8_t *target =
        buffers->outbound + sizeof(simulator_message_header_t) + buffers->outbound_length;
    memcpy(target, &header, sizeof(header));
    if (length_first) {
        memcpy(target + sizeof(header), data_first, length_first);
    }
    if (length_second) {
        memcpy(target + sizeof(header) + length_first, data_second, length_second);
    }
    buffers->outbound_length += needed;
}

void engine_t::frame_begin(uint32_t delta_time_us, uint32_t frame) {
    assert_true(state == engine_state_t::running);
    assert_true(delta_time_us > 0);
    buffers->outbound_length = 0;
    buffers->outbound_events = 0;
    buffers->outbound_packets = 0;
    simulator_step_t step = {delta_time_us, frame};
    record_append(SIMULATOR_RECORD_STEP, &step, sizeof(step), nullptr, 0);
}

void engine_t::frame_input(uint16_t kind, int32_t operand_first, int32_t operand_second) {
    assert_true(kind == SIMULATOR_RECORD_KEY || kind == SIMULATOR_RECORD_MOUSE);
    assert_true(buffers->outbound_events < SIMULATOR_EVENTS_MAX);
    buffers->outbound_events++;
    int32_t operands[2] = {operand_first, operand_second};
    record_append(kind, operands, sizeof(operands), nullptr, 0);
}

void engine_t::frame_text(const char *text, uint32_t length) {
    assert_true(text != nullptr || length == 0);
    assert_true(length <= SIMULATOR_TEXT_MAX);
    assert_true(buffers->outbound_events < SIMULATOR_EVENTS_MAX);
    buffers->outbound_events++;
    record_append(SIMULATOR_RECORD_TEXT, text, length, nullptr, 0);
}

void engine_t::frame_packet(const simulator_address_t &from, const uint8_t *data, uint32_t length) {
    assert_true(data != nullptr || length == 0);
    assert_true(length <= SIMULATOR_PACKET_MAX);
    assert_true(buffers->outbound_packets < SIMULATOR_PACKETS_MAX);
    buffers->outbound_packets++;
    record_append(SIMULATOR_RECORD_PACKET_IN, &from, sizeof(from), data, length);
}

bool engine_t::frame_end(reply_t *reply) {
    assert_true(reply != nullptr);
    assert_true(state == engine_state_t::running);
    assert_true(buffers->outbound_length > 0);
    message_send(SIMULATOR_MESSAGE_FRAME);
    reply->reset();
    return reply_read(reply);
}

void engine_t::quit(reply_t *last) {
    assert_true(last != nullptr);
    last->reset();
    if (state != engine_state_t::running) {
        return;
    }
    buffers->outbound_length = 0;
    message_send(SIMULATOR_MESSAGE_QUIT);
    // shutdown output, then EXIT; only the log text is kept. A reply that
    // is not the last returns true, and a failed one has left `running`.
    for (uint32_t i = 0; i < ENGINE_QUIT_MESSAGES_MAX; i++) {
        if (!reply_read(last)) {
            break;
        }
    }
    if (state == engine_state_t::running) {
        reap(engine_state_t::hung); // replies without end
    }
    last->payload = nullptr;
    last->payload_length = 0;
    last->has_probe = false;
    memset(&last->probe, 0, sizeof(last->probe));
    assert_true(state != engine_state_t::running);
    assert_true(process_id < 0);
}

// How long a hung engine gets to print its sanitizer report after SIGABRT.
constexpr uint32_t HUNG_POLLS_MAX = 50;
constexpr uint32_t HUNG_POLL_US = 100'000;

// SIGABRT first: sanitizer builds (handle_abort=1) print where the engine
// is stuck, which becomes the failure's signature. Then SIGKILL.
void engine_t::process_wait_hung() {
    assert_true(process_id > 0);
    assert_true(state != engine_state_t::not_started);
    // Best effort, as in deinit: a process that is gone is not an error.
    (void)kill(process_id, SIGABRT);
    for (uint32_t i = 0; i < HUNG_POLLS_MAX; i++) {
        if (waitpid(process_id, &exit_status, WNOHANG) == process_id) {
            process_id = -1;
            break;
        }
        (void)usleep(HUNG_POLL_US); // EINTR only shortens the wait
    }
    if (process_id > 0) {
        (void)kill(process_id, SIGKILL);
    }
}

void engine_t::reap(engine_state_t state_new) {
    assert_true(state_new != engine_state_t::running && state_new != engine_state_t::not_started);
    assert_true(descriptor >= 0 || process_id < 0 || state_new == engine_state_t::exited);
    if (descriptor >= 0) {
        descriptor_close(descriptor);
        descriptor = -1;
    }
    if (process_id > 0) {
        if (state_new == engine_state_t::hung) {
            process_wait_hung();
        }
        // an engine that sent EXIT is about to exit; one that closed the
        // link without EXIT has crashed or been killed
        constexpr uint32_t INTERRUPTIONS_MAX = 1 << 20;
        for (uint32_t i = 0; i < INTERRUPTIONS_MAX && process_id > 0; i++) {
            if (waitpid(process_id, &exit_status, 0) >= 0 || errno != EINTR) {
                break;
            }
        }
        process_id = -1;
    }
    if (state_new == engine_state_t::exited && WIFEXITED(exit_status) &&
        WEXITSTATUS(exit_status) != 0 && exit_reason == SIMULATOR_EXIT_QUIT) {
        state_new = engine_state_t::crashed; // e.g. ASan at exit
    }
    state = state_new;
    assert_true(process_id < 0);
}
