#ifndef ISOTPP_INCLUDE_ISOTPP_HPP
#define ISOTPP_INCLUDE_ISOTPP_HPP

/**
 * @file isotpp.hpp
 * @brief Public API for an ISO 15765-2 transport endpoint over classic CAN or CAN FD.
 *
 * Applications create an endpoint with IsoTpp::IsoTppFactory, pass raw CAN
 * payloads to handleIncomingCanFrame(), and provide a callback which writes
 * outgoing CAN payloads to their driver. CAN identifier filtering and the CAN
 * device itself remain the application's responsibility.
 */

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "types/can_id.hpp"
#include "types/frame_flags.hpp"
#include "types/frame_type.hpp"
#include "types/return_value.hpp"

namespace isotpp {

    using types::CanId;
    using types::FlowControlFlag;
    using types::FrameType;
    using types::ReturnValue;

    using std::deque;
    using std::recursive_mutex;
    using std::shared_ptr;
    using std::string;

    /** Byte buffer used for CAN frames and reassembled application payloads. */
    using buf_t = std::vector<std::uint8_t>;
    /** Optional diagnostic sink. Exceptions thrown by it are ignored. */
    using logcb_t = std::function<void(const std::string&)>;
    /**
     * CAN transmit adapter. The arguments are the CAN identifier and raw CAN
     * data bytes. Return true only when the driver accepted the frame. On an
     * endpoint configured for CAN FD, the adapter must submit every callback as
     * a CAN FD frame, including data fields containing eight bytes or fewer.
     */
    using sendcancb_t = std::function<bool(const CanId&, const buf_t&)>;
    /** Optional monotonic clock returning microseconds. */
    using gettickcb_t = std::function<std::uint64_t()>;
    /** Called synchronously when a complete application payload is reassembled. */
    using receivecb_t = std::function<void(const buf_t&)>;
    /** Called synchronously after a payload has been transmitted successfully. */
    using transmitcb_t = std::function<void(std::size_t)>;

    /**
     * @brief One bidirectional ISO-TP endpoint.
     *
     * Public operations are serialized and may be called from different threads.
     * Transport callbacks execute synchronously on the calling thread (or on the
     * background polling thread). Callback exceptions do not escape this class.
     *
     * An endpoint represents one addressing relationship. The application should
     * route only matching inbound CAN frames to it; IsoTpp does not receive the
     * inbound CAN identifier and therefore cannot filter frames itself.
     */
    class IsoTpp {
        public:
            /** Fluent builder used because IsoTpp has a protected constructor. */
            class IsoTppFactory;

        public: // +++ Constructor / Destructor +++
            IsoTpp(const IsoTpp&) = delete;
            IsoTpp& operator=(const IsoTpp&) = delete;
            virtual ~IsoTpp();

        public: // +++ Polling +++
            /**
             * Sends at most one due consecutive frame and processes send/receive
             * timeouts. Call this frequently unless startPolling() is used.
             */
            void poll();

            /**
             * Starts a worker which calls poll() at @p interval. Starting it again
             * first stops the existing worker. Non-positive intervals become 1 ms.
             */
            void startPolling(const std::chrono::milliseconds& interval);

            /** Stops and joins the background poller. Safe to call repeatedly. */
            void stopPolling();

        public: // +++ Public API +++
            /**
             * Processes one CAN data field.
             * @param frame The data bytes, excluding CAN identifier and metadata.
             * Classic endpoints accept 1..8 bytes; CAN FD endpoints additionally
             * accept the legal CAN FD data lengths through 64 bytes.
             */
            void handleIncomingCanFrame(const buf_t& frame);

            /**
             * Processes one CAN data field and reports protocol errors.
             * @param frame The data bytes, excluding CAN identifier and metadata.
             * @param receivedLength Set to the completed payload length, or zero when
             * this frame did not complete a payload. Values above 65535 are saturated.
             */
            ReturnValue handleIncomingCanFrame(const buf_t& frame, std::uint16_t& receivedLength);

            /**
             * Begins sending an application payload with the configured CAN ID.
             * Payloads up to seven bytes are sent before this call returns. Larger
             * payloads continue through poll() after peer flow control is received.
             */
            ReturnValue sendCanFrame(const buf_t& payload);

            /** As above, using @p canId for every frame in this transfer. */
            ReturnValue sendCanFrame(const buf_t& payload, CanId canId);

            /**
             * Removes the oldest completed payload from the receive queue.
             * @return SUCCESS, or NO_DATA when the queue is empty.
             */
            ReturnValue receive(buf_t& payload);

            /** Returns whether receive() can currently remove a completed payload. */
            bool hasReceivedData() const;

            /** Returns true while waiting for flow control or sending consecutive frames. */
            bool isTransmissionInProgress() const;

            /** Returns the most recent outbound protocol/driver result. */
            ReturnValue lastTransmissionResult() const;

            /** Returns the most recent inbound protocol result. */
            ReturnValue lastReceiveResult() const;

        protected:
            IsoTpp();

        private:
            /** Internal outbound protocol phases. */
            enum class SendState { IDLE, WAIT_FLOW_CONTROL, SEND_CONSECUTIVE, ERROR };
            /** Internal reassembly phases. */
            enum class ReceiveState { IDLE, IN_PROGRESS };

            ReturnValue sendFlowControlFrame(FlowControlFlag flag, std::uint8_t blockSize,
                                             std::uint32_t separationTimeUs);
            ReturnValue sendSingleFrame(const buf_t& payload, CanId id);
            ReturnValue sendFirstFrame(CanId id);
            ReturnValue sendConsecutiveFrame();
            ReturnValue sendRaw(CanId id, const buf_t& frame);
            std::uint64_t nowUs() const;
            void log(const string& message) const;
            void completeReceive();
            static std::uint8_t encodeSeparationTime(std::uint32_t microseconds);
            static std::uint32_t decodeSeparationTime(std::uint8_t encoded);
            static bool isValidCanFdDataLength(std::size_t length);
            static std::size_t paddedCanFdDataLength(std::size_t length);
            std::size_t maximumSingleFramePayload() const;
            void applyCanFdPadding(buf_t& frame) const;

            mutable recursive_mutex m_mutex;
            std::atomic<bool> m_keepPollerAlive;
            std::thread m_poller;

            buf_t m_receiveBuffer;
            buf_t m_sendBuffer;
            deque<buf_t> m_completedMessages;

            CanId m_canId;
            CanId m_activeSendId;
            std::chrono::milliseconds m_pollInterval;

            gettickcb_t m_getSysTickCallback;
            logcb_t m_logCallback;
            sendcancb_t m_sendCanCallback;
            receivecb_t m_receiveCallback;
            transmitcb_t m_transmitCallback;

            std::size_t m_maxReceiveSize;
            std::size_t m_receiveExpectedSize;
            std::size_t m_receiveFrameDataLength;
            std::size_t m_sendOffset;
            std::uint8_t m_sendSequence;
            std::uint8_t m_receiveSequence;
            std::uint32_t m_sendBlockRemaining;
            std::uint8_t m_receiveBlockRemaining;
            std::uint8_t m_waitFrameCount;

            std::uint8_t m_configuredBlockSize;
            std::uint8_t m_maxWaitFrames;
            std::uint8_t m_txDataLength;
            std::uint8_t m_canFdPadding;
            bool m_canFd;
            std::uint32_t m_configuredSeparationTimeUs;
            std::uint64_t m_responseTimeoutUs;
            std::uint64_t m_sendDeadlineUs;
            std::uint64_t m_receiveDeadlineUs;
            std::uint64_t m_nextConsecutiveFrameUs;
            std::uint32_t m_sendSeparationTimeUs;

            SendState m_sendState;
            ReceiveState m_receiveState;
            ReturnValue m_lastSendResult;
            ReturnValue m_lastReceiveResult;
    };

    /**
     * @brief Fluent configuration builder for IsoTpp.
     *
     * Defaults are classic CAN, CAN ID 0, 4095 receive bytes, block size 8,
     * STmin 0, one accepted wait frame, and a 100 ms response timeout. A
     * transmit callback is required before the endpoint can put any frame on
     * the CAN bus.
     */
    class IsoTpp::IsoTppFactory final {
        public: // +++ Constructor / Destructor +++
            /** Creates a builder containing a new endpoint with default settings. */
            IsoTppFactory() : m_instance(new IsoTpp()) {} // GCOVR_EXCL_BR_LINE: allocator failure is not recoverable here.
            IsoTppFactory(const IsoTppFactory&) = delete;
            IsoTppFactory& operator=(const IsoTppFactory&) = delete;

        public: // +++ Public Factory API +++
            /** Sets the normal outgoing CAN ID and the ID used for flow-control replies. */
            IsoTppFactory& setCanId(CanId value) { m_instance->m_canId = value; return *this; }

            /** @deprecated Backwards-compatible alias for setCanId(). */
            IsoTppFactory& getCanId(CanId value) { return setCanId(value); }

            /** Installs the required adapter used to submit CAN frames. */
            IsoTppFactory& setSendCanCallback(sendcancb_t value) { m_instance->m_sendCanCallback = value; return *this; }

            /**
             * Enables CAN FD and selects the fixed outgoing link-layer data
             * length. Valid values are 8, 12, 16, 20, 24, 32, 48, and 64.
             * @throws std::invalid_argument when @p txDataLength is invalid.
             */
            IsoTppFactory& setCanFd(std::uint8_t txDataLength = 64U);

            /** Sets the byte used when CAN FD output must be rounded to a legal DLC. */
            IsoTppFactory& setCanFdPadding(std::uint8_t value) { m_instance->m_canFdPadding = value; return *this; }

            /** Overrides the steady clock; the callback must return monotonic microseconds. */
            IsoTppFactory& setGetTickCallback(gettickcb_t value) { m_instance->m_getSysTickCallback = value; return *this; }

            /** Installs an optional diagnostic callback. */
            IsoTppFactory& setLogCallback(logcb_t value) { m_instance->m_logCallback = value; return *this; }

            /** Installs an optional reassembly-complete callback. Messages remain queued for receive(). */
            IsoTppFactory& setReceiveCallback(receivecb_t value) { m_instance->m_receiveCallback = value; return *this; }

            /** Installs an optional successful-transmission callback receiving the payload size. */
            IsoTppFactory& setTransmitCallback(transmitcb_t value) { m_instance->m_transmitCallback = value; return *this; }

            /** Sets the largest inbound application payload accepted. */
            IsoTppFactory& setMaximumReceiveSize(std::size_t value) { m_instance->m_maxReceiveSize = value; return *this; }

            /** Sets the advertised receive block size; zero permits an unlimited block. */
            IsoTppFactory& setBlockSize(std::uint8_t value) { m_instance->m_configuredBlockSize = value; return *this; }

            /** Sets the minimum consecutive-frame separation advertised to the peer, in microseconds. */
            IsoTppFactory& setSeparationTime(std::uint32_t microseconds) { m_instance->m_configuredSeparationTimeUs = microseconds; return *this; }

            /** Sets the flow-control and consecutive-frame response timeout. */
            IsoTppFactory& setResponseTimeout(std::chrono::milliseconds value) {
                m_instance->m_responseTimeoutUs = static_cast<std::uint64_t>(value.count()) * 1000U;
                return *this;
            }

            /** Sets how many peer WAIT flow-control frames are accepted before aborting. */
            IsoTppFactory& setMaximumWaitFrames(std::uint8_t value) { m_instance->m_maxWaitFrames = value; return *this; }

            /** Returns the configured shared endpoint. */
            shared_ptr<IsoTpp> build() const { return m_instance; }

            /** Convenience conversion equivalent to build(). */
            operator shared_ptr<IsoTpp>() const { return build(); }

        private:
            shared_ptr<IsoTpp> m_instance{};
    };

} // namespace isotpp

#endif
