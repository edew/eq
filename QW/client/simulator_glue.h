// simulator_glue.h -- the parts of simulator_glue.cpp that differ between glqwcl and qwsv.
// simulator_glue_client.cpp defines them for glqwcl and simulator_glue_server.cpp for qwsv;
// the Makefile links one into each program.

#ifndef SIMULATOR_GLUE_H
#define SIMULATOR_GLUE_H

#include "simulator_link.h"

// Applies a simulator event that simulator_glue.cpp does not handle itself: keys and
// mouse motion in glqwcl, nothing in qwsv.
void simulator_glue_event_apply(const simulator_event_t *event);
// Fills in the program-specific fields of the probe sent after each frame.
void simulator_glue_probe_fill(simulator_probe_t *probe);
// Runs one frame of the program: host_frame in glqwcl, server_frame in qwsv.
void simulator_glue_frame_run(float time_step);

#endif // SIMULATOR_GLUE_H
