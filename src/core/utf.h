#pragma once
#include "core/types.h"
#include <algorithm>
#include <string_view>

namespace px {
inline constexpr char32_t invalidCode = 0x110000;
inline constexpr char invalidUnicode[] = "invalid Unicode sequence";
// Instrument tags and extensions use ASCII folding. Preserve every byte of non-ASCII text.
constexpr char asciiLower(char c) {
    return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c;
}
Text asciiLower(Text text);
inline bool asciiEqual(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](char x, char y) { return asciiLower(x) == asciiLower(y); });
}

// Snap a byte offset in validated text out of a partial code point. End is a valid boundary.
size_t utf8Floor(std::string_view text, size_t offset);
size_t utf8Ceil(std::string_view text, size_t offset);
char32_t nextUtf8(std::string_view text, size_t& offset);
bool validUtf8(std::string_view text);
bool appendUtf8(Text& out, char32_t code);
std::u16string utf16(std::string_view text, Text& error);
Text utf8(std::u16string_view text, Text& error);
}
