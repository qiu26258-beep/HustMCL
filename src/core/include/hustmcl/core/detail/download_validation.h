#pragma once

#include <algorithm>
#include <string_view>

namespace hustmcl::core::detail {
inline bool validHex(std::string_view value, std::size_t expectedLength)
{
    return value.size() == expectedLength && std::all_of(value.begin(), value.end(), [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}
inline bool validSha1(std::string_view value)
{
    return validHex(value, 40);
}
inline bool validSha256(std::string_view value)
{
    return validHex(value, 64);
}
} // namespace hustmcl::core::detail
