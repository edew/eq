/*
frame_capture.h -- capture of rendered GL frames for golden tests.

    -framelog FILE              one line per rendered frame:
                                "<frame> <host_frame_count> <hash>"
    -framedump DIR FIRST LAST   also write frames FIRST..LAST as DIR/NNNNNN.ppm
    -simframes                  under the simulator, report each frame's hash

The hash is FNV-1a (64-bit) over the RGB pixels taken 32 bits at a time.
*/

#ifndef FRAME_CAPTURE_H
#define FRAME_CAPTURE_H

#include <stdint.h>

void frame_capture_initialize(
    int32_t argument_count, const char **argument_values, int32_t width, int32_t height
);
void frame_capture_take(int32_t host_frame_count); /* call before swapping */
void frame_capture_shutdown(void);

#endif
