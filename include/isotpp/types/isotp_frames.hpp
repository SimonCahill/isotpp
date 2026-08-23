#ifndef ISOTPP_INCLUDE_TYPES_ISOTPFRAMES_HPP
#define ISOTPP_INCLUDE_TYPES_ISOTPFRAMES_HPP

/**
 * @file isotp_frames.hpp
 * @brief Validated byte-vector views over classic-CAN and CAN FD ISO-TP frames.
 *
 * These helpers are optional; IsoTpp parses frames directly. They are useful
 * for diagnostics, tests, and applications which need to inspect PCI fields.
 * Constructors taking byte vectors validate the frame and throw
 * std::invalid_argument or std::out_of_range for malformed data.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#if defined(__linux__)
#include <linux/can.h>
#endif

#include "frame_flags.hpp"
#include "frame_type.hpp"
#include "big_endian_frames.hpp"
#include "little_endian_frames.hpp"

namespace isotpp::types {

    /** Raw classic-CAN or CAN FD data bytes used by the frame views. */
    using canf_t = std::vector<std::uint8_t>;

    using frames::SingleFrame_Struct;
    using frames::FirstFrame_Struct;
    using frames::ConsecutiveFrame_Struct;
    using frames::FlowControlFrame_Struct;

    using std::string;

    /**
     * Returns the PCI type encoded in the high nibble of the first byte.
     * @throws std::invalid_argument for an empty frame or a reserved type.
     */
    FrameType frameTypeOf(const canf_t& frame);

    /**
     * @brief Polymorphic base for validated ISO-TP frame views.
     */
    class IIsoTpFrame {
        public: // +++ Destructor +++
            virtual ~IIsoTpFrame() = default;

        public: // +++ Public API +++
            virtual canf_t      getFrameData() = 0; //!< Returns only the application-data bytes carried by this CAN frame.

            virtual FrameType   getFrameType() = 0; //!< Returns the PCI frame type represented by this view.

            virtual uint16_t    getDataLength() = 0; //!< Returns the encoded/application-data length appropriate to this frame type.

            virtual void        transfer() = 0; //!< Revalidates and transfers raw bytes into the typed view.

            canf_t              operator*() { return getFrameData(); }

        #if defined(__linux__)
            operator can_frame() const; //!< Converts payload bytes into a zero-initialized SocketCAN frame.
        #endif

            operator string() const; //!< Converts the raw frame bytes to a binary string (not hexadecimal text).

        protected: // +++ Constructor / Destructor +++
            explicit IIsoTpFrame(size_t size);
            explicit IIsoTpFrame(const canf_t& frame, size_t maximumSize = 64U);
            IIsoTpFrame(const IIsoTpFrame&) = default;

        protected: // +++ Protected API +++
            canf_t&     getCanFrame() { return m_canFrame; }
            size_t&     getFrameSize() { return m_frameSize; }

        protected: // +++ Frame storage for typed derived views +++
            canf_t m_canFrame;
            size_t m_frameSize;
    };

    /**
     * @brief Single-frame view using the compact or CAN FD escaped length form.
     */
    class SingleFrame final : public IIsoTpFrame {
        public:
            /** Allocates a single frame with @p size total CAN data bytes. */
            explicit SingleFrame(size_t size);
            /** Parses and validates a raw single frame. */
            explicit SingleFrame(const canf_t& frame);
            /** Reinterprets and validates another frame view as a single frame. */
            explicit SingleFrame(const IIsoTpFrame& frame);

            canf_t getFrameData() override;
            FrameType getFrameType() override { return FrameType::SINGLE_FRAME; }
            std::uint16_t getDataLength() override;
            void transfer() override;
    };

    /**
     * @brief First-frame view for a segmented application payload.
     */
    class FirstFrame final : public IIsoTpFrame {
        public:
            /** Allocates a legal 8..64-byte first-frame data field. */
            explicit FirstFrame(size_t size);
            /** Parses and validates a raw first frame. */
            explicit FirstFrame(const canf_t& frame);
            /** Reinterprets and validates another frame view as a first frame. */
            explicit FirstFrame(const IIsoTpFrame& frame);

            canf_t getFrameData() override;
            FrameType getFrameType() override { return FrameType::FIRST_FRAME; }
            std::uint16_t getDataLength() override;
            /** Returns the full 12-bit or escaped 32-bit application payload length. */
            std::uint32_t getExtendedDataLength();
            void transfer() override;

        private:
            size_t payloadOffset() const;
    };

    /**
     * @brief Consecutive-frame view carrying a sequence number and payload bytes.
     */
    class ConsecutiveFrame final : public IIsoTpFrame {
        public:
            /** Allocates a consecutive frame with @p size total CAN data bytes. */
            explicit ConsecutiveFrame(size_t size);
            /** Parses and validates a raw consecutive frame. */
            explicit ConsecutiveFrame(const canf_t& frame);
            /** Reinterprets and validates another frame view as a consecutive frame. */
            explicit ConsecutiveFrame(const IIsoTpFrame& frame);

            canf_t getFrameData() override;
            FrameType getFrameType() override { return FrameType::CONSECUTIVE_FRAME; }
            std::uint16_t getDataLength() override;
            /** Returns the low-nibble sequence number (0..15). */
            std::uint8_t getSequenceNumber();
            void transfer() override;
    };

    /**
     * @brief Flow-control view containing status, block size, and STmin.
     */
    class FlowControlFrame final : public IIsoTpFrame {
        public:
            /** Allocates a flow-control frame with at least three CAN data bytes. */
            explicit FlowControlFrame(size_t size);
            /** Parses and validates a raw flow-control frame. */
            explicit FlowControlFrame(const canf_t& frame);
            /** Reinterprets and validates another frame view as flow control. */
            explicit FlowControlFrame(const IIsoTpFrame& frame);

            canf_t getFrameData() override { return canf_t(); }
            FrameType getFrameType() override { return FrameType::FLOW_CONTROL_FRAME; }
            std::uint16_t getDataLength() override { return 0; }
            /** Returns Continue, Wait, or Abort/Overflow. */
            FlowControlFlag getFlowControlFlag();
            /** Returns the permitted consecutive-frame block size; zero means unlimited. */
            std::uint8_t getNextBlockSize();
            /** Returns the raw ISO-TP STmin encoding byte. */
            std::uint8_t getFrameSeparationTime();
            void transfer() override;
    };

} // namespace isotpp::types

#endif
