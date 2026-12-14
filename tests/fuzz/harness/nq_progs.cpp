/*
nq_progs.cpp -- libFuzzer harness: a progs.dat run by a server on start.bsp
(see nq_harness.h).
*/

#include <string.h>

#include "nq_harness.h"

constexpr int32_t OPERATION_SPAWN = NQ_OPERATION_HARNESS_FIRST;
constexpr int32_t OPERATION_PHYSICS = NQ_OPERATION_HARNESS_FIRST + 1;
constexpr int32_t PHYSICS_FRAMES_MAX = 10;

void nq_harness_operation_run(int32_t operation, void * /* argument */) {
    simulator_assert(operation == OPERATION_SPAWN || operation == OPERATION_PHYSICS);
    simulator_assert(simulator_active);
    if (operation == OPERATION_SPAWN) {
        server_spawn_map("start");
    } else {
        host_frame_time = 0.1;
        server_physics();
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static search_path_t search;

    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    /* progs.dat is looked up by name: a directory searched before the
    paks holds the fuzzed one */
    fuzz_file_write("fuzzprogs/progs.dat", data, size);
    memset(&search, 0, sizeof(search));
    string_copy(search.file_name, fuzz_base_directory_path("fuzzprogs"));
    search_path_t *const saved = file_search_paths;
    search.next = saved;
    file_search_paths = &search;
    int32_t result = nq_call(OPERATION_SPAWN, nullptr);
    file_search_paths = saved;
    for (int32_t i = 0; result == NQ_CALL_OK && server.active && i < PHYSICS_FRAMES_MAX; i++) {
        result = nq_call(OPERATION_PHYSICS, nullptr);
    }
    nq_flush();
    return 0;
}
