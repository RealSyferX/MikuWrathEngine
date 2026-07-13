#include "address_table.h"
#include "value_utils.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {
bool IsValidType(int type) { return type >= 0 && type <= (int)ValueType::AOB; }
}

void AddressTable::Add(uintptr_t addr, ValueType type, const char* desc) {
    AddressEntry e;
    e.address = addr;
    e.type = type;
    if (desc && desc[0]) {
        strncpy(e.description, desc, sizeof(e.description) - 1);
    } else {
        snprintf(e.description, sizeof(e.description), "0x%llX", (unsigned long long)addr);
    }
    m_entries.push_back(e);
}

bool AddressTable::AddPointerChain(const char* baseExpression, const int64_t* offsets, size_t depth,
                                   ValueType type, const char* desc) {
    if (!baseExpression || !baseExpression[0] || !offsets || depth == 0 || depth > AddressEntry::kMaxPointerDepth)
        return false;
    AddressEntry e = {};
    e.isPointerChain = true;
    e.pointerDepth = (uint8_t)depth;
    e.type = type;
    strncpy(e.pointerBase, baseExpression, sizeof(e.pointerBase) - 1);
    memcpy(e.pointerOffsets, offsets, depth * sizeof(e.pointerOffsets[0]));
    if (desc && desc[0]) strncpy(e.description, desc, sizeof(e.description) - 1);
    else snprintf(e.description, sizeof(e.description), "Pointer: %s", e.pointerBase);
    m_entries.push_back(e);
    return true;
}

bool AddressTable::ResolveEffectiveAddress(const ProcessManager& pm, const AddressEntry& entry,
                                           uintptr_t& address) const {
    if (!entry.isPointerChain) {
        address = entry.address;
        return true;
    }
    return pm.ResolvePointerChain(entry.pointerBase, entry.pointerOffsets, entry.pointerDepth, address);
}

void AddressTable::Remove(size_t index) {
    if (index < m_entries.size()) {
        m_entries.erase(m_entries.begin() + index);
        if (m_selected >= (int)index) m_selected--;
    }
}

void AddressTable::Clear() {
    m_entries.clear();
    m_selected = -1;
}

void AddressTable::ClearTargetState() {
    for (auto& entry : m_entries) {
        entry.frozen = false;
        entry.frozenValue[0] = '\0';
        entry.isEditing = false;
    }
    m_freezeTimer = 0.0f;
    m_lastFreezeError[0] = '\0';
}

void AddressTable::SetEditingEntry(int index) {
    for (int i = 0; i < (int)m_entries.size(); ++i) {
        m_entries[i].isEditing = (i == index);
    }
}

void AddressTable::UpdateFrozen(const ProcessManager& pm, float dt) {
    // Clear previous failure before re-evaluating so a successful pass leaves
    // the buffer empty and the UI stops showing a stale error.
    m_lastFreezeError[0] = '\0';
    m_freezeTimer += dt;
    if (m_freezeTimer < 0.01f) return;
    m_freezeTimer = 0.0f;
    for (auto& e : m_entries) {
        if (e.frozen && e.frozenValue[0] && !e.isEditing) {
            uintptr_t address = 0;
            bool ok = ResolveEffectiveAddress(pm, e, address) &&
                      ::WriteValueString(pm, address, e.type, e.frozenValue);
            if (!ok) {
                snprintf(m_lastFreezeError, sizeof(m_lastFreezeError),
                         "Freeze write failed%s (type %d)", e.isPointerChain ? " (unresolved pointer chain)" : "",
                         (int)e.type);
            }
        }
    }
}

void AddressTable::UpdateValues(const ProcessManager& pm, int scrollPos, int visibleCount) {
    int start = std::max(0, scrollPos);
    int end = std::min(scrollPos + visibleCount, (int)m_entries.size());
    for (int i = start; i < end; i++) {
        if (!m_entries[i].isEditing && !m_entries[i].frozen) {
            uintptr_t address = 0;
            std::string val = ResolveEffectiveAddress(pm, m_entries[i], address)
                ? ::ReadValueString(pm, address, m_entries[i].type) : "??";
            strncpy(m_entries[i].editValue, val.c_str(), sizeof(m_entries[i].editValue) - 1);
            m_entries[i].editValue[sizeof(m_entries[i].editValue) - 1] = '\0';
        }
    }
}

void AddressTable::Save(const char* path) const {
    std::ofstream f(path);
    if (!f) return;
    // MWT2 uses tab-separated fields terminated by newlines and has no escaping,
    // so any embedded tab/carriage-return/newline in a text field would desync
    // the record and cause Load to mis-parse every following field. Replace those
    // control characters with spaces on a local copy before writing.
    auto sanitize = [](const char* src) {
        std::string s(src);
        for (char& c : s) {
            if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        }
        return s;
    };
    f << "MWT3\t1\n";
    for (auto& e : m_entries) {
        f << (int)e.type << "\t" << e.address << "\t" << e.frozen << "\t"
          << sanitize(e.editValue) << "\t" << sanitize(e.description) << "\t"
          << e.isPointerChain << "\t" << sanitize(e.pointerBase) << "\t" << (unsigned)e.pointerDepth;
        for (size_t i = 0; i < e.pointerDepth; ++i) f << "\t" << e.pointerOffsets[i];
        f << "\n";
    }
}

void AddressTable::Load(const char* path) {
    std::ifstream f(path);
    if (!f) return;
    m_entries.clear();
    std::string line;
    bool firstLine = true;
    int formatRevision = 0;
    while (std::getline(f, line)) {
        if (firstLine) {
            firstLine = false;
            if (line.rfind("MWT3\t", 0) == 0) {
                formatRevision = 3;
                continue;
            }
            if (line.rfind("MWT2\t", 0) == 0) {
                formatRevision = 2;
                continue;
            }
        }
        if (formatRevision != 0) {
            std::istringstream iss(line);
            std::string typeStr, addrStr, frozenStr, valStr, descStr;
            std::getline(iss, typeStr, '\t');
            std::getline(iss, addrStr, '\t');
            std::getline(iss, frozenStr, '\t');
            std::getline(iss, valStr, '\t');
            if (formatRevision >= 3) std::getline(iss, descStr, '\t');
            else std::getline(iss, descStr);
            AddressEntry e = {};
            int typeInt;
            try {
                typeInt = std::stoi(typeStr);
                e.address = (uintptr_t)std::stoull(addrStr);
                e.frozen = (std::stoi(frozenStr) != 0);
            } catch (...) { continue; }
            if (!IsValidType(typeInt)) continue;
            e.type = (ValueType)typeInt;
            strncpy(e.editValue, valStr.c_str(), sizeof(e.editValue) - 1);
            strncpy(e.description, descStr.c_str(), sizeof(e.description) - 1);
            if (formatRevision >= 3) {
                std::string chainStr, baseStr, depthStr;
                std::getline(iss, chainStr, '\t');
                std::getline(iss, baseStr, '\t');
                std::getline(iss, depthStr, '\t');
                try {
                    if (std::stoi(chainStr) != 0) {
                        const int depth = std::stoi(depthStr);
                        if (baseStr.empty() || depth <= 0 || depth > (int)AddressEntry::kMaxPointerDepth) continue;
                        e.isPointerChain = true;
                        e.pointerDepth = (uint8_t)depth;
                        strncpy(e.pointerBase, baseStr.c_str(), sizeof(e.pointerBase) - 1);
                        for (int i = 0; i < depth; ++i) {
                            std::string offsetStr;
                            if (!std::getline(iss, offsetStr, '\t') || offsetStr.empty()) throw std::invalid_argument("missing offset");
                            e.pointerOffsets[i] = std::stoll(offsetStr);
                        }
                    }
                } catch (...) { continue; }
            }
            // A loaded frozen entry must hold its value from frozenValue; derive
            // it from the serialized editValue so freeze keeps working post-load.
            if (e.frozen) {
                strncpy(e.frozenValue, e.editValue, sizeof(e.frozenValue) - 1);
                e.frozenValue[sizeof(e.frozenValue) - 1] = '\0';
            }
            m_entries.push_back(e);
        } else {
            std::istringstream iss(line);
            int typeInt, frozen;
            uintptr_t addr;
            if (iss >> typeInt >> addr >> frozen) {
                if (!IsValidType(typeInt)) continue;
                AddressEntry e = {};
                e.type = (ValueType)typeInt;
                e.address = addr;
                e.frozen = frozen != 0;
                std::string val;
                iss >> val;
                strncpy(e.editValue, val.c_str(), sizeof(e.editValue) - 1);
                std::string desc;
                std::getline(iss >> std::ws, desc);
                strncpy(e.description, desc.c_str(), sizeof(e.description) - 1);
                if (e.frozen) {
                    strncpy(e.frozenValue, e.editValue, sizeof(e.frozenValue) - 1);
                    e.frozenValue[sizeof(e.frozenValue) - 1] = '\0';
                }
                m_entries.push_back(e);
            }
        }
    }
}
