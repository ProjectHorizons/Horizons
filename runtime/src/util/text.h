// Text helpers. ASCII alone: the bytes of any other letter in UTF-8 stay as they are.
#pragma once

#include <string>
#include <string_view>

namespace nx {

inline std::string trim(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == s.npos ? std::string() : std::string(s.substr(a, b - a + 1));
}

inline std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

}  // namespace nx
