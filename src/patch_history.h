#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// Process-independent state for reversible target-memory patches.  The caller
// performs reads/writes and only advances this state after the write succeeds.
struct PatchRecord {
    uintptr_t address = 0;
    std::vector<uint8_t> original;
    std::vector<uint8_t> replacement;
    std::string label;

    size_t RetainedBytes() const { return original.size() + replacement.size(); }
};

class PatchHistory {
public:
    explicit PatchHistory(size_t maxRecords = 100, size_t maxBytes = 64 * 1024)
        : m_maxRecords(maxRecords), m_maxBytes(maxBytes) {}

    void Clear() {
        m_done.clear();
        m_redo.clear();
        m_retainedBytes = 0;
    }

    void Record(PatchRecord record) {
        m_redo.clear();
        m_done.push_back(std::move(record));
        RecountAndEvict();
    }

    const PatchRecord* UndoCandidate() const {
        return m_done.empty() ? nullptr : &m_done.back();
    }

    const PatchRecord* RedoCandidate() const {
        return m_redo.empty() ? nullptr : &m_redo.back();
    }

    bool UndoMatches(const std::vector<uint8_t>& current) const {
        const PatchRecord* patch = UndoCandidate();
        return patch && current == patch->replacement;
    }

    bool RedoMatches(const std::vector<uint8_t>& current) const {
        const PatchRecord* patch = RedoCandidate();
        return patch && current == patch->original;
    }

    void CompleteUndo() {
        if (m_done.empty()) return;
        m_redo.push_back(std::move(m_done.back()));
        m_done.pop_back();
        RecountAndEvict();
    }

    void CompleteRedo() {
        if (m_redo.empty()) return;
        m_done.push_back(std::move(m_redo.back()));
        m_redo.pop_back();
        RecountAndEvict();
    }

    bool CanUndo() const { return !m_done.empty(); }
    bool CanRedo() const { return !m_redo.empty(); }
    size_t UndoCount() const { return m_done.size(); }
    size_t RedoCount() const { return m_redo.size(); }
    size_t RetainedBytes() const { return m_retainedBytes; }

private:
    void RecountAndEvict() {
        m_retainedBytes = 0;
        for (const auto& patch : m_done) m_retainedBytes += patch.RetainedBytes();
        for (const auto& patch : m_redo) m_retainedBytes += patch.RetainedBytes();

        // New patches always clear redo, so evicting the oldest completed edit
        // preserves the usual undo ordering. A single oversized edit is kept.
        while (m_done.size() + m_redo.size() > m_maxRecords ||
               (m_retainedBytes > m_maxBytes && m_done.size() + m_redo.size() > 1)) {
            if (!m_done.empty()) {
                m_retainedBytes -= m_done.front().RetainedBytes();
                m_done.erase(m_done.begin());
            } else {
                m_retainedBytes -= m_redo.front().RetainedBytes();
                m_redo.erase(m_redo.begin());
            }
        }
    }

    size_t m_maxRecords;
    size_t m_maxBytes;
    size_t m_retainedBytes = 0;
    std::vector<PatchRecord> m_done;
    std::vector<PatchRecord> m_redo;
};
