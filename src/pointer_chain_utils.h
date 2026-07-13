#pragma once
#include <cstdint>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

// Add a signed displacement without relying on implementation-defined signed
// overflow. This is shared by runtime resolution and unit tests.
inline bool AddSignedAddress(uintptr_t base, int64_t offset, uintptr_t& out) {
    if (offset >= 0) {
        const uintptr_t amount = static_cast<uintptr_t>(offset);
        if (amount > std::numeric_limits<uintptr_t>::max() - base) return false;
        out = base + amount;
    } else {
        // Avoid negating INT64_MIN: -(x + 1) + 1 is representable as uint64_t.
        const uint64_t amount = static_cast<uint64_t>(-(offset + 1)) + 1;
        if (amount > base) return false;
        out = base - static_cast<uintptr_t>(amount);
    }
    return true;
}

// Parse CE-style signed hexadecimal offsets separated by commas and/or
// whitespace. Every token must be complete; decimal-looking values are hex.
inline bool ParseSignedHexOffsetList(const std::string& text, size_t maxDepth,
                                     std::vector<int64_t>& offsets, std::string* error = nullptr) {
    offsets.clear();
    auto fail = [&](const char* message) { if (error) *error = message; return false; };
    size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && (std::isspace((unsigned char)text[pos]) || text[pos] == ',')) ++pos;
        if (pos == text.size()) break;
        const size_t begin = pos;
        bool negative = false;
        if (text[pos] == '+' || text[pos] == '-') negative = text[pos++] == '-';
        if (pos + 2 <= text.size() && text[pos] == '0' && (text[pos + 1] == 'x' || text[pos + 1] == 'X')) pos += 2;
        const size_t digits = pos;
        while (pos < text.size() && std::isxdigit((unsigned char)text[pos])) ++pos;
        if (digits == pos) return fail("Each offset must be signed hexadecimal");
        if (pos < text.size() && !std::isspace((unsigned char)text[pos]) && text[pos] != ',')
            return fail("Invalid character in offset list");
        errno = 0;
        const std::string magnitudeText = text.substr(digits, pos - digits);
        const unsigned long long magnitude = std::strtoull(magnitudeText.c_str(), nullptr, 16);
        if (errno == ERANGE || magnitude > (negative ? 0x8000000000000000ull : 0x7FFFFFFFFFFFFFFFull))
            return fail("Offset is outside signed 64-bit range");
        if (offsets.size() >= maxDepth) return fail("Pointer chain exceeds maximum depth");
        int64_t value;
        if (negative) value = magnitude == 0x8000000000000000ull ? std::numeric_limits<int64_t>::min() : -static_cast<int64_t>(magnitude);
        else value = static_cast<int64_t>(magnitude);
        offsets.push_back(value);
        (void)begin;
    }
    if (offsets.empty()) return fail("Enter at least one pointer offset");
    return true;
}

inline bool IsAddressExpressionSyntax(const std::string& text) {
    size_t first = 0, last = text.size();
    while (first < last && std::isspace((unsigned char)text[first])) ++first;
    while (last > first && std::isspace((unsigned char)text[last - 1])) --last;
    if (first == last) return false;
    const std::string trimmed = text.substr(first, last - first);
    const size_t plus = trimmed.find('+');
    if (plus != std::string::npos && (plus == 0 || plus + 1 == trimmed.size() || trimmed.find('+', plus + 1) != std::string::npos)) return false;
    const std::string value = plus == std::string::npos ? trimmed : trimmed.substr(plus + 1);
    size_t pos = (value.size() >= 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) ? 2 : 0;
    if (pos == value.size()) return false;
    for (; pos < value.size(); ++pos) if (!std::isxdigit((unsigned char)value[pos])) return false;
    return true;
}
