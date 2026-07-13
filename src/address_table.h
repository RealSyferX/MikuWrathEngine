#pragma once
#include "types.h"
#include "process_manager.h"
#include <algorithm>
#include <vector>
#include <string>

class AddressTable {
public:
    std::vector<AddressEntry>& Entries() { return m_entries; }

    void Add(uintptr_t addr, ValueType type, const char* desc = "");
    bool AddPointerChain(const char* baseExpression, const int64_t* offsets, size_t depth,
                         ValueType type, const char* desc = "");
    void Remove(size_t index);
    void Clear();

    // Preserve rows and their displayed values while discarding state that is
    // valid only for the currently attached target process.
    void ClearTargetState();

    void UpdateFrozen(const ProcessManager& pm, float dt);
    void UpdateValues(const ProcessManager& pm, int scrollPos, int visibleCount);

    // The UI owns focus, but freeze/value updates need a current editing flag
    // even when a row is not rendered this frame.
    void SetEditingEntry(int index);

    void Save(const char* path) const;
    void Load(const char* path);

    size_t Count() const { return m_entries.size(); }

    // Returns index of selected entry, or -1
    int GetSelected() const { return m_selected; }
    void SetSelected(int idx) { m_selected = idx; }

    int GetScrollPos() const { return m_scrollPos; }
    void SetScrollPos(int pos) { m_scrollPos = pos; }
    void ClampScroll(int maxScroll) { m_scrollPos = std::max(0, std::min(m_scrollPos, maxScroll)); }

    // Last failure reported by UpdateFrozen (cleared at the start of each pass).
    // Empty when the most recent freeze pass applied successfully.
    const char* LastFreezeError() const { return m_lastFreezeError; }
    bool HasFreezeError() const { return m_lastFreezeError[0] != '\0'; }
    bool ResolveEffectiveAddress(const ProcessManager& pm, const AddressEntry& entry,
                                 uintptr_t& address) const;

private:
    std::vector<AddressEntry> m_entries;
    float m_freezeTimer = 0.0f;
    int m_selected = -1;
    int m_scrollPos = 0;
    char m_lastFreezeError[256] = {};
};
