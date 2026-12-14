/*
nq_model.cpp -- libFuzzer harness: a model file loaded by model_for_name (see
nq_harness.h).
*/

#include "nq_harness.h"

constexpr int32_t OPERATION_LOAD = NQ_OPERATION_HARNESS_FIRST;

void nq_harness_operation_run(int32_t operation, void *argument) {
    simulator_assert(operation == OPERATION_LOAD);
    simulator_assert(argument != nullptr);
    (void)model_for_name(static_cast<const char *>(argument), true);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    fuzz_file_write("id1/progs/fuzz.mdl", data, size);
    const int32_t mark = hunk_low_mark();
    (void)nq_call(OPERATION_LOAD, const_cast<char *>("progs/fuzz.mdl"));
    model_t *model = model_name_find("progs/fuzz.mdl");
    simulator_assert(model != nullptr);
    /* alias models live in the cache; sprites keep a hunk pointer in
    cache.data, freed below with the hunk */
    if (model->type == MODEL_TYPE_ALIAS && cache_check(&model->cache)) {
        cache_free(&model->cache);
    }
    model->cache.data = nullptr;
    model->need_load = true;
    hunk_low_mark_free_to(mark);
    gl_textures_count = nq_textures_at_init;
    fuzz_file_remove("id1/glquake/fuzz.ms2"); /* alias mesh cache */
    nq_flush();
    return 0;
}
