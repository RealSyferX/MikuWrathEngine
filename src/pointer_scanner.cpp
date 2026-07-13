#include "pointer_scanner.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>
#include <unordered_set>

namespace {
constexpr size_t kReadChunk = 1024 * 1024;

bool AddSize(uintptr_t base, size_t size, uintptr_t& end) {
    if (size > std::numeric_limits<uintptr_t>::max() - base) return false;
    end = base + static_cast<uintptr_t>(size);
    return true;
}
}

bool PointerScanValueInRange(uintptr_t value, uintptr_t target, uintptr_t maxOffset) {
    const uintptr_t low = maxOffset > target ? 0 : target - maxOffset;
    const uintptr_t high = maxOffset > std::numeric_limits<uintptr_t>::max() - target
        ? std::numeric_limits<uintptr_t>::max() : target + maxOffset;
    return value >= low && value <= high;
}

bool PointerScanMakeOffset(uintptr_t pointerValue, uintptr_t target, int64_t& offset) {
    if (target >= pointerValue) {
        const uintptr_t distance = target - pointerValue;
        if (distance > static_cast<uintptr_t>(std::numeric_limits<int64_t>::max())) return false;
        offset = static_cast<int64_t>(distance);
    } else {
        const uintptr_t distance = pointerValue - target;
        const uint64_t minMagnitude = uint64_t(1) << 63;
        if (distance > minMagnitude) return false;
        offset = distance == minMagnitude ? std::numeric_limits<int64_t>::min()
                                          : -static_cast<int64_t>(distance);
    }
    return true;
}

bool PointerScanCanExpand(size_t depth, size_t maxDepth, size_t resultCount, size_t resultCap) {
    return depth < maxDepth && resultCount < resultCap;
}

bool PointerScanHasCycle(const std::vector<uintptr_t>& visited, uintptr_t address) {
    return std::find(visited.begin(), visited.end(), address) != visited.end();
}

std::string PointerScanFormatBase(uintptr_t storageAddress, const std::vector<PointerScanModule>& modules) {
    for (const auto& module : modules) {
        uintptr_t end = 0;
        if (AddSize(module.base, module.size, end) && storageAddress >= module.base && storageAddress < end) {
            char text[256];
            std::snprintf(text, sizeof(text), "%s+%llX", module.name.c_str(),
                          static_cast<unsigned long long>(storageAddress - module.base));
            return text;
        }
    }
    char text[32];
    std::snprintf(text, sizeof(text), "%llX", static_cast<unsigned long long>(storageAddress));
    return text;
}

PointerScanner::~PointerScanner() { Reset(); }

bool PointerScanner::Start(const PointerScanConfig& requested) {
    if (!m_process || !m_process->IsOpen() || m_scanning.load()) return false;
    Reset();
    PointerScanConfig config = requested;
    config.maxDepth = std::clamp(config.maxDepth, size_t(1), PointerScanConfig::kHardMaxDepth);
    config.maxOffset = std::min(config.maxOffset, PointerScanConfig::kHardMaxOffset);
    config.resultLimit = std::clamp(config.resultLimit, size_t(1), PointerScanConfig::kHardResultCap);
    m_cancel.store(false);
    m_cancelled.store(false);
    m_progress.store(0.0f);
    {
        std::lock_guard lock(m_mutex);
        m_results.clear();
        m_status = "Preparing pointer scan...";
    }
    m_scanning.store(true, std::memory_order_release);
    m_thread = std::thread(&PointerScanner::Worker, this, config);
    return true;
}

void PointerScanner::Reset() {
    m_cancel.store(true, std::memory_order_relaxed);
    if (m_thread.joinable()) m_thread.join();
    m_scanning.store(false, std::memory_order_release);
    std::lock_guard lock(m_mutex);
    m_results.clear();
    m_status.clear();
    m_progress.store(0.0f);
}

std::string PointerScanner::Status() const { std::lock_guard lock(m_mutex); return m_status; }
std::vector<PointerScanResult> PointerScanner::ResultsCopy() const { std::lock_guard lock(m_mutex); return m_results; }

std::vector<std::pair<uintptr_t, int64_t>> PointerScanner::FindPredecessors(
    uintptr_t target, const PointerScanConfig& config, const std::vector<MemoryRegion>& regions,
    size_t pointerSize, size_t& scannedRegions, size_t totalRegionPasses) {
    std::vector<std::pair<uintptr_t, int64_t>> found;
    std::vector<uint8_t> buffer(kReadChunk + sizeof(uint64_t));
    for (const auto& region : regions) {
        if (m_cancel.load(std::memory_order_relaxed)) break;
        uintptr_t regionEnd = 0;
        if (!AddSize(region.base, region.size, regionEnd)) { ++scannedRegions; continue; }
        for (uintptr_t address = region.base; address < regionEnd;) {
            if (m_cancel.load(std::memory_order_relaxed)) break;
            const size_t remaining = static_cast<size_t>(regionEnd - address);
            const size_t requested = std::min(kReadChunk, remaining);
            const size_t read = m_process->ReadPartial(address, buffer.data(), requested);
            if (read >= pointerSize) {
                // Compute aligned offsets from the chunk start instead of
                // rounding address upward with an overflowing addition.
                const size_t remainder = static_cast<size_t>(address & (pointerSize - 1));
                const size_t firstOffset = remainder == 0 ? 0 : pointerSize - remainder;
                const size_t lastOffset = read - pointerSize;
                for (size_t offsetInChunk = firstOffset; offsetInChunk <= lastOffset; offsetInChunk += pointerSize) {
                    const uintptr_t storage = address + offsetInChunk;
                    uint64_t raw = 0;
                    std::memcpy(&raw, buffer.data() + offsetInChunk, pointerSize);
                    if (raw <= std::numeric_limits<uintptr_t>::max()) {
                        const uintptr_t value = static_cast<uintptr_t>(raw);
                        int64_t offset = 0;
                        if (PointerScanValueInRange(value, target, config.maxOffset) &&
                            PointerScanMakeOffset(value, target, offset)) {
                            found.emplace_back(storage, offset);
                            if (found.size() >= PointerScanConfig::kHardNodeBudget) return found;
                        }
                    }
                }
            }
            if (requested == 0 || address > std::numeric_limits<uintptr_t>::max() - requested) break;
            address += requested;
        }
        ++scannedRegions;
        m_progress.store(std::min(0.99f, static_cast<float>(scannedRegions) /
            static_cast<float>(std::max<size_t>(1, totalRegionPasses))), std::memory_order_relaxed);
    }
    return found;
}

void PointerScanner::Worker(PointerScanConfig config) {
    const auto finish = [this](const char* message) {
        { std::lock_guard lock(m_mutex); m_status = message; }
        m_progress.store(1.0f);
        m_scanning.store(false, std::memory_order_release);
    };
    const size_t pointerSize = m_process->Is64Bit() ? sizeof(uint64_t) : sizeof(uint32_t);
    const auto regions = m_process->EnumerateRegions(false);
    std::vector<PointerScanModule> modules;
    for (const auto& module : m_process->EnumerateModules()) modules.push_back({module.base, module.size, module.name});
    if (regions.empty()) { finish("No readable committed regions."); return; }

    size_t scannedRegions = 0;
    const size_t totalPasses = regions.size() * (1 + PointerScanConfig::kHardExpansionSeeds);
    auto first = FindPredecessors(config.targetAddress, config, regions, pointerSize, scannedRegions, totalPasses);
    std::vector<Node> frontier;
    frontier.reserve(std::min(first.size(), PointerScanConfig::kHardNodeBudget));
    for (const auto& candidate : first) {
        if (m_cancel.load()) break;
        Node node;
        node.storage = candidate.first;
        node.offsets.push_back(candidate.second);
        node.visited.push_back(candidate.first);
        frontier.push_back(std::move(node));
        if (frontier.size() >= PointerScanConfig::kHardNodeBudget) break;
    }

    std::unordered_set<std::string> dedupe;
    std::vector<PointerScanResult> output;
    for (size_t depth = 1; !frontier.empty() && depth <= config.maxDepth && !m_cancel.load(); ++depth) {
        for (const auto& node : frontier) {
            const bool isModuleRoot = std::any_of(modules.begin(), modules.end(), [&](const PointerScanModule& module) {
                uintptr_t end = 0; return AddSize(module.base, module.size, end) && node.storage >= module.base && node.storage < end;
            });
            if (!config.moduleRootsOnly || isModuleRoot) {
                PointerScanResult result{PointerScanFormatBase(node.storage, modules), node.offsets};
                std::ostringstream key; key << result.baseExpression;
                for (int64_t offset : result.offsets) key << ':' << offset;
                if (dedupe.insert(key.str()).second) output.push_back(std::move(result));
                if (output.size() >= config.resultLimit) break;
            }
        }
        if (!PointerScanCanExpand(depth, config.maxDepth, output.size(), config.resultLimit)) break;

        std::vector<Node> next;
        size_t expansionSeeds = 0;
        for (const auto& node : frontier) {
            if (m_cancel.load() || next.size() >= PointerScanConfig::kHardNodeBudget ||
                expansionSeeds++ >= PointerScanConfig::kHardExpansionSeeds) break;
            auto predecessors = FindPredecessors(node.storage, config, regions, pointerSize, scannedRegions, totalPasses);
            for (const auto& candidate : predecessors) {
                if (PointerScanHasCycle(node.visited, candidate.first)) continue;
                Node parent;
                parent.storage = candidate.first;
                parent.offsets.reserve(node.offsets.size() + 1);
                parent.offsets.push_back(candidate.second);
                parent.offsets.insert(parent.offsets.end(), node.offsets.begin(), node.offsets.end());
                parent.visited = node.visited;
                parent.visited.push_back(candidate.first);
                next.push_back(std::move(parent));
                if (next.size() >= PointerScanConfig::kHardNodeBudget) break;
            }
        }
        frontier = std::move(next);
    }
    if (m_cancel.load()) {
        m_cancelled.store(true);
        { std::lock_guard lock(m_mutex); m_results.clear(); m_status = "Pointer scan cancelled."; }
        m_progress.store(1.0f);
        m_scanning.store(false, std::memory_order_release);
        return;
    }
    {
        std::lock_guard lock(m_mutex);
        m_results = std::move(output);
        std::ostringstream status; status << "Pointer scan complete: " << m_results.size() << " chains.";
        m_status = status.str();
    }
    finish(Status().c_str());
}
