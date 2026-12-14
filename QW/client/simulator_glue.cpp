/*
simulator_glue.c -- QuakeWorld under the simulator (see sim/simulator_protocol.h).

Built into both qwsv and glqwcl; simulator_glue_client.cpp and simulator_glue_server.cpp hold what differs. Each FRAME message is one
server_frame / host_frame with the given time step, after its events (console
text; for the client also keys and mouse) are applied. Packets are
exchanged through network_udp.cpp.
*/

#include "quakeworld_shared_definitions.h"
#include "simulator_glue.h"
#include "loop_bound.h"

// events the simulator can queue in the frame it drives
constexpr int32_t EVENTS_PER_FRAME_MAX = 65536;

static int32_t simulator_frames_count;

static void simulator_events_apply(void) {
    assert_true(simulator_events_count() >= 0);
    assert_true(simulator_active);

    for (int32_t i = 0; i < loop_bound_check(simulator_events_count(), EVENTS_PER_FRAME_MAX); i++) {
        const simulator_event_t *event = simulator_event(i);
        assert_true(event != nullptr);
        switch (event->kind) {
            case SIMULATOR_EVENT_TEXT:
                command_buffer_text_add(event->text);
                break;
            default:
                simulator_glue_event_apply(event);
                break;
        }
    }
}

static void simulator_probe_sample(void) {
    assert_true(simulator_active);
    assert_true(simulator_frames_count >= 0);
    simulator_probe_t probe;

    memory_set(&probe, 0, sizeof(probe));
    probe.host_frames = simulator_frames_count;
    simulator_glue_probe_fill(&probe);
    simulator_probe_add(&probe);
}

static int32_t pumped_this_frame;
static int32_t input_main_loop; // harnesses call host_frame without simulator_main_loop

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
    assert_true(simulator_active);
    assert_true(simulator_frames_count >= 0);

    input_main_loop = 1;

    simulator_reply_send(); // everything printed during initialisation

    // unbounded: the process main loop; it runs until the simulator ends the
    // session (simulator_frame_read returns a negative time and the engine quits)
    for (;;) {
        double delta_time = simulator_frame_read();
        if (delta_time < 0) {
            system_quit();
        }
        simulator_events_apply();
        pumped_this_frame = 0;
        simulator_glue_frame_run(static_cast<float>(delta_time));
        simulator_frames_count++;
        simulator_probe_sample();
        simulator_reply_send();
    }
}
