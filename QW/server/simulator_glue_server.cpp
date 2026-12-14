/*
simulator_glue_server.cpp -- the parts of simulator_glue.cpp that differ in qwsv
*/

#include "quakeworld_server_definitions.h"
#include "simulator_glue.h"

void simulator_glue_event_apply(const simulator_event_t *event) {
    assert_true(event != nullptr);
    (void)event; // the server has no keys or mouse
}

void simulator_glue_probe_fill(simulator_probe_t *probe) {
    assert_true(probe != nullptr);
    probe->program = SIMULATOR_PROGRAM_QWSV;
    probe->server_active = (server.state != SERVER_STATE_DEAD) ? 1 : 0;
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        if (server_static.clients[i].state != CLIENT_SLOT_FREE) {
            probe->server_clients++;
        }
    }
    probe->server_edicts_count = server.edicts_count;
    assert_true(probe->server_clients >= 0 && probe->server_clients <= CLIENTS_MAX);
    assert_true(server.edicts_count >= 0 && server.edicts_count <= EDICTS_MAX);
    probe->server_time = static_cast<float>(server.time);
}

void simulator_glue_frame_run(float time_step) {
    assert_true(time_step >= 0.0F);
    assert_true(server.edicts_count >= 0 && server.edicts_count <= EDICTS_MAX);
    server_frame(time_step);
}
