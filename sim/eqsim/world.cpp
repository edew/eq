#include "world.h"

#include <errno.h>
#include <sys/wait.h>

constexpr uint32_t PACKET_CHUNK_NONE = 0xffffffff;

void world_options_t::init() {
    engine.init();
    record = true;
    dump_packets.clear();
    verbose = false;
}

struct probe_field_entry_t {
    const char *name;
    double value;
};

bool probe_field(const simulator_probe_t &probe, const char *name, uint32_t length, double *value) {
    assert_true(name != nullptr && value != nullptr);
    assert_true(length <= SCENARIO_WORD_LENGTH_MAX);
    const probe_field_entry_t fields[] = {
        {"host_frames", static_cast<double>(probe.host_frames)},
        {"cl_state", static_cast<double>(probe.client_connection_state)},
        {"cl_signon", static_cast<double>(probe.client_signon)},
        {"cl_time", static_cast<double>(probe.client_time)},
        {"origin_x", static_cast<double>(probe.origin[0])},
        {"origin_y", static_cast<double>(probe.origin[1])},
        {"origin_z", static_cast<double>(probe.origin[2])},
        {"health", static_cast<double>(probe.health)},
        {"sv_active", static_cast<double>(probe.server_active)},
        {"sv_clients", static_cast<double>(probe.server_clients)},
        {"sv_edicts", static_cast<double>(probe.server_edicts_count)},
        {"sv_time", static_cast<double>(probe.server_time)},
    };
    for (const probe_field_entry_t &field : fields) {
        if (length == strlen(field.name) && memcmp(name, field.name, length) == 0) {
            *value = field.value;
            return true;
        }
    }
    return false;
}

// Character classes of std::regex in the C locale.
enum class character_class_t {
    digit,
    word,
    word_or_dash,
    hex_lower,
    colon_or_space,
    not_space
};

[[nodiscard]] static bool character_in_class(char character, character_class_t kind) {
    const bool is_digit = character >= '0' && character <= '9';
    const bool is_word = is_digit || (character >= 'a' && character <= 'z') ||
                         (character >= 'A' && character <= 'Z') || character == '_';
    switch (kind) {
        case character_class_t::digit:
            return is_digit;
        case character_class_t::word:
            return is_word;
        case character_class_t::word_or_dash:
            return is_word || character == '-';
        case character_class_t::hex_lower:
            return is_digit || (character >= 'a' && character <= 'f');
        case character_class_t::colon_or_space:
            return character == ':' || character == ' ';
        case character_class_t::not_space: {
            const bool is_space = character == ' ' || character == '\t' || character == '\n' ||
                                  character == '\v' || character == '\f' || character == '\r';
            return !is_space;
        }
        default:
            assert_true(false);
            return false;
    }
}

// The end of the run of characters from position that `kind` accepts.
[[nodiscard]] static uint32_t
run_end(const char *text, uint32_t length, uint32_t position, character_class_t kind) {
    assert_true(text != nullptr || length == 0);
    assert_true(position <= length);
    uint32_t end = position;
    for (; end < length; end++) {
        if (!character_in_class(text[end], kind)) {
            break;
        }
    }
    assert_true(end <= length);
    return end;
}

[[nodiscard]] static bool
text_matches_at(const char *text, uint32_t length, uint32_t position, const char *literal) {
    assert_true(text != nullptr || length == 0);
    assert_true(literal != nullptr);
    uint32_t literal_length = static_cast<uint32_t>(strlen(literal));
    return position <= length && literal_length <= length - position &&
           memcmp(text + position, literal, literal_length) == 0;
}

struct span_t {
    uint32_t start;
    uint32_t end;
};

// Leftmost match of
//   (AddressSanitizer|UndefinedBehaviorSanitizer|runtime error)[: ]+([\w-]+)
// in text; `word` is the second group. Each alternative starts with its own
// letter and no class overlaps the next, so no backtracking is needed.
[[nodiscard]] static bool sanitizer_match(const char *text, uint32_t length, span_t *word) {
    assert_true(text != nullptr || length == 0);
    assert_true(word != nullptr);
    assert_true(length <= WORLD_FAILURE_DETAIL_MAX);
    const char *const keywords[] = {
        "AddressSanitizer", "UndefinedBehaviorSanitizer", "runtime error"
    };
    for (uint32_t position = 0; position < length; position++) {
        uint32_t keyword_end = position;
        for (const char *keyword : keywords) {
            if (text_matches_at(text, length, position, keyword)) {
                keyword_end = position + static_cast<uint32_t>(strlen(keyword));
                break;
            }
        }
        if (keyword_end == position) {
            continue;
        }
        uint32_t separator_end =
            run_end(text, length, keyword_end, character_class_t::colon_or_space);
        uint32_t word_end = run_end(text, length, separator_end, character_class_t::word_or_dash);
        if (separator_end > keyword_end && word_end > separator_end) {
            word->start = separator_end;
            word->end = word_end;
            return true;
        }
    }
    return false;
}

// Skips "(...)" from position, nested parentheses included (function pointer
// parameters). False if it is not closed on its line.
[[nodiscard]] static bool parentheses_skip(const char *text, uint32_t length, uint32_t *position) {
    assert_true(text != nullptr && position != nullptr);
    assert_true(*position < length);
    uint32_t depth = 0;
    uint32_t index = *position;
    for (; index < length && text[index] != '\n'; index++) {
        if (text[index] == '(') {
            depth++;
        } else if (text[index] == ')') {
            depth--;
            if (depth == 0) {
                index++;
                break;
            }
        }
    }
    if (depth != 0) {
        return false;
    }
    *position = index;
    return true;
}

// "#\d+ 0x[0-9a-f]+ in " at exactly position; `after` is the end of it.
[[nodiscard]] static bool
frame_prefix_match(const char *text, uint32_t length, uint32_t position, uint32_t *after) {
    assert_true(text != nullptr && after != nullptr);
    assert_true(position <= length);
    if (!text_matches_at(text, length, position, "#")) {
        return false;
    }
    uint32_t digits_end = run_end(text, length, position + 1, character_class_t::digit);
    if (digits_end == position + 1 || !text_matches_at(text, length, digits_end, " 0x")) {
        return false;
    }
    uint32_t hex_start = digits_end + 3;
    uint32_t hex_end = run_end(text, length, hex_start, character_class_t::hex_lower);
    if (hex_end == hex_start || !text_matches_at(text, length, hex_end, " in ")) {
        return false;
    }
    *after = hex_end + 4;
    return true;
}

// A match of  #\d+ 0x[0-9a-f]+ in (\w+)(\(...\))? ([^\s]+)  at exactly position.
[[nodiscard]] static bool frame_match_at(
    const char *text, uint32_t length, uint32_t position, span_t *function, span_t *where
) {
    assert_true(function != nullptr && where != nullptr);
    assert_true(text != nullptr && position <= length);
    uint32_t cursor = 0;
    if (!frame_prefix_match(text, length, position, &cursor)) {
        return false;
    }
    function->start = cursor;
    cursor = run_end(text, length, cursor, character_class_t::word);
    function->end = cursor;
    // C++ frames carry a parameter list, "f(char const*)"
    if (cursor < length && text[cursor] == '(' && !parentheses_skip(text, length, &cursor)) {
        return false;
    }
    if (function->end == function->start || !text_matches_at(text, length, cursor, " ")) {
        return false;
    }
    cursor += 1;
    where->start = cursor;
    cursor = run_end(text, length, cursor, character_class_t::not_space);
    where->end = cursor;
    return where->end > where->start;
}

[[nodiscard]] static bool span_is(const char *text, span_t span, const char *literal) {
    assert_true(text != nullptr && literal != nullptr);
    assert_true(span.start <= span.end);
    uint32_t literal_length = static_cast<uint32_t>(strlen(literal));
    return span.end - span.start == literal_length &&
           memcmp(text + span.start, literal, literal_length) == 0;
}

[[nodiscard]] static bool span_starts(const char *text, span_t span, const char *literal) {
    assert_true(text != nullptr && literal != nullptr);
    assert_true(span.start <= span.end);
    uint32_t literal_length = static_cast<uint32_t>(strlen(literal));
    return span.end - span.start >= literal_length &&
           memcmp(text + span.start, literal, literal_length) == 0;
}

// Frames of the sanitizer runtime say nothing about the engine.
[[nodiscard]] static bool frame_is_runtime(const char *text, span_t function) {
    assert_true(text != nullptr);
    assert_true(function.start < function.end);
    return span_starts(text, function, "__asan") || span_starts(text, function, "__interceptor") ||
           span_starts(text, function, "__sanitizer") || span_is(text, function, "memcpy") ||
           span_is(text, function, "strcpy");
}

// The file name of a "directory/file:line:column" location, without the
// column, so the signature survives small edits elsewhere in the function
// only loosely.
[[nodiscard]] static span_t location_file_name(const char *text, span_t where) {
    assert_true(text != nullptr);
    assert_true(where.start < where.end);
    uint32_t file = where.start;
    for (uint32_t i = where.start; i < where.end; i++) {
        if (text[i] == '/') {
            file = i + 1;
        }
    }
    uint32_t file_end = file;
    for (; file_end < where.end && text[file_end] != ':'; file_end++) {
    }
    return span_t{file, file_end};
}

constexpr uint32_t SIGNATURE_FRAMES_MAX = 3;

// " function@file" for up to three in-engine frames after `from`.
static void
signature_frames(signature_string_t *out, const char *text, uint32_t length, uint32_t from) {
    assert_true(out != nullptr);
    assert_true(from <= length);
    uint32_t frames = 0;
    uint32_t position = from;
    // Every iteration moves `position` on by at least one byte.
    for (uint32_t iteration = 0; iteration < length && position < length; iteration++) {
        if (frames >= SIGNATURE_FRAMES_MAX) {
            break;
        }
        span_t function;
        span_t where;
        if (!frame_match_at(text, length, position, &function, &where)) {
            position++;
            continue;
        }
        position = where.end;
        if (frame_is_runtime(text, function)) {
            continue;
        }
        span_t file = location_file_name(text, where);
        out->append_char(' ');
        out->append(text + function.start, function.end - function.start);
        out->append_char('@');
        out->append(text + file.start, file.end - file.start);
        frames++;
    }
}

constexpr uint32_t SIGNATURE_TEXT_MAX = 160;

// Error text: digits and quoted names vary run to run, the message does not.
// Its first line, with every run of digits made "N" and then every quoted
// string "S", cut to 160 bytes. Digits hold no quotes, so both replacements
// can be made in one pass.
static void signature_text(signature_string_t *out, const char *detail, uint32_t length) {
    assert_true(out != nullptr);
    assert_true(detail != nullptr);
    int64_t newline = text_find(detail, length, 0, "\n", 1);
    uint32_t line_end = newline < 0 ? length : static_cast<uint32_t>(newline);
    uint32_t written = 0;
    uint32_t position = 0;
    // Every iteration moves `position` on by at least one byte.
    for (uint32_t iteration = 0; iteration < line_end; iteration++) {
        if (position >= line_end || written >= SIGNATURE_TEXT_MAX) {
            break;
        }
        int64_t close = -1;
        if (detail[position] == '"') {
            close = text_find(detail, line_end, position + 1, "\"", 1);
        }
        uint32_t digits_end = run_end(detail, line_end, position, character_class_t::digit);
        const char *piece = detail + position;
        uint32_t piece_length = 1;
        uint32_t consumed = 1;
        if (close >= 0) {
            piece = "\"S\"";
            piece_length = 3;
            consumed = static_cast<uint32_t>(close) + 1 - position;
        } else if (digits_end > position) {
            piece = "N";
            consumed = digits_end - position;
        }
        uint32_t take = piece_length < SIGNATURE_TEXT_MAX - written ? piece_length
                                                                    : SIGNATURE_TEXT_MAX - written;
        out->append(piece, take);
        written += take;
        position += consumed;
    }
}

void failure_signature(
    signature_string_t *out, const char *kind, const char *detail, uint32_t length
) {
    assert_true(out != nullptr && kind != nullptr);
    assert_true(detail != nullptr);
    out->clear();
    out->append_text(kind);
    out->append_char(':');
    // sanitizer report: kind of error plus the first three in-engine frames
    span_t word;
    if (sanitizer_match(detail, length, &word)) {
        out->append(detail + word.start, word.end - word.start);
        signature_frames(out, detail, length, word.end);
        return;
    }
    signature_text(out, detail, length);
}

// Pass one of log_normalise: removes  (^|\n)Exe: [^\n]*\n  ->  $1  in place;
// returns the new length.
[[nodiscard]] static uint32_t exe_lines_remove(char *text, uint32_t length) {
    assert_true(text != nullptr);
    assert_true(length <= ENGINE_LOG_MAX);
    uint32_t written = 0;
    uint32_t read = 0;
    // Every iteration moves `read` on by at least one byte.
    for (uint32_t iteration = 0; iteration < length && read < length; iteration++) {
        int64_t newline = -1;
        bool lead = false; // the "\n" of the second alternative, kept
        if (read == 0 && text_matches_at(text, length, 0, "Exe: ")) {
            newline = text_find(text, length, 5, "\n", 1);
        }
        if (newline < 0 && text[read] == '\n' && text_matches_at(text, length, read + 1, "Exe: ")) {
            newline = text_find(text, length, read + 6, "\n", 1);
            lead = true;
        }
        if (newline >= 0) {
            if (lead) {
                text[written++] = '\n';
            }
            read = static_cast<uint32_t>(newline) + 1;
            continue;
        }
        text[written++] = text[read++];
    }
    assert_true(written <= length);
    return written;
}

// Pass two of log_normalise: replaces  \(Build \d+\)  ->  (Build N)  in
// place; returns the new length.
[[nodiscard]] static uint32_t build_numbers_replace(char *text, uint32_t length) {
    assert_true(text != nullptr);
    assert_true(length <= ENGINE_LOG_MAX);
    uint32_t written = 0;
    uint32_t read = 0;
    // Every iteration moves `read` on by at least one byte.
    for (uint32_t iteration = 0; iteration < length && read < length; iteration++) {
        if (text_matches_at(text, length, read, "(Build ")) {
            uint32_t digits_end = run_end(text, length, read + 7, character_class_t::digit);
            if (digits_end > read + 7 && text_matches_at(text, length, digits_end, ")")) {
                // The log text is counted, not terminated.
                // NOLINTNEXTLINE(bugprone-not-null-terminated-result)
                memcpy(text + written, "(Build N)", 9);
                written += 9;
                read = digits_end + 1;
                continue;
            }
        }
        text[written++] = text[read++];
    }
    assert_true(written <= length);
    return written;
}

void log_normalise(log_string_t *text) {
    assert_true(text != nullptr);
    assert_true(text->length <= ENGINE_LOG_MAX);
    uint32_t length = exe_lines_remove(text->bytes, text->length);
    length = build_numbers_replace(text->bytes, length);
    text->truncate(length);
}

[[nodiscard]] static bool in_flight_earlier(const in_flight_t &first, const in_flight_t &second) {
    assert_true(first.length <= SIMULATOR_PACKET_MAX);
    assert_true(second.length <= SIMULATOR_PACKET_MAX);
    return first.deliver_us != second.deliver_us ? first.deliver_us < second.deliver_us
                                                 : first.sequence < second.sequence;
}

// A heap of WORLD_IN_FLIGHT_MAX items is at most this many levels deep.
constexpr uint32_t HEAP_LEVELS_MAX = 32;

void in_flight_heap_t::push(const in_flight_t &item) {
    assert_true(count < WORLD_IN_FLIGHT_MAX);
    assert_true(item.length <= SIMULATOR_PACKET_MAX);
    uint32_t i = count++;
    items[i] = item;
    for (uint32_t level = 0; level < HEAP_LEVELS_MAX && i > 0; level++) {
        uint32_t parent = (i - 1) / 2;
        if (!in_flight_earlier(items[i], items[parent])) {
            break;
        }
        in_flight_t swapped = items[i];
        items[i] = items[parent];
        items[parent] = swapped;
        i = parent;
    }
}

in_flight_t in_flight_heap_t::pop() {
    assert_true(count > 0);
    assert_true(count <= WORLD_IN_FLIGHT_MAX);
    in_flight_t first = items[0];
    count--;
    items[0] = items[count];
    uint32_t i = 0;
    for (uint32_t level = 0; level < HEAP_LEVELS_MAX; level++) {
        uint32_t least = i;
        for (uint32_t child = 2 * i + 1; child <= 2 * i + 2 && child < count; child++) {
            if (in_flight_earlier(items[child], items[least])) {
                least = child;
            }
        }
        if (least == i) {
            break;
        }
        in_flight_t swapped = items[i];
        items[i] = items[least];
        items[least] = swapped;
        i = least;
    }
    return first;
}

void packet_pool_t::init() {
    for (uint32_t i = 0; i < WORLD_PACKET_CHUNKS_MAX; i++) {
        chunk_next[i] = i + 1 < WORLD_PACKET_CHUNKS_MAX ? i + 1 : PACKET_CHUNK_NONE;
    }
    free_first = 0;
    free_count = WORLD_PACKET_CHUNKS_MAX;
}

[[nodiscard]] static uint32_t packet_chunks_count(uint32_t length) {
    assert_true(length <= SIMULATOR_PACKET_MAX);
    const uint32_t chunks_count =
        (length + WORLD_PACKET_CHUNK_BYTES - 1) / WORLD_PACKET_CHUNK_BYTES;
    assert_true(chunks_count * WORLD_PACKET_CHUNK_BYTES >= length);
    return chunks_count;
}

[[nodiscard]] static size_t packet_chunk_offset(uint32_t index) {
    assert_true(index < WORLD_PACKET_CHUNKS_MAX);
    return static_cast<size_t>(index) * WORLD_PACKET_CHUNK_BYTES;
}

// The bytes of chunk number `index` of a packet of `length` bytes.
[[nodiscard]] static uint32_t packet_chunk_bytes(uint32_t length, uint32_t index) {
    assert_true(length <= SIMULATOR_PACKET_MAX);
    assert_true(index < packet_chunks_count(length));
    uint32_t offset = index * WORLD_PACKET_CHUNK_BYTES;
    assert_true(offset < length);
    return length - offset < WORLD_PACKET_CHUNK_BYTES ? length - offset : WORLD_PACKET_CHUNK_BYTES;
}

bool packet_pool_t::store(const uint8_t *data, uint32_t length, uint32_t *first) {
    assert_true(data != nullptr || length == 0);
    assert_true(first != nullptr);
    uint32_t needed = packet_chunks_count(length);
    if (needed > free_count) {
        return false;
    }
    *first = needed ? free_first : PACKET_CHUNK_NONE;
    uint32_t chunk = free_first;
    uint32_t last = PACKET_CHUNK_NONE;
    for (uint32_t k = 0; k < needed; k++) {
        assert_true(chunk < WORLD_PACKET_CHUNKS_MAX);
        const uint32_t bytes = packet_chunk_bytes(length, k);
        assert_true(bytes <= WORLD_PACKET_CHUNK_BYTES);
        memcpy(chunks[chunk], data + packet_chunk_offset(k), bytes);
        last = chunk;
        chunk = chunk_next[chunk];
    }
    if (needed) {
        chunk_next[last] = PACKET_CHUNK_NONE;
    }
    free_first = chunk;
    free_count -= needed;
    return true;
}

void packet_pool_t::load(uint32_t first, uint32_t length, uint8_t *data) const {
    assert_true(data != nullptr || length == 0);
    assert_true(first < WORLD_PACKET_CHUNKS_MAX || first == PACKET_CHUNK_NONE);
    uint32_t chunk = first;
    uint32_t needed = packet_chunks_count(length);
    for (uint32_t k = 0; k < needed; k++) {
        assert_true(chunk < WORLD_PACKET_CHUNKS_MAX);
        const uint32_t bytes = packet_chunk_bytes(length, k);
        assert_true(bytes <= WORLD_PACKET_CHUNK_BYTES);
        memcpy(data + packet_chunk_offset(k), chunks[chunk], bytes);
        chunk = chunk_next[chunk];
    }
    assert_true(chunk == PACKET_CHUNK_NONE);
}

void packet_pool_t::release(uint32_t first, uint32_t length) {
    uint32_t needed = packet_chunks_count(length);
    if (needed == 0) {
        assert_true(first == PACKET_CHUNK_NONE);
        return;
    }
    assert_true(first < WORLD_PACKET_CHUNKS_MAX);
    uint32_t last = first;
    for (uint32_t k = 1; k < needed; k++) {
        last = chunk_next[last];
        assert_true(last < WORLD_PACKET_CHUNKS_MAX);
    }
    assert_true(chunk_next[last] == PACKET_CHUNK_NONE);
    chunk_next[last] = free_first;
    free_first = first;
    free_count += needed;
    assert_true(free_count <= WORLD_PACKET_CHUNKS_MAX);
}

static void path_join(path_string_t *out, const path_string_t &directory, const char *name) {
    assert_true(out != nullptr && name != nullptr);
    assert_true(!directory.empty());
    out->assign(directory.bytes, directory.length);
    out->append_char('/');
    out->append_text(name);
}

// Replaces every `token` ("{name}") in argument with `address`.
static void argument_substitute(word_string_t *argument, const char *token, const char *address) {
    assert_true(argument != nullptr && token != nullptr);
    assert_true(address != nullptr);
    uint32_t token_length = static_cast<uint32_t>(strlen(token));
    assert_true(token_length > 0);
    // Each replacement removes one token, and a word holds fewer tokens
    // than bytes; an address holds no braces, so none is made.
    for (uint32_t i = 0; i <= SCENARIO_WORD_LENGTH_MAX; i++) {
        int64_t found = text_find(argument->bytes, argument->length, 0, token, token_length);
        if (found < 0) {
            return;
        }
        word_string_t replaced;
        replaced.append(argument->bytes, static_cast<uint32_t>(found));
        uint32_t address_length = static_cast<uint32_t>(strlen(address));
        uint32_t tail_start = static_cast<uint32_t>(found) + token_length;
        if (!replaced.fits(address_length + argument->length - tail_start)) {
            die("argument too long after replacing %s", token);
        }
        replaced.append_text(address);
        replaced.append(argument->bytes + tail_start, argument->length - tail_start);
        *argument = replaced;
    }
    die("argument has too many replacements of %s", token);
}

// {name} in the arguments of a process becomes that process's address.
static void arguments_substitute(
    process_specification_t *specification,
    const scenario_t &scenario,
    const address_string_t *texts
) {
    assert_true(specification != nullptr && texts != nullptr);
    assert_true(specification->arguments_count <= SCENARIO_PROCESS_ARGUMENTS_MAX);
    for (uint32_t k = 0; k < specification->arguments_count; k++) {
        for (uint32_t j = 0; j < scenario.processes_count; j++) {
            bounded_string_t<SCENARIO_WORD_LENGTH_MAX + 2> token;
            token.append_char('{');
            const word_string_t &name = scenario.processes[j].name;
            token.append(name.bytes, name.length);
            token.append_char('}');
            argument_substitute(&specification->arguments[k], token.chars(), texts[j].chars());
        }
    }
}

// Process i is 10.0.0.(i + 1), at the port its program listens on.
static void addresses_make(
    const scenario_t &scenario, simulator_address_t *addresses, address_string_t *texts
) {
    assert_true(addresses != nullptr && texts != nullptr);
    assert_true(scenario.processes_count <= SCENARIO_PROCESSES_MAX);
    for (uint32_t i = 0; i < scenario.processes_count; i++) {
        memset(&addresses[i], 0, sizeof(addresses[i]));
        addresses[i].ip[0] = 10;
        addresses[i].ip[1] = 0;
        addresses[i].ip[2] = 0;
        addresses[i].ip[3] = static_cast<uint8_t>(i + 1);
        addresses[i].port = scenario.processes[i].program == program_t::qwsv ? 27500 : 27001;
        address_to_string(addresses[i], &texts[i]);
    }
}

void world_t::processes_init(const simulator_address_t *addresses, const address_string_t *texts) {
    assert_true(addresses != nullptr && texts != nullptr);
    assert_true(processes_count == scenario->processes_count);
    process_specification_t &specification = specification_scratch;
    for (uint32_t i = 0; i < processes_count; i++) {
        specification = scenario->processes[i];
        arguments_substitute(&specification, *scenario, texts);
        world_process_t &process = processes[i];
        process.engine.init(specification, addresses[i], &options.engine, &buffers);
        process.next_frame_us = 0;
        process.frames = 0;
        process.started = false;
        process.done = false;
        process.log = nullptr;
        process.frames_file = nullptr;
        process.probe_file = nullptr;
        memset(&process.probe, 0, sizeof(process.probe));
        process.next_action = 0;
    }
}

void world_t::init(const scenario_t *scenario_new, const world_options_t &options_new) {
    assert_true(scenario_new != nullptr);
    assert_true(scenario_new->processes_count > 0);
    assert_true(scenario_new->processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(scenario_new->expectations_count <= SCENARIO_EXPECTATIONS_MAX);
    assert_true(scenario_new->frame_us > 0);
    scenario = scenario_new;
    options = options_new;
    random_generator.init(scenario->seed);
    trace.init();
    network.count = 0;
    pool.init();
    sequence = 0;
    now_us = 0;
    dumped = 0;
    result.trace_hash = 0;
    result.end_us = 0;
    result.failures_count = 0;
    memset(result.last_probe, 0, sizeof(result.last_probe));
    memset(expectation_met, 0, sizeof(expectation_met));
    buffers.outbound_length = 0;
    reply.reset();

    directories_create(options.engine.output_directory.chars());
    if (!options.dump_packets.empty()) {
        path_string_t path;
        path_join(&path, options.dump_packets, "to-qwsv");
        directories_create(path.chars());
        path_join(&path, options.dump_packets, "to-qwcl");
        directories_create(path.chars());
    }

    processes_count = scenario->processes_count;
    simulator_address_t addresses[SCENARIO_PROCESSES_MAX];
    address_string_t texts[SCENARIO_PROCESSES_MAX];
    addresses_make(*scenario, addresses, texts);
    processes_init(addresses, texts);
}

// A process file that cannot be closed has lost output.
static void file_close(FILE *file) {
    assert_true(file != nullptr);
    assert_true(file != stdout && file != stderr);
    if (fclose(file) != 0) {
        die("can't finish writing a process file: %s", strerror(errno));
    }
}

[[noreturn]] static void file_write_fail(const char *what) {
    assert_true(what != nullptr);
    assert_true(what[0] != 0);
    die("can't write %s: %s", what, strerror(errno));
}

void world_t::deinit() {
    assert_true(processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(processes_count == 0 || scenario != nullptr);
    for (uint32_t i = 0; i < processes_count; i++) {
        world_process_t &process = processes[i];
        if (process.log) {
            file_close(process.log);
            process.log = nullptr;
        }
        if (process.frames_file) {
            file_close(process.frames_file);
            process.frames_file = nullptr;
        }
        if (process.probe_file) {
            file_close(process.probe_file);
            process.probe_file = nullptr;
        }
        process.engine.deinit();
    }
    processes_count = 0;
}

void world_t::failure_add(
    uint32_t process_index,
    const char *kind,
    const detail_string_t &failure_detail,
    const char *failure_signature_text
) {
    assert_true(process_index < processes_count);
    assert_true(kind != nullptr && failure_signature_text != nullptr);
    assert_true(result.failures_count < WORLD_FAILURES_MAX);
    failure_t &failure = result.failures[result.failures_count];
    result.failures_count++;
    failure.process = scenario->processes[process_index].name;
    failure.kind.assign_text(kind);
    failure.detail.assign(failure_detail.bytes, failure_detail.length);
    if (failure_signature_text[0] == 0) {
        failure_signature(&failure.signature, kind, failure_detail.bytes, failure_detail.length);
    } else {
        failure.signature.assign_text(failure_signature_text);
    }
    assert_true(failure.signature.length > 0);
}

int32_t world_t::process_find(const simulator_address_t &address) const {
    assert_true(processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(address.port != 0);
    for (uint32_t i = 0; i < processes_count; i++) {
        const simulator_address_t &candidate = processes[i].engine.address;
        if (memcmp(address.ip, candidate.ip, 4) == 0 && address.port == candidate.port) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

// Opens base + suffix for writing; null if that fails.
[[nodiscard]] static FILE *file_open(const path_string_t &base, const char *suffix) {
    assert_true(suffix != nullptr);
    assert_true(!base.empty());
    path_string_t path;
    path.assign(base.bytes, base.length);
    path.append_text(suffix);
    return fopen(path.chars(), "w");
}

void world_t::process_files_open(uint32_t process_index) {
    assert_true(process_index < processes_count);
    assert_true(options.record);
    world_process_t &process = processes[process_index];
    path_string_t base;
    path_join(
        &base, options.engine.output_directory, scenario->processes[process_index].name.chars()
    );
    process.log = file_open(base, ".log");
    process.probe_file = file_open(base, ".probe");
    if (scenario->processes[process_index].frames) {
        process.frames_file = file_open(base, ".frames");
    }
    if (!process.log || !process.probe_file) {
        die("can't write to %s", options.engine.output_directory.chars());
    }
}

void world_t::process_start(uint32_t process_index) {
    assert_true(process_index < processes_count);
    world_process_t &process = processes[process_index];
    assert_true(!process.started);
    process.started = true;
    process.next_frame_us = now_us;
    if (options.record) {
        process_files_open(process_index);
    }
    if (options.verbose) {
        address_string_t address_text;
        process.engine.address_string(&address_text);
        // Diagnostics: there is nothing to do if stderr itself fails.
        (void)fprintf(
            stderr,
            "eqsim: %.3fs start %s at %s\n",
            static_cast<double>(now_us) / 1e6,
            scenario->processes[process_index].name.chars(),
            address_text.chars()
        );
    }
    bool started = process.engine.start(&reply);
    assert_true(process.engine.state != engine_state_t::not_started);
    process_record(process_index, &reply);
    packets_route(process_index, reply);
    if (!started) {
        process_end_report(process_index);
    }
}

// One "frame number host_frames hash" line per frame hash record of reply.
static void frame_hashes_write(FILE *frames_file, const reply_t &reply) {
    assert_true(frames_file != nullptr);
    assert_true(reply.payload != nullptr || reply.payload_length == 0);
    uint32_t position = 0;
    reply_record_t record;
    for (uint32_t k = 0; k < ENGINE_MESSAGE_MAX; k++) {
        if (!reply_record_next(reply, &position, &record)) {
            break;
        }
        if (record.kind != SIMULATOR_RECORD_FRAME_HASH) {
            continue;
        }
        simulator_frame_hash_t frame_hash;
        memcpy(&frame_hash, record.data, sizeof(frame_hash));
        if (fprintf(
                frames_file,
                "%u %d %08x%08x\n",
                frame_hash.frame,
                reply.probe.host_frames,
                frame_hash.hash_high,
                frame_hash.hash_low
            ) < 0) {
            file_write_fail("the frames file");
        }
    }
}

static void probe_write(FILE *probe_file, uint32_t frames, uint64_t now_us, const reply_t &reply) {
    assert_true(probe_file != nullptr);
    assert_true(reply.has_probe);
    const simulator_probe_t &probe = reply.probe;
    if (fprintf(
            probe_file,
            "%u t=%.6f frames=%d cl=%d/%d time=%.4f org=%.3f,%.3f,%.3f "
            "ang=%.3f,%.3f,%.3f hp=%d sv=%d/%d/%d svtime=%.4f\n",
            frames,
            static_cast<double>(now_us) / 1e6,
            probe.host_frames,
            probe.client_connection_state,
            probe.client_signon,
            static_cast<double>(probe.client_time),
            static_cast<double>(probe.origin[0]),
            static_cast<double>(probe.origin[1]),
            static_cast<double>(probe.origin[2]),
            static_cast<double>(probe.angles[0]),
            static_cast<double>(probe.angles[1]),
            static_cast<double>(probe.angles[2]),
            probe.health,
            probe.server_active,
            probe.server_clients,
            probe.server_edicts_count,
            static_cast<double>(probe.server_time)
        ) < 0) {
        file_write_fail("the probe file");
    }
}

// Adds a reply to the trace hash and the process's files. Normalises the
// reply's log text.
void world_t::process_record(uint32_t process_index, reply_t *process_reply) {
    assert_true(process_index < processes_count);
    assert_true(process_reply != nullptr);
    assert_true(process_reply->payload_length <= ENGINE_MESSAGE_MAX);
    log_normalise(&process_reply->log);
    world_process_t &process = processes[process_index];
    uint32_t index = process_index;
    trace.add(&index, sizeof(index));
    trace.add(process_reply->log.bytes, process_reply->log.length);
    // every packet, then every frame hash, as they arrived
    const uint16_t kinds[] = {SIMULATOR_RECORD_PACKET_OUT, SIMULATOR_RECORD_FRAME_HASH};
    for (uint16_t kind : kinds) {
        uint32_t position = 0;
        reply_record_t record;
        for (uint32_t k = 0; k < ENGINE_MESSAGE_MAX; k++) {
            if (!reply_record_next(*process_reply, &position, &record)) {
                break;
            }
            if (record.kind == kind) {
                trace.add(record.data, record.length);
            }
        }
    }
    if (process_reply->has_probe) {
        trace.add(&process_reply->probe, sizeof(process_reply->probe));
        process.probe = process_reply->probe;
        result.last_probe[process_index] = process_reply->probe;
    }

    if (!options.record) {
        return;
    }
    if (process.log && process_reply->log.length > 0) {
        if (fwrite(process_reply->log.bytes, 1, process_reply->log.length, process.log) !=
            process_reply->log.length) {
            file_write_fail("the log file");
        }
    }
    if (process.frames_file) {
        frame_hashes_write(process.frames_file, *process_reply);
    }
    if (process.probe_file && process_reply->has_probe) {
        probe_write(process.probe_file, process.frames, now_us, *process_reply);
    }
}

void world_t::packet_dump(uint32_t to, const uint8_t *data, uint32_t length) {
    assert_true(to < processes_count);
    assert_true(data != nullptr || length == 0);
    if (options.dump_packets.empty() || dumped >= WORLD_DUMPED_MAX) {
        return;
    }
    const char *directory =
        scenario->processes[to].program == program_t::qwsv ? "to-qwsv" : "to-qwcl";
    path_string_t path;
    path.append_format(
        "%s/%s/%06llu",
        options.dump_packets.chars(),
        directory,
        static_cast<unsigned long long>(dumped++)
    );
    FILE *file = fopen(path.chars(), "wb");
    if (file) {
        // A seed corpus is best effort: a packet that cannot be saved is skipped.
        (void)fwrite(data, 1, length, file);
        (void)fclose(file);
    }
}

void world_t::packet_route(uint32_t from, uint32_t to, const uint8_t *data, uint32_t length) {
    assert_true(from < processes_count && to < processes_count);
    assert_true(length <= SIMULATOR_PACKET_MAX);
    assert_true(network.count <= WORLD_IN_FLIGHT_MAX);
    const network_specification_t &faults = scenario->network;
    uint32_t copies = random_generator.chance(faults.duplicate) ? 2 : 1;
    for (uint32_t copy = 0; copy < copies; copy++) {
        memcpy(packet, data, length);
        uint32_t packet_length = length;
        if (packet_length > 0 && random_generator.chance(faults.corrupt)) {
            uint64_t byte = random_generator.below(packet_length);
            packet[byte] ^= static_cast<uint8_t>(1U << random_generator.below(8));
        }
        if (packet_length > 0 && random_generator.chance(faults.truncate)) {
            packet_length = static_cast<uint32_t>(random_generator.below(packet_length));
        }
        assert_true(packet_length <= length);
        uint64_t delay = faults.latency_us;
        if (faults.jitter_us) {
            delay += random_generator.below(faults.jitter_us + 1);
        }
        if (copy == 1) {
            delay += random_generator.below(50'000);
        }
        in_flight_t flight;
        flight.deliver_us = now_us + delay;
        flight.sequence = sequence++;
        flight.to = to;
        flight.length = packet_length;
        flight.from = processes[from].engine.address; // receiver sees the sender
        if (network.count >= WORLD_IN_FLIGHT_MAX) {
            continue; // a flood: drop, like a full router queue
        }
        if (!pool.store(packet, packet_length, &flight.chunk_first)) {
            continue; // likewise
        }
        network.push(flight);
    }
}

// Sends a process's outbound packets into the network, applying the
// scenario's faults. Packets to unknown addresses (master servers) vanish.
void world_t::packets_route(uint32_t from, const reply_t &from_reply) {
    assert_true(from < processes_count);
    assert_true(from_reply.payload_length <= ENGINE_MESSAGE_MAX);
    uint32_t position = 0;
    reply_record_t record;
    for (uint32_t k = 0; k < ENGINE_MESSAGE_MAX; k++) {
        if (!reply_record_next(from_reply, &position, &record)) {
            break;
        }
        if (record.kind != SIMULATOR_RECORD_PACKET_OUT) {
            continue;
        }
        simulator_address_t address;
        memcpy(&address, record.data, sizeof(address));
        int32_t to = process_find(address);
        if (to < 0 || static_cast<uint32_t>(to) == from) {
            continue;
        }
        if (random_generator.chance(scenario->network.loss)) {
            continue;
        }
        packet_route(
            from,
            static_cast<uint32_t>(to),
            record.data + sizeof(simulator_address_t),
            record.length - static_cast<uint32_t>(sizeof(simulator_address_t))
        );
    }
}

// A fatal error: the exit text and the end of stderr, signed by the error
// text with its numbers removed.
void world_t::failure_exited(uint32_t process_index) {
    const engine_t &engine = processes[process_index].engine;
    assert_true(engine.state == engine_state_t::exited);
    assert_true(engine.exit_reason != SIMULATOR_EXIT_QUIT);
    detail.append(engine.exit_text.bytes, engine.exit_text.length);
    if (engine.exit_reason == SIMULATOR_EXIT_PROTOCOL) {
        failure_add(process_index, "protocol", detail, "");
        return;
    }
    detail.append_char('\n');
    detail.append(tail.bytes, tail.length);
    failure_signature(&signature, "", engine.exit_text.bytes, engine.exit_text.length);
    signature_prefixed.append_text("fatal-error:");
    signature_prefixed.append(signature.bytes + 1, signature.length - 1);
    failure_add(process_index, "fatal-error", detail, signature_prefixed.chars());
}

// An engine that did not answer: signed by the sanitizer report in its
// stderr if there is one, else by the program.
void world_t::failure_hung(uint32_t process_index) {
    assert_true(processes[process_index].engine.state == engine_state_t::hung);
    assert_true(detail.empty());
    detail.append_text("no reply within the timeout\n");
    detail.append(tail.bytes, tail.length);
    if (text_find(tail.bytes, tail.length, 0, "AddressSanitizer", 16) >= 0) {
        failure_signature(&signature_prefixed, "hang", tail.bytes, tail.length);
    } else {
        signature_prefixed.append_text("hang:");
        signature_prefixed.append_text(program_name(scenario->processes[process_index].program));
    }
    failure_add(process_index, "hang", detail, signature_prefixed.chars());
}

void world_t::process_end_report(uint32_t process_index) {
    assert_true(process_index < processes_count);
    world_process_t &process = processes[process_index];
    const engine_t &engine = process.engine;
    assert_true(engine.state != engine_state_t::running);
    process.done = true;
    engine.stderr_tail(&tail);
    bounded_string_t<64> how;
    if (WIFSIGNALED(engine.exit_status)) {
        how.append_format("killed by signal %d", WTERMSIG(engine.exit_status));
    } else {
        how.append_format("exit status %d", WEXITSTATUS(engine.exit_status));
    }
    if (options.verbose) {
        // Diagnostics: there is nothing to do if stderr itself fails.
        (void)fprintf(
            stderr,
            "eqsim: %.3fs %s ended: %s\n",
            static_cast<double>(now_us) / 1e6,
            scenario->processes[process_index].name.chars(),
            how.chars()
        );
    }
    detail.clear();
    signature_prefixed.clear();
    switch (engine.state) {
        case engine_state_t::exited:
            if (engine.exit_reason != SIMULATOR_EXIT_QUIT) { // a normal quit is no failure
                failure_exited(process_index);
            }
            return;
        case engine_state_t::crashed:
            detail.append(how.bytes, how.length);
            detail.append_char('\n');
            detail.append(tail.bytes, tail.length);
            failure_add(process_index, "crash", detail, "");
            return;
        case engine_state_t::hung:
            failure_hung(process_index);
            return;
        default:
            assert_true(false);
    }
}

// This process's actions due by now, in time order: indices of input events
// (at most SIMULATOR_EVENTS_MAX; excess input this frame is dropped) and
// whether to quit.
bool world_t::actions_due(uint32_t process_index, uint32_t *events, uint32_t *events_count) {
    assert_true(process_index < processes_count);
    assert_true(events != nullptr && events_count != nullptr);
    world_process_t &process = processes[process_index];
    assert_true(process.next_action <= scenario->actions_count);
    bool quit = false;
    *events_count = 0;
    for (uint32_t k = 0; k < SCENARIO_ACTIONS_MAX; k++) {
        if (process.next_action >= scenario->actions_count) {
            break;
        }
        const action_t &action = scenario->actions[process.next_action];
        if (action.process != process_index) {
            process.next_action++;
            continue;
        }
        if (action.time_us > now_us) {
            break;
        }
        process.next_action++;
        if (action.kind == action_kind_t::quit) {
            quit = true;
            continue;
        }
        if (*events_count == SIMULATOR_EVENTS_MAX) {
            continue;
        }
        events[(*events_count)++] = process.next_action - 1;
    }
    assert_true(*events_count <= SIMULATOR_EVENTS_MAX);
    return quit;
}

// Hands the due input events (indices into the scenario's actions) to the
// frame being built.
void world_t::events_send(uint32_t process_index, const uint32_t *events, uint32_t events_count) {
    assert_true(process_index < processes_count);
    assert_true(events_count <= SIMULATOR_EVENTS_MAX);
    engine_t &engine = processes[process_index].engine;
    for (uint32_t k = 0; k < events_count; k++) {
        assert_true(events[k] < scenario->actions_count);
        const action_t &action = scenario->actions[events[k]];
        if (action.kind == action_kind_t::text) {
            uint32_t length =
                action.text_length < SIMULATOR_TEXT_MAX ? action.text_length : SIMULATOR_TEXT_MAX;
            engine.frame_text(scenario->action_text(action), length);
        } else {
            uint16_t kind =
                action.kind == action_kind_t::key ? SIMULATOR_RECORD_KEY : SIMULATOR_RECORD_MOUSE;
            engine.frame_input(kind, action.operand_first, action.operand_second);
        }
    }
}

// The packets due for this process go into its frame; the others go back in
// the queue.
void world_t::packets_deliver(uint32_t process_index) {
    assert_true(process_index < processes_count);
    assert_true(network.count <= WORLD_IN_FLIGHT_MAX);
    uint32_t later_count = 0;
    uint32_t delivered = 0;
    for (uint32_t k = 0; k < WORLD_IN_FLIGHT_MAX; k++) {
        if (network.count == 0 || network.top().deliver_us > now_us) {
            break;
        }
        in_flight_t flight = network.pop();
        if (flight.to == process_index && delivered < SIMULATOR_PACKETS_MAX) {
            pool.load(flight.chunk_first, flight.length, packet);
            pool.release(flight.chunk_first, flight.length);
            packet_dump(process_index, packet, flight.length);
            processes[process_index].engine.frame_packet(flight.from, packet, flight.length);
            delivered++;
        } else {
            later[later_count++] = flight;
        }
    }
    for (uint32_t k = 0; k < later_count; k++) {
        network.push(later[k]);
    }
}

void world_t::process_step(uint32_t process_index) {
    assert_true(process_index < processes_count);
    world_process_t &process = processes[process_index];
    assert_true(process.started && !process.done);

    uint32_t events[SIMULATOR_EVENTS_MAX];
    uint32_t events_count = 0;
    if (actions_due(process_index, events, &events_count)) {
        process.engine.quit(&reply);
        process_record(process_index, &reply);
        process_end_report(process_index);
        return;
    }

    process.engine.frame_begin(scenario->frame_us, process.frames);
    events_send(process_index, events, events_count);
    packets_deliver(process_index);

    bool alive = process.engine.frame_end(&reply);
    assert_true(alive == (process.engine.state == engine_state_t::running));
    process.frames++;
    process_record(process_index, &reply);
    packets_route(process_index, reply);
    if (!alive) {
        process_end_report(process_index);
        return;
    }
    expectations_check(process_index);
    process.next_frame_us += scenario->frame_us;
}

// Written without == and != on floating point: both are false on NaN, as
// before.
[[nodiscard]] static bool
expectation_holds(expectation_comparison_t comparison, double actual, double expected) {
    assert_true(comparison <= expectation_comparison_t::greater_equal);
    const bool equal = actual <= expected && actual >= expected;
    switch (comparison) {
        case expectation_comparison_t::equal:
            return equal;
        case expectation_comparison_t::not_equal:
            return !equal;
        case expectation_comparison_t::less:
            return actual < expected;
        case expectation_comparison_t::less_equal:
            return actual <= expected;
        case expectation_comparison_t::greater:
            return actual > expected;
        case expectation_comparison_t::greater_equal:
            return actual >= expected;
        default:
            assert_true(false);
            return false;
    }
}

void world_t::expectations_check(uint32_t process_index) {
    assert_true(process_index < processes_count);
    assert_true(scenario->expectations_count <= SCENARIO_EXPECTATIONS_MAX);
    for (uint32_t k = 0; k < scenario->expectations_count; k++) {
        const expectation_t &expectation = scenario->expectations[k];
        if (expectation.process != process_index || expectation_met[k]) {
            continue;
        }
        double actual = 0;
        if (!probe_field(
                processes[process_index].probe,
                expectation.field.bytes,
                expectation.field.length,
                &actual
            )) {
            die("unknown probe field '%s'", expectation.field.chars());
        }
        if (expectation_holds(expectation.comparison, actual, expectation.value)) {
            expectation_met[k] = true;
        }
    }
}

void world_t::deadlines_check() {
    assert_true(scenario->expectations_count <= SCENARIO_EXPECTATIONS_MAX);
    assert_true(result.failures_count <= WORLD_FAILURES_MAX);
    for (uint32_t k = 0; k < scenario->expectations_count; k++) {
        const expectation_t &expectation = scenario->expectations[k];
        if (expectation_met[k] || expectation.by_us > now_us) {
            continue;
        }
        expectation_met[k] = true; // report once
        double actual = 0;
        // An unknown field leaves 0: expectations_check rejects it as soon
        // as its process steps.
        (void)probe_field(
            processes[expectation.process].probe,
            expectation.field.bytes,
            expectation.field.length,
            &actual
        );
        detail.clear();
        detail.append_format(
            "expect %s (actual %g at %.3fs)",
            expectation.text.chars(),
            actual,
            static_cast<double>(now_us) / 1e6
        );
        signature.clear();
        signature.append_text("expectation:");
        signature.append(expectation.text.bytes, expectation.text.length);
        failure_add(expectation.process, "expectation", detail, signature.chars());
    }
}

// The next moment something happens, at most end_us; false if nothing will.
bool world_t::moment_next(uint64_t end_us, uint64_t *next_us) const {
    assert_true(next_us != nullptr);
    assert_true(processes_count > 0);
    uint64_t next = end_us;
    bool any = false;
    for (uint32_t i = 0; i < processes_count; i++) {
        const world_process_t &process = processes[i];
        if (!process.started) {
            uint64_t start_us = scenario->processes[i].start_us;
            next = start_us < next ? start_us : next;
            any = true;
        } else if (!process.done) {
            next = process.next_frame_us < next ? process.next_frame_us : next;
            any = true;
        }
    }
    *next_us = next;
    return any;
}

// One tick of the clock: starts the processes due, steps the ones whose
// frame is due, checks the oracles and moves the clock. False when the run
// is over.
bool world_t::run_step(uint64_t end_us) {
    assert_true(processes_count > 0);
    assert_true(now_us <= end_us);
    for (uint32_t i = 0; i < processes_count; i++) {
        if (!processes[i].started && scenario->processes[i].start_us <= now_us) {
            process_start(i);
        }
    }
    for (uint32_t i = 0; i < processes_count; i++) {
        const world_process_t &process = processes[i];
        if (process.started && !process.done && process.next_frame_us <= now_us) {
            process_step(i);
        }
    }
    deadlines_check();
    if (result.failures_count > 0) {
        return false; // first failure ends the run: it is the interesting state
    }
    uint64_t next = 0;
    if (!moment_next(end_us, &next) || next >= end_us) {
        return false;
    }
    assert_true(next >= now_us);
    now_us = next > now_us + 1 ? next : now_us + 1;
    return true;
}

// Shuts everything down; failures at shutdown (ASan at exit) count too.
void world_t::processes_quit() {
    assert_true(processes_count > 0);
    assert_true(result.failures_count <= WORLD_FAILURES_MAX);
    for (uint32_t i = 0; i < processes_count; i++) {
        world_process_t &process = processes[i];
        if (!process.started || process.done) {
            continue;
        }
        process.engine.quit(&reply);
        process_record(i, &reply);
        process_end_report(i);
    }
}

void world_t::run() {
    assert_true(processes_count > 0);
    assert_true(scenario->frame_us > 0);
    const uint64_t end_us = scenario->duration_us;
    // every process steps once per frame_us; bounded by duration
    const uint64_t steps_max = (end_us / scenario->frame_us + 2) * processes_count + 16;
    bool finished = false;
    for (uint64_t step = 0; step <= steps_max; step++) {
        if (!run_step(end_us)) {
            finished = true;
            break;
        }
    }
    assert_true(finished);
    assert_true(now_us <= end_us);

    result.end_us = now_us;
    processes_quit();
    if (result.failures_count == 0) {
        deadlines_check();
    }
    result.trace_hash = trace.hash;
}
