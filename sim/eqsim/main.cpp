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
//   --time SECS        simulated seconds per case (default 20, at most 120)
//   --jobs N           cases in parallel (default half the CPUs, at most 64)
//   --known FILE       signatures already known; only new ones fail
//   --record           append new signatures to the --known file
//   --no-rerun         skip the determinism reruns (every 10th case)
//
// Exit status: 0 ok, 1 failure found, 2 usage or setup error.
//
// The simulator uses no C++ standard library, exceptions or RTTI, and
// allocates its memory at startup (see util.h).

#include "fuzz.h"
#include "scenario.h"
#include "util.h"
#include "world.h"

[[noreturn]] static void usage() {
    // Nothing can be done if stderr is broken: the exit follows anyway.
    (void)fputs(
        "usage: eqsim run SCENARIO [options]\n"
        "       eqsim fuzz qw|nq [--count N] [--time SECS] [--known FILE] [options]\n"
        "see the comment at the top of sim/eqsim/main.cpp\n",
        stderr
    );
    exit(2);
}

static void process_result_print(const scenario_t &scenario, const world_result_t &result) {
    assert_true(scenario.processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(result.failures_count <= WORLD_FAILURES_MAX);
    for (uint32_t i = 0; i < scenario.processes_count; i++) {
        const simulator_probe_t &probe = result.last_probe[i];
        printf(
            "  %-8s %-4s frames %-6d cl_state %d sv_clients %d\n",
            scenario.processes[i].name.chars(),
            program_name(scenario.processes[i].program),
            probe.host_frames,
            probe.client_connection_state,
            probe.server_clients
        );
    }
}

static void result_print(const scenario_t &scenario, const world_result_t &result) {
    assert_true(scenario.processes_count <= SCENARIO_PROCESSES_MAX);
    assert_true(result.failures_count <= WORLD_FAILURES_MAX);
    printf(
        "trace %016llx  end %.3fs\n",
        static_cast<unsigned long long>(result.trace_hash),
        static_cast<double>(result.end_us) / 1e6
    );
    process_result_print(scenario, result);
    for (uint32_t k = 0; k < result.failures_count; k++) {
        const failure_t &failure = result.failures[k];
        printf(
            "FAIL %s: %s [%s]\n%s\n",
            failure.process.chars(),
            failure.kind.chars(),
            failure.signature.chars(),
            failure.detail.chars()
        );
    }
}

template <uint32_t capacity>
static void argument_copy(bounded_string_t<capacity> *out, const char *value) {
    assert_true(out != nullptr);
    assert_true(value != nullptr);
    uint32_t length = static_cast<uint32_t>(strlen(value));
    if (length > capacity) {
        die("argument too long: %s", value);
    }
    out->assign(value, length);
}

// The end of the word of `text` that starts at `start`: the next space, or
// the end of the text.
static uint32_t word_end(const char *text, uint32_t start, uint32_t length) {
    assert_true(text != nullptr);
    assert_true(start <= length);
    for (uint32_t i = start; i < length; i++) {
        if (text[i] == ' ') {
            return i;
        }
    }
    return length;
}

// e.g. --wrap "/usr/bin/gdb -batch -ex run -ex bt --args": words between
// single spaces, empty ones skipped.
static void wrap_parse(engine_configuration_t *configuration, const char *words) {
    assert_true(configuration != nullptr);
    assert_true(words != nullptr);
    uint32_t length = static_cast<uint32_t>(strlen(words));
    for (uint32_t start = 0; start < length;) {
        uint32_t end = word_end(words, start, length);
        if (end > start) {
            if (configuration->wrap_count == ENGINE_WRAP_MAX ||
                end - start > SCENARIO_WORD_LENGTH_MAX) {
                die("--wrap: too many or too long words");
            }
            configuration->wrap[configuration->wrap_count++].assign(words + start, end - start);
        }
        start = end + 1;
    }
}

struct arguments_t {
    world_options_t options;
    fuzz_options_t fuzz;
    bool have_seed;
    uint64_t seed;
};

// An integer option value, as atoi reads it: leading digits, 0 if none.
static int32_t integer_parse(const char *text) {
    assert_true(text != nullptr);
    return static_cast<int32_t>(strtol(text, nullptr, 10));
}

// The value of an option: a usage error if the command line ended before it.
static const char *value_require(const char *value) {
    if (value == nullptr) {
        usage();
    }
    assert_true(value != nullptr);
    return value;
}

// Options naming a directory or file of the engines.
static bool option_path_parse(arguments_t *arguments, const char *option, const char *value) {
    assert_true(arguments != nullptr);
    assert_true(option != nullptr);
    engine_configuration_t &engine = arguments->options.engine;
    if (strcmp(option, "--bin-dir") == 0) {
        argument_copy(&engine.binary_directory, value_require(value));
    } else if (strcmp(option, "--data") == 0) {
        argument_copy(&engine.data_directory, value_require(value));
    } else if (strcmp(option, "--qwprogs") == 0) {
        argument_copy(&engine.qwprogs, value_require(value));
    } else if (strcmp(option, "--out") == 0) {
        argument_copy(&engine.output_directory, value_require(value));
    } else if (strcmp(option, "--display") == 0) {
        argument_copy(&engine.display, value_require(value));
    } else if (strcmp(option, "--dump-packets") == 0) {
        argument_copy(&arguments->options.dump_packets, value_require(value));
    } else if (strcmp(option, "--known") == 0) {
        argument_copy(&arguments->fuzz.known_path, value_require(value));
    } else {
        return false;
    }
    return true;
}

// Options taking a number or a command.
static bool option_number_parse(arguments_t *arguments, const char *option, const char *value) {
    assert_true(arguments != nullptr);
    assert_true(option != nullptr);
    if (strcmp(option, "--seed") == 0) {
        arguments->seed = strtoull(value_require(value), nullptr, 10);
        arguments->have_seed = true;
    } else if (strcmp(option, "--count") == 0) {
        arguments->fuzz.count = strtoull(value_require(value), nullptr, 10);
    } else if (strcmp(option, "--time") == 0) {
        arguments->fuzz.seconds = strtod(value_require(value), nullptr);
    } else if (strcmp(option, "--jobs") == 0) {
        arguments->fuzz.jobs = integer_parse(value_require(value));
    } else if (strcmp(option, "--timeout") == 0) {
        arguments->options.engine.reply_timeout_ms = integer_parse(value_require(value)) * 1000;
    } else if (strcmp(option, "--wrap") == 0) {
        wrap_parse(&arguments->options.engine, value_require(value));
    } else {
        return false;
    }
    return true;
}

// Options that take no value.
static bool option_flag_parse(arguments_t *arguments, const char *option) {
    assert_true(arguments != nullptr);
    assert_true(option != nullptr);
    if (strcmp(option, "--no-setarch") == 0) {
        arguments->options.engine.setarch = false;
    } else if (strcmp(option, "--no-rerun") == 0) {
        arguments->fuzz.rerun_every = 0;
    } else if (strcmp(option, "--record") == 0) {
        arguments->fuzz.record = true;
    } else if (strcmp(option, "-v") == 0) {
        arguments->options.verbose = true;
    } else {
        return false;
    }
    return true;
}

// Applies `option`, whose value is `value` (null if the command line ended).
// Returns how many command-line words it used: 1 for a flag, 2 with a value;
// an unknown option, or one missing its value, is a usage error.
static int32_t option_parse(arguments_t *arguments, const char *option, const char *value) {
    assert_true(arguments != nullptr);
    assert_true(option != nullptr);
    if (option_flag_parse(arguments, option)) {
        return 1;
    }
    if (option_path_parse(arguments, option, value) ||
        option_number_parse(arguments, option, value)) {
        return 2;
    }
    usage();
}

static int32_t mode_run(const arguments_t &arguments, const char *path) {
    assert_true(path != nullptr);
    assert_true(path[0] != 0);
    scenario_t *scenario = static_cast<scenario_t *>(allocate_zeroed(sizeof(scenario_t)));
    world_t *world = static_cast<world_t *>(allocate_zeroed(sizeof(world_t)));
    scenario_parse(scenario, path);
    if (arguments.have_seed) {
        scenario->seed = arguments.seed;
    }
    world->init(scenario, arguments.options);
    world->run();
    result_print(*scenario, world->result);
    world->deinit();
    assert_true(world->result.failures_count <= WORLD_FAILURES_MAX);
    return world->result.failures_count == 0 ? 0 : 1;
}

// The scenario limits hold for generated cases up to FUZZ_SECONDS_MAX.
static void seconds_check(double seconds) {
    if (seconds > FUZZ_SECONDS_MAX) {
        die("--time is at most %g seconds", FUZZ_SECONDS_MAX);
    }
}

// Prints the scenario that a fuzz seed runs.
static int32_t mode_gen(const arguments_t &arguments, const char *target) {
    assert_true(target != nullptr);
    assert_true(target[0] != 0);
    fuzz_target_t fuzz_target = strcmp(target, "nq") == 0 ? fuzz_target_t::nq : fuzz_target_t::qw;
    seconds_check(arguments.fuzz.seconds);
    scenario_t *scenario = static_cast<scenario_t *>(allocate_zeroed(sizeof(scenario_t)));
    scenario_generate(
        scenario, fuzz_target, arguments.have_seed ? arguments.seed : 1, arguments.fuzz.seconds
    );
    assert_true(scenario->actions_count <= SCENARIO_ACTIONS_MAX);
    scenario_write(*scenario, stdout);
    return 0;
}

static int32_t mode_fuzz(arguments_t *arguments, const char *target) {
    assert_true(arguments != nullptr);
    assert_true(target != nullptr);
    if (strcmp(target, "qw") == 0) {
        arguments->fuzz.target = fuzz_target_t::qw;
    } else if (strcmp(target, "nq") == 0) {
        arguments->fuzz.target = fuzz_target_t::nq;
    } else {
        usage();
    }
    seconds_check(arguments->fuzz.seconds);
    assert_true(arguments->fuzz.rerun_every >= 0);
    arguments->fuzz.first_seed = arguments->have_seed ? arguments->seed : 1;
    return fuzz_run(arguments->fuzz, arguments->options);
}

// The defaults every option overrides.
static void arguments_defaults(arguments_t *arguments) {
    assert_true(arguments != nullptr);
    // main hands over zero-filled memory
    assert_true(arguments->seed == 0);
    assert_true(!arguments->have_seed);
    arguments->options.init();
    arguments->options.engine.binary_directory.assign_text("build");
    arguments->options.engine.data_directory.assign_text("id1");
    arguments->options.engine.qwprogs.assign_text("qw-qc/qwprogs.dat");
    arguments->options.engine.output_directory.assign_text("build/eqsim-out");
    const char *display = getenv("DISPLAY");
    if (display != nullptr) {
        argument_copy(&arguments->options.engine.display, display);
    }
    arguments->fuzz.init();
    arguments->have_seed = false;
    arguments->seed = 0;
}

// argc and argv are the C++ entry point's own parameters: a pointer to
// pointers by definition, and the only place that sees them; everything
// below takes single strings.
int main(int argc, char **argv) {
    if (argc < 3) {
        usage();
    }
    assert_true(argv != nullptr);
    assert_true(argv[1] != nullptr);
    assert_true(argv[2] != nullptr);
    const char *mode = argv[1];
    const char *target = argv[2];

    arguments_t *arguments = static_cast<arguments_t *>(allocate_zeroed(sizeof(arguments_t)));
    arguments_defaults(arguments);

    for (int32_t index = 3; index < argc;) {
        const char *value = index + 1 < argc ? argv[index + 1] : nullptr;
        index += option_parse(arguments, argv[index], value);
    }

    if (strcmp(mode, "run") == 0) {
        return mode_run(*arguments, target);
    }
    if (strcmp(mode, "gen") == 0) {
        return mode_gen(*arguments, target);
    }
    if (strcmp(mode, "fuzz") == 0) {
        return mode_fuzz(arguments, target);
    }
    usage();
}
