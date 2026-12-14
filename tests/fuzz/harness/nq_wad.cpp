/*
nq_wad.cpp -- libFuzzer harness: a WAD2 file loaded by wad_file_load (see
nq_harness.h).
*/

#include "nq_harness.h"

constexpr int32_t OPERATION_LOAD = NQ_OPERATION_HARNESS_FIRST;
constexpr int32_t OPERATION_LUMP = NQ_OPERATION_HARNESS_FIRST + 1;
constexpr int32_t LUMP_NAME_BYTES = 16;

/* lumps the engine looks up in gfx.wad (wad_lump_name_get is only ever
called with such literal names) */
static const char LUMP_NAMES[][LUMP_NAME_BYTES] = {
    "conchars",  "backtile",   "ibar",     "sbar",  "scorebar", "num_0",       "anum_minus",
    "num_colon", "disc",       "pause",    "net",   "turtle",   "inv_shotgun", "sb_armor1",
    "face1",     "face_invis", "complete", "inter", "ranking",  "sb_quad"
};

void nq_harness_operation_run(int32_t operation, void *argument) {
    simulator_assert(operation == OPERATION_LOAD || operation == OPERATION_LUMP);
    if (operation == OPERATION_LOAD) {
        wad_file_load("fuzz.wad");
    } else {
        simulator_assert(argument != nullptr);
        (void)wad_lump_name_get(static_cast<const char *>(argument));
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    fuzz_file_write("id1/fuzz.wad", data, size);
    const int saved_lumps_count = wad_lumps_count;
    lump_info_t *const saved_lumps = wad_lumps;
    uint8_t *const saved_base = wad_base;
    const int32_t mark = hunk_low_mark();
    if (nq_call(OPERATION_LOAD, nullptr) == NQ_CALL_OK) {
        for (size_t i = 0; i < sizeof(LUMP_NAMES) / sizeof(LUMP_NAMES[0]); i++) {
            (void)nq_call(OPERATION_LUMP, const_cast<char *>(LUMP_NAMES[i]));
        }
    }
    hunk_low_mark_free_to(mark);
    wad_lumps_count = saved_lumps_count;
    wad_lumps = saved_lumps;
    wad_base = saved_base;
    nq_flush();
    return 0;
}
