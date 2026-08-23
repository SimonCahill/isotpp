# isotpp

`isotpp` is a C++17 implementation of ISO 15765-2 (ISO-TP) over classic CAN and
CAN FD. It provides a platform-independent transport state machine while
leaving CAN I/O, identifier filtering, frame metadata, and device ownership to
the application.

The current implementation is bidirectional and includes:

- single-frame and segmented transmission and reassembly;
- ISO-TP flow control, block sizes, `STmin` pacing, WAIT handling, and timeouts;
- conventional 12-bit lengths and the ISO 15765-2:2016 32-bit first-frame escape;
- manual polling or an optional background polling thread;
- queued receive, receive-complete, transmit-complete, and diagnostic callbacks;
- thread-safe public endpoint operations;
- SocketCAN-compatible CAN identifiers on every supported platform; and
- validated helpers for inspecting raw ISO-TP frames.

Classic CAN remains the default. CAN FD is opt-in and supports fixed transmit
data lengths of 8, 12, 16, 20, 24, 32, 48, or 64 bytes, including the extended
single-frame length encoding. Extended or mixed ISO-TP addressing, CAN device
access, and inbound CAN-ID filtering are not implemented by this library.

## Requirements

- a C++17 compiler;
- CMake 3.16 or newer; and
- a threading implementation supported by CMake's `Threads` package.

CI builds and tests Linux on x86, x86_64, armhf, aarch64, riscv64, and big-endian
s390x, plus 32-bit and 64-bit Windows.

## Build

The default build produces a shared library:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Use `-Disotpp_BUILD_STATIC=ON` for a static library. This repository does not
currently define CMake install or package-export rules; when embedding the
source tree, use `add_subdirectory` and link the `isotpp` target:

```cmake
add_subdirectory(path/to/isotpp)
target_link_libraries(my_application PRIVATE isotpp)
```

## Quick start

An `IsoTpp` object represents one ISO-TP addressing relationship. Configure the
CAN identifier used for normal transmissions and flow-control replies, then
adapt the send callback to your CAN driver:

```cpp
#include <isotpp/isotpp.hpp>

#include <chrono>
#include <cstdint>
#include <iostream>

using isotpp::IsoTpp;
using isotpp::buf_t;
using isotpp::types::CanId;
using isotpp::types::ReturnValue;

bool writeClassicCanFrame(std::uint32_t canId, const std::uint8_t* data,
                          std::size_t size);

int main() {
    auto endpoint = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setSendCanCallback([](const CanId& id, const buf_t& data) {
            return writeClassicCanFrame(static_cast<std::uint32_t>(id),
                                        data.data(), data.size());
        })
        .setReceiveCallback([](const buf_t& payload) {
            std::cout << "received " << payload.size() << " bytes\n";
        })
        .build();

    // Polling drives segmented output and both send and receive timeouts.
    endpoint->startPolling(std::chrono::milliseconds(1));

    const ReturnValue result = endpoint->sendCanFrame({0x22, 0xF1, 0x90});
    if (result != ReturnValue::SUCCESS)
        return 1;

    // In the CAN driver's receive path, first filter on the expected CAN ID.
    // Pass only the 1..8 data bytes, without the CAN ID or driver metadata.
    endpoint->handleIncomingCanFrame({0x03, 0x62, 0xF1, 0x90});

    buf_t payload;
    if (endpoint->receive(payload) == ReturnValue::SUCCESS) {
        // Process the queued, reassembled payload.
    }

    endpoint->stopPolling();
}
```

For an event-loop or embedded integration, call `poll()` frequently instead of
starting the worker thread. A payload of at most seven bytes is transmitted
synchronously. For a larger payload, `sendCanFrame()` sends the first frame and
returns; the transfer completes after peer flow control is delivered through
`handleIncomingCanFrame()` and subsequent `poll()` calls send the consecutive
frames.

`ReturnValue::SUCCESS` from a segmented `sendCanFrame()` therefore means the
transfer started successfully, not that it has finished. Use
`isTransmissionInProgress()`, `lastTransmissionResult()`, or a transmit callback
to observe completion.

## CAN FD

Enable CAN FD per endpoint and select its transmit data length:

```cpp
auto endpoint = IsoTpp::IsoTppFactory()
    .setCanId(CanId(0x700U))
    .setCanFd(64)
    .setCanFdPadding(0xCC)
    .setSendCanCallback([](const CanId& id, const buf_t& data) {
        return writeCanFdFrame(static_cast<std::uint32_t>(id),
                               data.data(), data.size());
    })
    .build();
```

For a CAN-FD-configured endpoint, the adapter must submit every callback as a
CAN FD frame even when `data.size()` is eight or less. The padding byte defaults
to `0xCC` and is used when output above eight bytes must be rounded to a legal
CAN FD data length.

## Documentation

- [API and integration guide](docs/api.md)
- [Building, testing, and coverage](docs/development.md)
- Public headers under [`include/isotpp`](include/isotpp) contain the API-level
  reference comments.

## License

This project is available under the [MIT License](LICENSE).
