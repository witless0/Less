#pragma once
#include "less_runtime.hpp"

// Correct rounding and locale-independent float conversion live at this narrow
// native boundary. Text algorithms and integer/bool parsing are written in Less.
namespace less_rt {
template <class T> int parse_finite_decimal(const u8 *bytes, std::size_t count, T *output) {
    if (!count || !bytes || !output)
        return 0;
    const char *first = reinterpret_cast<const char *>(bytes);
    const char *last = first + count;
    if (*first == '+') {
        ++first;
        if (first == last || *first == '+' || *first == '-')
            return 0;
    }
    T value{};
    auto result = std::from_chars(first, last, value, std::chars_format::general);
    if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(value))
        return 0;
    *output = value;
    return 1;
}
} // namespace less_rt

namespace less_game::text {
inline int ls_parseFloat(const less_rt::u8 *bytes, std::size_t count, float *output) {
    return less_rt::parse_finite_decimal(bytes, count, output);
}
inline int ls_parseDouble(const less_rt::u8 *bytes, std::size_t count, double *output) {
    return less_rt::parse_finite_decimal(bytes, count, output);
}
} // namespace less_game::text
