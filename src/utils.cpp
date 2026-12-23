// Numbers as text (without <sstream>, which is large on a PSP)
#include "utils.hpp"

#include <cstdio>
#include <cstdlib>

std::string Utils::to_string(int i) {
    char b[16];
    std::snprintf(b, sizeof b, "%d", i);
    return b;
}
std::string Utils::to_string(char c) { return std::string(1, c); }
std::string Utils::to_hex_string(int i) {
    char b[16];
    std::snprintf(b, sizeof b, "%x", unsigned(i));
    return b;
}
uint32_t Utils::from_hex_string(std::string s) { return uint32_t(std::strtoul(s.c_str(), nullptr, 16)); }
