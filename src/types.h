#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

enum class ValueType : int {
    Byte = 0,
    Word,
    Dword,
    Qword,
    Float32,
    Float64,
    String,
    AOB
};

inline const char* ValueTypeName(ValueType t) {
    switch (t) {
    case ValueType::Byte:    return "Byte";
    case ValueType::Word:    return "2 Bytes";
    case ValueType::Dword:   return "4 Bytes";
    case ValueType::Qword:   return "8 Bytes";
    case ValueType::Float32: return "Float";
    case ValueType::Float64: return "Double";
    case ValueType::String:  return "String";
    case ValueType::AOB:     return "AOB";
    }
    return "?";
}

inline size_t ValueTypeSize(ValueType t) {
    switch (t) {
    case ValueType::Byte:    return 1;
    case ValueType::Word:    return 2;
    case ValueType::Dword:   return 4;
    case ValueType::Qword:   return 8;
    case ValueType::Float32: return 4;
    case ValueType::Float64: return 8;
    default: return 0;
    }
}

inline bool IsNumericType(ValueType t) {
    return t <= ValueType::Float64;
}

struct ProcessInfo {
    DWORD pid = 0;
    std::string name;
};

struct MemoryRegion {
    uintptr_t base = 0;
    size_t size = 0;
    DWORD protect = 0;
    bool writable = false;
};

struct AddressEntry {
    static constexpr size_t kMaxPointerDepth = 16;
    uintptr_t address = 0;
    // Direct entries use address. Pointer-chain entries retain their textual
    // base so module-relative addresses survive ASLR and are resolved on use.
    bool isPointerChain = false;
    char pointerBase[128] = {};
    int64_t pointerOffsets[kMaxPointerDepth] = {};
    uint8_t pointerDepth = 0;
    ValueType type = ValueType::Dword;
    char description[128] = {};
    bool frozen = false;
    char editValue[64] = {};
    char frozenValue[256] = {};   // canonical value to hold while frozen (decoupled from editValue)
    bool isEditing = false;
};

struct DisasmInstruction {
    uint64_t address = 0;
    uint8_t bytes[16] = {};
    uint8_t size = 0;
    char mnemonic[32] = {};
    char opStr[160] = {};
};

// ============================================================
// Clipboard helpers — shared across app, memory viewer, and UI
// ============================================================
inline void CopyToClipboard(HWND hwnd, const char* text) {
    if (!text || !OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t len = strlen(text) + 1;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, len);
    if (h) {
        if (void* p = GlobalLock(h)) {
            memcpy(p, text, len);
            GlobalUnlock(h);
            // Ownership only transfers to the system on success.
            if (!SetClipboardData(CF_TEXT, h)) {
                GlobalFree(h);
            }
        } else {
            // Lock failed: SetClipboardData never called, so we still own h.
            GlobalFree(h);
        }
    }
    CloseClipboard();
}

inline std::string PasteFromClipboard(HWND hwnd) {
    if (!OpenClipboard(hwnd)) return "";
    HANDLE h = GetClipboardData(CF_TEXT);
    std::string result;
    if (h) {
        if (const char* p = (const char*)GlobalLock(h)) {
            result = p;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return result;
}
