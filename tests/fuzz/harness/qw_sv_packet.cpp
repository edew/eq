/*
qw_sv_packet.cpp -- libFuzzer harness on the QuakeWorld server (QW/server).

  qw_sv_packet   UDP packets to qwsv on start.bsp: (u8 source, u16 length,
                 bytes)*, from one of four client addresses, a server frame
                 after each. Connectionless packets (getchallenge, connect,
                 status, rcon, ...), the network channel and
                 server_client_message_execute.

The challenge for each of the four addresses is fixed at 1000 + index, so
a connect packet in the corpus stays valid (tests/fuzz/make_corpus.py).
Clients are dropped after each input. See fuzz.h for how errors are
handled.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuzz.h"
#include "quakeworld_server_definitions.h"
#include "simulator_link.h"

constexpr int32_t CLIENT_ADDRESSES_COUNT = 4;
constexpr int32_t MEMORY_BYTES = 32 * 1024 * 1024;
constexpr int32_t OPERATION_FRAME = 1;
constexpr int32_t OPERATION_MAP = 2;
constexpr int32_t OPERATION_DROP = 3;
constexpr int32_t DRAIN_FRAMES = 3;

void fuzz_operation_run(int32_t operation, void *argument) {
    simulator_assert(operation >= OPERATION_FRAME && operation <= OPERATION_DROP);
    switch (operation) {
        case OPERATION_FRAME:
            simulator_assert(argument != nullptr);
            server_frame(*static_cast<float *>(argument));
            break;
        case OPERATION_MAP:
            command_string_execute("map start");
            break;
        case OPERATION_DROP:
            simulator_assert(argument != nullptr);
            server_client_drop(static_cast<server_client_t *>(argument));
            break;
        default:
            simulator_assert(operation == OPERATION_FRAME);
            break;
    }
}

static void reply_flush(void) {
    simulator_assert(simulator_active);
    simulator_assert(!fuzz_armed);
    simulator_reply_send();
}

static simulator_address_t client_address(int32_t index) {
    simulator_assert(index >= 0);
    simulator_assert(index < CLIENT_ADDRESSES_COUNT);
    simulator_address_t address;
    memset(&address, 0, sizeof(address));
    address.ip[0] = 10;
    address.ip[1] = 0;
    address.ip[2] = 0;
    address.ip[3] = static_cast<uint8_t>(2 + index);
    address.port = 27001;
    return address;
}

[[nodiscard]] static bool frame_run(float delta_time) {
    simulator_assert(delta_time > 0.0F);
    simulator_assert(!fuzz_armed);
    const bool fatal = fuzz_call(OPERATION_FRAME, &delta_time);
    reply_flush();
    return fatal;
}

/* One challenge per client address, with known values. */
static void challenges_fix(void) {
    static const char get[] = "\xff\xff\xff\xffgetchallenge\n";

    simulator_assert(!fuzz_armed);
    simulator_assert(simulator_active);

    /* a frame each, a second apart: server_connectionless_challenge_get replaces the
    oldest slot, and slots made in the same second (challenge_t.time is
    an int) are equally old */
    for (int32_t i = 0; i < CLIENT_ADDRESSES_COUNT; i++) {
        const simulator_address_t address = client_address(i);
        simulator_packet_inject(&address, get, sizeof(get) - 1);
        (void)frame_run(1.0F);
    }
    for (int32_t j = 0; j < CHALLENGES_MAX; j++) {
        for (int32_t i = 0; i < CLIENT_ADDRESSES_COUNT; i++) {
            const network_address_t *address = &server_static.challenges[j].address;
            if (address->ip[0] == 10 && address->ip[3] == 2 + i) {
                server_static.challenges[j].challenge = 1000 + i;
            }
        }
    }
}

static void initialize_once(void) {
    static bool ready;
    static quake_parameters_t parameters;

    simulator_assert(!fuzz_armed);
    if (ready) {
        return;
    }
    int32_t argument_count = 0;
    const char **arguments = fuzz_arguments_build("10.0.0.1:27500", nullptr, &argument_count);
    simulator_assert(argument_count > 0 && arguments != nullptr);
    simulator_initialize(argument_count, arguments);
    argument_initialize(argument_count, arguments);
    parameters.argument_count = command_line_argument_count;
    parameters.memory_size = MEMORY_BYTES;
    // Startup only: the engine's one memory block, as in the real program.
    parameters.memory_base = malloc(static_cast<size_t>(parameters.memory_size));
    simulator_assert(parameters.memory_base != nullptr);
    parameters.base_directory = fuzz_base_directory();
    server_initialize(&parameters);
    ready = true;
    (void)frame_run(0.1F);
    challenges_fix();
}

/* Injects the input's packets, a server frame after each; true if the server
hit a fatal error (the server would have exited). */
[[nodiscard]] static bool packets_play(fuzz_reader_t *reader) {
    simulator_assert(reader != nullptr);
    simulator_assert(reader->position <= reader->size);
    for (int32_t count = 0; count < FUZZ_PACKETS_MAX; count++) {
        const int32_t source = fuzz_reader_byte_read(reader);
        int32_t length = fuzz_reader_short_read(reader);
        if (source < 0 || length < 0) {
            break;
        }
        if (static_cast<size_t>(length) > reader->size - reader->position) {
            length = static_cast<int32_t>(reader->size - reader->position);
        }
        if (length > MESSAGE_LENGTH_MAX) {
            length = MESSAGE_LENGTH_MAX;
        }
        const simulator_address_t address = client_address(source % CLIENT_ADDRESSES_COUNT);
        simulator_packet_inject(&address, reader->data + reader->position, length);
        reader->position += static_cast<size_t>(length);
        if (frame_run(0.02F)) {
            return true;
        }
    }
    return false;
}

static void clients_drop(void) {
    simulator_assert(!fuzz_armed);
    simulator_assert(fuzz_errors >= 0);
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        if (server_static.clients[i].state != CLIENT_SLOT_FREE &&
            server_static.clients[i].state != CLIENT_SLOT_ZOMBIE) {
            (void)fuzz_call(OPERATION_DROP, &server_static.clients[i]);
        }
    }
    for (int32_t i = 0; i < CLIENTS_MAX; i++) {
        server_static.clients[i].state = CLIENT_SLOT_FREE;
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    fuzz_reader_t reader = {data, size, 0};

    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    initialize_once();
    if (server.state != SERVER_STATE_ACTIVE) {
        (void)fuzz_call(OPERATION_MAP, nullptr);
        reply_flush();
        if (server.state != SERVER_STATE_ACTIVE) {
            return 0;
        }
    }
    (void)packets_play(&reader);
    for (int32_t i = 0; i < DRAIN_FRAMES && server.state == SERVER_STATE_ACTIVE; i++) {
        (void)frame_run(0.02F);
    }
    simulator_packets_clear();
    clients_drop();
    reply_flush();
    if (fuzz_errors != 0) {
        /* after server_error the server state is not to be trusted:
        start again */
        fuzz_errors = 0;
        server.state = SERVER_STATE_DEAD;
    }
    return 0;
}
