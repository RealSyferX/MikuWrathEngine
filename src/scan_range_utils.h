#pragma once

#include "types.h"
#include <limits>
#include <vector>

// An exclusive-end scan interval. Keeping the end out of Scanner's public
// interface avoids accidental overflow from converting an end address to size.
struct NormalizedScanRange {
    uintptr_t base = 0;
    size_t size = 0;
};

// Validates [start, end) and converts it to Scanner's base/size form. This is
// deliberately process-independent so UI parsing and range arithmetic can be
// tested without attaching to a process.
inline bool NormalizeScanRange(uintptr_t start, uintptr_t end, NormalizedScanRange& out) {
    if (start == 0 || end <= start) return false;

    uintptr_t length = end - start; // Safe only after the ordering check above.
    if (length > (uintptr_t)std::numeric_limits<size_t>::max()) return false;

    out.base = start;
    out.size = (size_t)length;
    return true;
}

// Returns true when [range.base, range.base + range.size) overlaps a readable
// committed region returned by ProcessManager::EnumerateRegions. Region ends
// are saturated so malformed/extreme inputs cannot wrap during the check.
inline bool ScanRangeIntersectsRegions(const NormalizedScanRange& range,
                                       const std::vector<MemoryRegion>& regions) {
    if (range.base == 0 || range.size == 0) return false;

    uintptr_t rangeEnd = std::numeric_limits<uintptr_t>::max();
    if (range.size <= std::numeric_limits<uintptr_t>::max() - range.base)
        rangeEnd = range.base + (uintptr_t)range.size;
    for (const auto& region : regions) {
        if (region.size == 0) continue;
        uintptr_t regionEnd = std::numeric_limits<uintptr_t>::max();
        if (region.size <= std::numeric_limits<uintptr_t>::max() - region.base)
            regionEnd = region.base + (uintptr_t)region.size;
        if (region.base < rangeEnd && regionEnd > range.base) return true;
    }
    return false;
}
