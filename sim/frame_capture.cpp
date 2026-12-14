/*
frame_capture.cpp -- capture of rendered GL frames for golden tests (see
frame_capture.h).

The one allocation, the pixel buffer, is made at initialization.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/gl.h>

#include "frame_capture.h"
#include "simulator_link.h"

constexpr int32_t PIXEL_BYTES = 3; // RGB
constexpr int32_t FRAME_DIMENSION_MAX = 16384;
constexpr int32_t PATH_BYTES_MAX = 1024;

static FILE *frame_log_file;
static const char *frame_dump_directory;
static int32_t frame_dump_first;
static int32_t frame_dump_last;
static bool report_hashes;
static int32_t frame_number;
static uint8_t *frame_pixels;
static int32_t frame_width;
static int32_t frame_height;

[[noreturn]] static void frame_capture_fatal(const char *what, const char *detail) {
    char text[512];

    simulator_assert(what != nullptr);
    simulator_assert(detail != nullptr);
    if (snprintf(text, sizeof(text), "framecap: %s %s", what, detail) < 0) {
        text[0] = 0;
    }
    // Best effort: stderr is the only place left to say what went wrong.
    (void)fprintf(stderr, "%s\n", text);
    if (simulator_active) {
        simulator_exit(SIMULATOR_EXIT_SYSTEM_ERROR, 1, text);
    }
    exit(1);
}

static void arguments_parse(int32_t argument_count, const char **argument_values) {
    simulator_assert(argument_count >= 0);
    simulator_assert(argument_values != nullptr);
    for (int32_t i = 1; i < argument_count; i++) {
        const char *argument = argument_values[i];
        if (strcmp(argument, "-framelog") == 0 && i + 1 < argument_count) {
            frame_log_file = fopen(argument_values[i + 1], "w");
            if (frame_log_file == nullptr) {
                frame_capture_fatal("couldn't open -framelog file", argument_values[i + 1]);
            }
        } else if (strcmp(argument, "-framedump") == 0 && i + 3 < argument_count) {
            frame_dump_directory = argument_values[i + 1];
            frame_dump_first = static_cast<int32_t>(strtol(argument_values[i + 2], nullptr, 10));
            frame_dump_last = static_cast<int32_t>(strtol(argument_values[i + 3], nullptr, 10));
        } else if (strcmp(argument, "-simframes") == 0) {
            report_hashes = simulator_active;
        }
    }
}

void frame_capture_initialize(
    int32_t argument_count, const char **argument_values, int32_t width, int32_t height
) {
    simulator_assert(width > 0 && width <= FRAME_DIMENSION_MAX);
    simulator_assert(height > 0 && height <= FRAME_DIMENSION_MAX);
    arguments_parse(argument_count, argument_values);
    if (frame_log_file == nullptr && frame_dump_directory == nullptr && !report_hashes) {
        return;
    }
    frame_width = width;
    frame_height = height;
    // Startup only: the capture buffer is allocated once, before the first frame.
    frame_pixels =
        static_cast<uint8_t *>(malloc(static_cast<size_t>(width * height * PIXEL_BYTES)));
    if (frame_pixels == nullptr) {
        frame_capture_fatal("couldn't allocate the capture buffer", "");
    }
}

[[nodiscard]] static uint64_t frame_capture_hash(const uint8_t *data, int32_t size) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    int32_t i = 0;

    simulator_assert(data != nullptr);
    simulator_assert(size >= 0);
    for (; i + 4 <= size; i += 4) {
        uint32_t word = 0;
        memcpy(&word, data + i, 4);
        hash ^= word;
        hash *= 0x100000001b3ULL;
    }
    for (; i < size; i++) {
        hash ^= data[i];
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

static void frame_capture_dump(void) {
    char name[PATH_BYTES_MAX];

    simulator_assert(frame_dump_directory != nullptr);
    simulator_assert(frame_pixels != nullptr);
    if (snprintf(name, sizeof(name), "%s/%06d.ppm", frame_dump_directory, frame_number) < 0) {
        frame_capture_fatal("couldn't name", frame_dump_directory);
    }
    FILE *file = fopen(name, "wb");
    if (file == nullptr) {
        frame_capture_fatal("couldn't write", name);
    }
    bool failed = fprintf(file, "P6\n%d %d\n255\n", frame_width, frame_height) < 0;
    // GL rows are bottom-up
    for (int32_t row = frame_height - 1; row >= 0; row--) {
        const size_t row_bytes = static_cast<size_t>(frame_width * PIXEL_BYTES);
        failed =
            failed ||
            fwrite(frame_pixels + row * frame_width * PIXEL_BYTES, 1, row_bytes, file) != row_bytes;
    }
    failed = fclose(file) != 0 || failed;
    if (failed) {
        frame_capture_fatal("couldn't write", name);
    }
}

void frame_capture_take(int32_t host_frame_count) {
    if (frame_pixels == nullptr) {
        return;
    }
    simulator_assert(frame_width > 0 && frame_height > 0);
    simulator_assert(frame_number >= 0);

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, frame_width, frame_height, GL_RGB, GL_UNSIGNED_BYTE, frame_pixels);

    if (frame_log_file != nullptr || report_hashes) {
        const uint64_t hash =
            frame_capture_hash(frame_pixels, frame_width * frame_height * PIXEL_BYTES);
        if (frame_log_file != nullptr) {
            const int32_t written = fprintf(
                frame_log_file,
                "%d %d %016llx\n",
                frame_number,
                host_frame_count,
                static_cast<unsigned long long>(hash)
            );
            if (written < 0) {
                frame_capture_fatal("couldn't write", "-framelog file");
            }
        }
        if (report_hashes) {
            simulator_frame_hash_add(static_cast<uint32_t>(frame_number), hash);
        }
    }

    if (frame_dump_directory != nullptr && frame_number >= frame_dump_first &&
        frame_number <= frame_dump_last) {
        frame_capture_dump();
    }

    frame_number++;
}

void frame_capture_shutdown(void) {
    simulator_assert(frame_number >= 0);
    simulator_assert(frame_log_file == nullptr || frame_pixels != nullptr);
    if (frame_log_file != nullptr) {
        if (fclose(frame_log_file) != 0) {
            frame_capture_fatal("couldn't close", "-framelog file");
        }
        frame_log_file = nullptr;
    }
}
