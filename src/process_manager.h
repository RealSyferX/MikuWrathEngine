#pragma once
#include "types.h"
#include <vector>
#include <string>

class ProcessManager {
public:
    std::vector<ProcessInfo> EnumerateProcesses();
    bool OpenTarget(DWORD pid);
    void CloseTarget();

    bool IsOpen() const { return m_hProcess != nullptr; }
    HANDLE GetHandle() const { return m_hProcess; }
    DWORD GetPid() const { return m_pid; }
    const std::string& GetName() const { return m_processName; }
    bool Is64Bit() const { return m_is64Bit; }
    // True only when the target was opened with VM_WRITE/VM_OPERATION access.
    // When false, the handle is a read-only fallback and all Write calls fail.
    bool CanWrite() const { return m_writable; }

    bool Read(uintptr_t addr, void* buf, size_t size) const;
    // Best-effort read: issues a single ReadProcessMemory and returns the
    // number of bytes actually read (0 on failure). Unlike Read, it does not
    // require the entire range to succeed, so callers can still use the
    // readable prefix when a request straddles the end of a committed region.
    size_t ReadPartial(uintptr_t addr, void* buf, size_t size) const;
    bool Write(uintptr_t addr, const void* buf, size_t size) const;

    std::vector<MemoryRegion> EnumerateRegions(bool writableOnly = false) const;

    std::string GetProcessPath() const;
    uintptr_t GetModuleBase(const char* moduleName = nullptr) const;

    struct ModuleInfo {
        uintptr_t base = 0;
        size_t size = 0;
        std::string name;
    };
    std::vector<ModuleInfo> EnumerateModules() const;

    // Module-relative address formatting/parsing
    std::string FormatAddress(uintptr_t addr) const;
    uintptr_t ParseAddressString(const std::string& str) const;
    // Resolves base -> dereference -> signed offset for every chain element.
    // No partial result is returned on a failed read or arithmetic overflow.
    bool ResolvePointerChain(const char* baseExpression, const int64_t* offsets,
                             size_t depth, uintptr_t& resolvedAddress) const;

private:
    // Enumerate all module handles for the target, growing the buffer until it
    // fits so processes with more than a fixed count are not silently truncated.
    bool EnumModules(std::vector<HMODULE>& out) const;

    HANDLE m_hProcess = nullptr;
    DWORD m_pid = 0;
    std::string m_processName;
    bool m_is64Bit = false;
    bool m_writable = false;

    // Lazy module cache for FormatAddress (avoids re-enumerating on every call)
    mutable std::vector<ModuleInfo> m_cachedModules;
    mutable bool m_modulesDirty = true;
};
