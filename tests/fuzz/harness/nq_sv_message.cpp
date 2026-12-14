/*
nq_sv_message.cpp -- libFuzzer harness: client-to-server messages over the
loopback connection (see nq_harness.h).
*/

#include <string.h>

#include "nq_harness.h"

constexpr int32_t OPERATION_SEND = NQ_OPERATION_HARNESS_FIRST;
constexpr int32_t OPERATION_SEND_UNRELIABLE = NQ_OPERATION_HARNESS_FIRST + 1;
constexpr size_t MESSAGE_BYTES_MAX = 1024;

void nq_harness_operation_run(int32_t operation, void *argument) {
    sized_buffer_t *message = static_cast<sized_buffer_t *>(argument);

    simulator_assert(message != nullptr);
    simulator_assert(operation == OPERATION_SEND || operation == OPERATION_SEND_UNRELIABLE);
    if (message->size_current == 0) {
        return;
    }
    if (operation == OPERATION_SEND) {
        if (client_static.network_connection &&
            network_can_send_message(client_static.network_connection)) {
            // the harness only drives the engine; a refused send is not an error here
            (void)network_message_send(client_static.network_connection, message);
        }
    } else if (client_static.network_connection) {
        // an unreliable message that is lost is not retried
        (void)network_unreliable_message_send(client_static.network_connection, message);
    }
}

/* One message from the input: flags, length, bytes. False at the end. */
[[nodiscard]] static bool
message_next(fuzz_reader_t *reader, sized_buffer_t *message, uint8_t *storage, int32_t *flags) {
    simulator_assert(reader != nullptr);
    simulator_assert(message != nullptr);
    *flags = fuzz_reader_byte_read(reader);
    int32_t length = fuzz_reader_short_read(reader);
    if (*flags < 0 || length < 0) {
        return false;
    }
    if (length > static_cast<int32_t>(MESSAGE_BYTES_MAX)) {
        length = static_cast<int32_t>(MESSAGE_BYTES_MAX);
    }
    if (static_cast<size_t>(length) > reader->size - reader->position) {
        length = static_cast<int32_t>(reader->size - reader->position);
    }
    memset(message, 0, sizeof(*message));
    message->data = storage;
    message->size_max = static_cast<int>(MESSAGE_BYTES_MAX);
    memcpy(storage, reader->data + reader->position, static_cast<size_t>(length));
    message->size_current = length;
    reader->position += static_cast<size_t>(length);
    return true;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static uint8_t storage[MESSAGE_BYTES_MAX];
    sized_buffer_t message;
    fuzz_reader_t reader = {data, size, 0};

    simulator_assert(data != nullptr || size == 0);
    simulator_assert(size <= FUZZ_INPUT_BYTES_MAX);
    nq_initialize_once();
    if (!nq_game_start()) {
        return 0;
    }
    for (int32_t count = 0; count < FUZZ_PACKETS_MAX; count++) {
        int32_t flags = 0;
        if (!message_next(&reader, &message, storage, &flags)) {
            break;
        }
        (void)nq_call((flags & 1) != 0 ? OPERATION_SEND : OPERATION_SEND_UNRELIABLE, &message);
        (void)nq_frame(0.05F);
        if (!server.active || client_static.state != CLIENT_CONNECTION_STATE_CONNECTED) {
            break;
        }
    }
    (void)nq_frame(0.05F);
    return 0;
}
