#include "fuzz.h"

#include <pthread.h>
#include <unistd.h>

void fuzz_options_t::init() {
    target = fuzz_target_t::qw;
    first_seed = 1;
    count = 100;
    seconds = 20;
    known_path.clear();
    record = false;
    jobs = 0;
    rerun_every = 10;
}

static const char *const QW_MAPS[] = {
    "start", "e1m1", "e1m2", "e1m3", "e1m4", "e1m5", "e1m6", "e1m7", "e1m8", "e2m1",
    "e2m2",  "e2m3", "e2m4", "e2m5", "e2m6", "e2m7", "e3m1", "e3m2", "e3m3", "e3m4",
    "e3m5",  "e3m6", "e3m7", "e4m1", "e4m2", "e4m3", "e4m4", "e4m5", "e4m6", "e4m7",
    "e4m8",  "end",  "dm1",  "dm2",  "dm3",  "dm4",  "dm5",  "dm6",
};

// Keys a player would press: movement, fire, jump, weapons, menus, console.
static const char *const PLAY_KEYS[] = {
    "uparrow", "downarrow", "leftarrow", "rightarrow", "ctrl", "space", "mouse1", "mouse2", "alt",
    "shift",   "1",         "2",         "3",          "4",    "5",     "6",      "7",      "8",
    "a",       "z",         "c",         "d",          "tab",  "enter", "escape", "`",      "/",
    "f1",      "f5",        "end",       "pgup",       "pgdn", "del",
};

static const char *map_pick(random_generator_t *generator) {
    assert_true(generator != nullptr);
    const char *map = QW_MAPS[generator->below(sizeof(QW_MAPS) / sizeof(QW_MAPS[0]))];
    assert_true(map[0] != 0);
    return map;
}

static const char *key_pick(random_generator_t *generator) {
    assert_true(generator != nullptr);
    const char *key = PLAY_KEYS[generator->below(sizeof(PLAY_KEYS) / sizeof(PLAY_KEYS[0]))];
    assert_true(key[0] != 0);
    return key;
}

// One generated console command: the longest is "cmd echo " and 80 bytes.
using command_string_t = bounded_string_t<256>;

// Printable junk with the characters Quake's parsers care about.
static void random_word(command_string_t *out, random_generator_t *generator, int64_t length_max) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(length_max >= 0);
    assert_true(length_max <= 80);
    static const char alphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789 _-.\"\\;$/%:{}()*+\t";
    int64_t count = generator->range(0, length_max);
    for (int64_t i = 0; i < count; i++) {
        if (generator->chance(0.03)) {
            out->append_char(static_cast<char>(generator->range(1, 255))); // raw byte
        } else {
            out->append_char(alphabet[generator->below(sizeof(alphabet) - 1)]);
        }
    }
}

static void random_int(command_string_t *out, random_generator_t *generator) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    switch (generator->below(4)) {
        case 0:
            out->append_format("%lld", static_cast<long long>(generator->range(0, 10)));
            break;
        case 1:
            out->append_format("%lld", static_cast<long long>(generator->range(-1000, 100000)));
            break;
        case 2:
            out->append_format(
                "%lld",
                static_cast<long long>(
                    static_cast<int64_t>(generator->next() % 4294967296ULL) - 2147483648LL
                )
            );
            break;
        default:
            out->append_format("%g", (generator->unit() - 0.5) * 1e6);
            break;
    }
}

// The pieces of each command are drawn left to right.
static void
client_command_qw(command_string_t *out, random_generator_t *generator, const char *server) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(server != nullptr);
    switch (generator->below(10)) {
        case 0:
            out->append_text("team ");
            random_word(out, generator, 20);
            break;
        case 1:
            out->append_text("skin ");
            random_word(out, generator, 20);
            break;
        case 2:
            out->append_text("rate ");
            random_int(out, generator);
            break;
        case 3:
            out->append_text("cl_maxfps ");
            random_int(out, generator);
            break;
        case 4:
            out->append_text("setinfo ");
            random_word(out, generator, 10);
            out->append_text(" ");
            random_word(out, generator, 20);
            break;
        case 5:
            out->append_text("spectator ");
            random_int(out, generator);
            break;
        case 6:
            out->append_text("download ");
            random_word(out, generator, 30);
            break;
        case 7:
            out->append_text("disconnect");
            break;
        case 8:
            out->append_text("reconnect");
            break;
        default:
            out->append_text("connect ");
            out->append_text(server);
            break;
    }
}

// Commands 0..10: a word and a number, or a plain command.
static void
client_command_simple(command_string_t *out, random_generator_t *generator, uint64_t which) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(which <= 10);
    switch (which) {
        case 0:
            out->append_text("impulse ");
            random_int(out, generator);
            break;
        case 1:
            out->append_text("say ");
            random_word(out, generator, 60);
            break;
        case 2:
            out->append_text("name ");
            random_word(out, generator, 40);
            break;
        case 3:
            out->append_text("kill");
            break;
        case 4:
            out->append_text("color ");
            random_int(out, generator);
            out->append_text(" ");
            random_int(out, generator);
            break;
        case 5:
            out->append_text("+attack");
            break;
        case 6:
            out->append_text("-attack");
            break;
        case 7:
            out->append_text("+jump; wait; -jump");
            break;
        case 8:
            out->append_text("fov ");
            random_int(out, generator);
            break;
        case 9:
            out->append_text("viewsize ");
            random_int(out, generator);
            break;
        default:
            out->append_text("cl_rollangle ");
            random_int(out, generator);
            break;
    }
}

// Commands 11..21: toggles, items, bindings and unknown input.
static void
client_command_extra(command_string_t *out, random_generator_t *generator, uint64_t which) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(which >= 11);
    assert_true(which <= 21);
    switch (which) {
        case 11:
            out->append_text("god");
            break;
        case 12:
            out->append_text("noclip");
            break;
        case 13:
            out->append_text("give ");
            out->append_char("snrcha"[generator->below(6)]);
            out->append_text(" ");
            random_int(out, generator);
            break;
        case 14:
            out->append_text("bind ");
            out->append_text(key_pick(generator));
            out->append_text(" \"");
            random_word(out, generator, 20);
            out->append_text("\"");
            break;
        case 15:
            out->append_text("alias ");
            random_word(out, generator, 8);
            out->append_text(" \"");
            random_word(out, generator, 30);
            out->append_text("\"");
            break;
        case 16:
            out->append_text("echo ");
            random_word(out, generator, 80);
            break;
        case 17:
            out->append_text("fly");
            break;
        case 18:
            out->append_text("centerview");
            break;
        case 19:
            out->append_text("sensitivity ");
            random_int(out, generator);
            break;
        case 20:
            random_word(out, generator, 40); // unknown command or cvar
            break;
        default:
            out->append_text("cmd ");
            random_word(out, generator, 60);
            break;
    }
}

static void
client_command(command_string_t *out, random_generator_t *generator, bool qw, const char *server) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(server != nullptr);
    uint64_t which = generator->below(qw ? 24 : 22);
    if (which <= 10) {
        client_command_simple(out, generator, which);
    } else if (which <= 21) {
        client_command_extra(out, generator, which);
    } else if (which == 22) { // QW only
        client_command_qw(out, generator, server);
    } else {
        assert_true(qw);
        assert_true(which == 23);
        out->append_text("pushlatency ");
        random_int(out, generator);
    }
}

// A command, then a word of up to `word_max` bytes, then another of up to
// `second_max` (0: none).
static void command_words(
    command_string_t *out,
    random_generator_t *generator,
    const char *command,
    int64_t word_max,
    int64_t second_max
) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(command != nullptr);
    out->append_text(command);
    random_word(out, generator, word_max);
    if (second_max > 0) {
        out->append_text(" ");
        random_word(out, generator, second_max);
    }
}

static void command_int(command_string_t *out, random_generator_t *generator, const char *command) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    assert_true(command != nullptr);
    out->append_text(command);
    random_int(out, generator);
}

static void server_command(command_string_t *out, random_generator_t *generator) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    switch (generator->below(16)) {
        case 0:
            out->append_text("map ");
            out->append_text(map_pick(generator));
            break;
        case 1:
            command_int(out, generator, "kick ");
            break;
        case 2:
            command_int(out, generator, "fraglimit ");
            break;
        case 3:
            command_int(out, generator, "timelimit ");
            break;
        case 4:
            out->append_text("status");
            break;
        case 5:
            command_words(out, generator, "serverinfo ", 10, 20);
            break;
        case 6:
            command_words(out, generator, "localinfo ", 10, 20);
            break;
        case 7:
            command_int(out, generator, "sv_gravity ");
            break;
        case 8:
            command_int(out, generator, "deathmatch ");
            break;
        case 9:
            command_words(out, generator, "say ", 60, 0);
            break;
        case 10:
            command_int(out, generator, "teamplay ");
            break;
        case 11:
            command_int(out, generator, "sv_maxspeed ");
            break;
        case 12:
            command_words(out, generator, "spawn_point ", 10, 0); // unknown
            break;
        case 13:
            command_int(out, generator, "user ");
            break;
        case 14:
            command_int(out, generator, "maxclients ");
            break;
        default:
            random_word(out, generator, 40);
            break;
    }
}

static void nq_command(command_string_t *out, random_generator_t *generator) {
    assert_true(out != nullptr);
    assert_true(generator != nullptr);
    switch (generator->below(10)) {
        case 0:
            out->append_text("map ");
            out->append_text(map_pick(generator));
            break;
        case 1:
            out->append_text("changelevel ");
            out->append_text(map_pick(generator));
            break;
        case 2:
            command_int(out, generator, "skill ");
            break;
        case 3:
            out->append_format("save s%llu", static_cast<unsigned long long>(generator->below(3)));
            break;
        case 4:
            out->append_format("load s%llu", static_cast<unsigned long long>(generator->below(3)));
            break;
        case 5:
            out->append_text("restart");
            break;
        case 6:
            command_int(out, generator, "coop ");
            break;
        case 7:
            command_int(out, generator, "deathmatch ");
            break;
        case 8:
            command_int(out, generator, "sv_gravity ");
            break;
        default:
            out->append_text("notarget");
            break;
    }
}

// What one player's generated input looks like.
struct player_input_t {
    uint32_t process;
    uint64_t start_us;
    uint64_t end_us;
    bool calm;
    bool qw;
    const char *server;
    bool nq;
};

static void
player_text(random_generator_t *generator, const player_input_t &input, command_string_t *text) {
    assert_true(generator != nullptr);
    assert_true(text != nullptr);
    text->clear();
    if (input.nq && generator->chance(0.3)) {
        nq_command(text, generator);
    } else if (input.qw && generator->chance(0.3)) { // a command for the server's QuakeC
        text->append_text("cmd ");
        client_command(text, generator, input.qw, input.server);
    } else {
        client_command(text, generator, input.qw, input.server);
    }
    text->append_char('\n');
}

// A key press (pushed here) and its release later (left in `action`, for the
// caller to push). Calm cases stay away from menus and the console.
static void player_key_add(
    random_generator_t *generator,
    scenario_t *scenario,
    const player_input_t &input,
    action_t *action
) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    assert_true(action != nullptr);
    action->kind = action_kind_t::key;
    if (input.calm || generator->chance(0.9)) {
        const char *key = key_pick(generator);
        action->operand_first = key_number(key, static_cast<uint32_t>(strlen(key)));
    } else {
        action->operand_first = static_cast<int32_t>(generator->below(256));
    }
    int32_t key_number_pressed = action->operand_first;
    if (input.calm && (key_number_pressed == 27 || key_number_pressed == '`' ||
                       key_number_pressed == 13 || key_number_pressed == '/')) {
        action->operand_first = 128; // no menus or console in calm cases
    }
    action->operand_second = 1;
    *scenario->action_push() = *action;
    action->time_us += static_cast<uint64_t>(generator->range(10'000, 1'500'000));
    action->operand_second = 0;
}

// The most actions one player generates: about 6 a second of a long case.
constexpr uint32_t PLAYER_STEPS_MAX = 20000;

// Random input for one player between start and end.
static void
player_input_add(random_generator_t *generator, scenario_t *scenario, const player_input_t &input) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    assert_true(input.process < scenario->processes_count);
    // about 6 actions a second
    uint64_t time_us = input.start_us + generator->below(500'000);
    command_string_t text;
    for (uint32_t step = 0; step < PLAYER_STEPS_MAX && time_us < input.end_us; step++) {
        action_t action;
        memset(&action, 0, sizeof(action));
        action.process = input.process;
        action.time_us = time_us;
        uint64_t roll = generator->below(100);
        if (roll < 55) {
            player_key_add(generator, scenario, input, &action);
        } else if (roll < 85) {
            action.kind = action_kind_t::mouse;
            action.operand_first = static_cast<int32_t>(generator->range(-300, 300));
            action.operand_second = static_cast<int32_t>(generator->range(-100, 100));
        } else if (!input.calm) {
            action.kind = action_kind_t::text;
            player_text(generator, input, &text);
            scenario->action_text_set(&action, text.bytes, text.length);
        } else {
            time_us += static_cast<uint64_t>(generator->range(30'000, 300'000));
            continue;
        }
        *scenario->action_push() = action;
        time_us += static_cast<uint64_t>(generator->range(30'000, 300'000));
    }
}

static void expectation_add(
    scenario_t *scenario,
    uint32_t process,
    const char *field,
    uint64_t deadline_us,
    const char *text
) {
    assert_true(scenario != nullptr);
    assert_true(field != nullptr);
    assert_true(text != nullptr);
    assert_true(process < scenario->processes_count);
    expectation_t *expectation = scenario->expectation_push();
    expectation->process = process;
    expectation->field.assign_text(field);
    expectation->comparison = expectation_comparison_t::equal;
    expectation->value = 4;
    expectation->by_us = deadline_us;
    expectation->text.assign_text(text);
}

static void generate_nq(random_generator_t *generator, scenario_t *scenario, bool calm) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    process_specification_t *process = scenario->process_push();
    process->name.assign_text("nq");
    process->program = program_t::nq;
    bounded_string_t<24> skill;
    skill.append_format("%llu", static_cast<unsigned long long>(generator->below(4)));
    process->argument_push("+skill");
    process->argument_push(skill.chars());
    process->argument_push("+map");
    process->argument_push(map_pick(generator));
    player_input_t input = {0, 1'000'000, scenario->duration_us, calm, false, "", true};
    player_input_add(generator, scenario, input);
    if (calm) {
        uint64_t deadline_us =
            scenario->duration_us < 8'000'000 ? scenario->duration_us : 8'000'000;
        expectation_add(scenario, 0, "cl_signon", deadline_us, "nq cl_signon == 4 by 8");
    }
}

static void generate_qw_server(random_generator_t *generator, scenario_t *scenario, bool calm) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    if (!calm && generator->chance(0.6)) {
        scenario->network.latency_us = static_cast<uint32_t>(generator->below(200'000));
        scenario->network.jitter_us = static_cast<uint32_t>(generator->below(50'000));
        scenario->network.loss = generator->unit() * 0.3;
        scenario->network.duplicate = generator->unit() * 0.1;
        scenario->network.corrupt = generator->chance(0.5) ? generator->unit() * 0.05 : 0;
        scenario->network.truncate = generator->chance(0.5) ? generator->unit() * 0.05 : 0;
    }
    process_specification_t *server = scenario->process_push();
    server->name.assign_text("sv");
    server->program = program_t::qwsv;
    bounded_string_t<24> deathmatch;
    deathmatch.append_format("%llu", static_cast<unsigned long long>(generator->below(4)));
    const char *map = map_pick(generator);
    if (generator->chance(0.3)) {
        bounded_string_t<24> teamplay;
        teamplay.append_format("%llu", static_cast<unsigned long long>(generator->below(3)));
        server->argument_push("+teamplay");
        server->argument_push(teamplay.chars());
    }
    server->argument_push("+deathmatch");
    server->argument_push(deathmatch.chars());
    server->argument_push("+map");
    server->argument_push(map);
}

static void
generate_qw_disruption(random_generator_t *generator, scenario_t *scenario, int64_t clients) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    assert_true(clients >= 1);
    assert_true(clients <= 4);
    uint64_t count = generator->below(8);
    command_string_t text;
    for (uint64_t i = 0; i < count; i++) {
        action_t *action = scenario->action_push();
        action->process = 0;
        action->time_us = generator->below(scenario->duration_us);
        action->kind = action_kind_t::text;
        text.clear();
        server_command(&text, generator);
        text.append_char('\n');
        scenario->action_text_set(action, text.bytes, text.length);
    }
    // a client that leaves for good
    if (clients > 1 && generator->chance(0.3)) {
        action_t *action = scenario->action_push();
        action->process = static_cast<uint32_t>(generator->range(1, clients));
        action->time_us = generator->below(scenario->duration_us);
        action->kind = action_kind_t::quit;
    }
}

// Client `index` (0-based) of a QW case: a process joining the server, its
// input and, in a calm case, the expectation that it gets in game.
static void
generate_qw_client(random_generator_t *generator, scenario_t *scenario, int64_t index, bool calm) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    assert_true(index >= 0);
    assert_true(index < 4);
    process_specification_t *client = scenario->process_push();
    client->name.append_format("c%lld", static_cast<long long>(index) + 1);
    client->program = program_t::qwcl;
    client->start_us = generator->below(3'000'000);
    bounded_string_t<24> name;
    name.append_format("fuzz%lld", static_cast<long long>(index) + 1);
    client->argument_push("+name");
    client->argument_push(name.chars());
    client->argument_push("+connect");
    client->argument_push("{sv}");
    uint32_t process = static_cast<uint32_t>(index + 1);
    player_input_t input = {
        process,
        client->start_us + 2'000'000,
        scenario->duration_us,
        calm,
        true,
        "10.0.0.1:27500",
        false
    };
    player_input_add(generator, scenario, input);
    if (calm) {
        uint64_t start_by_us = client->start_us + 8'000'000;
        uint64_t deadline_us =
            scenario->duration_us < start_by_us ? scenario->duration_us : start_by_us;
        bounded_string_t<64> text;
        text.append_format(
            "c%lld cl_state == 4 by %g",
            static_cast<long long>(index) + 1,
            static_cast<double>(deadline_us) / 1e6
        );
        expectation_add(scenario, process, "cl_state", deadline_us, text.chars());
    }
}

static void generate_qw(random_generator_t *generator, scenario_t *scenario, bool calm) {
    assert_true(generator != nullptr);
    assert_true(scenario != nullptr);
    generate_qw_server(generator, scenario, calm);
    int64_t clients = generator->range(1, 4);
    for (int64_t index = 0; index < clients; index++) {
        generate_qw_client(generator, scenario, index, calm);
    }
    if (!calm) {
        generate_qw_disruption(generator, scenario, clients);
    }
}

// Never ask an engine to quit through the console: that is not a bug. The
// text holds "quit" or "exit" and a newline: room for "echo\n".
static void quit_actions_neutralise(scenario_t *scenario) {
    assert_true(scenario != nullptr);
    assert_true(scenario->actions_count <= SCENARIO_ACTIONS_MAX);
    for (uint32_t i = 0; i < scenario->actions_count; i++) {
        action_t &action = scenario->actions[i];
        if (action.kind != action_kind_t::text) {
            continue;
        }
        const char *text = scenario->action_text(action);
        if (text_find(text, action.text_length, 0, "quit", 4) >= 0 ||
            text_find(text, action.text_length, 0, "exit", 4) >= 0) {
            assert_true(action.text_length >= 5);
            memcpy(scenario->text + action.text_offset, "echo\n", 5);
            action.text_length = 5;
        }
    }
}

void scenario_generate(scenario_t *scenario, fuzz_target_t target, uint64_t seed, double seconds) {
    assert_true(scenario != nullptr);
    assert_true(seconds <= FUZZ_SECONDS_MAX);
    random_generator_t generator;
    generator.init(seed * 0x9e3779b97f4a7c15ULL + 17);
    scenario->init();
    scenario->seed = seed;
    scenario->duration_us = static_cast<uint64_t>(seconds * 1e6);
    // a fifth of the cases are calm: no faults, plain play, and liveness checked
    bool calm = generator.chance(0.2);
    if (target == fuzz_target_t::nq) {
        generate_nq(&generator, scenario, calm);
    } else {
        generate_qw(&generator, scenario, calm);
    }
    quit_actions_neutralise(scenario);
    scenario->actions_sort();
}

// Signatures already known, read from the --known file and added to as new
// ones are found.
struct known_set_t {
    path_string_t path;
    uint32_t count;
    uint32_t offsets[FUZZ_KNOWN_MAX];
    uint32_t lengths[FUZZ_KNOWN_MAX];
    uint32_t text_length;
    char text[FUZZ_KNOWN_BYTES_MAX];

    void load(const path_string_t &known_path);
    [[nodiscard]] bool contains(const signature_string_t &signature) const;
    void add(const signature_string_t &signature, const char *note, bool record);

  private:
    void insert(const char *signature, uint32_t length);
};

void known_set_t::insert(const char *signature, uint32_t length) {
    assert_true(signature != nullptr || length == 0);
    assert_true(count <= FUZZ_KNOWN_MAX);
    assert_true(text_length <= FUZZ_KNOWN_BYTES_MAX);
    if (count == FUZZ_KNOWN_MAX || length > FUZZ_KNOWN_BYTES_MAX - text_length) {
        die("too many known signatures");
    }
    if (length > 0) {
        memcpy(text + text_length, signature, length);
    }
    offsets[count] = text_length;
    lengths[count] = length;
    count++;
    text_length += length;
}

// The most bytes read from a --known file.
constexpr uint32_t KNOWN_FILE_BYTES_MAX = 64 * 1024 * 1024;

// Each line: a signature, a tab and a note. Empty lines and lines starting
// with '#' are skipped.
void known_set_t::load(const path_string_t &known_path) {
    assert_true(known_path.length <= PATH_LENGTH_MAX);
    assert_true(count <= FUZZ_KNOWN_MAX);
    path = known_path;
    count = 0;
    text_length = 0;
    if (path.empty()) {
        return;
    }
    FILE *file = fopen(path.chars(), "rb");
    if (file == nullptr) {
        return;
    }
    signature_string_t signature;
    uint32_t column = 0;      // bytes of the current line read so far
    bool comment = false;     // the line starts with '#'
    bool in_signature = true; // no tab yet
    for (uint32_t i = 0; i < KNOWN_FILE_BYTES_MAX; i++) {
        int32_t character = getc(file);
        if (character == EOF || character == '\n') {
            if (column > 0 && !comment) {
                insert(signature.bytes, signature.length);
            }
            if (character == EOF) {
                break;
            }
            signature.clear();
            column = 0;
            comment = false;
            in_signature = true;
            continue;
        }
        if (column == 0 && character == '#') {
            comment = true;
        }
        column++;
        if (character == '\t') {
            in_signature = false;
        }
        if (in_signature && !comment) {
            if (!signature.fits(1)) {
                die("%s: signature too long", path.chars());
            }
            signature.append_char(static_cast<char>(character));
        }
    }
    if (!feof(file)) {
        die("%s: file too large", path.chars());
    }
    // The file was only read: a failed close loses nothing.
    (void)fclose(file);
}

bool known_set_t::contains(const signature_string_t &signature) const {
    assert_true(count <= FUZZ_KNOWN_MAX);
    assert_true(text_length <= FUZZ_KNOWN_BYTES_MAX);
    for (uint32_t i = 0; i < count; i++) {
        if (signature.equals(text + offsets[i], lengths[i])) {
            return true;
        }
    }
    return false;
}

void known_set_t::add(const signature_string_t &signature, const char *note, bool record) {
    assert_true(note != nullptr);
    assert_true(count <= FUZZ_KNOWN_MAX);
    insert(signature.bytes, signature.length);
    if (record && !path.empty()) {
        FILE *file = fopen(path.chars(), "ab");
        if (file != nullptr) {
            // Recording is best effort: a signature that is not written is
            // reported as new again by the next run.
            (void)fwrite(signature.bytes, 1, signature.length, file);
            (void)fprintf(file, "\t%s\n", note);
            (void)fclose(file);
        }
    }
}

struct fuzz_shared_t;

// One worker's resources, allocated before the workers start.
struct fuzz_job_t {
    scenario_t *scenario;
    world_t *world;
    world_options_t options;
    failure_t nondeterminism;
    const failure_t *failures;
    uint32_t failures_count;
    fuzz_shared_t *shared;
    pthread_t thread;
};

struct fuzz_shared_t {
    const fuzz_options_t *fuzz;
    const world_options_t *base;
    const char *target;
    known_set_t known;
    pthread_mutex_t mutex;
    uint64_t next;
    uint64_t done;
    uint64_t failed;
    uint64_t fresh;
};

// A mutex failing means the simulator itself is broken: stop.
static void shared_lock(fuzz_shared_t *shared) {
    assert_true(shared != nullptr);
    int32_t result = pthread_mutex_lock(&shared->mutex);
    assert_true(result == 0);
}

static void shared_unlock(fuzz_shared_t *shared) {
    assert_true(shared != nullptr);
    int32_t result = pthread_mutex_unlock(&shared->mutex);
    assert_true(result == 0);
}

// Runs the job's scenario once in a fresh world, writing under `options`.
static void world_run_once(fuzz_job_t *job, const world_options_t &options) {
    assert_true(job != nullptr);
    assert_true(job->world != nullptr);
    job->world->init(job->scenario, options);
    job->world->run();
    job->world->deinit();
}

// The suffix of the directory of a determinism rerun.
constexpr char RERUN_SUFFIX[] = "-rerun";

// Runs the case again and compares its trace with the first run's; a
// difference becomes a failure of its own.
static void case_rerun(fuzz_job_t *job, uint64_t first_hash) {
    assert_true(job != nullptr);
    assert_true(job->failures_count == 0);
    world_options_t &options = job->options;
    world_t *world = job->world;
    options.engine.output_directory.append_text(RERUN_SUFFIX);
    world_run_once(job, options);
    if (world->result.failures_count > 0 || world->result.trace_hash != first_hash) {
        failure_t &failure = job->nondeterminism;
        failure.process.clear();
        failure.kind.assign_text("nondeterminism");
        failure.detail.clear();
        failure.detail.append_format(
            "trace %016llx then %016llx",
            static_cast<unsigned long long>(first_hash),
            static_cast<unsigned long long>(world->result.trace_hash)
        );
        failure.signature.assign_text("nondeterminism");
        job->failures = &job->nondeterminism;
        job->failures_count = 1;
    }
    tree_remove(options.engine.output_directory.chars());
    options.engine.output_directory.truncate(
        options.engine.output_directory.length - (sizeof(RERUN_SUFFIX) - 1)
    );
}

static void case_run(fuzz_job_t *job, uint64_t seed, bool rerun) {
    assert_true(job != nullptr);
    assert_true(job->shared != nullptr);
    assert_true(job->scenario != nullptr);
    assert_true(job->world != nullptr);
    const fuzz_options_t &fuzz = *job->shared->fuzz;
    scenario_generate(job->scenario, fuzz.target, seed, fuzz.seconds);
    world_options_t &options = job->options;
    options = *job->shared->base;
    options.engine.output_directory.clear();
    options.engine.output_directory.append_format(
        "%s/%llu",
        job->shared->base->engine.output_directory.chars(),
        static_cast<unsigned long long>(seed)
    );

    world_run_once(job, options);
    job->failures = job->world->result.failures;
    job->failures_count = job->world->result.failures_count;
    uint64_t first_hash = job->world->result.trace_hash;
    if (job->failures_count == 0 && rerun) {
        case_rerun(job, first_hash);
    }

    if (job->failures_count == 0) {
        tree_remove(options.engine.output_directory.chars());
        return;
    }
    path_string_t path;
    path.assign(options.engine.output_directory.bytes, options.engine.output_directory.length);
    path.append_text("/scenario.txt");
    FILE *file = fopen(path.chars(), "w");
    if (file != nullptr) {
        scenario_write(*job->scenario, file);
        // Saving the scenario is best effort: the failure is reported either way.
        (void)fclose(file);
    }
}

// The failure lines of a case and the signatures they add; under the mutex.
static void case_failure_report(fuzz_shared_t *shared, const failure_t &failure, uint64_t seed) {
    assert_true(shared != nullptr);
    assert_true(shared->known.count <= FUZZ_KNOWN_MAX);
    bool is_new = !shared->known.contains(failure.signature);
    bounded_string_t<128> repro;
    repro.append_format(
        "eqsim fuzz %s --seed %llu --count 1", shared->target, static_cast<unsigned long long>(seed)
    );
    if (is_new) {
        shared->fresh++;
        shared->known.add(failure.signature, repro.chars(), shared->fuzz->record);
    }
    printf(
        "%s seed %llu: %s %s [%s]\n",
        is_new ? "NEW " : "known",
        static_cast<unsigned long long>(seed),
        failure.process.chars(),
        failure.kind.chars(),
        failure.signature.chars()
    );
    if (is_new) {
        int32_t detail_length =
            failure.detail.length < 3000 ? static_cast<int32_t>(failure.detail.length) : 3000;
        printf("    repro: %s\n    %.*s\n", repro.chars(), detail_length, failure.detail.bytes);
    }
}

// Prints a finished case and adds its new signatures; under the mutex.
static void case_report(fuzz_shared_t *shared, const fuzz_job_t &job, uint64_t seed) {
    assert_true(shared != nullptr);
    assert_true(job.failures_count <= WORLD_FAILURES_MAX);
    shared->done++;
    if (job.failures_count > 0) {
        shared->failed++;
    }
    for (uint32_t k = 0; k < job.failures_count; k++) {
        case_failure_report(shared, job.failures[k], seed);
    }
    // Progress lines are best effort; a closed stdout loses nothing else.
    (void)fflush(stdout);
}

// The thread body: pthread_create can only start a function through a
// pointer, which is why this is the one function-pointer use in the program.
static void *fuzz_worker(void *argument) {
    fuzz_job_t *job = static_cast<fuzz_job_t *>(argument);
    assert_true(job != nullptr);
    fuzz_shared_t *shared = job->shared;
    assert_true(shared != nullptr);
    const fuzz_options_t &fuzz = *shared->fuzz;
    // Each iteration takes a case number; a worker stops at the first one
    // past the count, so `count` iterations are the most it can run.
    for (uint64_t iteration = 0; iteration < fuzz.count; iteration++) {
        shared_lock(shared);
        uint64_t index = shared->next++;
        shared_unlock(shared);
        if (index >= fuzz.count) {
            break;
        }
        uint64_t seed = fuzz.first_seed + index;
        bool rerun = fuzz.rerun_every > 0 && index % static_cast<uint64_t>(fuzz.rerun_every) == 0;
        case_run(job, seed, rerun);

        shared_lock(shared);
        case_report(shared, *job, seed);
        shared_unlock(shared);
    }
    return nullptr;
}

// How many workers run: the option, or half the CPUs; never more than the
// cases, nor FUZZ_JOBS_MAX.
static uint32_t jobs_count(const fuzz_options_t &fuzz) {
    assert_true(fuzz.count < (1ULL << 62));
    int64_t jobs = fuzz.jobs;
    if (jobs <= 0) {
        int64_t half = sysconf(_SC_NPROCESSORS_ONLN) / 2;
        jobs = half > 1 ? half : 1;
    }
    // more workers than cases would only wait; past the limit, cases queue
    if (static_cast<uint64_t>(jobs) > fuzz.count) {
        jobs = static_cast<int64_t>(fuzz.count);
    }
    if (jobs > FUZZ_JOBS_MAX) {
        jobs = FUZZ_JOBS_MAX;
    }
    assert_true(jobs >= 0);
    assert_true(jobs <= FUZZ_JOBS_MAX);
    return static_cast<uint32_t>(jobs);
}

int32_t fuzz_run(const fuzz_options_t &fuzz, const world_options_t &options) {
    assert_true(fuzz.seconds <= FUZZ_SECONDS_MAX);
    uint32_t jobs_total = jobs_count(fuzz);

    // Startup allocation: the shared state and every worker's buffers, before
    // any worker runs.
    fuzz_shared_t *shared = static_cast<fuzz_shared_t *>(allocate_zeroed(sizeof(fuzz_shared_t)));
    shared->fuzz = &fuzz;
    shared->base = &options;
    shared->target = fuzz.target == fuzz_target_t::qw ? "qw" : "nq";
    shared->known.load(fuzz.known_path);
    int32_t result = pthread_mutex_init(&shared->mutex, nullptr);
    assert_true(result == 0);

    fuzz_job_t *jobs = nullptr;
    if (jobs_total > 0) {
        jobs = static_cast<fuzz_job_t *>(allocate_zeroed(sizeof(fuzz_job_t) * jobs_total));
    }
    for (uint32_t j = 0; j < jobs_total; j++) {
        jobs[j].scenario = static_cast<scenario_t *>(allocate_zeroed(sizeof(scenario_t)));
        jobs[j].world = static_cast<world_t *>(allocate_zeroed(sizeof(world_t)));
        jobs[j].shared = shared;
    }
    for (uint32_t j = 0; j < jobs_total; j++) {
        if (pthread_create(&jobs[j].thread, nullptr, fuzz_worker, &jobs[j]) != 0) {
            die("pthread_create failed");
        }
    }
    for (uint32_t j = 0; j < jobs_total; j++) {
        result = pthread_join(jobs[j].thread, nullptr);
        assert_true(result == 0);
    }
    assert_true(shared->done <= fuzz.count);
    assert_true(shared->failed <= shared->done);

    printf(
        "fuzz %s: %llu cases from seed %llu, %llu failed, %llu new signature(s)\n",
        shared->target,
        static_cast<unsigned long long>(shared->done),
        static_cast<unsigned long long>(fuzz.first_seed),
        static_cast<unsigned long long>(shared->failed),
        static_cast<unsigned long long>(shared->fresh)
    );
    return shared->fresh > 0 ? 1 : 0;
}
