#pragma once
#include "types.h"
#include <string>
#include <cstdint>
#include <cstdlib>
#include <cctype>
#include <cstring>

// ============================================================
// Pure, process-independent parsing helpers.
//
// These are factored out of Scanner::ParseAndWrite and
// ProcessManager::ParseAddressString so the parsing edge cases can be
// exercised by the unit test target without a live process.
// ============================================================

// True when 'str', after skipping leading whitespace, begins with a '-' sign.
// Used to route signed decimal input through the signed parser so the result
// is consistent across integer widths regardless of platform unsigned-long size.
inline bool HasLeadingMinus(const std::string& str) {
    size_t i = 0;
    while (i < str.size() && isspace((unsigned char)str[i])) ++i;
    return i < str.size() && str[i] == '-';
}

// Parse a numeric string into 'size' raw little-endian bytes at 'out' per the
// given ValueType. Returns false on parse failure (non-numeric, out of range).
// Integer values wider than the target type are truncated to the low bytes,
// matching the historical C-style cast behavior (e.g. Byte "256" -> 0).
//
// Signed decimal input (a leading '-') is parsed with the signed counterpart
// (std::stoll) and reinterpreted into the fixed-width unsigned target via
// two's-complement truncation of the low N bytes. This makes negative values
// consistent across widths (e.g. -1 -> 0xFF / 0xFFFF / 0xFFFFFFFF /
// 0xFFFFFFFFFFFFFFFF, -128 Byte -> 0x80). Positive decimal and all hex input
// retain the unsigned path so large unsigned values (e.g. a Qword above
// INT64_MAX) still parse correctly.
inline bool ParseValueToBytes(ValueType type, const std::string& str,
                              uint8_t* out, size_t /*size*/, bool hex) {
    int base = hex ? 16 : 10;
    bool neg = !hex && HasLeadingMinus(str);
    try {
        switch (type) {
        case ValueType::Byte: {
            auto v = neg ? (uint8_t)(uint64_t)std::stoll(str, nullptr, 10)
                         : (uint8_t)std::stoul(str, nullptr, base);
            memcpy(out, &v, 1); return true;
        }
        case ValueType::Word: {
            auto v = neg ? (uint16_t)(uint64_t)std::stoll(str, nullptr, 10)
                         : (uint16_t)std::stoul(str, nullptr, base);
            memcpy(out, &v, 2); return true;
        }
        case ValueType::Dword: {
            auto v = neg ? (uint32_t)(uint64_t)std::stoll(str, nullptr, 10)
                         : (uint32_t)std::stoul(str, nullptr, base);
            memcpy(out, &v, 4); return true;
        }
        case ValueType::Qword: {
            auto v = neg ? (uint64_t)std::stoll(str, nullptr, 10)
                         : (uint64_t)std::stoull(str, nullptr, base);
            memcpy(out, &v, 8); return true;
        }
        case ValueType::Float32: {
            float v = std::stof(str);
            memcpy(out, &v, 4); return true;
        }
        case ValueType::Float64: {
            double v = std::stod(str);
            memcpy(out, &v, 8); return true;
        }
        default: return false;
        }
    } catch (...) { return false; }
}

// Parse a numeric string using the write-path contract shared with the
// scanner: decimal by default, hexadecimal only when an explicit "0x"/"0X"
// prefix follows optional leading whitespace and an optional '+'/'-' sign.
//
// This exists because the previous WriteValueString used std::stoul/stoull
// with base 0, whose auto-detection reads a leading '0' as OCTAL ("010" -> 8,
// diverging from ParseValueToBytes' decimal scan path) and rejects "08"/"09"
// outright (std::invalid_argument was swallowed by catch(...), turning edits
// and freezes into silent no-ops). Routing every integer edit through this
// helper keeps scan-then-freeze and manual writes on one parsing contract.
inline bool ParseWriteValueString(ValueType type, const std::string& str,
                                  uint8_t* out, size_t size) {
    size_t i = 0;
    while (i < str.size() && isspace((unsigned char)str[i])) ++i;
    if (i < str.size() && (str[i] == '+' || str[i] == '-')) ++i;
    const bool hex = (i + 1 < str.size()) && str[i] == '0'
                  && (str[i + 1] == 'x' || str[i + 1] == 'X');
    return ParseValueToBytes(type, str, out, size, hex);
}

// Split a "module+offset" address string into a trimmed module name and the
// parsed offset. Returns true when the string is in module-relative form
// (contains '+'); false for a plain address (caller should parse as hex).
inline bool SplitModuleOffset(const std::string& str,
                              std::string& moduleOut, uintptr_t& offsetOut) {
    size_t plus = str.find('+');
    if (plus == std::string::npos) return false;

    std::string modName = str.substr(0, plus);
    std::string offsetStr = str.substr(plus + 1);

    // Trim trailing whitespace from module name
    while (!modName.empty() && isspace((unsigned char)modName.back()))
        modName.pop_back();
    // Trim leading whitespace from offset
    size_t start = offsetStr.find_first_not_of(" \t");
    if (start != std::string::npos) offsetStr = offsetStr.substr(start);

    moduleOut = modName;
    // Cheat-Engine convention: module offsets are hexadecimal. Base 16 also
    // accepts a leading "0x" prefix, so it handles both bare and prefixed forms.
    offsetOut = (uintptr_t)strtoull(offsetStr.c_str(), nullptr, 16);
    return true;
}

// Parse a plain hexadecimal address string (optional "0x" prefix accepted).
inline uintptr_t ParsePlainHexAddress(const std::string& str) {
    return (uintptr_t)strtoull(str.c_str(), nullptr, 16);
}
