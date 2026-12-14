/*
nq_pak.cpp -- libFuzzer harness: a pack file loaded by pack_file_load, files
read back (see nq_harness.h).
*/

#include "nq_harness.h"

constexpr int32_t OPERATION_LOAD = NQ_OPERATION_HARNESS_FIRST;
constexpr int32_t FILES_READ_MAX = 16;

static pack_archive_t *volatile loaded;
static search_path_t *volatile saved_paths;

void nq_harness_operation_run(int32_t operation, void * /* argument */) {
    static search_path_t search;
    char name[QUAKE_PATH_MAX];

    simulator_assert(operation == OPERATION_LOAD);
    simulator_assert(loaded == nullptr);
    loaded = pack_file_load(fuzz_base_directory_path("fuzz.pak"));
    if (loaded == nullptr) {
        return;
    }
    memset(&search, 0, sizeof(search));
    search.pack = loaded;
    search.next = file_search_paths;
    saved_paths = file_search_paths;
    file_search_paths = &search;
    for (int32_t i = 0; i < loaded->files_count && i < FILES_READ_MAX; i++) {
        const int32_t mark = hunk_low_mark();
        string_copy_limited(name, loaded->files[i].name, sizeof(name) - 1);
        name[sizeof(name) - 1] = 0;
        (void)file_hunk_load(name);
        hunk_low_mark_free_to(mark);
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    fuzz_file_write("fuzz.pak", data, size);
    const int32_t mark = hunk_low_mark();
    loaded = nullptr;
    saved_paths = nullptr;
    (void)nq_call(OPERATION_LOAD, nullptr);
    if (saved_paths != nullptr) {
        file_search_paths = saved_paths;
    }
    if (loaded != nullptr) {
        system_file_close(loaded->handle);
    }
    hunk_low_mark_free_to(mark);
    nq_flush();
    return 0;
}
