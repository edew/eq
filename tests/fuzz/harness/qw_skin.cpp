/*
qw_skin.cpp -- libFuzzer harness: a PCX file loaded as a player skin by
skin_cache (see qwcl_harness.h).
*/

#include <string.h>

#include "qwcl_harness.h"

constexpr int32_t OPERATION_SKIN = QWCL_OPERATION_HARNESS_FIRST;

void qwcl_harness_operation_run(int32_t operation, void *argument) {
    simulator_assert(operation == OPERATION_SKIN);
    simulator_assert(argument != nullptr);
    // the harness looks only for crashes; the pixels are not needed.
    (void)skin_cache(static_cast<skin_t *>(argument));
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static skin_t skin;

    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    qwcl_initialize_once();
    fuzz_file_write("qw/skins/fuzz.pcx", data, size);
    memset(&skin, 0, sizeof(skin));
    memcpy(skin.name, "fuzz", sizeof("fuzz"));
    (void)qwcl_call(OPERATION_SKIN, &skin);
    if (cache_check(&skin.cache)) {
        cache_free(&skin.cache);
    }
    qwcl_flush();
    return 0;
}
