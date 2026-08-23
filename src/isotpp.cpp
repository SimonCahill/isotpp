#include "isotpp/isotpp.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace isotpp {

namespace {
// Block size zero in a received flow-control frame means no further FC pause.
const std::uint32_t UnlimitedBlockSize = std::numeric_limits<std::uint32_t>::max();
}

IsoTpp::IsoTpp()
    : m_keepPollerAlive(false),
      m_canId(),
      m_activeSendId(),
      m_pollInterval(1),
      m_maxReceiveSize(4095U),
      m_receiveExpectedSize(0),
      m_receiveFrameDataLength(8U),
      m_sendOffset(0),
      m_sendSequence(1),
      m_receiveSequence(1),
      m_sendBlockRemaining(0),
      m_receiveBlockRemaining(0),
      m_waitFrameCount(0),
      m_configuredBlockSize(8),
      m_maxWaitFrames(1),
      m_txDataLength(8U),
      m_canFdPadding(0xCCU),
      m_canFd(false),
      m_configuredSeparationTimeUs(0),
      m_responseTimeoutUs(100000U),
      m_sendDeadlineUs(0),
      m_receiveDeadlineUs(0),
      m_nextConsecutiveFrameUs(0),
      m_sendSeparationTimeUs(0),
      m_sendState(SendState::IDLE),
      m_receiveState(ReceiveState::IDLE),
      m_lastSendResult(ReturnValue::SUCCESS),
      m_lastReceiveResult(ReturnValue::NO_DATA) {}

IsoTpp::IsoTppFactory& IsoTpp::IsoTppFactory::setCanFd(std::uint8_t txDataLength) {
    if (txDataLength < 8U || !IsoTpp::isValidCanFdDataLength(txDataLength))
        throw std::invalid_argument("CAN FD TX data length must be 8, 12, 16, 20, 24, 32, 48, or 64");
    m_instance->m_canFd = true;
    m_instance->m_txDataLength = txDataLength;
    return *this;
}

IsoTpp::~IsoTpp() { stopPolling(); }

std::uint64_t IsoTpp::nowUs() const {
    if (m_getSysTickCallback) return m_getSysTickCallback();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

void IsoTpp::log(const std::string& message) const {
    if (!m_logCallback) return;
    try { m_logCallback(message); } catch (...) {}
}

ReturnValue IsoTpp::sendRaw(CanId id, const buf_t& frame) {
    if (!m_sendCanCallback) {
        log("No CAN transmit callback has been configured");
        return ReturnValue::ERROR;
    }
    try {
        return m_sendCanCallback(id, frame) ? ReturnValue::SUCCESS : ReturnValue::ERROR;
    } catch (...) {
        log("The CAN transmit callback threw an exception");
        return ReturnValue::ERROR;
    }
}

std::uint8_t IsoTpp::encodeSeparationTime(std::uint32_t microseconds) {
    // ISO 15765-2 represents 100..900 us as 0xF1..0xF9 and otherwise uses ms.
    if (microseconds >= 100U && microseconds <= 900U && microseconds % 100U == 0)
        return static_cast<std::uint8_t>(0xF0U + microseconds / 100U);
    if (microseconds <= 127000U)
        return static_cast<std::uint8_t>((microseconds + 999U) / 1000U);
    return 0x7FU;
}

std::uint32_t IsoTpp::decodeSeparationTime(std::uint8_t encoded) {
    if (encoded <= 0x7FU) return static_cast<std::uint32_t>(encoded) * 1000U;
    if (encoded >= 0xF1U && encoded <= 0xF9U)
        return static_cast<std::uint32_t>(encoded - 0xF0U) * 100U;
    return 0;
}

bool IsoTpp::isValidCanFdDataLength(std::size_t length) {
    return length >= 1U && length <= 8U ? true :
           length == 12U || length == 16U || length == 20U || length == 24U ||
           length == 32U || length == 48U || length == 64U;
}

std::size_t IsoTpp::paddedCanFdDataLength(std::size_t length) {
    static const std::size_t lengths[] = {8U, 12U, 16U, 20U, 24U, 32U, 48U, 64U};
    for (std::size_t value : lengths)
        if (length <= value) return value;
    return 64U; // GCOVR_EXCL_LINE: callers only provide lengths through the CAN FD maximum.
}

std::size_t IsoTpp::maximumSingleFramePayload() const {
    return m_txDataLength <= 8U ? 7U : static_cast<std::size_t>(m_txDataLength) - 2U;
}

void IsoTpp::applyCanFdPadding(buf_t& frame) const {
    if (m_canFd && frame.size() > 8U)
        frame.resize(paddedCanFdDataLength(frame.size()), m_canFdPadding);
}

ReturnValue IsoTpp::sendFlowControlFrame(FlowControlFlag flag, std::uint8_t blockSize,
                                         std::uint32_t separationTimeUs) {
    buf_t frame(3U, 0);
    frame[0] = static_cast<std::uint8_t>(0x30U | static_cast<std::uint8_t>(flag));
    frame[1] = blockSize;
    frame[2] = encodeSeparationTime(separationTimeUs);
    return sendRaw(m_canId, frame);
}

ReturnValue IsoTpp::sendSingleFrame(const buf_t& payload, CanId id) {
    const bool escapedLength = payload.size() > 7U;
    const std::size_t payloadOffset = escapedLength ? 2U : 1U;
    buf_t frame(payload.size() + payloadOffset, 0);
    if (escapedLength)
        frame[1] = static_cast<std::uint8_t>(payload.size());
    else
        frame[0] = static_cast<std::uint8_t>(payload.size());
    std::copy(payload.begin(), payload.end(), frame.begin() + static_cast<buf_t::difference_type>(payloadOffset));
    applyCanFdPadding(frame);
    return sendRaw(id, frame);
}

ReturnValue IsoTpp::sendFirstFrame(CanId id) {
    buf_t frame(m_txDataLength, 0);
    const std::size_t size = m_sendBuffer.size();
    std::size_t payloadOffset;
    if (size <= 4095U) {
        // Conventional first frame: 12-bit total payload length and six bytes.
        frame[0] = static_cast<std::uint8_t>(0x10U | ((size >> 8U) & 0x0FU));
        frame[1] = static_cast<std::uint8_t>(size & 0xFFU);
        payloadOffset = 2U;
    } else {
        // ISO 15765-2:2016 escape: zero 12-bit length, 32-bit length, two bytes.
        // Constructing a vector beyond 4 GiB is not a practical unit-test path.
        if (size > std::numeric_limits<std::uint32_t>::max()) return ReturnValue::OVERFLOW_OCCURRED; // GCOVR_EXCL_BR_LINE
        const std::uint32_t length = static_cast<std::uint32_t>(size);
        frame[0] = 0x10U;
        frame[1] = 0;
        frame[2] = static_cast<std::uint8_t>(length >> 24U);
        frame[3] = static_cast<std::uint8_t>(length >> 16U);
        frame[4] = static_cast<std::uint8_t>(length >> 8U);
        frame[5] = static_cast<std::uint8_t>(length);
        payloadOffset = 6U;
    }
    const std::size_t count = std::min(size, frame.size() - payloadOffset);
    std::copy_n(m_sendBuffer.begin(), count, frame.begin() + static_cast<buf_t::difference_type>(payloadOffset));
    m_sendOffset = count;
    const ReturnValue result = sendRaw(id, frame);
    if (result != ReturnValue::SUCCESS) m_sendOffset = 0;
    return result;
}

ReturnValue IsoTpp::sendConsecutiveFrame() {
    const std::size_t remaining = m_sendBuffer.size() - m_sendOffset;
    const std::size_t count = std::min<std::size_t>(remaining, m_txDataLength - 1U);
    buf_t frame;
    frame.reserve(count + 1U);
    frame.push_back(static_cast<std::uint8_t>(0x20U | m_sendSequence));
    frame.insert(frame.end(),
                 m_sendBuffer.begin() + static_cast<buf_t::difference_type>(m_sendOffset),
                 m_sendBuffer.begin() + static_cast<buf_t::difference_type>(m_sendOffset + count));
    applyCanFdPadding(frame);

    // Publish the next state before calling the driver. This permits a driver
    // or test adapter to deliver the peer's flow control synchronously.
    const std::size_t oldOffset = m_sendOffset;
    const std::uint8_t oldSequence = m_sendSequence;
    const std::uint32_t oldBlockRemaining = m_sendBlockRemaining;
    const SendState oldState = m_sendState;
    m_sendOffset += count;
    m_sendSequence = static_cast<std::uint8_t>((m_sendSequence + 1U) & 0x0FU);
    const bool completed = m_sendOffset >= m_sendBuffer.size();
    if (completed) {
        m_sendState = SendState::IDLE;
    } else if (m_sendBlockRemaining != UnlimitedBlockSize && m_sendBlockRemaining <= 1U) {
        m_sendBlockRemaining = 0;
        m_sendState = SendState::WAIT_FLOW_CONTROL;
        m_sendDeadlineUs = nowUs() + m_responseTimeoutUs;
    } else if (m_sendBlockRemaining != UnlimitedBlockSize) {
        --m_sendBlockRemaining;
    }

    const ReturnValue result = sendRaw(m_activeSendId, frame);
    if (result != ReturnValue::SUCCESS) {
        m_sendOffset = oldOffset;
        m_sendSequence = oldSequence;
        m_sendBlockRemaining = oldBlockRemaining;
        m_sendState = oldState;
        return result;
    }

    if (completed) {
        const std::size_t sentSize = m_sendBuffer.size();
        m_lastSendResult = ReturnValue::SUCCESS;
        m_sendBuffer.clear();
        if (m_transmitCallback) {
            try { m_transmitCallback(sentSize); } catch (...) { log("The transmit callback threw an exception"); }
        }
    }
    return ReturnValue::SUCCESS;
}

ReturnValue IsoTpp::sendCanFrame(const buf_t& payload) { return sendCanFrame(payload, m_canId); }

ReturnValue IsoTpp::sendCanFrame(const buf_t& payload, CanId canId) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (payload.empty()) return ReturnValue::INVALID_LENGTH;
    if (m_sendState == SendState::WAIT_FLOW_CONTROL || m_sendState == SendState::SEND_CONSECUTIVE)
        return ReturnValue::IN_PROGRESS;

    m_lastSendResult = ReturnValue::SUCCESS;
    if (payload.size() <= maximumSingleFramePayload()) {
        const ReturnValue result = sendSingleFrame(payload, canId);
        m_lastSendResult = result;
        if (result == ReturnValue::SUCCESS && m_transmitCallback) {
            try { m_transmitCallback(payload.size()); } catch (...) { log("The transmit callback threw an exception"); }
        }
        return result;
    }

    m_sendBuffer = payload;
    m_activeSendId = canId;
    m_sendOffset = 0;
    m_sendSequence = 1;
    m_sendBlockRemaining = 0;
    m_sendSeparationTimeUs = 0;
    m_waitFrameCount = 0;
    m_sendState = SendState::WAIT_FLOW_CONTROL;
    m_sendDeadlineUs = nowUs() + m_responseTimeoutUs;
    const ReturnValue result = sendFirstFrame(canId);
    if (result != ReturnValue::SUCCESS) {
        m_sendBuffer.clear();
        m_lastSendResult = result;
        m_sendState = SendState::ERROR;
        return result;
    }

    return ReturnValue::SUCCESS;
}

void IsoTpp::completeReceive() {
    m_receiveState = ReceiveState::IDLE;
    m_receiveDeadlineUs = 0;
    m_lastReceiveResult = ReturnValue::SUCCESS;
    m_completedMessages.push_back(m_receiveBuffer);
    if (m_receiveCallback) {
        try { m_receiveCallback(m_receiveBuffer); } catch (...) { log("The receive callback threw an exception"); }
    }
    m_receiveBuffer.clear();
    m_receiveExpectedSize = 0;
    m_receiveFrameDataLength = 8U;
}

void IsoTpp::handleIncomingCanFrame(const buf_t& frame) {
    std::uint16_t ignored = 0;
    (void)handleIncomingCanFrame(frame, ignored);
}

ReturnValue IsoTpp::handleIncomingCanFrame(const buf_t& frame, std::uint16_t& receivedLength) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    receivedLength = 0;
    if (frame.empty() || (!m_canFd && frame.size() > 8U) ||
        (m_canFd && !isValidCanFdDataLength(frame.size())))
        return ReturnValue::INVALID_LENGTH;

    const std::uint8_t type = static_cast<std::uint8_t>(frame[0] >> 4U);
    ReturnValue result = ReturnValue::SUCCESS;
    // Each branch both validates its PCI fields and advances the corresponding
    // half of the endpoint state machine.
    if (type == static_cast<std::uint8_t>(FrameType::SINGLE_FRAME)) {
        const bool escapedLength = frame.size() > 8U;
        const std::size_t offset = escapedLength ? 2U : 1U;
        const std::size_t length = escapedLength ? frame[1] : frame[0] & 0x0FU;
        if ((escapedLength && (frame[0] & 0x0FU) != 0U) || length == 0U ||
            (!escapedLength && length > 7U) || (escapedLength && length <= 7U) ||
            length > frame.size() - offset)
            result = ReturnValue::INVALID_LENGTH;
        else if (length > m_maxReceiveSize)
            result = ReturnValue::BUFFER_FULL;
        else {
            m_receiveState = ReceiveState::IDLE;
            m_receiveBuffer.assign(frame.begin() + static_cast<buf_t::difference_type>(offset),
                                   frame.begin() + static_cast<buf_t::difference_type>(offset + length));
            receivedLength = static_cast<std::uint16_t>(length);
            completeReceive();
        }
    } else if (type == static_cast<std::uint8_t>(FrameType::FIRST_FRAME)) {
        if (frame.size() < 8U) {
            result = ReturnValue::INVALID_LENGTH;
        } else {
            std::uint32_t length = (static_cast<std::uint32_t>(frame[0] & 0x0FU) << 8U) | frame[1];
            std::size_t offset = 2U;
            if (length == 0) {
                length = (static_cast<std::uint32_t>(frame[2]) << 24U) |
                         (static_cast<std::uint32_t>(frame[3]) << 16U) |
                         (static_cast<std::uint32_t>(frame[4]) << 8U) | frame[5];
                offset = 6U;
            }
            const std::size_t singleFrameCapacity = frame.size() <= 8U ? 7U : frame.size() - 2U;
            if (length <= singleFrameCapacity) {
                result = ReturnValue::INVALID_LENGTH;
            } else if (length > m_maxReceiveSize) {
                m_receiveState = ReceiveState::IDLE;
                result = ReturnValue::BUFFER_FULL;
                (void)sendFlowControlFrame(FlowControlFlag::ABORT_TRANSMISSION, 0, 0);
            } else {
                m_receiveExpectedSize = length;
                m_receiveFrameDataLength = frame.size();
                m_receiveBuffer.assign(frame.begin() + static_cast<buf_t::difference_type>(offset), frame.end());
                m_receiveSequence = 1;
                m_receiveBlockRemaining = m_configuredBlockSize;
                m_receiveState = ReceiveState::IN_PROGRESS;
                result = sendFlowControlFrame(FlowControlFlag::CONTINUE, m_configuredBlockSize,
                                              m_configuredSeparationTimeUs);
                if (result == ReturnValue::SUCCESS)
                    m_receiveDeadlineUs = nowUs() + m_responseTimeoutUs;
                else
                    m_receiveState = ReceiveState::IDLE;
            }
        }
    } else if (type == static_cast<std::uint8_t>(FrameType::CONSECUTIVE_FRAME)) {
        if (m_receiveState != ReceiveState::IN_PROGRESS)
            result = ReturnValue::UNEXPECTED_FRAME;
        else if (frame.size() < 2U)
            result = ReturnValue::INVALID_LENGTH;
        else if ((frame[0] & 0x0FU) != m_receiveSequence) {
            m_receiveState = ReceiveState::IDLE;
            result = ReturnValue::UNEXPECTED_FRAME;
        } else {
            const std::size_t remaining = m_receiveExpectedSize - m_receiveBuffer.size();
            const std::size_t count = std::min<std::size_t>(remaining, frame.size() - 1U);
            if (frame.size() > m_receiveFrameDataLength ||
                frame.size() - 1U < std::min<std::size_t>(remaining, m_receiveFrameDataLength - 1U)) {
                m_receiveState = ReceiveState::IDLE;
                result = ReturnValue::INVALID_LENGTH;
            } else {
                m_receiveBuffer.insert(m_receiveBuffer.end(), frame.begin() + 1,
                                       frame.begin() + 1 + static_cast<buf_t::difference_type>(count));
                m_receiveSequence = static_cast<std::uint8_t>((m_receiveSequence + 1U) & 0x0FU);
                m_receiveDeadlineUs = nowUs() + m_responseTimeoutUs;
                if (m_receiveBuffer.size() >= m_receiveExpectedSize) {
                    receivedLength = static_cast<std::uint16_t>(
                        std::min<std::size_t>(m_receiveExpectedSize, std::numeric_limits<std::uint16_t>::max()));
                    completeReceive();
                } else if (m_configuredBlockSize != 0U && --m_receiveBlockRemaining == 0U) {
                    m_receiveBlockRemaining = m_configuredBlockSize;
                    result = sendFlowControlFrame(FlowControlFlag::CONTINUE, m_configuredBlockSize,
                                                  m_configuredSeparationTimeUs);
                }
            }
        }
    } else if (type == static_cast<std::uint8_t>(FrameType::FLOW_CONTROL_FRAME)) {
        if (frame.size() < 3U) {
            result = ReturnValue::INVALID_LENGTH;
        } else if (m_sendState != SendState::WAIT_FLOW_CONTROL) {
            result = ReturnValue::UNEXPECTED_FRAME;
        } else {
            const std::uint8_t status = frame[0] & 0x0FU;
            m_sendDeadlineUs = nowUs() + m_responseTimeoutUs;
            if (status == static_cast<std::uint8_t>(FlowControlFlag::ABORT_TRANSMISSION)) {
                m_sendState = SendState::ERROR;
                m_sendBuffer.clear();
                result = ReturnValue::OVERFLOW_OCCURRED;
            } else if (status == static_cast<std::uint8_t>(FlowControlFlag::WAIT)) {
                if (++m_waitFrameCount > m_maxWaitFrames) {
                    m_sendState = SendState::ERROR;
                    m_sendBuffer.clear();
                    result = ReturnValue::TIMEOUT_OCCURRED;
                }
            } else if (status == static_cast<std::uint8_t>(FlowControlFlag::CONTINUE)) {
                m_sendBlockRemaining = frame[1] == 0 ? UnlimitedBlockSize : frame[1];
                m_sendSeparationTimeUs = decodeSeparationTime(frame[2]);
                m_waitFrameCount = 0;
                m_nextConsecutiveFrameUs = nowUs();
                m_sendState = SendState::SEND_CONSECUTIVE;
            } else {
                m_sendState = SendState::ERROR;
                m_sendBuffer.clear();
                result = ReturnValue::INVALID_FLOW_STATUS;
            }
        }
    } else {
        result = ReturnValue::UNEXPECTED_FRAME;
    }

    if (type == static_cast<std::uint8_t>(FrameType::FLOW_CONTROL_FRAME)) m_lastSendResult = result;
    else m_lastReceiveResult = result;
    return result;
}

void IsoTpp::poll() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const std::uint64_t current = nowUs();
    if (m_sendState == SendState::SEND_CONSECUTIVE && current >= m_nextConsecutiveFrameUs) {
        const ReturnValue result = sendConsecutiveFrame();
        if (result != ReturnValue::SUCCESS) {
            m_lastSendResult = result;
            m_sendState = SendState::ERROR;
        } else if (m_sendState == SendState::SEND_CONSECUTIVE) {
            m_nextConsecutiveFrameUs = current + m_sendSeparationTimeUs;
        }
    } else if (m_sendState == SendState::WAIT_FLOW_CONTROL && current >= m_sendDeadlineUs) {
        m_lastSendResult = ReturnValue::TIMEOUT_OCCURRED;
        m_sendState = SendState::ERROR;
        m_sendBuffer.clear();
    }

    if (m_receiveState == ReceiveState::IN_PROGRESS && current >= m_receiveDeadlineUs) {
        m_lastReceiveResult = ReturnValue::TIMEOUT_OCCURRED;
        m_receiveState = ReceiveState::IDLE;
        m_receiveBuffer.clear();
        m_receiveExpectedSize = 0;
        m_receiveFrameDataLength = 8U;
    }
}

void IsoTpp::startPolling(const std::chrono::milliseconds& interval) {
    stopPolling();
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        m_pollInterval = interval.count() > 0 ? interval : std::chrono::milliseconds(1);
        m_keepPollerAlive.store(true);
    }
    m_poller = std::thread([this]() {
        while (m_keepPollerAlive.load()) {
            poll();
            std::this_thread::sleep_for(m_pollInterval);
        }
    });
}

void IsoTpp::stopPolling() {
    m_keepPollerAlive.store(false);
    if (m_poller.joinable()) {
        if (m_poller.get_id() == std::this_thread::get_id()) m_poller.detach();
        else m_poller.join();
    }
}

ReturnValue IsoTpp::receive(buf_t& payload) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (m_completedMessages.empty()) return ReturnValue::NO_DATA;
    payload = m_completedMessages.front();
    m_completedMessages.pop_front();
    return ReturnValue::SUCCESS;
}

bool IsoTpp::hasReceivedData() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return !m_completedMessages.empty();
}

bool IsoTpp::isTransmissionInProgress() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_sendState == SendState::WAIT_FLOW_CONTROL || m_sendState == SendState::SEND_CONSECUTIVE;
}

ReturnValue IsoTpp::lastTransmissionResult() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_lastSendResult;
}

ReturnValue IsoTpp::lastReceiveResult() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_lastReceiveResult;
}

} // namespace isotpp
