#pragma once
#include "process_manager.h"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Pure helpers are deliberately public so their boundary behaviour can be
// tested without opening a process.
struct PointerScanModule {
    uintptr_t base = 0;
    size_t size = 0;
    std::string name;
};

bool PointerScanValueInRange(uintptr_t value, uintptr_t target, uintptr_t maxOffset);
bool PointerScanMakeOffset(uintptr_t pointerValue, uintptr_t target, int64_t& offset);
bool PointerScanCanExpand(size_t depth, size_t maxDepth, size_t resultCount, size_t resultCap);
bool PointerScanHasCycle(const std::vector<uintptr_t>& visited, uintptr_t address);
std::string PointerScanFormatBase(uintptr_t storageAddress, const std::vector<PointerScanModule>& modules);

struct PointerScanConfig {
    static constexpr size_t kHardMaxDepth = 4;
    static constexpr uintptr_t kHardMaxOffset = 0x1000000; // 16 MiB
    static constexpr size_t kHardResultCap = 10000;
    // These caps bound retained graph state and expensive reverse passes. They
    // intentionally make this a responsive candidate finder rather than an
    // exhaustive Cheat Engine-style pointer database builder.
    static constexpr size_t kHardNodeBudget = 2048;
    static constexpr size_t kHardExpansionSeeds = 16;

    uintptr_t targetAddress = 0;
    size_t maxDepth = 3;
    uintptr_t maxOffset = 0x1000;
    size_t resultLimit = 1000;
    bool moduleRootsOnly = false;
};

struct PointerScanResult {
    std::string baseExpression;
    std::vector<int64_t> offsets;
};

// A deliberately bounded, reverse pointer scan. It only reads committed,
// readable pages and is independent from Scanner so normal value scans retain
// their state and cancellation semantics.
class PointerScanner {
public:
    PointerScanner() = default;
    ~PointerScanner();

    void SetProcess(ProcessManager* process) { m_process = process; }
    bool Start(const PointerScanConfig& config);
    void RequestCancel() { m_cancel.store(true, std::memory_order_relaxed); }
    void Reset();

    bool IsScanning() const { return m_scanning.load(std::memory_order_acquire); }
    bool WasCancelled() const { return m_cancelled.load(std::memory_order_acquire); }
    float Progress() const { return m_progress.load(std::memory_order_relaxed); }
    std::string Status() const;
    std::vector<PointerScanResult> ResultsCopy() const;

private:
    struct Node {
        uintptr_t storage = 0;
        std::vector<int64_t> offsets;
        std::vector<uintptr_t> visited;
    };

    ProcessManager* m_process = nullptr;
    std::atomic<bool> m_scanning{false};
    std::atomic<bool> m_cancel{false};
    std::atomic<bool> m_cancelled{false};
    std::atomic<float> m_progress{0.0f};
    std::thread m_thread;
    mutable std::mutex m_mutex;
    std::string m_status;
    std::vector<PointerScanResult> m_results;

    void Worker(PointerScanConfig config);
    std::vector<std::pair<uintptr_t, int64_t>> FindPredecessors(
        uintptr_t target, const PointerScanConfig& config,
        const std::vector<MemoryRegion>& regions, size_t pointerSize,
        size_t& scannedRegions, size_t totalRegionPasses);
};
