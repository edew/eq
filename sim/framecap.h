/*
framecap.h -- capture of rendered GL frames for golden tests.

    -framelog FILE              one line per rendered frame:
                                "<frame> <host_framecount> <hash>"
    -framedump DIR FIRST LAST   also write frames FIRST..LAST as DIR/NNNNNN.ppm
    -simframes                  under the simulator, report each frame's hash

The hash is FNV-1a (64-bit) over the RGB pixels taken 32 bits at a time.
*/

#ifndef FRAMECAP_H
#define FRAMECAP_H

void FrameCap_Init (int argc, char **argv, int width, int height);
void FrameCap_Capture (int host_framecount);	/* call before swapping */
void FrameCap_Shutdown (void);

#endif
