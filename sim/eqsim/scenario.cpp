#include "scenario.h"

#include <ctype.h>
#include <math.h>

const char *program_name(program_t program) {
    switch (program) {
        case program_t::nq:
            return "nq";
        case program_t::qwsv:
            return "qwsv";
        case program_t::qwcl:
            return "qwcl";
        default:
            break;
    }
    assert_true(false); // a program_t holds one of the three values
    return "?";
}

void process_specification_t::init() {
    name.clear();
    program = program_t::qwsv;
    arguments_count = 0;
    frames = false;
    start_us = 0;
}

void process_specification_t::argument_push(const char *text) {
    assert_true(text != nullptr);
    assert_true(arguments_count < SCENARIO_PROCESS_ARGUMENTS_MAX);
    arguments[arguments_count].assign_text(text);
    arguments_count++;
}

void scenario_t::init() {
    seed = 1;
    duration_us = 10'000'000;
    frame_us = 13'889; // every process runs at 72 Hz
    memset(&network, 0, sizeof(network));
    processes_count = 0;
    actions_count = 0;
    expectations_count = 0;
    text_length = 0;
}

int32_t scenario_t::process_find(const char *name, uint32_t length) const {
    assert_true(name != nullptr);
    assert_true(processes_count <= SCENARIO_PROCESSES_MAX);
    for (uint32_t i = 0; i < processes_count; i++) {
        if (processes[i].name.equals(name, length)) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

process_specification_t *scenario_t::process_push() {
    assert_true(processes_count < SCENARIO_PROCESSES_MAX);
    process_specification_t *process = &processes[processes_count++];
    process->init();
    assert_true(process->arguments_count == 0);
    return process;
}

action_t *scenario_t::action_push() {
    assert_true(actions_count < SCENARIO_ACTIONS_MAX);
    action_t *action = &actions[actions_count++];
    memset(action, 0, sizeof(*action));
    action->kind = action_kind_t::text;
    assert_true(actions_count <= SCENARIO_ACTIONS_MAX);
    return action;
}

expectation_t *scenario_t::expectation_push() {
    assert_true(expectations_count < SCENARIO_EXPECTATIONS_MAX);
    expectation_t *expectation = &expectations[expectations_count++];
    expectation->process = 0;
    expectation->field.clear();
    expectation->comparison = expectation_comparison_t::equal;
    expectation->value = 0;
    expectation->by_us = 0;
    expectation->text.clear();
    assert_true(expectations_count <= SCENARIO_EXPECTATIONS_MAX);
    return expectation;
}

void scenario_t::action_text_set(action_t *action, const char *data, uint32_t length) {
    assert_true(action != nullptr);
    assert_true(data != nullptr || length == 0);
    assert_true(length <= SCENARIO_TEXT_BYTES_MAX - text_length);
    if (length > 0) {
        memcpy(text + text_length, data, length);
    }
    action->text_offset = text_length;
    action->text_length = length;
    text_length += length;
    assert_true(text_length <= SCENARIO_TEXT_BYTES_MAX);
}

// Merges the sorted runs [low, middle) and [middle, high) of source into
// target[low, high). The left run wins ties, which makes the sort stable.
static void actions_merge(
    const action_t *source, action_t *target, uint32_t low, uint32_t middle, uint32_t high
) {
    assert_true(source != nullptr);
    assert_true(target != nullptr);
    assert_true(low <= middle);
    assert_true(middle <= high);
    assert_true(high <= SCENARIO_ACTIONS_MAX);
    uint32_t left = low;
    uint32_t right = middle;
    for (uint32_t k = low; k < high; k++) {
        if (left < middle && (right >= high || source[left].time_us <= source[right].time_us)) {
            target[k] = source[left++];
        } else {
            target[k] = source[right++];
        }
    }
    assert_true(left == middle);
    assert_true(right == high);
}

// Bottom-up merge sort: stable, like std::stable_sort, without recursion.
void scenario_t::actions_sort() {
    assert_true(actions_count <= SCENARIO_ACTIONS_MAX);
    action_t *source = actions;
    action_t *target = actions_scratch;
    for (uint32_t width = 1; width < actions_count; width *= 2) {
        for (uint32_t low = 0; low < actions_count; low += 2 * width) {
            uint32_t middle = low + width < actions_count ? low + width : actions_count;
            uint32_t high = middle + width < actions_count ? middle + width : actions_count;
            actions_merge(source, target, low, middle, high);
        }
        action_t *swap = source;
        source = target;
        target = swap;
    }
    if (source != actions) {
        memcpy(actions, source, sizeof(action_t) * actions_count);
    }
    for (uint32_t k = 1; k < actions_count; k++) {
        assert_true(actions[k - 1].time_us <= actions[k].time_us);
    }
}

struct key_name_t {
    const char *name;
    int32_t number;
};

static const key_name_t KEY_NAMES[] = {
    {"tab", 9},          {"enter", 13},    {"escape", 27},     {"space", 32},
    {"backspace", 127},  {"uparrow", 128}, {"downarrow", 129}, {"leftarrow", 130},
    {"rightarrow", 131}, {"alt", 132},     {"ctrl", 133},      {"shift", 134},
    {"f1", 135},         {"f2", 136},      {"f3", 137},        {"f4", 138},
    {"f5", 139},         {"f6", 140},      {"f7", 141},        {"f8", 142},
    {"f9", 143},         {"f10", 144},     {"f11", 145},       {"f12", 146},
    {"ins", 147},        {"del", 148},     {"pgdn", 149},      {"pgup", 150},
    {"home", 151},       {"end", 152},     {"mouse1", 200},    {"mouse2", 201},
    {"mouse3", 202},     {"pause", 255},
};

constexpr uint32_t KEY_NAMES_COUNT = sizeof(KEY_NAMES) / sizeof(KEY_NAMES[0]);

// name is NUL-terminated after length bytes (and may hold NULs before).
int32_t key_number(const char *name, uint32_t length) {
    assert_true(name != nullptr);
    assert_true(name[length] == 0);
    if (length == 1) {
        return static_cast<uint8_t>(tolower(name[0]));
    }
    for (uint32_t k = 0; k < KEY_NAMES_COUNT; k++) {
        if (length == strlen(KEY_NAMES[k].name) && memcmp(name, KEY_NAMES[k].name, length) == 0) {
            return KEY_NAMES[k].number;
        }
    }
    char *end = nullptr;
    int64_t number = strtol(name, &end, 10);
    if (end && *end == 0 && number >= 0 && number < 256) {
        return static_cast<int32_t>(number);
    }
    return -1;
}

// One line being parsed: `code` is the line before any '#'; `words` holds
// the same text with a NUL after every whitespace-separated word, which
// `word_offsets` and `word_lengths` locate.
constexpr uint32_t LINE_WORDS_MAX = SCENARIO_LINE_LENGTH_MAX / 2 + 1;

struct line_parser_t {
    char where[PATH_LENGTH_MAX + 32];
    line_string_t line;
    line_string_t code;
    line_string_t words;
    uint32_t words_count;
    uint32_t word_offsets[LINE_WORDS_MAX];
    uint32_t word_lengths[LINE_WORDS_MAX];

    [[nodiscard]] const char *word(uint32_t index) const {
        assert_true(index < words_count);
        assert_true(word_offsets[index] + word_lengths[index] <= words.length);
        return words.bytes + word_offsets[index];
    }

    [[nodiscard]] uint32_t word_length(uint32_t index) const {
        assert_true(index < words_count);
        assert_true(word_lengths[index] > 0);
        return word_lengths[index];
    }

    [[nodiscard]] bool word_is(uint32_t index, const char *text) const {
        assert_true(index < words_count);
        assert_true(text != nullptr);
        return word_lengths[index] == strlen(text) &&
               memcmp(word(index), text, word_lengths[index]) == 0;
    }
};

// Like std::istream >> std::string in the C locale.
static bool is_word_space(char character) {
    return character == ' ' || character == '\t' || character == '\n' || character == '\v' ||
           character == '\f' || character == '\r';
}

// Splits parser->line into words: the part before '#', each space turned
// into a NUL, each maximal run of other bytes a word.
static void line_split(line_parser_t *parser) {
    assert_true(parser != nullptr);
    assert_true(parser->line.length <= SCENARIO_LINE_LENGTH_MAX);
    int64_t hash = text_find(parser->line.bytes, parser->line.length, 0, "#", 1);
    parser->code.assign(
        parser->line.bytes, hash < 0 ? parser->line.length : static_cast<uint32_t>(hash)
    );
    parser->words.assign(parser->code.bytes, parser->code.length);
    parser->words_count = 0;
    bool in_word = false;
    for (uint32_t i = 0; i < parser->words.length; i++) {
        if (is_word_space(parser->words.bytes[i])) {
            parser->words.bytes[i] = 0;
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            assert_true(parser->words_count < LINE_WORDS_MAX);
            parser->word_offsets[parser->words_count] = i;
            parser->word_lengths[parser->words_count] = 1;
            parser->words_count++;
        } else {
            parser->word_lengths[parser->words_count - 1]++;
        }
    }
    assert_true(parser->words_count <= parser->words.length);
}

static uint64_t time_parse(const char *text, const char *where) {
    assert_true(text != nullptr);
    assert_true(where != nullptr);
    assert_true(where[0] != 0);
    char *end = nullptr;
    double seconds = strtod(text, &end);
    if (!end || *end || !(seconds >= 0) || seconds > 1e6) {
        die("%s: bad time '%s'", where, text);
    }
    return static_cast<uint64_t>(llround(seconds * 1e6));
}

static double number_parse(const char *text, const char *where) {
    assert_true(text != nullptr);
    assert_true(where != nullptr);
    assert_true(where[0] != 0);
    char *end = nullptr;
    double value = strtod(text, &end);
    if (!end || *end || !isfinite(value)) {
        die("%s: bad number '%s'", where, text);
    }
    return value;
}

static expectation_comparison_t comparison_parse(const char *text, const char *where) {
    assert_true(text != nullptr);
    assert_true(where != nullptr);
    assert_true(where[0] != 0);
    if (strcmp(text, "==") == 0) {
        return expectation_comparison_t::equal;
    }
    if (strcmp(text, "!=") == 0) {
        return expectation_comparison_t::not_equal;
    }
    if (strcmp(text, "<") == 0) {
        return expectation_comparison_t::less;
    }
    if (strcmp(text, "<=") == 0) {
        return expectation_comparison_t::less_equal;
    }
    if (strcmp(text, ">") == 0) {
        return expectation_comparison_t::greater;
    }
    if (strcmp(text, ">=") == 0) {
        return expectation_comparison_t::greater_equal;
    }
    die("%s: bad operator '%s'", where, text);
}

static bool is_blank(char character) {
    return character == ' ' || character == '\t';
}

// The first position at or after `position` in code whose byte is (or, with
// `blank` false, is not) a space or tab; code.length if there is none.
static uint32_t blank_scan(const line_string_t &code, uint32_t position, bool blank) {
    assert_true(position <= code.length);
    assert_true(code.length <= SCENARIO_LINE_LENGTH_MAX);
    for (uint32_t i = position; i < code.length; i++) {
        if (is_blank(code.bytes[i]) == blank) {
            return i;
        }
    }
    return code.length;
}

// The position in code of the text after its first `skip` words, words being
// separated by spaces and tabs only; code.length if there is none.
static uint32_t rest_of_line_start(const line_string_t &code, uint32_t skip) {
    assert_true(skip > 0);
    assert_true(code.length <= SCENARIO_LINE_LENGTH_MAX);
    uint32_t position = 0;
    for (uint32_t i = 0; i < skip; i++) {
        position = blank_scan(code, position, false);
        position = blank_scan(code, position, true);
        if (position == code.length) {
            return position;
        }
    }
    position = blank_scan(code, position, false);
    assert_true(position <= code.length);
    return position;
}

static void word_copy(word_string_t *out, const line_parser_t &parser, uint32_t index) {
    assert_true(out != nullptr);
    assert_true(index < parser.words_count);
    if (parser.word_length(index) > SCENARIO_WORD_LENGTH_MAX) {
        die("%s: word too long", parser.where);
    }
    out->assign(parser.word(index), parser.word_length(index));
}

static void network_parse(scenario_t *scenario, const line_parser_t &parser) {
    assert_true(scenario != nullptr);
    assert_true(parser.word_is(0, "net"));
    for (uint32_t i = 1; i + 1 < parser.words_count; i += 2) {
        double value = number_parse(parser.word(i + 1), parser.where);
        if (parser.word_is(i, "latency")) {
            scenario->network.latency_us = static_cast<uint32_t>(value * 1000);
        } else if (parser.word_is(i, "jitter")) {
            scenario->network.jitter_us = static_cast<uint32_t>(value * 1000);
        } else if (parser.word_is(i, "loss")) {
            scenario->network.loss = value;
        } else if (parser.word_is(i, "dup")) {
            scenario->network.duplicate = value;
        } else if (parser.word_is(i, "corrupt")) {
            scenario->network.corrupt = value;
        } else if (parser.word_is(i, "truncate")) {
            scenario->network.truncate = value;
        } else {
            die("%s: unknown net setting '%s'", parser.where, parser.word(i));
        }
    }
}

static void process_options_parse(process_specification_t *process, const line_parser_t &parser) {
    assert_true(process != nullptr);
    assert_true(parser.words_count >= 3);
    for (uint32_t i = 3; i < parser.words_count; i++) {
        const char *word = parser.word(i);
        if (parser.word_is(i, "@frames")) {
            process->frames = true;
        } else if (parser.word_length(i) >= 7 && memcmp(word, "@start=", 7) == 0) {
            process->start_us = time_parse(word + 7, parser.where);
        } else if (word[0] == '@') {
            die("%s: unknown option %s", parser.where, word);
        } else {
            if (process->arguments_count == SCENARIO_PROCESS_ARGUMENTS_MAX) {
                die("%s: too many arguments", parser.where);
            }
            word_copy(&process->arguments[process->arguments_count], parser, i);
            process->arguments_count++;
        }
    }
}

static void process_parse(scenario_t *scenario, const line_parser_t &parser) {
    assert_true(scenario != nullptr);
    assert_true(parser.words_count >= 3);
    if (scenario->process_find(parser.word(1), parser.word_length(1)) >= 0) {
        die("%s: duplicate process %s", parser.where, parser.word(1));
    }
    if (scenario->processes_count == SCENARIO_PROCESSES_MAX) {
        die("too many processes");
    }
    process_specification_t *process = scenario->process_push();
    word_copy(&process->name, parser, 1);
    if (parser.word_is(2, "nq")) {
        process->program = program_t::nq;
    } else if (parser.word_is(2, "qwsv")) {
        process->program = program_t::qwsv;
    } else if (parser.word_is(2, "qwcl")) {
        process->program = program_t::qwcl;
    } else {
        die("%s: unknown program '%s'", parser.where, parser.word(2));
    }
    process_options_parse(process, parser);
}

static action_t *action_push_checked(scenario_t *scenario) {
    assert_true(scenario != nullptr);
    assert_true(scenario->actions_count <= SCENARIO_ACTIONS_MAX);
    if (scenario->actions_count == SCENARIO_ACTIONS_MAX) {
        die("too many actions");
    }
    return scenario->action_push();
}

// "key NAME down|up|tap": a tap is a press now (pushed here) and a release
// 100 ms later (left in `action` for the caller to push).
static void at_key_parse(scenario_t *scenario, const line_parser_t &parser, action_t *action) {
    assert_true(scenario != nullptr);
    assert_true(action != nullptr);
    assert_true(parser.words_count == 6);
    action->kind = action_kind_t::key;
    action->operand_first = key_number(parser.word(4), parser.word_length(4));
    if (action->operand_first < 0) {
        die("%s: unknown key %s", parser.where, parser.word(4));
    }
    if (parser.word_is(5, "tap")) {
        action->operand_second = 1;
        *action_push_checked(scenario) = *action;
        action->time_us += 100'000;
        action->operand_second = 0;
    } else if (parser.word_is(5, "down") || parser.word_is(5, "up")) {
        action->operand_second = parser.word_is(5, "down") ? 1 : 0;
    } else {
        die("%s: key needs down, up or tap", parser.where);
    }
}

// "console TEXT": the rest of the line, with a newline, as the action's text.
static void at_console_parse(scenario_t *scenario, const line_parser_t &parser, action_t *action) {
    assert_true(scenario != nullptr);
    assert_true(action != nullptr);
    assert_true(parser.words_count >= 5);
    action->kind = action_kind_t::text;
    uint32_t start = rest_of_line_start(parser.code, 4);
    uint32_t length = parser.code.length - start;
    if (SCENARIO_TEXT_BYTES_MAX - scenario->text_length < length + 1) {
        die("too much console text");
    }
    scenario->action_text_set(action, parser.code.bytes + start, length);
    assert_true(scenario->text_length < SCENARIO_TEXT_BYTES_MAX);
    scenario->text[scenario->text_length] = '\n';
    scenario->text_length++;
    action->text_length++;
}

static void at_parse(scenario_t *scenario, const line_parser_t &parser) {
    assert_true(scenario != nullptr);
    assert_true(parser.words_count >= 4);
    action_t action;
    memset(&action, 0, sizeof(action));
    action.time_us = time_parse(parser.word(1), parser.where);
    int32_t process = scenario->process_find(parser.word(2), parser.word_length(2));
    if (process < 0) {
        die("%s: unknown process %s", parser.where, parser.word(2));
    }
    action.process = static_cast<uint32_t>(process);
    if (parser.word_is(3, "key") && parser.words_count == 6) {
        at_key_parse(scenario, parser, &action);
    } else if (parser.word_is(3, "mouse") && parser.words_count == 6) {
        action.kind = action_kind_t::mouse;
        action.operand_first = static_cast<int32_t>(number_parse(parser.word(4), parser.where));
        action.operand_second = static_cast<int32_t>(number_parse(parser.word(5), parser.where));
    } else if (parser.word_is(3, "console") && parser.words_count >= 5) {
        at_console_parse(scenario, parser, &action);
    } else if (parser.word_is(3, "quit") && parser.words_count == 4) {
        action.kind = action_kind_t::quit;
    } else {
        die("%s: bad 'at' line", parser.where);
    }
    *action_push_checked(scenario) = action;
}

static void expect_parse(scenario_t *scenario, const line_parser_t &parser) {
    assert_true(scenario != nullptr);
    assert_true(parser.words_count == 7);
    int32_t process = scenario->process_find(parser.word(1), parser.word_length(1));
    if (process < 0) {
        die("%s: unknown process %s", parser.where, parser.word(1));
    }
    if (scenario->expectations_count == SCENARIO_EXPECTATIONS_MAX) {
        die("%s: too many expectations", parser.where);
    }
    expectation_t *expectation = scenario->expectation_push();
    expectation->process = static_cast<uint32_t>(process);
    word_copy(&expectation->field, parser, 2);
    expectation->comparison = comparison_parse(parser.word(3), parser.where);
    expectation->value = number_parse(parser.word(4), parser.where);
    expectation->by_us = time_parse(parser.word(6), parser.where);
    uint32_t start = rest_of_line_start(parser.code, 1);
    expectation->text.append(parser.code.bytes + start, parser.code.length - start);
}

static void line_parse(scenario_t *scenario, const line_parser_t &parser) {
    assert_true(scenario != nullptr);
    assert_true(parser.words_count > 0);
    if (parser.word_is(0, "seed") && parser.words_count == 2) {
        scenario->seed = strtoull(parser.word(1), nullptr, 10);
    } else if (parser.word_is(0, "run") && parser.words_count == 2) {
        scenario->duration_us = time_parse(parser.word(1), parser.where);
    } else if (parser.word_is(0, "net")) {
        network_parse(scenario, parser);
    } else if (parser.word_is(0, "process") && parser.words_count >= 3) {
        process_parse(scenario, parser);
    } else if (parser.word_is(0, "at") && parser.words_count >= 4) {
        at_parse(scenario, parser);
    } else if (parser.word_is(0, "expect") && parser.words_count == 7 && parser.word_is(5, "by")) {
        expect_parse(scenario, parser);
    } else {
        die("%s: can't parse '%s'", parser.where, parser.line.chars());
    }
}

// Reads one line without its '\n' into line, like std::getline. False at
// the end of the file.
static bool line_read(FILE *file, line_string_t *line, const char *path, uint32_t line_number) {
    assert_true(file != nullptr);
    assert_true(line != nullptr);
    assert_true(path != nullptr);
    assert_true(line_number > 0);
    line->clear();
    for (uint32_t i = 0; i <= SCENARIO_LINE_LENGTH_MAX; i++) {
        int32_t character = getc(file);
        if (character == EOF) {
            return i > 0;
        }
        if (character == '\n') {
            return true;
        }
        if (i == SCENARIO_LINE_LENGTH_MAX) {
            break;
        }
        line->append_char(static_cast<char>(character));
    }
    die("%s:%u: line too long", path, line_number);
}

constexpr uint32_t SCENARIO_LINES_MAX = 1 << 20;

void scenario_parse(scenario_t *scenario, const char *path) {
    assert_true(scenario != nullptr);
    assert_true(path != nullptr);
    FILE *file = fopen(path, "rb");
    if (file == nullptr) {
        die("can't open scenario %s", path);
    }
    scenario->init();
    // Startup allocation (a scenario is read once, before the run); the
    // parser is large and zero-filled memory is its valid empty state.
    line_parser_t *parser_memory =
        static_cast<line_parser_t *>(allocate_zeroed(sizeof(line_parser_t)));
    line_parser_t &parser = *parser_memory;
    for (uint32_t line_number = 1; line_number <= SCENARIO_LINES_MAX; line_number++) {
        if (!line_read(file, &parser.line, path, line_number)) {
            break;
        }
        // A location cut short only shortens an error message.
        (void)snprintf(parser.where, sizeof(parser.where), "%s:%u", path, line_number);
        line_split(&parser);
        if (parser.words_count > 0) {
            line_parse(scenario, parser);
        }
    }
    if (!feof(file)) {
        die("%s: too many lines", path);
    }
    // The file was only read: a failed close loses nothing.
    (void)fclose(file);

    scenario->actions_sort();
    if (scenario->processes_count == 0) {
        die("%s: no processes", path);
    }
    assert_true(scenario->processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(scenario->expectations_count <= SCENARIO_EXPECTATIONS_MAX);
}

// Writing a scenario is best effort (a copy saved next to a failure, or text
// for a pipe): output errors are not reported, so these helpers discard them.
static void text_write(FILE *file, const char *text) {
    assert_true(file != nullptr);
    assert_true(text != nullptr);
    assert_true(strlen(text) < SCENARIO_LINE_LENGTH_MAX);
    (void)fputs(text, file);
}

static void bytes_write(FILE *file, const char *bytes, uint32_t count) {
    assert_true(file != nullptr);
    assert_true(bytes != nullptr || count == 0);
    (void)fwrite(bytes, 1, count, file);
}

// The name of a key as `key_number` reads it: a table name, the character
// itself in `buffer`, or its number in `buffer`.
static const char *key_name_of(int32_t number, char *buffer, uint32_t buffer_length) {
    assert_true(buffer != nullptr);
    assert_true(buffer_length >= 12);
    for (uint32_t k = 0; k < KEY_NAMES_COUNT; k++) {
        if (number == KEY_NAMES[k].number) {
            return KEY_NAMES[k].name;
        }
    }
    if (number > 32 && number < 127) {
        buffer[0] = static_cast<char>(number);
        buffer[1] = 0;
    } else {
        int32_t written = snprintf(buffer, buffer_length, "%d", number);
        assert_true(written > 0 && static_cast<uint32_t>(written) < buffer_length);
    }
    return buffer;
}

static void seconds_write(FILE *file, uint64_t microseconds) {
    assert_true(file != nullptr);
    bounded_string_t<64> text;
    text.append_format("%.6g", static_cast<double>(microseconds) / 1e6);
    text_write(file, text.chars());
}

// One console line per action; embedded newlines become ';' and '#' (which
// would start a comment) a space.
static void action_text_write(const scenario_t &scenario, const action_t &action, FILE *file) {
    assert_true(file != nullptr);
    assert_true(action.kind == action_kind_t::text);
    const char *text = scenario.action_text(action);
    uint32_t length = action.text_length;
    for (uint32_t i = 0; i < action.text_length && length > 0 && text[length - 1] == '\n'; i++) {
        length--;
    }
    text_write(file, " console ");
    for (uint32_t i = 0; i < length; i++) {
        char character = text[i];
        if (character == '\n') {
            character = ';';
        } else if (character == '#') {
            character = ' ';
        }
        bytes_write(file, &character, 1);
    }
    text_write(file, "\n");
}

static void action_write(const scenario_t &scenario, const action_t &action, FILE *file) {
    assert_true(file != nullptr);
    assert_true(action.process < scenario.processes_count);
    text_write(file, "at ");
    seconds_write(file, action.time_us);
    text_write(file, " ");
    const word_string_t &name = scenario.processes[action.process].name;
    bytes_write(file, name.bytes, name.length);
    switch (action.kind) {
        case action_kind_t::key: {
            char buffer[16];
            bounded_string_t<64> text;
            text.append_format(
                " key %s%s\n",
                key_name_of(action.operand_first, buffer, sizeof(buffer)),
                action.operand_second ? " down" : " up"
            );
            text_write(file, text.chars());
            break;
        }
        case action_kind_t::mouse: {
            bounded_string_t<64> text;
            text.append_format(" mouse %d %d\n", action.operand_first, action.operand_second);
            text_write(file, text.chars());
            break;
        }
        case action_kind_t::text:
            action_text_write(scenario, action, file);
            break;
        case action_kind_t::quit:
            text_write(file, " quit\n");
            break;
        default:
            assert_true(false); // an action_kind_t holds one of the four values
            break;
    }
}

static void process_write(const process_specification_t &process, FILE *file) {
    assert_true(file != nullptr);
    assert_true(process.arguments_count <= SCENARIO_PROCESS_ARGUMENTS_MAX);
    text_write(file, "process ");
    bytes_write(file, process.name.bytes, process.name.length);
    text_write(file, " ");
    text_write(file, program_name(process.program));
    if (process.frames) {
        text_write(file, " @frames");
    }
    if (process.start_us != 0) {
        text_write(file, " @start=");
        seconds_write(file, process.start_us);
    }
    for (uint32_t k = 0; k < process.arguments_count; k++) {
        text_write(file, " ");
        bytes_write(file, process.arguments[k].bytes, process.arguments[k].length);
    }
    text_write(file, "\n");
}

void scenario_write(const scenario_t &scenario, FILE *file) {
    assert_true(file != nullptr);
    assert_true(scenario.processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(scenario.actions_count <= SCENARIO_ACTIONS_MAX);
    bounded_string_t<512> header;
    header.append_format("seed %llu\n", static_cast<unsigned long long>(scenario.seed));
    text_write(file, header.chars());
    text_write(file, "run ");
    seconds_write(file, scenario.duration_us);
    text_write(file, "\n");
    header.clear();
    header.append_format(
        "net latency %g jitter %g loss %g dup %g corrupt %g truncate %g\n",
        scenario.network.latency_us / 1000.0,
        scenario.network.jitter_us / 1000.0,
        scenario.network.loss,
        scenario.network.duplicate,
        scenario.network.corrupt,
        scenario.network.truncate
    );
    text_write(file, header.chars());
    for (uint32_t i = 0; i < scenario.processes_count; i++) {
        process_write(scenario.processes[i], file);
    }
    for (uint32_t i = 0; i < scenario.actions_count; i++) {
        action_write(scenario, scenario.actions[i], file);
    }
    for (uint32_t i = 0; i < scenario.expectations_count; i++) {
        text_write(file, "expect ");
        bytes_write(
            file, scenario.expectations[i].text.bytes, scenario.expectations[i].text.length
        );
        text_write(file, "\n");
    }
}
