#pragma once

#include <algorithm>
#include <string_view>

namespace gamepad {

constexpr char ascii_lower(char ch) noexcept {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

constexpr bool ascii_case_insensitive_less(std::string_view left, std::string_view right) noexcept {
    return std::ranges::lexicographical_compare(left, right, {}, ascii_lower, ascii_lower);
}

constexpr bool ascii_case_insensitive_equals(std::string_view left, std::string_view right) noexcept {
    return std::ranges::equal(left, right, {}, ascii_lower, ascii_lower);
}

}
