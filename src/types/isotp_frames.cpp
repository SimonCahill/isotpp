#include "isotpp/types/isotp_frames.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace isotpp { namespace types {

namespace {

// Shared validation for the public typed frame views.
void requireSize(const canf_t& frame, std::size_t minimum, const char* message) {
    // IIsoTpFrame already guarantees the upper bound before this validator runs.
    if (frame.size() < minimum || frame.size() > 8U) throw std::invalid_argument(message); // GCOVR_EXCL_BR_LINE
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
    if (size == 0 || size > 8U) throw std::out_of_range("A classic CAN frame must contain 1 to 8 bytes");
}

IIsoTpFrame::IIsoTpFrame(const canf_t& frame, std::size_t maximumSize)
    : m_canFrame(frame), m_frameSize(frame.size()) {
    if (frame.empty() || frame.size() > maximumSize)
        throw std::out_of_range("A classic CAN frame must contain 1 to 8 bytes");
}

#if defined(__linux__)
IIsoTpFrame::operator can_frame() const {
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
    m_canFrame[0] = static_cast<std::uint8_t>(size - 1U);
}
SingleFrame::SingleFrame(const canf_t& frame) : IIsoTpFrame(frame) { transfer(); }
SingleFrame::SingleFrame(const IIsoTpFrame& frame) : IIsoTpFrame(frame) { transfer(); }
void SingleFrame::transfer() {
    requireSize(m_canFrame, 2U, "A single frame must contain a PCI byte and payload");
    requireType(m_canFrame, FrameType::SINGLE_FRAME);
    const std::size_t length = m_canFrame[0] & 0x0FU;
    if (length == 0 || length > 7U || length > m_canFrame.size() - 1U)
        throw std::invalid_argument("Invalid single-frame payload length");
}
std::uint16_t SingleFrame::getDataLength() { return static_cast<std::uint16_t>(m_canFrame[0] & 0x0FU); }
canf_t SingleFrame::getFrameData() { transfer(); return bytes(m_canFrame, 1U, getDataLength()); }

FirstFrame::FirstFrame(std::size_t size) : IIsoTpFrame(size) {
    if (size != 8U) throw std::out_of_range("A first frame must contain exactly 8 bytes");
    m_canFrame[0] = 0x10U;
}
FirstFrame::FirstFrame(const canf_t& frame) : IIsoTpFrame(frame) { transfer(); }
FirstFrame::FirstFrame(const IIsoTpFrame& frame) : IIsoTpFrame(frame) { transfer(); }
std::size_t FirstFrame::payloadOffset() const {
    // A zero 12-bit length selects the 2016 32-bit length escape format.
    return (m_canFrame[0] & 0x0FU) == 0 && m_canFrame[1] == 0 ? 6U : 2U;
}
void FirstFrame::transfer() {
    requireSize(m_canFrame, 8U, "A first frame must contain exactly 8 bytes");
    requireType(m_canFrame, FrameType::FIRST_FRAME);
    if (getExtendedDataLength() <= 7U) throw std::invalid_argument("Invalid first-frame payload length");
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
