# API and integration guide

## Endpoint model

`isotpp::IsoTpp` is a bidirectional ISO-TP endpoint. Construct it through
`IsoTpp::IsoTppFactory`; the resulting `std::shared_ptr<IsoTpp>` owns all send,
receive, timeout, and polling state.

The endpoint receives only a CAN data field, not its identifier. The application
must filter and route inbound CAN frames to the correct endpoint. In a typical
request/response setup, create one endpoint per addressing relationship:

- `setCanId()` selects the identifier for ordinary outbound frames and
  flow-control replies generated while receiving;
- `sendCanFrame(payload, canId)` overrides the outbound identifier for that
  transfer only; and
- the CAN adapter selects which inbound identifier(s) are passed to
  `handleIncomingCanFrame()`.

The callback receives the complete SocketCAN-compatible identifier value. Use
`CanId::setExtendedFrame()` when the driver needs the extended-frame-format flag.
On non-Linux platforms, `can_id.hpp` provides the same flag and mask constants
as SocketCAN.

## Configuration

The factory defaults and setters are:

| Setting | Default | Meaning |
| --- | ---: | --- |
| `setCanId(CanId)` | `0` | Normal transmit ID and receive-side flow-control reply ID |
| `setSendCanCallback(sendcancb_t)` | unset | Required platform adapter for writing outgoing CAN data fields |
| `setCanFd(uint8_t)` | disabled | Enables CAN FD and selects TX data length: 8, 12, 16, 20, 24, 32, 48, or 64 |
| `setCanFdPadding(uint8_t)` | `0xCC` | Padding used when CAN FD output must be rounded to a legal DLC length |
| `setGetTickCallback(gettickcb_t)` | steady clock | Monotonic time source returning microseconds |
| `setLogCallback(logcb_t)` | unset | Optional diagnostic sink |
| `setReceiveCallback(receivecb_t)` | unset | Called when a complete payload is reassembled |
| `setTransmitCallback(transmitcb_t)` | unset | Called with the payload length after successful completion |
| `setMaximumReceiveSize(size_t)` | `4095` | Largest accepted inbound payload |
| `setBlockSize(uint8_t)` | `8` | Consecutive frames accepted before another flow-control frame; `0` is unlimited |
| `setSeparationTime(uint32_t)` | `0 µs` | Minimum separation advertised to a sender |
| `setResponseTimeout(milliseconds)` | `100 ms` | Flow-control and consecutive-frame timeout |
| `setMaximumWaitFrames(uint8_t)` | `1` | Peer WAIT frames accepted during an outbound transfer |

`getCanId(CanId)` remains as a deprecated compatibility alias for `setCanId()`.
Calling `setCanFd()` without an argument selects 64 bytes. Invalid transmit data
lengths throw `std::invalid_argument`. Neither CAN FD setting changes classic
behavior unless `setCanFd()` is called.

Separation time is encoded according to ISO-TP: exact values from 100 through
900 microseconds use `0xF1` through `0xF9`; other supported values are rounded up
to milliseconds and capped at 127 milliseconds. Reserved `STmin` values received
from a peer are treated as zero delay.

The default receive limit is 4095 bytes even though the endpoint understands the
32-bit first-frame length escape. Raise `setMaximumReceiveSize()` before receiving
larger messages.

## Sending

```cpp
const isotpp::buf_t payload{0x01, 0x02, 0x03};
const auto result = endpoint->sendCanFrame(payload);
```

Empty payloads are rejected. In classic mode, payloads of 1–7 bytes are written
as a single frame before `sendCanFrame()` returns. In CAN FD mode, payloads up to
`TX_DL - 2` use a single frame; values above seven use the extended `SF_DL`
encoding. Larger payloads begin a segmented transfer:

1. The first frame is sent immediately.
2. The endpoint waits for a flow-control frame from the peer.
3. `poll()` emits at most one due consecutive frame per call and observes the
   peer's block-size and separation-time requirements.
4. Completion is reported by `setTransmitCallback()`, and
   `lastTransmissionResult()` records the final status.

Only one segmented outbound transfer may be active on an endpoint. A new send
returns `IN_PROGRESS` while the previous one is waiting for flow control or
sending consecutive frames.

The CAN send callback must return `true` only when the driver accepts the frame.
On a CAN-FD-configured endpoint it must submit all callbacks as CAN FD, including
short data fields. A missing callback, a `false` result, or an exception becomes
`ReturnValue::ERROR`.

## Receiving

Pass each already-filtered CAN data field to either overload:

```cpp
std::uint16_t completedLength = 0;
const auto result = endpoint->handleIncomingCanFrame(data, completedLength);
```

`data` must not include the CAN identifier, DLC, flags, or timestamp. Classic
endpoints accept 1–8 bytes. CAN FD endpoints also accept 12, 16, 20, 24, 32, 48,
and 64-byte data fields and remove ISO-TP padding from completed payloads.
`completedLength` is zero unless this frame completes a message. It saturates at
65535 for a larger extended-length message.

Complete payloads remain in a FIFO queue even when a receive callback is
installed:

```cpp
isotpp::buf_t payload;
while (endpoint->receive(payload) == isotpp::types::ReturnValue::SUCCESS) {
    // Consume payload.
}
```

Use `hasReceivedData()` as a non-destructive queue check. If an announced
segmented payload exceeds the configured receive maximum, the endpoint returns
`BUFFER_FULL` and attempts to send an overflow/abort flow-control response.

## Polling and time

`poll()` sends at most one due consecutive frame and checks send and receive
deadlines. Call it frequently enough for the required `STmin` and timeout
precision. Alternatively:

```cpp
endpoint->startPolling(std::chrono::milliseconds(1));
// ...
endpoint->stopPolling();
```

Starting polling again stops the previous worker first. A non-positive interval
is normalized to one millisecond. Destruction stops and joins the worker.

The custom tick callback, when supplied, must be monotonic and return
microseconds. It is mainly useful when integrating an existing platform clock or
testing deterministic timing.

## Results

| `ReturnValue` | Meaning |
| --- | --- |
| `SUCCESS` | The operation succeeded or a segmented send started successfully |
| `ERROR` | The CAN adapter was unavailable, rejected a frame, or threw |
| `IN_PROGRESS` | Another segmented outbound transfer is active |
| `OVERFLOW_OCCURRED` | The peer aborted for overflow, or an outbound size cannot be encoded |
| `UNEXPECTED_FRAME` | A frame arrived in the wrong state, with the wrong sequence, or with a reserved PCI type |
| `BUFFER_FULL` | An inbound payload exceeds the configured maximum |
| `TIMEOUT_OCCURRED` | Flow control or a consecutive frame did not arrive in time, or too many WAIT frames arrived |
| `INVALID_LENGTH` | A payload or CAN data field has an invalid or inconsistent length |
| `NO_DATA` | `receive()` found no queued complete payload |
| `INVALID_FLOW_STATUS` | A flow-control frame used a reserved status |

`lastTransmissionResult()` is updated by outbound work and inbound flow-control
frames. `lastReceiveResult()` is updated by inbound single, first, consecutive,
or invalid/reserved frames.

## Callbacks and threading

Public endpoint operations are serialized and may be called from multiple
threads. Callbacks are synchronous: they run on the thread that invoked the
operation, or on the background poller for work completed there. Keep them
short and do not assume a dedicated callback thread.

Exceptions from send, log, receive, and transmit callbacks do not escape the
endpoint. A send callback exception fails the CAN write; exceptions from the
other callbacks are logged when a log callback is available.

## Frame inspection helpers

Include `<isotpp/types/isotp_frames.hpp>` to use validated views:

```cpp
isotpp::types::FirstFrame frame({0x10, 0x14, 0, 1, 2, 3, 4, 5});
const std::uint32_t totalLength = frame.getExtendedDataLength();
const isotpp::types::canf_t firstPayload = frame.getFrameData();
```

`SingleFrame`, `FirstFrame`, `ConsecutiveFrame`, and `FlowControlFrame` validate
classic and CAN FD byte-vector formats. Malformed input throws
`std::invalid_argument` or `std::out_of_range`. `frameTypeOf()` identifies a
valid PCI type. On Linux, conversion to `can_frame` is available for views of
eight bytes or fewer.

These views are optional utilities. `IsoTpp` parses incoming frames directly.

## Current protocol scope

Implemented:

- classic CAN ISO-TP single, first, consecutive, and flow-control frames;
- CAN FD ISO-TP with legal data lengths through 64 bytes and extended single frames;
- 4-bit consecutive-frame sequence rollover;
- receive and transmit block flow control;
- millisecond and 100–900 microsecond `STmin` encodings;
- WAIT and overflow/abort outcomes;
- 12-bit and escaped 32-bit segmented lengths.

Outside the current scope:

- extended and mixed ISO-TP addressing bytes;
- functional-addressing policy;
- CAN sockets, device configuration, inbound ID filtering, and retransmission
  below the callback boundary.
