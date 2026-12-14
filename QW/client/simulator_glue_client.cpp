/*
simulator_glue_client.cpp -- the parts of simulator_glue.cpp that differ in glqwcl
*/

#include "quake_definitions.h"
#include "simulator_glue.h"

void simulator_glue_event_apply(const simulator_event_t *event) {
    assert_true(event != nullptr);
    assert_true(simulator_active);
    switch (event->kind) {
        case SIMULATOR_EVENT_KEY:
            if (event->operand_first >= 0 && event->operand_first < 256) {
                key_event(event->operand_first, event->operand_second != 0);
            }
            break;
        case SIMULATOR_EVENT_MOUSE:
            input_mouse_simulate(event->operand_first, event->operand_second);
            break;
        default:
            break;
    }
}

void simulator_glue_probe_fill(simulator_probe_t *probe) {
    assert_true(probe != nullptr);
    assert_true(
        client_static.state >= CLIENT_CONNECTION_STATE_DISCONNECTED &&
        client_static.state <= CLIENT_CONNECTION_STATE_ACTIVE
    );
    probe->program = SIMULATOR_PROGRAM_QWCL;
    probe->host_frames = host_frame_count;
    probe->client_connection_state = client_static.state;
    probe->client_signon = client_state.valid_sequence != 0 ? 1 : 0;
    probe->client_time = static_cast<float>(real_time);
    for (int32_t i = 0; i < 3; i++) {
        probe->origin[i] = client_state.simulated_origin[i];
        probe->angles[i] = client_state.view_angles[i];
    }
    assert_true(real_time >= 0.0);
    probe->health = client_state.stats[STATISTIC_HEALTH];
}

void simulator_glue_frame_run(float time_step) {
    assert_true(time_step >= 0.0F);
    assert_true(simulator_active);
    host_frame(time_step);
}
