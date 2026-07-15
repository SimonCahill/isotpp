#ifndef ISOTPP_INCLUDE_TYPES_CANID_HPP
#define ISOTPP_INCLUDE_TYPES_CANID_HPP

/**
 * @file can_id.hpp
 * @brief Portable wrapper for a SocketCAN-compatible CAN identifier value.
 */

#include <cstdint>

#if defined(__linux__)
#   include <linux/can.h>
#else
typedef std::uint32_t canid_t;
static const std::uint32_t CAN_EFF_FLAG = 0x80000000U;
static const std::uint32_t CAN_RTR_FLAG = 0x40000000U;
static const std::uint32_t CAN_ERR_FLAG = 0x20000000U;
static const std::uint32_t CAN_SFF_MASK = 0x000007FFU;
static const std::uint32_t CAN_EFF_MASK = 0x1FFFFFFFU;
static const std::uint32_t CAN_ERR_MASK = 0x1FFFFFFFU;
static const std::uint32_t CAN_MAX_DLEN = 8U;
#endif

namespace isotpp::types {

    using std::int32_t;
    using std::uint32_t;

    /**
     * @brief CAN identifier plus the EFF, RTR, and error flags.
     *
     * The stored representation matches Linux SocketCAN's `canid_t`. On other
     * platforms the same flag and mask constants are provided by this header.
     * Use getStandardFormat() or getExtendedFormat() to strip flags and mask
     * the numeric arbitration identifier to the appropriate width.
     */
    class CanId {
        public: // +++ Constructor / Destructor +++
            constexpr           CanId(): m_canId(0) {}
            constexpr explicit  CanId(uint32_t id): m_canId(id) {}
            constexpr explicit  CanId(int32_t id): m_canId(static_cast<uint32_t>(id)) {}

        public: // +++ Operators +++
            constexpr       operator uint32_t() const { return m_canId; }
            explicit        operator int32_t() const { return static_cast<std::int32_t>(m_canId); }

            CanId&          operator=(uint32_t id) { m_canId = id; return *this; }
            CanId&          operator=(int32_t id) { m_canId = static_cast<uint32_t>(id); return *this; }

            constexpr bool  operator==(const CanId& other) const { return m_canId == other.m_canId; }
            constexpr bool  operator!=(const CanId& other) const { return !(*this == other); }

        public: // +++ Flag inspection and manipulation +++
            /** Returns whether the extended-frame-format flag is set. */
            constexpr bool  isExtendedFrame() const { return (m_canId & CAN_EFF_FLAG) != 0; }
            /** Returns whether the remote-transmission-request flag is set. */
            constexpr bool  isRemoteTrFrame() const { return (m_canId & CAN_RTR_FLAG) != 0; }
            /** Returns whether the error-frame flag is set. */
            constexpr bool  isErrorFrame() const { return (m_canId & CAN_ERR_FLAG) != 0; }

            /** Sets or clears the extended-frame-format flag. */
            constexpr void  setExtendedFrame(bool enabled = true) { setFlag(CAN_EFF_FLAG, enabled); }
            /** Sets or clears the remote-transmission-request flag. */
            constexpr void  setRemoteTrFrame(bool enabled = true) { setFlag(CAN_RTR_FLAG, enabled); }
            /** Sets or clears the error-frame flag. */
            constexpr void  setErrorFrame(bool enabled = true) { setFlag(CAN_ERR_FLAG, enabled); }

            /** Returns the stored value masked to an 11-bit standard identifier. */
            constexpr CanId getStandardFormat() const { return CanId(m_canId & CAN_SFF_MASK); }
            /** Returns the stored value masked to a 29-bit extended identifier. */
            constexpr CanId getExtendedFormat() const { return CanId(m_canId & CAN_EFF_MASK); }

        private:
            constexpr void setFlag(uint32_t flag, bool enabled) {
                if (enabled) m_canId |= flag;
                else m_canId &= ~flag;
            }

            uint32_t m_canId;
    };

} // isotpp::types

#endif
