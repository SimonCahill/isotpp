/**
 * @file return_value.hpp
 * @author Simon Cahill (contact@simonc.eu)
 * @brief Contains the different return values possible with isotpp
 * @version 0.1
 * @date 2022-10-16
 * 
 * @copyright Copyright (c) 2022 Simon Cahill
 */

#ifndef ISOTPP_INCLUDE_TYPES_RETURNVALUE_HPP
#define ISOTPP_INCLUDE_TYPES_RETURNVALUE_HPP

namespace isotpp { namespace types {

    /**
     * @brief Enumerations of return values for the IsoTpp class.
     */
    enum class ReturnValue {
        /**
         * @brief Everything went to plan.
         */
        SUCCESS             = 0,

        /** A callback or underlying CAN transmission failed. */
        ERROR               = 1,

        /**
         * @brief A transmission is currently already in progress.
         */
        IN_PROGRESS         = 2,

        /** The peer rejected a transfer for overflow, or a payload cannot be encoded. */
        OVERFLOW_OCCURRED   = 3,

        /** A frame arrived in the wrong state or with the wrong sequence number. */
        UNEXPECTED_FRAME    = 4,

        /** The announced inbound payload exceeds the configured receive limit. */
        BUFFER_FULL         = 5,

        /**
         * @brief A timeout error has occurred. The client no longer responded.
         */
        TIMEOUT_OCCURRED    = 6,

        /**
         * @brief The frame was an unexpected size.
         */
        INVALID_LENGTH      = 7,

        /** No complete application message is waiting to be read. */
        NO_DATA             = 8,

        /** A flow-control frame contained a reserved/invalid status. */
        INVALID_FLOW_STATUS = 9
    };

} /* namespace types */ } /* namespace isotpp */

#endif // ISOTPP_INCLUDE_TYPES_RETURNVALUE_HPP
