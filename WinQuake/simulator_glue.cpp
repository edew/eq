/*
simulator_glue.cpp -- NetQuake under the simulator (see sim/simulator_protocol.h).

The simulator owns time and input: each FRAME message is one host_frame with
the given time step, after its key, mouse and console events are applied.
*/

#include "quake_definitions.h"
#include "simulator_link.h"

static void simulator_events_apply(void) {
    const int32_t events_count = simulator_events_count();
    assert_true(events_count >= 0);
    assert_true(events_count <= SIMULATOR_EVENTS_MAX);
    for (int32_t i = 0; i < events_count; i++) {
        const simulator_event_t *event = simulator_event(i);
        assert_true(event != nullptr);
        switch (event->kind) {
            case SIMULATOR_EVENT_KEY:
                if (event->operand_first >= 0 && event->operand_first < 256) {
                    key_event(event->operand_first, event->operand_second != 0);
                    if (host_error_state.pending) {
                        return;
                    }
                }
                break;
            case SIMULATOR_EVENT_MOUSE:
                input_mouse_simulate(event->operand_first, event->operand_second);
                break;
            case SIMULATOR_EVENT_TEXT:
                command_buffer_text_add(event->text);
                break;
            default:
                break;
        }
    }
}

static void simulator_probe_sample(void) {
    simulator_probe_t value;
    (void)memset(&value, 0, sizeof(value)); // the result is the destination pointer
    value.program = SIMULATOR_PROGRAM_NQ;
    value.host_frames = host_frame_count;
    value.client_connection_state = client_static.state;
    value.client_signon = client_static.signon;
    value.client_time = static_cast<float>(client_state.time);
    assert_true(server_static.clients_max >= 0);
    assert_true(server_static.clients_max <= SCOREBOARD_MAX);
    if (client_state.view_entity > 0 && client_state.view_entity < EDICTS_MAX) {
        for (int32_t i = 0; i < 3; i++) {
            assert_true(client_state.view_entity >= 0);
            assert_true(client_state.view_entity < array_count(client_entities));
            value.origin[i] = client_entities[client_state.view_entity].origin[i];
        }
    }
    for (int32_t i = 0; i < 3; i++) {
        value.angles[i] = client_state.view_angles[i];
    }
    assert_true(STATISTIC_HEALTH >= 0);
    assert_true(STATISTIC_HEALTH < array_count(client_state.stats));
    value.health = client_state.stats[STATISTIC_HEALTH];
    value.server_active = server.active ? 1 : 0;
    if (server.active) {
        for (int32_t i = 0; i < server_static.clients_max; i++) {
            if (server_static.clients[i].active) {
                value.server_clients++;
            }
        }
        value.server_edicts_count = server.edicts_count;
        value.server_time = static_cast<float>(server.time);
    }
    simulator_probe_add(&value);
}

static int32_t pumped_this_frame;
static int32_t input_main_loop;        // harnesses call host_frame without simulator_main_loop
static int32_t simulator_frames_count; // frames run, nested ones included

void simulator_input_pump(void) {
    assert_true(pumped_this_frame == 0 || pumped_this_frame == 1);
    assert_true(input_main_loop == 0 || input_main_loop == 1);

    if (!simulator_active || !input_main_loop) {
        return;
    }
    if (!pumped_this_frame) {
        pumped_this_frame = 1; // the frame's own call: input already applied
        return;
    }
    // a modal loop inside this frame: yield to the simulator
    simulator_probe_sample();
    simulator_reply_send();
    double delta_time = simulator_frame_read();
    if (delta_time < 0) {
        system_quit();
    }
    simulator_frames_count++;
    simulator_events_apply();
}

void simulator_main_loop(void) {
    assert_true(input_main_loop == 0);
    assert_true(simulator_frames_count >= 0);

    input_main_loop = 1;

    simulator_reply_send(); // everything host_initialize printed

    // unbounded: the simulator's outermost loop. It runs one host_frame per
    // FRAME message and leaves through system_quit when the simulator hangs up.
    for (;;) {
        double delta_time = simulator_frame_read();
        if (delta_time < 0) {
            system_quit();
        }
        simulator_events_apply();
        pumped_this_frame = 0;
        host_frame(static_cast<float>(delta_time));
        simulator_probe_sample();
        simulator_reply_send();
    }
}
