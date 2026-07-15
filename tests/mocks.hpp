#ifndef ISOTPP_TESTS_MOCKS_HPP
#define ISOTPP_TESTS_MOCKS_HPP

#include "isotpp/isotpp.hpp"

#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace isotpp::test {

struct SentFrame {
    std::uint32_t id;
    buf_t data;
};

/** Deterministic monotonic clock used to drive protocol deadlines and STmin. */
class MockClock {
public:
    explicit MockClock(std::uint64_t initial = 0) : m_now(initial) {}

    std::uint64_t now() const { return m_now; }
    void set(std::uint64_t value) { m_now = value; }
    void advance(std::uint64_t delta) { m_now += delta; }
    gettickcb_t callback() { return [this]() { return now(); }; }

private:
    std::uint64_t m_now;
};

/** Scriptable CAN driver mock which records every attempted transmission. */
class MockCanDriver {
public:
    enum class Behavior { ACCEPT, REJECT, THROW };

    sendcancb_t callback() {
        return [this](const CanId& id, const buf_t& data) { return send(id, data); };
    }

    bool send(const CanId& id, const buf_t& data) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_attempts.push_back(SentFrame{static_cast<std::uint32_t>(id), data});
        if (m_behavior == Behavior::THROW) throw std::runtime_error("mock CAN failure");
        return m_behavior == Behavior::ACCEPT;
    }

    void setBehavior(Behavior behavior) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_behavior = behavior;
    }

    std::vector<SentFrame> attempts() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_attempts;
    }

    void clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_attempts.clear();
    }

private:
    mutable std::mutex m_mutex;
    Behavior m_behavior = Behavior::ACCEPT;
    std::vector<SentFrame> m_attempts;
};

/** Records diagnostic and completion callbacks and can deliberately throw. */
class MockCallbacks {
public:
    logcb_t logCallback() {
        return [this](const std::string& message) {
            logs.push_back(message);
            if (throwFromLog) throw std::runtime_error("mock log failure");
        };
    }

    receivecb_t receiveCallback() {
        return [this](const buf_t& payload) {
            received.push_back(payload);
            if (throwFromReceive) throw std::runtime_error("mock receive failure");
        };
    }

    transmitcb_t transmitCallback() {
        return [this](std::size_t size) {
            transmitted.push_back(size);
            if (throwFromTransmit) throw std::runtime_error("mock transmit failure");
        };
    }

    bool throwFromLog = false;
    bool throwFromReceive = false;
    bool throwFromTransmit = false;
    std::vector<std::string> logs;
    std::vector<buf_t> received;
    std::vector<std::size_t> transmitted;
};

} // namespace isotpp::test

#endif
