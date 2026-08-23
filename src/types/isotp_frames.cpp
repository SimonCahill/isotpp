#include "isotpp/types/isotp_frames.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace isotpp { namespace types {

namespace {

bool isValidDataLength(std::size_t length) {
    return length >= 1U && length <= 8U ? true :
           length == 12U || length == 16U || length == 20U || length == 24U ||
           length == 32U || length == 48U || length == 64U;
}

// Shared validation for the public typed frame views.
void requireSize(const canf_t& frame, std::size_t minimum, const char* message) {
    // IIsoTpFrame already guarantees the upper bound before this validator runs.
    if (frame.size() < minimum || !isValidDataLength(frame.size())) throw std::invalid_argument(message); // GCOVR_EXCL_BR_LINE: base construction already validates the DLC.
}

void requireType(const canf_t& frame, FrameType expected) {
    if (frameTypeOf(frame) != expected) throw std::invalid_argument("Unexpected ISO-TP frame type");
}

canf_t bytes(const canf_t& frame, std::size_t offset, std::size_t count) {
    count = std::min(count, frame.size() - offset);
    return canf_t(frame.begin() + static_cast<canf_t::difference_type>(offset), frame.begin() + static_cast<canf_t::difference_type>(offset + count));
}

} // namespace

FrameType frameTypeOf(const canf_t& frame) {
    if (frame.empty()) throw std::invalid_argument("An ISO-TP frame cannot be empty");
    const std::uint8_t value = static_cast<std::uint8_t>(frame[0] >> 4U);
    if (value > static_cast<std::uint8_t>(FrameType::FLOW_CONTROL_FRAME))
        throw std::invalid_argument("Reserved ISO-TP frame type");
    return static_cast<FrameType>(value);
}

IIsoTpFrame::IIsoTpFrame(std::size_t size) : m_canFrame(size, 0), m_frameSize(size) {
    if (!isValidDataLength(size)) throw std::out_of_range("Invalid classic CAN or CAN FD data length");
}

IIsoTpFrame::IIsoTpFrame(const canf_t& frame, std::size_t maximumSize)
    : m_canFrame(frame), m_frameSize(frame.size()) {
    if (!isValidDataLength(frame.size()) || frame.size() > maximumSize) // GCOVR_EXCL_BR_LINE: current views use the CAN FD maximum.
        throw std::out_of_range("Invalid classic CAN or CAN FD data length");
}

#if defined(__linux__)
IIsoTpFrame::operator can_frame() const {
    if (m_canFrame.size() > CAN_MAX_DLEN)
        throw std::out_of_range("A CAN FD data field cannot be converted to can_frame");
    can_frame frame;
    std::memset(&frame, 0, sizeof(frame));
    frame.can_dlc = static_cast<__u8>(m_canFrame.size());
    std::memcpy(frame.data, m_canFrame.data(), m_canFrame.size());
    return frame;
}
#endif

IIsoTpFrame::operator std::string() const {
    return std::string(m_canFrame.begin(), m_canFrame.end());
}

SingleFrame::SingleFrame(std::size_t size) : IIsoTpFrame(size) {
    if (size < 2U) throw std::out_of_range("A single frame must contain a payload");
    if (size <= 8U)
        m_canFrame[0] = static_cast<std::uint8_t>(size - 1U);
    else
        m_canFrame[1] = static_cast<std::uint8_t>(size - 2U);
}
SingleFrame::SingleFrame(const canf_t& frame) : IIsoTpFrame(frame) { transfer(); }
SingleFrame::SingleFrame(const IIsoTpFrame& frame) : IIsoTpFrame(frame) { transfer(); }
void SingleFrame::transfer() {
    requireSize(m_canFrame, 2U, "A single frame must contain a PCI byte and payload");
    requireType(m_canFrame, FrameType::SINGLE_FRAME);
    const bool escapedLength = m_canFrame.size() > 8U;
    const std::size_t offset = escapedLength ? 2U : 1U;
    const std::size_t length = escapedLength ? m_canFrame[1] : m_canFrame[0] & 0x0FU;
    if ((escapedLength && (m_canFrame[0] & 0x0FU) != 0U) || length == 0U ||
        (!escapedLength && length > 7U) || (escapedLength && length <= 7U) ||
        length > m_canFrame.size() - offset)
        throw std::invalid_argument("Invalid single-frame payload length");
}
std::uint16_t SingleFrame::getDataLength() {
    return static_cast<std::uint16_t>(m_canFrame.size() > 8U ? m_canFrame[1] : m_canFrame[0] & 0x0FU);
}
canf_t SingleFrame::getFrameData() {
    transfer();
    return bytes(m_canFrame, m_canFrame.size() > 8U ? 2U : 1U, getDataLength());
}

FirstFrame::FirstFrame(std::size_t size) : IIsoTpFrame(size) {
    if (size < 8U) throw std::out_of_range("A first frame must contain at least 8 bytes");
    m_canFrame[0] = 0x10U;
}
FirstFrame::FirstFrame(const canf_t& frame) : IIsoTpFrame(frame) { transfer(); }
FirstFrame::FirstFrame(const IIsoTpFrame& frame) : IIsoTpFrame(frame) { transfer(); }
std::size_t FirstFrame::payloadOffset() const {
    // A zero 12-bit length selects the 2016 32-bit length escape format.
    return (m_canFrame[0] & 0x0FU) == 0 && m_canFrame[1] == 0 ? 6U : 2U;
}
void FirstFrame::transfer() {
    requireSize(m_canFrame, 8U, "A first frame must contain a legal 8..64-byte data field");
    requireType(m_canFrame, FrameType::FIRST_FRAME);
    const std::size_t singleFrameCapacity = m_canFrame.size() <= 8U ? 7U : m_canFrame.size() - 2U;
    if (getExtendedDataLength() <= singleFrameCapacity)
        throw std::invalid_argument("Invalid first-frame payload length");
}
std::uint32_t FirstFrame::getExtendedDataLength() {
    const std::uint32_t shortLength = (static_cast<std::uint32_t>(m_canFrame[0] & 0x0FU) << 8U) | m_canFrame[1];
    if (shortLength != 0) return shortLength;
    return (static_cast<std::uint32_t>(m_canFrame[2]) << 24U) |
           (static_cast<std::uint32_t>(m_canFrame[3]) << 16U) |
           (static_cast<std::uint32_t>(m_canFrame[4]) << 8U) |
           static_cast<std::uint32_t>(m_canFrame[5]);
}
std::uint16_t FirstFrame::getDataLength() {
    return static_cast<std::uint16_t>(std::min<std::uint32_t>(getExtendedDataLength(), 0xFFFFU));
}
canf_t FirstFrame::getFrameData() {
    transfer();
    return bytes(m_canFrame, payloadOffset(), m_canFrame.size() - payloadOffset());
}

ConsecutiveFrame::ConsecutiveFrame(std::size_t size) : IIsoTpFrame(size) {
    if (size < 2U) throw std::out_of_range("A consecutive frame must contain a payload");
    m_canFrame[0] = 0x20U;
}
ConsecutiveFrame::ConsecutiveFrame(const canf_t& frame) : IIsoTpFrame(frame) { transfer(); }
ConsecutiveFrame::ConsecutiveFrame(const IIsoTpFrame& frame) : IIsoTpFrame(frame) { transfer(); }
void ConsecutiveFrame::transfer() {
    requireSize(m_canFrame, 2U, "A consecutive frame must contain a PCI byte and payload");
    requireType(m_canFrame, FrameType::CONSECUTIVE_FRAME);
}
std::uint16_t ConsecutiveFrame::getDataLength() { return static_cast<std::uint16_t>(m_canFrame.size() - 1U); }
std::uint8_t ConsecutiveFrame::getSequenceNumber() { return static_cast<std::uint8_t>(m_canFrame[0] & 0x0FU); }
canf_t ConsecutiveFrame::getFrameData() { transfer(); return bytes(m_canFrame, 1U, getDataLength()); }

FlowControlFrame::FlowControlFrame(std::size_t size) : IIsoTpFrame(size) {
    if (size < 3U) throw std::out_of_range("A flow-control frame must contain at least 3 bytes");
    m_canFrame[0] = 0x30U;
}
FlowControlFrame::FlowControlFrame(const canf_t& frame) : IIsoTpFrame(frame) { transfer(); }
FlowControlFrame::FlowControlFrame(const IIsoTpFrame& frame) : IIsoTpFrame(frame) { transfer(); }
void FlowControlFrame::transfer() {
    requireSize(m_canFrame, 3U, "A flow-control frame must contain at least 3 bytes");
    requireType(m_canFrame, FrameType::FLOW_CONTROL_FRAME);
    if ((m_canFrame[0] & 0x0FU) > 2U) throw std::invalid_argument("Invalid flow-control status");
}
FlowControlFlag FlowControlFrame::getFlowControlFlag() {
    transfer(); return static_cast<FlowControlFlag>(m_canFrame[0] & 0x0FU);
}
std::uint8_t FlowControlFrame::getNextBlockSize() { transfer(); return m_canFrame[1]; }
std::uint8_t FlowControlFrame::getFrameSeparationTime() { transfer(); return m_canFrame[2]; }

} }
