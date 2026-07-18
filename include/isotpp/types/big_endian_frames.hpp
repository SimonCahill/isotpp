/**
 * @file big_endian_frames.hpp
 * @author Simon Cahill (contact@simonc.eu)
 * @brief Contains the declaration of the different frame types used for big endian (be) machines.
 * @version 0.1
 * @date 2022-10-16
 *
 * @copyright Copyright (c) 2022 Simon Cahill
 */

#ifndef ISOTPP_INCLUDE_TYPES_BIGENDIANFRAMES_HPP
#define ISOTPP_INCLUDE_TYPES_BIGENDIANFRAMES_HPP

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__

#include <stdint.h>

#include "frame_flags.hpp"
#include "frame_type.hpp"

#if defined(_MSC_VER)
#pragma pack(push, 1)
#define ISOTPP_PACKED
#else
#define ISOTPP_PACKED __attribute__((packed))
#endif

namespace isotpp::types::frames {

    /**
     * @brief Provides the protocol-control byte layout for big-endian frames.
     *
     * @remarks This is the Protocol Control Information (PCI)
     */
    struct BaseFrame_Struct {
        FrameType       frameType: 4; //!< The frame type
        uint8_t         reserved: 4; //!< First nybble of the message.
        uint8_t         reservedData[7]; //!< The rest of the CAN frame
    } ISOTPP_PACKED;

    /**
     * @brief Represents a single frame sent via CAN.
     *
     * @remarks A single frame has max. 7 data bytes and 1 control byte, containing the data length and frame type.
     */
    struct SingleFrame_Struct {
        FrameType       frameType: 4; //!< The second nybble of the message. Equal to SINGLE_FRAME.
        uint8_t         dataLength: 4; //!< First nybble of the message, containing the data length (0-7)
        uint8_t         frameData[7]; //!< The actual data sent with the frame
    } ISOTPP_PACKED;

    /**
     * @brief Represents the conventional 12-bit first-frame wire layout.
     *
     * @remarks The PCI contains 12 bits for the total application-data length,
     * leaving six payload bytes. The
     * ISO 15765-2:2016 32-bit escape reuses the same eight wire bytes but stores
     * its length in bytes 2..5 and therefore carries two payload bytes; inspect
     * that form through FirstFrame rather than this conventional layout.
     */
    struct FirstFrame_Struct {
        FrameType       frameType: 4; //!< The frame type. Equal to FIRST_FRAME.
        uint8_t         dataLengthHigh: 4; //!< First nybble of the message containing the four high-bits of the data length
        uint8_t         dataLengthLow; //!< The low 8 bits of the data length (equaling 12 bits total length)
        uint8_t         frameData[6]; //!< Six bytes of actual possible data. Remember, we lost one byte to the higher capacity
    } ISOTPP_PACKED;

    /**
     * @brief A segmented-transfer frame with a rolling 4-bit sequence number.
     *
     * The sequence rolls from 15 to 0 and continues across flow-control blocks.
     * These frames contain up to 7 bytes of data.
     */
    struct ConsecutiveFrame_Struct {
        FrameType       frameType: 4; //!< Second nybble of the message. Equal to CONSECUTIVE_FRAME
        uint8_t         frameIndex: 4; //!< First nybble of the message. Contains the frame's index.
        uint8_t         frameData[7]; //!< The next load of data sent with this frame
    } ISOTPP_PACKED;

    /**
     * @brief Flow-control frame. These frames tell the server how to proceed with the transmission.
     */
    struct FlowControlFrame_Struct {
        FrameType       frameType: 4; //!< The frame type. Equal to FLOW_CONTROL_FRAME.
        FlowControlFlag flowControlFlag: 4; //!< First nybble of the message. Contains the flow control flags (continue, wait, overflow/abort)
        uint8_t         blockSize; //!< The amount of frames to send before next flow-control frame.
        uint8_t         frameSeparationTime; //!< The separation time (in ms) between sending frames. <= 127 = millis. 0xf1 - 0xf9 100 to 900 microseconds
    } ISOTPP_PACKED;

} /* namespace isotpp::types::frames */

#if defined(_MSC_VER)
#pragma pack(pop)
#endif
#undef ISOTPP_PACKED

#endif // big endian
#endif // ISOTPP_INCLUDE_TYPES_BIGENDIANFRAMES_HPP
