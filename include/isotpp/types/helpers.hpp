#ifndef ISOTPP_INCLUDE_TYPES_HELPERS_HPP
#define ISOTPP_INCLUDE_TYPES_HELPERS_HPP

/**
 * @file helpers.hpp
 * @brief Small conversion helpers for integrating pointer-based CAN APIs.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace isotpp::types {

    using std::size_t;
    using std::vector;

    /**
     * Copies @p len bytes from @p data into an owning vector.
     *
     * @param data Source bytes. A null pointer produces an empty vector.
     * @param len Number of source bytes available.
     * @param truncate When true, copy at most eight classic-CAN bytes.
     */
    inline vector<std::uint8_t> bytePtrToVector(const uint8_t* data, size_t len, bool truncate = false) {
        if (data == 0) { return vector<uint8_t>(); }

        const size_t size = truncate ? std::min<size_t>(len, 8U) : len;
        return vector<uint8_t>(data, data + size);
    }

} // namespace isotpp::types

#endif
