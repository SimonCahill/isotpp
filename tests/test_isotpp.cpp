#include "isotpp/isotpp.hpp"
#include "isotpp/types/helpers.hpp"
#include "isotpp/types/isotp_frames.hpp"
#include "mocks.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using isotpp::IsoTpp;
using isotpp::buf_t;
using isotpp::types::CanId;
using isotpp::types::ReturnValue;

struct SentFrame {
    std::uint32_t id;
    buf_t data;
};

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Exception, typename Callable>
void expectThrows(Callable&& callable, const std::string& message) {
    try {
        callable();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

std::shared_ptr<IsoTpp> makeLink(std::vector<SentFrame>& sent, std::uint64_t& tick,
                                  std::uint8_t blockSize = 8) {
    return IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setGetTickCallback([&tick]() { return tick; })
        .setSendCanCallback([&sent](const CanId& id, const buf_t& data) {
            sent.push_back(SentFrame{static_cast<std::uint32_t>(id), data});
            return true;
        })
        .setBlockSize(blockSize)
        .build();
}

void testSingleFrames() {
    std::vector<SentFrame> sent;
    std::uint64_t tick = 0;
    std::size_t transmitted = 0;
    std::shared_ptr<IsoTpp> link = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setGetTickCallback([&tick]() { return tick; })
        .setSendCanCallback([&sent](const CanId& id, const buf_t& data) {
            sent.push_back(SentFrame{static_cast<std::uint32_t>(id), data}); return true;
        })
        .setTransmitCallback([&transmitted](std::size_t size) { transmitted = size; })
        .build();

    check(link->sendCanFrame(buf_t{1, 2, 3}) == ReturnValue::SUCCESS, "single-frame send failed");
    check(sent.size() == 1 && sent[0].data == buf_t({0x03, 1, 2, 3}), "single-frame encoding is wrong");
    check(sent[0].id == 0x700U && transmitted == 3, "single-frame metadata is wrong");

    std::uint16_t receivedLength = 0;
    check(link->handleIncomingCanFrame(buf_t{0x03, 9, 8, 7}, receivedLength) == ReturnValue::SUCCESS,
          "single-frame receive failed");
    check(receivedLength == 3, "single-frame completion length is wrong");
    buf_t received;
    check(link->receive(received) == ReturnValue::SUCCESS && received == buf_t({9, 8, 7}),
          "single-frame payload is wrong");
    check(link->receive(received) == ReturnValue::NO_DATA, "receive queue should be empty");
    check(link->sendCanFrame(buf_t()) == ReturnValue::INVALID_LENGTH, "empty payload should be rejected");
}

void testMultiFrameSend() {
    std::vector<SentFrame> sent;
    std::uint64_t tick = 1000;
    std::shared_ptr<IsoTpp> link = makeLink(sent, tick);
    buf_t payload;
    for (std::uint8_t i = 0; i < 20; ++i) payload.push_back(i);

    check(link->sendCanFrame(payload, CanId(0x7DFU)) == ReturnValue::SUCCESS, "first frame failed");
    check(sent.size() == 1 && sent[0].id == 0x7DFU, "alternate ID was not used for first frame");
    check(sent[0].data == buf_t({0x10, 0x14, 0, 1, 2, 3, 4, 5}), "first-frame encoding is wrong");
    check(link->isTransmissionInProgress(), "multi-frame transfer should be active");

    std::uint16_t ignored = 0;
    check(link->handleIncomingCanFrame(buf_t{0x30, 2, 0}, ignored) == ReturnValue::SUCCESS,
          "flow-control frame failed");
    link->poll();
    link->poll();
    check(sent.size() == 3, "consecutive frames were not emitted");
    check(sent[1].id == 0x7DFU && sent[2].id == 0x7DFU, "alternate ID was not retained");
    check(sent[1].data == buf_t({0x21, 6, 7, 8, 9, 10, 11, 12}), "first consecutive frame is wrong");
    check(sent[2].data == buf_t({0x22, 13, 14, 15, 16, 17, 18, 19}), "second consecutive frame is wrong");
    check(!link->isTransmissionInProgress(), "completed transfer is still active");
}

void testSeparationAndTimeout() {
    std::vector<SentFrame> sent;
    std::uint64_t tick = 0;
    std::shared_ptr<IsoTpp> link = makeLink(sent, tick);
    buf_t payload(15U, 0x55U);
    check(link->sendCanFrame(payload) == ReturnValue::SUCCESS, "paced send failed to start");
    std::uint16_t ignored = 0;
    check(link->handleIncomingCanFrame(buf_t{0x30, 0, 5}, ignored) == ReturnValue::SUCCESS,
          "paced flow control failed");
    link->poll();
    check(sent.size() == 2, "first paced consecutive frame missing");
    tick = 4999;
    link->poll();
    check(sent.size() == 2, "separation time was not respected");
    tick = 5000;
    link->poll();
    check(sent.size() == 3 && !link->isTransmissionInProgress(), "paced send did not complete");

    sent.clear();
    tick = 10000;
    check(link->sendCanFrame(buf_t(8U, 1U)) == ReturnValue::SUCCESS, "timeout send failed to start");
    tick = 110001;
    link->poll();
    check(link->lastTransmissionResult() == ReturnValue::TIMEOUT_OCCURRED,
          "flow-control timeout was not reported");
}

void testMultiFrameReceiveAndBlockControl() {
    std::vector<SentFrame> sent;
    std::uint64_t tick = 0;
    std::shared_ptr<IsoTpp> link = makeLink(sent, tick, 2);
    std::uint16_t length = 0;
    check(link->handleIncomingCanFrame(buf_t{0x10, 0x1B, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "first receive frame failed");
    check(sent.size() == 1 && sent[0].data == buf_t({0x30, 2, 0}), "initial flow control is wrong");
    check(link->handleIncomingCanFrame(buf_t{0x21, 6, 7, 8, 9, 10, 11, 12}, length) == ReturnValue::SUCCESS,
          "first receive CF failed");
    check(link->handleIncomingCanFrame(buf_t{0x22, 13, 14, 15, 16, 17, 18, 19}, length) == ReturnValue::SUCCESS,
          "second receive CF failed");
    check(sent.size() == 2 && sent[1].data == buf_t({0x30, 2, 0}), "block renewal flow control is wrong");
    check(link->handleIncomingCanFrame(buf_t{0x23, 20, 21, 22, 23, 24, 25, 26}, length) == ReturnValue::SUCCESS,
          "final receive CF failed");
    check(length == 27, "multi-frame completion length is wrong");
    buf_t received;
    check(link->receive(received) == ReturnValue::SUCCESS && received.size() == 27,
          "multi-frame receive did not complete");
    for (std::size_t i = 0; i < received.size(); ++i)
        check(received[i] == i, "multi-frame payload was corrupted");

    check(link->handleIncomingCanFrame(buf_t{0x10, 0x08, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "sequence test failed to start");
    check(link->handleIncomingCanFrame(buf_t{0x22, 6, 7}, length) == ReturnValue::UNEXPECTED_FRAME,
          "wrong sequence number was accepted");
}

void testFrameWrappers() {
    isotpp::types::SingleFrame single(buf_t{0x03, 1, 2, 3});
    check(single.getDataLength() == 3 && single.getFrameData() == buf_t({1, 2, 3}),
          "single-frame wrapper failed");
    isotpp::types::FirstFrame first(buf_t{0x10, 0x14, 0, 1, 2, 3, 4, 5});
    check(first.getExtendedDataLength() == 20 && first.getFrameData() == buf_t({0, 1, 2, 3, 4, 5}),
          "first-frame wrapper failed");
    isotpp::types::ConsecutiveFrame consecutive(buf_t{0x2F, 8, 9});
    check(consecutive.getSequenceNumber() == 15 && consecutive.getFrameData() == buf_t({8, 9}),
          "consecutive-frame wrapper failed");
    isotpp::types::FlowControlFrame flow(buf_t{0x30, 8, 0xF3});
    check(flow.getNextBlockSize() == 8 && flow.getFrameSeparationTime() == 0xF3,
          "flow-control wrapper failed");
}

void testRawFrameLayouts() {
    using namespace isotpp::types;

    const std::uint16_t endianProbe = 0x0102U;
    const auto firstHostByte = *reinterpret_cast<const std::uint8_t*>(&endianProbe);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    check(firstHostByte == 0x01U, "big-endian frame definitions selected on a little-endian host");
    static_assert(sizeof(frames::BaseFrame_Struct) == 8, "base-frame wire layout changed");
    frames::BaseFrame_Struct base{};
    base.frameType = FrameType::FLOW_CONTROL_FRAME;
    check(*reinterpret_cast<const std::uint8_t*>(&base) == 0x30,
          "big-endian base-frame raw layout is wrong");
#else
    check(firstHostByte == 0x02U, "little-endian frame definitions selected on a big-endian host");
#endif

    static_assert(sizeof(SingleFrame_Struct) == 8, "single-frame wire layout changed");
    static_assert(sizeof(FirstFrame_Struct) == 8, "first-frame wire layout changed");
    static_assert(sizeof(ConsecutiveFrame_Struct) == 8, "consecutive-frame wire layout changed");
    static_assert(sizeof(FlowControlFrame_Struct) == 3, "flow-control wire layout changed");

    SingleFrame_Struct single{};
    single.dataLength = 3;
    single.frameType = FrameType::SINGLE_FRAME;
    single.frameData[0] = 0xAA;
    const auto* singleBytes = reinterpret_cast<const std::uint8_t*>(&single);
    check(singleBytes[0] == 0x03 && singleBytes[1] == 0xAA,
          "single-frame raw layout is wrong");

    FirstFrame_Struct first{};
    first.dataLengthHigh = 1;
    first.frameType = FrameType::FIRST_FRAME;
    first.dataLengthLow = 0x23;
    const auto* firstBytes = reinterpret_cast<const std::uint8_t*>(&first);
    check(firstBytes[0] == 0x11 && firstBytes[1] == 0x23,
          "first-frame raw layout is wrong");

    ConsecutiveFrame_Struct consecutive{};
    consecutive.frameIndex = 0x0F;
    consecutive.frameType = FrameType::CONSECUTIVE_FRAME;
    check(*reinterpret_cast<const std::uint8_t*>(&consecutive) == 0x2F,
          "consecutive-frame raw layout is wrong");

    FlowControlFrame_Struct flow{};
    flow.flowControlFlag = FlowControlFlag::ABORT_TRANSMISSION;
    flow.frameType = FrameType::FLOW_CONTROL_FRAME;
    flow.blockSize = 8;
    flow.frameSeparationTime = 5;
    const auto* flowBytes = reinterpret_cast<const std::uint8_t*>(&flow);
    check(flowBytes[0] == 0x32 && flowBytes[1] == 8 && flowBytes[2] == 5,
          "flow-control raw layout is wrong");
}

void testSynchronousLinkedEndpoints() {
    std::uint64_t tick = 0;
    std::shared_ptr<IsoTpp> sender;
    std::shared_ptr<IsoTpp> receiver;
    sender = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x701U))
        .setGetTickCallback([&tick]() { return tick; })
        .setSendCanCallback([&receiver](const CanId&, const buf_t& data) {
            std::uint16_t length = 0;
            return receiver->handleIncomingCanFrame(data, length) == ReturnValue::SUCCESS;
        })
        .build();
    receiver = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setBlockSize(2)
        .setGetTickCallback([&tick]() { return tick; })
        .setSendCanCallback([&sender](const CanId&, const buf_t& data) {
            std::uint16_t length = 0;
            return sender->handleIncomingCanFrame(data, length) == ReturnValue::SUCCESS;
        })
        .build();

    buf_t payload;
    for (std::uint8_t i = 0; i < 27; ++i) payload.push_back(i);
    check(sender->sendCanFrame(payload) == ReturnValue::SUCCESS,
          "synchronously linked transfer failed to start");
    for (int i = 0; i < 8 && sender->isTransmissionInProgress(); ++i) sender->poll();
    check(!sender->isTransmissionInProgress(), "synchronously linked transfer did not finish");
    buf_t received;
    check(receiver->receive(received) == ReturnValue::SUCCESS && received == payload,
          "synchronously linked transfer was corrupted");
}

void testProtocolErrorsAndExtendedLength() {
    std::vector<SentFrame> sent;
    std::uint64_t tick = 0;
    std::shared_ptr<IsoTpp> link = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setMaximumReceiveSize(16)
        .setGetTickCallback([&tick]() { return tick; })
        .setSendCanCallback([&sent](const CanId& id, const buf_t& data) {
            sent.push_back(SentFrame{static_cast<std::uint32_t>(id), data}); return true;
        })
        .build();
    std::uint16_t length = 0;
    check(link->handleIncomingCanFrame(buf_t{0x10, 0x20, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::BUFFER_FULL,
          "receive overflow was not reported");
    check(sent.size() == 1 && sent[0].data == buf_t({0x32, 0, 0}), "overflow flow control is wrong");

    sent.clear();
    check(link->sendCanFrame(buf_t(8U, 1U)) == ReturnValue::SUCCESS, "wait-frame test failed to start");
    check(link->handleIncomingCanFrame(buf_t{0x31, 0, 0}, length) == ReturnValue::SUCCESS,
          "first wait frame was rejected");
    check(link->handleIncomingCanFrame(buf_t{0x31, 0, 0}, length) == ReturnValue::TIMEOUT_OCCURRED,
          "excess wait frames were accepted");

    check(link->sendCanFrame(buf_t(8U, 1U)) == ReturnValue::SUCCESS, "invalid-flow test failed to start");
    check(link->handleIncomingCanFrame(buf_t{0x3F, 0, 0}, length) == ReturnValue::INVALID_FLOW_STATUS,
          "reserved flow status was accepted");

    sent.clear();
    std::shared_ptr<IsoTpp> extended = makeLink(sent, tick);
    check(extended->sendCanFrame(buf_t(4096U, 0xA5U)) == ReturnValue::SUCCESS,
          "extended-length send failed");
    check(sent[0].data.size() == 8 && sent[0].data[0] == 0x10 && sent[0].data[1] == 0 &&
              sent[0].data[2] == 0 && sent[0].data[3] == 0 && sent[0].data[4] == 0x10 &&
              sent[0].data[5] == 0,
          "extended first-frame length is wrong");
}

void testCanIdHelpersAndFactory() {
    using isotpp::types::bytePtrToVector;

    CanId id;
    check(static_cast<std::uint32_t>(id) == 0U, "default CAN ID is not zero");
    const CanId signedConstructorId(static_cast<std::int32_t>(-2));
    check(static_cast<std::uint32_t>(signedConstructorId) == 0xFFFFFFFEU,
          "signed CAN ID constructor failed");
    id = 0x123U;
    check(id == CanId(0x123U) && id != CanId(0x124U), "CAN ID comparison failed");
    id.setExtendedFrame();
    id.setRemoteTrFrame();
    id.setErrorFrame();
    check(id.isExtendedFrame() && id.isRemoteTrFrame() && id.isErrorFrame(), "CAN ID flags were not set");
    id.setExtendedFrame(false);
    id.setRemoteTrFrame(false);
    id.setErrorFrame(false);
    check(!id.isExtendedFrame() && !id.isRemoteTrFrame() && !id.isErrorFrame(), "CAN ID flags were not cleared");
    check(static_cast<std::uint32_t>(CanId(0xFFFFFFFFU).getStandardFormat()) == CAN_SFF_MASK,
          "standard CAN mask failed");
    check(static_cast<std::uint32_t>(CanId(0xFFFFFFFFU).getExtendedFormat()) == CAN_EFF_MASK,
          "extended CAN mask failed");
    id = static_cast<std::int32_t>(-1);
    check(static_cast<std::int32_t>(id) == -1, "signed CAN conversion failed");

    const std::uint8_t bytes[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    check(bytePtrToVector(nullptr, 4).empty(), "null pointer conversion should be empty");
    check(bytePtrToVector(bytes, 3) == buf_t({1, 2, 3}), "pointer conversion failed");
    check(bytePtrToVector(bytes, 9, true).size() == 8, "classic CAN truncation failed");

    isotpp::test::MockCanDriver driver;
    isotpp::test::MockClock clock(42);
    isotpp::test::MockCallbacks callbacks;
    IsoTpp::IsoTppFactory factory;
    factory.getCanId(CanId(0x456U))
        .setSendCanCallback(driver.callback())
        .setGetTickCallback(clock.callback())
        .setLogCallback(callbacks.logCallback())
        .setReceiveCallback(callbacks.receiveCallback())
        .setTransmitCallback(callbacks.transmitCallback())
        .setMaximumReceiveSize(128)
        .setBlockSize(0)
        .setSeparationTime(1500)
        .setResponseTimeout(std::chrono::milliseconds(5))
        .setMaximumWaitFrames(2);
    std::shared_ptr<IsoTpp> link = factory;
    check(!link->hasReceivedData(), "new endpoint unexpectedly has data");
    check(link->lastReceiveResult() == ReturnValue::NO_DATA, "initial receive result is wrong");
    check(link->lastTransmissionResult() == ReturnValue::SUCCESS, "initial transmit result is wrong");
    link->handleIncomingCanFrame(buf_t{0x01, 0xAA});
    check(link->hasReceivedData() && callbacks.received.size() == 1, "void receive overload failed");
}

void testCallbackAndDriverFailures() {
    isotpp::test::MockCanDriver driver;
    isotpp::test::MockClock clock;
    isotpp::test::MockCallbacks callbacks;
    auto link = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setGetTickCallback(clock.callback())
        .setLogCallback(callbacks.logCallback())
        .setSendCanCallback(driver.callback())
        .setReceiveCallback(callbacks.receiveCallback())
        .setTransmitCallback(callbacks.transmitCallback())
        .build();

    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::REJECT);
    check(link->sendCanFrame({1}) == ReturnValue::ERROR, "rejected single frame was accepted");
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::THROW);
    check(link->sendCanFrame({1}) == ReturnValue::ERROR && !callbacks.logs.empty(),
          "throwing CAN callback was not contained");

    callbacks.throwFromLog = true;
    check(link->sendCanFrame({1}) == ReturnValue::ERROR, "throwing log callback escaped");
    callbacks.throwFromLog = false;

    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::REJECT);
    check(link->sendCanFrame(buf_t(8, 1)) == ReturnValue::ERROR,
          "rejected first frame did not fail the transfer");

    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::ACCEPT);
    callbacks.throwFromTransmit = true;
    check(link->sendCanFrame({1, 2}) == ReturnValue::SUCCESS, "single transmit callback test failed");
    check(!callbacks.logs.empty(), "transmit callback exception was not logged");

    callbacks.throwFromReceive = true;
    std::uint16_t length = 0;
    check(link->handleIncomingCanFrame({0x01, 0x42}, length) == ReturnValue::SUCCESS,
          "receive callback exception changed protocol result");
    callbacks.throwFromReceive = false;

    callbacks.throwFromTransmit = false;
    auto noCompletionCallback = IsoTpp::IsoTppFactory().setSendCanCallback(driver.callback()).build();
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::ACCEPT);
    check(noCompletionCallback->sendCanFrame({1}) == ReturnValue::SUCCESS,
          "single frame without completion callback failed");

    auto normalMultiCompletion = IsoTpp::IsoTppFactory()
        .setGetTickCallback(clock.callback())
        .setSendCanCallback(driver.callback())
        .setTransmitCallback(callbacks.transmitCallback())
        .build();
    check(normalMultiCompletion->sendCanFrame(buf_t(8, 1)) == ReturnValue::SUCCESS,
          "normal multi completion setup failed");
    std::uint16_t completionLength = 0;
    check(normalMultiCompletion->handleIncomingCanFrame({0x30, 0, 0}, completionLength) == ReturnValue::SUCCESS,
          "normal multi completion flow control failed");
    normalMultiCompletion->poll();

    check(link->sendCanFrame(buf_t(14, 2)) == ReturnValue::SUCCESS, "segmented failure test did not start");
    check(link->sendCanFrame({1}) == ReturnValue::IN_PROGRESS, "parallel send was not rejected");
    check(link->handleIncomingCanFrame({0x30, 0, 0}, length) == ReturnValue::SUCCESS,
          "segmented failure flow control failed");
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::REJECT);
    link->poll();
    check(link->lastTransmissionResult() == ReturnValue::ERROR && !link->isTransmissionInProgress(),
          "consecutive-frame failure was not recorded");

    auto missingDriver = IsoTpp::IsoTppFactory().setLogCallback(callbacks.logCallback()).build();
    check(missingDriver->sendCanFrame({1}) == ReturnValue::ERROR,
          "missing CAN callback was not rejected");

    // Exercise the built-in steady clock rather than an injected mock clock.
    auto steadyClockLink = IsoTpp::IsoTppFactory().setSendCanCallback(driver.callback()).build();
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::ACCEPT);
    check(steadyClockLink->sendCanFrame(buf_t(8, 1)) == ReturnValue::SUCCESS,
          "default steady clock path failed");
    std::uint16_t ignored = 0;
    check(steadyClockLink->handleIncomingCanFrame({0x32, 0, 0}, ignored) == ReturnValue::OVERFLOW_OCCURRED,
          "default clock transfer cleanup failed");
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::THROW);
    check(steadyClockLink->sendCanFrame({1}) == ReturnValue::ERROR,
          "driver exception without a log callback escaped");
}

void testProtocolValidationAndTimingEncodings() {
    isotpp::test::MockCanDriver driver;
    isotpp::test::MockClock clock;
    std::uint16_t length = 999;
    auto link = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setMaximumReceiveSize(32)
        .setGetTickCallback(clock.callback())
        .setSendCanCallback(driver.callback())
        .build();

    check(link->handleIncomingCanFrame({}, length) == ReturnValue::INVALID_LENGTH && length == 0,
          "empty CAN frame was accepted");
    check(link->handleIncomingCanFrame(buf_t(9, 0), length) == ReturnValue::INVALID_LENGTH,
          "oversized CAN frame was accepted");
    check(link->handleIncomingCanFrame({0x00}, length) == ReturnValue::INVALID_LENGTH,
          "zero-length single frame was accepted");
    check(link->handleIncomingCanFrame({0x03, 1}, length) == ReturnValue::INVALID_LENGTH,
          "truncated single frame was accepted");
    check(link->handleIncomingCanFrame({0x08, 1, 2, 3, 4, 5, 6, 7}, length) == ReturnValue::INVALID_LENGTH,
          "eight-byte classic single payload was accepted");

    auto zeroBuffer = IsoTpp::IsoTppFactory()
        .setMaximumReceiveSize(0)
        .setSendCanCallback(driver.callback())
        .build();
    check(zeroBuffer->handleIncomingCanFrame({0x01, 1}, length) == ReturnValue::BUFFER_FULL,
          "single-frame receive limit was ignored");

    check(link->handleIncomingCanFrame({0x10, 8}, length) == ReturnValue::INVALID_LENGTH,
          "short first frame was accepted");
    check(link->handleIncomingCanFrame({0x10, 7, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::INVALID_LENGTH,
          "segmentation was accepted for a short payload");
    check(link->handleIncomingCanFrame({0x20}, length) == ReturnValue::UNEXPECTED_FRAME,
          "idle consecutive frame was accepted");
    check(link->handleIncomingCanFrame({0x30, 0}, length) == ReturnValue::INVALID_LENGTH,
          "short flow-control frame was accepted");
    check(link->handleIncomingCanFrame({0x30, 0, 0}, length) == ReturnValue::UNEXPECTED_FRAME,
          "idle flow-control frame was accepted");
    check(link->handleIncomingCanFrame({0x40, 0}, length) == ReturnValue::UNEXPECTED_FRAME,
          "reserved PCI type was accepted");

    check(link->handleIncomingCanFrame({0x10, 8, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "receive validation setup failed");
    check(link->handleIncomingCanFrame({0x21}, length) == ReturnValue::INVALID_LENGTH,
          "empty consecutive payload was accepted");

    check(link->handleIncomingCanFrame({0x10, 9, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "short-CF setup failed");
    check(link->handleIncomingCanFrame({0x21, 6}, length) == ReturnValue::INVALID_LENGTH,
          "short consecutive payload was accepted");

    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::REJECT);
    check(link->handleIncomingCanFrame({0x10, 8, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::ERROR,
          "failed flow-control transmission was ignored");
    check(link->handleIncomingCanFrame({0x21, 6, 7}, length) == ReturnValue::UNEXPECTED_FRAME,
          "receive continued after failed flow control");
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::ACCEPT);

    // Extended-length first frame with a small escaped length exercises the
    // 2016 wire format without allocating a huge payload.
    check(link->handleIncomingCanFrame({0x10, 0, 0, 0, 0, 8, 0, 1}, length) == ReturnValue::SUCCESS,
          "escaped receive length was rejected");
    check(link->handleIncomingCanFrame({0x21, 2, 3, 4, 5, 6, 7}, length) == ReturnValue::SUCCESS && length == 8,
          "escaped-length receive did not complete");

    auto timeoutLink = IsoTpp::IsoTppFactory()
        .setGetTickCallback(clock.callback())
        .setResponseTimeout(std::chrono::milliseconds(1))
        .setSendCanCallback(driver.callback())
        .build();
    clock.set(0);
    check(timeoutLink->handleIncomingCanFrame({0x10, 8, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "receive timeout setup failed");
    timeoutLink->poll();
    clock.set(1001);
    timeoutLink->poll();
    check(timeoutLink->lastReceiveResult() == ReturnValue::TIMEOUT_OCCURRED,
          "receive timeout was not recorded");

    auto encodedMicroseconds = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setSeparationTime(100)
        .setSendCanCallback(driver.callback())
        .build();
    driver.clear();
    check(encodedMicroseconds->handleIncomingCanFrame({0x10, 8, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "microsecond STmin setup failed");
    check(driver.attempts().back().data[2] == 0xF1, "microsecond STmin encoding is wrong");

    auto clampedSeparation = IsoTpp::IsoTppFactory()
        .setSeparationTime(128000)
        .setSendCanCallback(driver.callback())
        .build();
    check(clampedSeparation->handleIncomingCanFrame({0x10, 8, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "clamped STmin setup failed");
    check(driver.attempts().back().data[2] == 0x7F, "large STmin was not clamped");

    auto roundedMicroseconds = IsoTpp::IsoTppFactory()
        .setSeparationTime(150)
        .setSendCanCallback(driver.callback())
        .build();
    check(roundedMicroseconds->handleIncomingCanFrame({0x10, 8, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "rounded STmin setup failed");
    check(driver.attempts().back().data[2] == 1, "non-step microsecond STmin was not rounded");

    // Decode a 100 us wire value and a reserved value (treated as zero).
    auto decodeLink = IsoTpp::IsoTppFactory()
        .setGetTickCallback(clock.callback())
        .setSendCanCallback(driver.callback())
        .build();
    clock.set(0);
    check(decodeLink->sendCanFrame(buf_t(15, 1)) == ReturnValue::SUCCESS, "STmin decode setup failed");
    check(decodeLink->handleIncomingCanFrame({0x30, 0, 0xF1}, length) == ReturnValue::SUCCESS,
          "microsecond STmin was rejected");
    check(decodeLink->sendCanFrame({1}) == ReturnValue::IN_PROGRESS,
          "send during consecutive-frame state was accepted");
    decodeLink->poll();
    clock.set(99);
    decodeLink->poll();
    clock.set(100);
    decodeLink->poll();

    check(decodeLink->sendCanFrame(buf_t(8, 1)) == ReturnValue::SUCCESS, "reserved STmin setup failed");
    check(decodeLink->handleIncomingCanFrame({0x30, 0, 0x80}, length) == ReturnValue::SUCCESS,
          "reserved STmin was rejected");
    decodeLink->poll();

    check(decodeLink->sendCanFrame(buf_t(8, 1)) == ReturnValue::SUCCESS, "high reserved STmin setup failed");
    check(decodeLink->handleIncomingCanFrame({0x30, 0, 0xFA}, length) == ReturnValue::SUCCESS,
          "high reserved STmin was rejected");
    decodeLink->poll();

    // Block size zero must not decrement or emit a renewal flow-control frame.
    auto unlimitedReceive = IsoTpp::IsoTppFactory()
        .setBlockSize(0)
        .setSendCanCallback(driver.callback())
        .build();
    driver.setBehavior(isotpp::test::MockCanDriver::Behavior::ACCEPT);
    check(unlimitedReceive->handleIncomingCanFrame({0x10, 20, 0, 1, 2, 3, 4, 5}, length) == ReturnValue::SUCCESS,
          "unlimited receive block setup failed");
    check(unlimitedReceive->handleIncomingCanFrame({0x21, 6, 7, 8, 9, 10, 11, 12}, length) == ReturnValue::SUCCESS,
          "unlimited receive block failed");
}

void testFlowControlOutcomesAndSequenceRollover() {
    isotpp::test::MockCanDriver driver;
    isotpp::test::MockClock clock;
    std::uint16_t length = 0;
    auto link = IsoTpp::IsoTppFactory()
        .setGetTickCallback(clock.callback())
        .setSendCanCallback(driver.callback())
        .build();

    check(link->sendCanFrame(buf_t(8, 1)) == ReturnValue::SUCCESS, "overflow test did not start");
    link->poll();
    check(link->handleIncomingCanFrame({0x32, 0, 0}, length) == ReturnValue::OVERFLOW_OCCURRED,
          "peer overflow was not reported");

    check(link->sendCanFrame(buf_t(120, 0xA5)) == ReturnValue::SUCCESS,
          "sequence rollover transfer did not start");
    check(link->handleIncomingCanFrame({0x30, 0, 0}, length) == ReturnValue::SUCCESS,
          "unlimited block was rejected");
    while (link->isTransmissionInProgress()) link->poll();
    const auto frames = driver.attempts();
    bool foundSequenceZero = false;
    for (const auto& frame : frames) {
        if (!frame.data.empty() && frame.data[0] == 0x20) foundSequenceZero = true;
    }
    check(foundSequenceZero, "consecutive sequence number did not roll over to zero");
}

void testFrameViewsAndValidation() {
    using namespace isotpp::types;

    check(frameTypeOf({0x00}) == FrameType::SINGLE_FRAME, "single PCI detection failed");
    check(frameTypeOf({0x10}) == FrameType::FIRST_FRAME, "first PCI detection failed");
    check(frameTypeOf({0x20}) == FrameType::CONSECUTIVE_FRAME, "consecutive PCI detection failed");
    check(frameTypeOf({0x30}) == FrameType::FLOW_CONTROL_FRAME, "flow PCI detection failed");
    expectThrows<std::invalid_argument>([] { frameTypeOf({}); }, "empty PCI detection did not throw");
    expectThrows<std::invalid_argument>([] { frameTypeOf({0x40}); }, "reserved PCI detection did not throw");

    expectThrows<std::out_of_range>([] { SingleFrame(0); }, "zero-size frame did not throw");
    expectThrows<std::out_of_range>([] { SingleFrame(9); }, "oversized frame did not throw");
    expectThrows<std::out_of_range>([] { SingleFrame(1); }, "empty single frame did not throw");
    expectThrows<std::out_of_range>([] { SingleFrame(canf_t{}); }, "empty vector frame did not throw");
    expectThrows<std::out_of_range>([] { SingleFrame(canf_t(9, 0)); }, "oversized vector did not throw");
    expectThrows<std::invalid_argument>([] { SingleFrame(canf_t{0x00, 1}); }, "zero SF_DL did not throw");
    expectThrows<std::invalid_argument>([] { SingleFrame(canf_t{0x03, 1}); }, "truncated SF did not throw");
    expectThrows<std::invalid_argument>([] { SingleFrame(canf_t{0x08, 1, 2, 3, 4, 5, 6, 7}); },
                                        "oversized SF_DL did not throw");
    expectThrows<std::invalid_argument>([] { SingleFrame(canf_t{0x21, 1}); }, "wrong SF type did not throw");

    SingleFrame allocatedSingle(4);
    check(allocatedSingle.getFrameType() == FrameType::SINGLE_FRAME &&
              allocatedSingle.getFrameData() == canf_t({0, 0, 0}),
          "allocated single frame is wrong");
    SingleFrame parsedSingle(canf_t{0x02, 0xAA, 0xBB});
    SingleFrame copiedSingle(static_cast<const IIsoTpFrame&>(parsedSingle));
    check(*copiedSingle == canf_t({0xAA, 0xBB}), "single frame base copy failed");
    check(static_cast<std::string>(parsedSingle) == std::string("\x02\xAA\xBB", 3),
          "binary frame string conversion failed");
#if defined(__linux__)
    const can_frame native = static_cast<can_frame>(parsedSingle);
    check(native.can_dlc == 3 && native.can_id == 0 && native.data[1] == 0xAA,
          "SocketCAN conversion failed");
#endif

    expectThrows<std::out_of_range>([] { FirstFrame(7); }, "short allocated first frame did not throw");
    expectThrows<std::invalid_argument>([] { FirstFrame(canf_t{0x10, 8}); }, "short first frame did not throw");
    expectThrows<std::invalid_argument>([] { FirstFrame(canf_t{0x20, 8, 0, 0, 0, 0, 0, 0}); },
                                        "wrong first type did not throw");
    expectThrows<std::invalid_argument>([] { FirstFrame(canf_t{0x10, 7, 0, 0, 0, 0, 0, 0}); },
                                        "short first payload length did not throw");
    FirstFrame allocatedFirst(8);
    check(allocatedFirst.getFrameType() == FrameType::FIRST_FRAME, "allocated first-frame type is wrong");
    FirstFrame longFirst(canf_t{0x10, 0, 0, 1, 0, 0, 0xAA, 0xBB});
    check(longFirst.getExtendedDataLength() == 65536U && longFirst.getDataLength() == 65535U &&
              longFirst.getFrameData() == canf_t({0xAA, 0xBB}),
          "extended first-frame view failed");
    FirstFrame copiedFirst(static_cast<const IIsoTpFrame&>(longFirst));
    check(copiedFirst.getExtendedDataLength() == 65536U, "first frame base copy failed");
    FirstFrame highNibbleFirst(canf_t{0x11, 0, 0, 1, 2, 3, 4, 5});
    check(highNibbleFirst.getExtendedDataLength() == 256U && highNibbleFirst.getFrameData().size() == 6,
          "high-nibble first-frame length failed");

    expectThrows<std::out_of_range>([] { ConsecutiveFrame(1); }, "empty allocated CF did not throw");
    expectThrows<std::invalid_argument>([] { ConsecutiveFrame(canf_t{0x10, 1}); }, "wrong CF type did not throw");
    ConsecutiveFrame allocatedConsecutive(2);
    check(allocatedConsecutive.getFrameType() == FrameType::CONSECUTIVE_FRAME &&
              allocatedConsecutive.getDataLength() == 1,
          "allocated CF is wrong");
    ConsecutiveFrame parsedConsecutive(canf_t{0x2F, 1});
    ConsecutiveFrame copiedConsecutive(static_cast<const IIsoTpFrame&>(parsedConsecutive));
    check(copiedConsecutive.getSequenceNumber() == 15, "CF base copy failed");

    expectThrows<std::out_of_range>([] { FlowControlFrame(2); }, "short allocated FC did not throw");
    expectThrows<std::invalid_argument>([] { FlowControlFrame(canf_t{0x20, 0, 0}); }, "wrong FC type did not throw");
    expectThrows<std::invalid_argument>([] { FlowControlFrame(canf_t{0x33, 0, 0}); },
                                        "reserved FC status did not throw");
    FlowControlFrame allocatedFlow(3);
    check(allocatedFlow.getFrameType() == FrameType::FLOW_CONTROL_FRAME &&
              allocatedFlow.getDataLength() == 0 && allocatedFlow.getFrameData().empty() &&
              allocatedFlow.getFlowControlFlag() == FlowControlFlag::CONTINUE,
          "allocated flow-control frame is wrong");
    FlowControlFrame waitFlow(canf_t{0x31, 4, 5});
    FlowControlFrame copiedFlow(static_cast<const IIsoTpFrame&>(waitFlow));
    check(copiedFlow.getFlowControlFlag() == FlowControlFlag::WAIT &&
              copiedFlow.getNextBlockSize() == 4 && copiedFlow.getFrameSeparationTime() == 5,
          "flow-control base copy failed");
}

void testCanFdConfigurationAndSending() {
    expectThrows<std::invalid_argument>([] { IsoTpp::IsoTppFactory().setCanFd(0); },
                                        "zero CAN FD TX_DL was accepted");
    expectThrows<std::invalid_argument>([] { IsoTpp::IsoTppFactory().setCanFd(7); },
                                        "undersized CAN FD TX_DL was accepted");
    expectThrows<std::invalid_argument>([] { IsoTpp::IsoTppFactory().setCanFd(9); },
                                        "illegal CAN FD TX_DL was accepted");

    const std::uint8_t supportedLengths[] = {8, 12, 16, 20, 24, 32, 48, 64};
    for (const std::uint8_t txLength : supportedLengths) {
        isotpp::test::MockCanDriver driver;
        auto link = IsoTpp::IsoTppFactory()
            .setCanFd(txLength)
            .setSendCanCallback(driver.callback())
            .build();
        const std::size_t capacity = txLength == 8U ? 7U : txLength - 2U;
        check(link->sendCanFrame(buf_t(capacity, 0x5AU)) == ReturnValue::SUCCESS,
              "CAN FD single frame failed for a supported TX_DL");
        const auto attempts = driver.attempts();
        check(attempts.size() == 1 && attempts[0].data.size() == txLength,
              "CAN FD single frame did not use the configured TX_DL capacity");
        if (txLength > 8U) {
            check(attempts[0].data[0] == 0 && attempts[0].data[1] == capacity,
                  "CAN FD escaped single-frame length is wrong");
        }
    }

    isotpp::test::MockCanDriver defaultPaddingDriver;
    auto defaultPadding = IsoTpp::IsoTppFactory()
        .setCanFd()
        .setSendCanCallback(defaultPaddingDriver.callback())
        .build();
    const std::size_t paddingPayloads[] = {8U, 11U, 15U, 19U, 23U, 31U, 47U};
    const std::size_t paddedLengths[] = {12U, 16U, 20U, 24U, 32U, 48U, 64U};
    for (std::size_t i = 0; i < 7U; ++i) {
        check(defaultPadding->sendCanFrame(buf_t(paddingPayloads[i], 0x5AU)) == ReturnValue::SUCCESS,
              "CAN FD DLC rounding send failed");
        const buf_t rounded = defaultPaddingDriver.attempts().back().data;
        check(rounded.size() == paddedLengths[i] && rounded.back() == 0xCCU,
              "CAN FD output was not rounded with the default padding byte");
    }

    isotpp::test::MockCanDriver driver;
    isotpp::test::MockClock clock;
    auto link = IsoTpp::IsoTppFactory()
        .setCanId(CanId(0x700U))
        .setCanFd()
        .setCanFdPadding(0xAAU)
        .setGetTickCallback(clock.callback())
        .setSendCanCallback(driver.callback())
        .build();

    check(link->sendCanFrame(buf_t(7U, 0x11U)) == ReturnValue::SUCCESS,
          "compact CAN FD single frame failed");
    check(driver.attempts().back().data == buf_t({0x07, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11}),
          "compact CAN FD single frame changed classic encoding");

    check(link->sendCanFrame(buf_t(8U, 0x22U)) == ReturnValue::SUCCESS,
          "escaped CAN FD single frame failed");
    const buf_t escaped = driver.attempts().back().data;
    check(escaped.size() == 12U && escaped[0] == 0 && escaped[1] == 8U &&
              escaped[10] == 0xAAU && escaped[11] == 0xAAU,
          "CAN FD single-frame padding is wrong");

    driver.clear();
    check(link->sendCanFrame(buf_t(70U, 0x33U)) == ReturnValue::SUCCESS,
          "segmented CAN FD send failed to start");
    check(driver.attempts().front().data.size() == 64U &&
              driver.attempts().front().data[0] == 0x10U &&
              driver.attempts().front().data[1] == 70U,
          "CAN FD first frame is wrong");
    std::uint16_t ignored = 0;
    check(link->handleIncomingCanFrame({0x30, 0, 0}, ignored) == ReturnValue::SUCCESS,
          "CAN FD flow control was rejected");
    link->poll();
    const buf_t finalFrame = driver.attempts().back().data;
    check(finalFrame.size() == 12U && finalFrame[0] == 0x21U &&
              finalFrame[9] == 0xAAU && finalFrame[11] == 0xAAU,
          "CAN FD final consecutive-frame padding is wrong");

    driver.clear();
    check(link->sendCanFrame(buf_t(4096U, 0x44U)) == ReturnValue::SUCCESS,
          "extended-length CAN FD send failed");
    const buf_t extended = driver.attempts().front().data;
    check(extended.size() == 64U && extended[0] == 0x10U && extended[1] == 0 &&
              extended[2] == 0 && extended[3] == 0 && extended[4] == 0x10U && extended[5] == 0,
          "extended-length CAN FD first-frame encoding is wrong");
}

void testCanFdReceivingAndRoundTrip() {
    isotpp::test::MockCanDriver driver;
    std::uint16_t length = 0;
    auto classic = IsoTpp::IsoTppFactory().setSendCanCallback(driver.callback()).build();
    check(classic->handleIncomingCanFrame(buf_t(12U, 0), length) == ReturnValue::INVALID_LENGTH,
          "classic endpoint accepted a CAN FD data field");

    auto receiver = IsoTpp::IsoTppFactory()
        .setCanFd(12)
        .setMaximumReceiveSize(256)
        .setSendCanCallback(driver.callback())
        .build();
    check(receiver->handleIncomingCanFrame({0x00, 0x08, 0, 1, 2, 3, 4, 5, 6, 7, 0xCC, 0xCC}, length) ==
              ReturnValue::SUCCESS && length == 8U,
          "escaped CAN FD single frame was not received");
    buf_t payload;
    check(receiver->receive(payload) == ReturnValue::SUCCESS && payload == buf_t({0, 1, 2, 3, 4, 5, 6, 7}),
          "CAN FD single-frame padding leaked into the payload");
    check(receiver->handleIncomingCanFrame(buf_t(9U, 0), length) == ReturnValue::INVALID_LENGTH,
          "illegal CAN FD DLC length was accepted");
    check(receiver->handleIncomingCanFrame({0x01, 0x08, 0, 1, 2, 3, 4, 5, 6, 7, 0, 0}, length) ==
              ReturnValue::INVALID_LENGTH,
          "nonzero escaped CAN FD SF nibble was accepted");
    check(receiver->handleIncomingCanFrame({0x00, 0x07, 0, 1, 2, 3, 4, 5, 6, 0, 0, 0}, length) ==
              ReturnValue::INVALID_LENGTH,
          "noncanonical escaped CAN FD single frame was accepted");

    driver.clear();
    check(receiver->handleIncomingCanFrame({0x10, 0x0B, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, length) ==
              ReturnValue::SUCCESS,
          "CAN FD first frame was rejected");
    check(driver.attempts().back().data == buf_t({0x30, 8, 0}),
          "CAN FD receive flow-control response is wrong");
    check(receiver->handleIncomingCanFrame({0x21, 10}, length) == ReturnValue::SUCCESS && length == 11U,
          "short final CAN FD consecutive frame did not complete");
    check(receiver->receive(payload) == ReturnValue::SUCCESS && payload.size() == 11U,
          "segmented CAN FD payload was not queued");
    for (std::size_t i = 0; i < payload.size(); ++i)
        check(payload[i] == i, "segmented CAN FD payload was corrupted");

    check(receiver->handleIncomingCanFrame({0x10, 0x14, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, length) ==
              ReturnValue::SUCCESS,
          "oversized consecutive-frame validation setup failed");
    buf_t oversizedConsecutive(16U, 0x55U);
    oversizedConsecutive[0] = 0x21U;
    check(receiver->handleIncomingCanFrame(oversizedConsecutive, length) == ReturnValue::INVALID_LENGTH,
          "consecutive frame larger than the first frame was accepted");

    std::shared_ptr<IsoTpp> sender;
    std::shared_ptr<IsoTpp> linkedReceiver;
    sender = IsoTpp::IsoTppFactory()
        .setCanFd(64)
        .setSendCanCallback([&linkedReceiver](const CanId&, const buf_t& data) {
            std::uint16_t completed = 0;
            return linkedReceiver->handleIncomingCanFrame(data, completed) == ReturnValue::SUCCESS;
        })
        .build();
    linkedReceiver = IsoTpp::IsoTppFactory()
        .setCanFd(64)
        .setBlockSize(2)
        .setMaximumReceiveSize(512)
        .setSendCanCallback([&sender](const CanId&, const buf_t& data) {
            std::uint16_t completed = 0;
            return sender->handleIncomingCanFrame(data, completed) == ReturnValue::SUCCESS;
        })
        .build();
    buf_t expected(200U);
    for (std::size_t i = 0; i < expected.size(); ++i) expected[i] = static_cast<std::uint8_t>(i);
    check(sender->sendCanFrame(expected) == ReturnValue::SUCCESS,
          "linked CAN FD transfer failed to start");
    while (sender->isTransmissionInProgress()) sender->poll();
    check(linkedReceiver->receive(payload) == ReturnValue::SUCCESS && payload == expected,
          "linked CAN FD transfer was corrupted");
}

void testCanFdFrameViews() {
    using namespace isotpp::types;

    class ExposedFrame final : public IIsoTpFrame {
    public:
        explicit ExposedFrame(const canf_t& frame, std::size_t maximumSize = 64U)
            : IIsoTpFrame(frame, maximumSize) {}

        canf_t getFrameData() override { return getCanFrame(); }
        FrameType getFrameType() override { return FrameType::SINGLE_FRAME; }
        std::uint16_t getDataLength() override { return static_cast<std::uint16_t>(getFrameSize()); }
        void transfer() override {}

        canf_t& rawFrame() { return getCanFrame(); }
        std::size_t& rawSize() { return getFrameSize(); }
    };

    ExposedFrame exposed({0x01, 0xAA});
    check(exposed.rawFrame() == canf_t({0x01, 0xAA}) && exposed.rawSize() == 2U,
          "protected frame-view storage accessors failed");
    expectThrows<std::out_of_range>([] { ExposedFrame(canf_t(12U, 0), 8U); },
                                    "frame-view maximum size was ignored");

    SingleFrame allocatedSingle(12);
    check(allocatedSingle.getDataLength() == 10U && allocatedSingle.getFrameData() == canf_t(10U, 0),
          "allocated CAN FD single-frame view is wrong");
    SingleFrame single({0x00, 0x08, 0, 1, 2, 3, 4, 5, 6, 7, 0xCC, 0xCC});
    check(single.getDataLength() == 8U && single.getFrameData() == canf_t({0, 1, 2, 3, 4, 5, 6, 7}),
          "parsed CAN FD single-frame view is wrong");
    expectThrows<std::out_of_range>([] { SingleFrame(canf_t(10U, 0)); },
                                    "illegal CAN FD view data length was accepted");
    expectThrows<std::invalid_argument>([] {
        SingleFrame(canf_t{0x00, 0x07, 0, 1, 2, 3, 4, 5, 6, 0, 0, 0});
    }, "noncanonical CAN FD single-frame view was accepted");
    expectThrows<std::invalid_argument>([] {
        SingleFrame(canf_t{0x01, 0x08, 0, 1, 2, 3, 4, 5, 6, 7, 0, 0});
    }, "nonzero escaped CAN FD single-frame nibble was accepted by the view");

    const std::size_t fdLengths[] = {12U, 16U, 20U, 24U, 32U, 48U, 64U};
    for (const std::size_t fdLength : fdLengths) {
        ConsecutiveFrame supported(fdLength);
        check(supported.getDataLength() == fdLength - 1U,
              "portable frame view rejected a legal CAN FD data length");
    }

    FirstFrame first({0x10, 0x0B, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    check(first.getExtendedDataLength() == 11U && first.getFrameData() == canf_t({0, 1, 2, 3, 4, 5, 6, 7, 8, 9}),
          "CAN FD first-frame view is wrong");
    expectThrows<std::invalid_argument>([] {
        FirstFrame(canf_t{0x10, 0x0A, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    }, "unnecessary CAN FD first frame was accepted");

    ConsecutiveFrame consecutive({0x2A, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
    check(consecutive.getSequenceNumber() == 10U && consecutive.getDataLength() == 11U,
          "CAN FD consecutive-frame view is wrong");
    FlowControlFrame flow({0x30, 4, 5, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC});
    check(flow.getNextBlockSize() == 4U && flow.getFrameSeparationTime() == 5U,
          "padded CAN FD flow-control view is wrong");
#if defined(__linux__)
    expectThrows<std::out_of_range>([&single] { (void)static_cast<can_frame>(single); },
                                    "CAN FD view was converted to classic can_frame");
#endif
}

void testBackgroundPollerAndCompletionExceptions() {
    isotpp::test::MockCanDriver driver;
    isotpp::test::MockCallbacks callbacks;
    std::shared_ptr<IsoTpp> link;
    link = IsoTpp::IsoTppFactory()
        .setSendCanCallback(driver.callback())
        .setLogCallback(callbacks.logCallback())
        .setTransmitCallback([&link, &callbacks](std::size_t size) {
            link->stopPolling();
            callbacks.transmitted.push_back(size);
            throw std::runtime_error("mock background completion failure");
        })
        .build();

    check(link->sendCanFrame(buf_t(8, 1)) == ReturnValue::SUCCESS, "background transfer did not start");
    std::uint16_t length = 0;
    check(link->handleIncomingCanFrame({0x30, 0, 0}, length) == ReturnValue::SUCCESS,
          "background flow control failed");
    link->startPolling(std::chrono::milliseconds(0));
    for (int i = 0; i < 100 && link->isTransmissionInProgress(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(!link->isTransmissionInProgress(), "background poller did not complete transfer");
    link->stopPolling();
    link->startPolling(std::chrono::milliseconds(1));
    link->stopPolling();
}

} // namespace

int main() {
    try {
        testSingleFrames();
        testMultiFrameSend();
        testSeparationAndTimeout();
        testMultiFrameReceiveAndBlockControl();
        testFrameWrappers();
        testRawFrameLayouts();
        testSynchronousLinkedEndpoints();
        testProtocolErrorsAndExtendedLength();
        testCanIdHelpersAndFactory();
        testCallbackAndDriverFailures();
        testProtocolValidationAndTimingEncodings();
        testFlowControlOutcomesAndSequenceRollover();
        testFrameViewsAndValidation();
        testCanFdConfigurationAndSending();
        testCanFdReceivingAndRoundTrip();
        testCanFdFrameViews();
        testBackgroundPollerAndCompletionExceptions();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    std::cout << "All ISO-TP tests passed\n";
    return 0;
}
