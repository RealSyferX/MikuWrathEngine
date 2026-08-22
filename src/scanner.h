#pragma once
#include "types.h"
#include "process_manager.h"
#include <atomic>
#include <mutex>
#include <thread>

class Scanner {
public:
    Scanner() = default;
    ~Scanner();

    void SetProcess(ProcessManager* pm) { m_pm = pm; }

    // Restrict scanning to a memory range (e.g. a single module).
    // base=0, size=0 means scan all regions.
    void SetScanRange(uintptr_t base, size_t size) { m_scanBase = base; m_scanSize = size; }

    // scanType: 0=exact, 1=bigger, 2=smaller, 3=between, 4=unknown
    void NewScanAsync(ValueType type, int scanType,
                      const std::string& valueStr, const std::string& valueStr2,
                      bool hex, bool writableOnly);

    // nextScanType: 0=exact, 1=bigger, 2=smaller, 3=between,
    //               4=changed, 5=unchanged, 6=increased, 7=decreased
    bool NextScanAsync(int nextScanType,
                       const std::string& valueStr, const std::string& valueStr2,
                       bool hex);

    void Reset();

    bool IsScanning() const { return m_scanning; }
    void RequestCancel() { m_scanning.store(false, std::memory_order_relaxed); }
    float GetProgress() const { return m_progress; }
    size_t GetResultCount() const;
    bool IsFirstScan() const { return m_firstScan.load(std::memory_order_acquire); }
    ValueType GetValueType() const { return m_valueType; }

    std::vector<uintptr_t> GetResultsCopy() const;
    std::string ReadValueString(uintptr_t addr) const;

    // User-readable reason the most recent next scan refused to run (invalid
    // numeric target, or a relative operator after a cancelled prev-value
    // snapshot). Empty when the scan ran normally or was only cancelled.
    // NextScanAsync returns true before the worker discovers the refusal, so
    // the UI polls this once it observes IsScanning() drop.
    std::string LastRejectReason() const;

    struct BytePattern {
        std::vector<uint8_t> bytes;
        std::vector<bool> mask;
        bool valid = false;
    };
    static BytePattern ParseAOB(const std::string& pattern);

    const BytePattern& GetAOBPattern() const { return m_aobPattern; }

private:
    ProcessManager* m_pm = nullptr;
    mutable std::mutex m_mutex;
    std::atomic<bool> m_scanning{false};
    std::atomic<float> m_progress{0.0f};
    std::thread m_thread;

    std::vector<uintptr_t> m_results;
    std::atomic<bool> m_firstScan{true};
    ValueType m_valueType = ValueType::Dword;

    // For changed/unchanged: snapshot of previous values.
    // Large regions are stored as several overlapping chunks (each <= kChunk
    // bytes). data overlaps the next chunk by (m_valueSize - 1) bytes so a
    // value straddling a chunk boundary is still fully readable; emitLen is
    // the number of leading offsets this chunk is responsible for emitting so
    // the same absolute address is never produced twice. emitLen == 0 means
    // "emit all readable offsets" (a non-chunked / legacy snapshot).
    struct RegionSnapshot {
        uintptr_t base = 0;
        std::vector<uint8_t> data;
        size_t emitLen = 0;
    };
    std::vector<RegionSnapshot> m_snapshot;
    std::atomic<bool> m_hasSnapshot{false};
    std::atomic<size_t> m_cachedResultCount{0};

    // Previous values for explicit results (changed/unchanged/increased/decreased)
    std::vector<uint8_t> m_prevValues;
    // True only when m_prevValues was filled completely; a snapshot cut short
    // by a cancel request keeps zero-filled placeholders in its tail, so
    // relative operators must refuse to filter against it. Guarded by m_mutex.
    bool m_prevValuesValid = false;
    // Refusal message for the most recent next scan. Guarded by m_mutex like
    // the other cross-thread result state: workers clear it on entry and
    // populate it strictly before dropping m_scanning, so a UI that observes
    // completion always reads a settled value through LastRejectReason().
    std::string m_lastRejectReason;
    // Scan parameters. Written by NewScanAsync/NextScanAsync on the UI thread
    // BEFORE the worker thread is constructed (std::thread construction gives
    // the worker a happens-before edge), then only read by workers — so no
    // lock is required for these fields.
    size_t m_valueSize = 0;

    BytePattern m_aobPattern;
    std::string m_searchString;

    // Scan range restriction (0/0 = scan everything)
    uintptr_t m_scanBase = 0;
    size_t m_scanSize = 0;

    void NewScanWorker(ValueType type, int scanType,
                       std::string valueStr, std::string valueStr2,
                       bool hex, bool writableOnly);

    bool NextScanWorker(int nextScanType,
                        std::string valueStr, std::string valueStr2,
                        bool hex);

    double ToDouble(const uint8_t* data) const;
    // Integer-aware read that avoids the precision loss of routing large
    // 8-byte values through double (uint64_t -> double loses bits above 2^53).
    uint64_t ToUInt64(const uint8_t* data) const;
    // True for Byte/Word/Dword/Qword — the types that must use integer
    // comparisons rather than the double path (which is for Float32/Float64).
    bool IsIntegerValueType() const;
    std::string FormatValue(const uint8_t* data) const;
    bool ParseAndWrite(const std::string& str, uint8_t* out, size_t size, bool hex) const;
    void StorePrevValues();
    // Publish (reason != nullptr) or clear (reason == nullptr) the next-scan
    // refusal message under m_mutex. See m_lastRejectReason.
    void SetRejectReason(const char* reason);
};
