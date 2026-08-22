// ============================================================
// MikuWrathEngine — pure logic unit tests
//
// No external test framework. A tiny CHECK macro prints failures and
// increments a counter; main() returns non-zero if any check failed.
//
// Only genuinely pure / process-independent logic is exercised here:
//   - Scanner::ParseAOB           (public static, pure)
//   - ParseValueToBytes           (parse_utils.h — backs Scanner::ParseAndWrite)
//   - ParseWriteValueString       (parse_utils.h — backs WriteValueString)
//   - SplitModuleOffset /
//     ParsePlainHexAddress        (parse_utils.h — backs ParseAddressString)
//   - Settings::Load / Save       (settings.h — INI parse, clamping, CR/LF strip)
// ============================================================
#include "scanner.h"
#include "parse_utils.h"
#include "value_utils.h"
#include "scan_chunk.h"
#include "scan_range_utils.h"
#include "types.h"
#include "settings.h"
#include "address_table.h"
#include "patch_history.h"
#include "pointer_chain_utils.h"
#include "pointer_scanner.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        ++g_checks;                                                        \
        if (!(cond)) {                                                     \
            ++g_failures;                                                  \
            std::printf("FAIL [%s:%d] %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                  \
    } while (0)

// --- helpers ------------------------------------------------------------

static uint64_t ReadLE(const uint8_t* p, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

// ============================================================
// ParseAOB
// ============================================================
static void test_parse_aob() {
    // Valid pattern with wildcard: "7F ?? 90"
    auto p = Scanner::ParseAOB("7F ?? 90");
    CHECK(p.valid);
    CHECK(p.bytes.size() == 3);
    CHECK(p.mask.size() == 3);
    CHECK(p.bytes[0] == 0x7F && p.mask[0] == true);
    CHECK(p.mask[1] == false);            // wildcard: masked out
    CHECK(p.bytes[2] == 0x90 && p.mask[2] == true);

    // Single '?' also treated as wildcard
    auto q = Scanner::ParseAOB("AA ? BB");
    CHECK(q.valid);
    CHECK(q.bytes.size() == 3);
    CHECK(q.mask[1] == false);

    // Empty string -> invalid (no bytes)
    auto e = Scanner::ParseAOB("");
    CHECK(!e.valid);
    CHECK(e.bytes.empty());

    // Whitespace-only -> invalid
    auto ws = Scanner::ParseAOB("   ");
    CHECK(!ws.valid);

    // Non-hex token -> invalid
    auto z = Scanner::ParseAOB("ZZ");
    CHECK(!z.valid);

    // Mixed valid then invalid -> invalid (bails on the bad token)
    auto m = Scanner::ParseAOB("7F GG");
    CHECK(!m.valid);

    // Multi-digit token that overflows a byte must be rejected, not silently
    // truncated. "1234 56" previously parsed 0x1234 -> byte 0x34 and searched
    // for "34 56"; it must now be invalid with no partial bytes left behind.
    auto over = Scanner::ParseAOB("1234 56");
    CHECK(!over.valid);
    CHECK(over.bytes.empty());
    CHECK(over.mask.empty());

    // Trailing junk after a valid hex run must be rejected (not just "7F").
    auto junk = Scanner::ParseAOB("7Fzz");
    CHECK(!junk.valid);
    CHECK(junk.bytes.empty());

    // Three hex digits overflow a byte (0x1FF > 0xFF) -> invalid.
    auto wide = Scanner::ParseAOB("1FF");
    CHECK(!wide.valid);
    CHECK(wide.bytes.empty());

    // A valid pattern with a wildcard still parses: 3 entries, mask
    // {true,false,true}, bytes {0x7F,0,0x90} (wildcard byte slot is 0).
    auto ok = Scanner::ParseAOB("7F ?? 90");
    CHECK(ok.valid);
    CHECK(ok.bytes.size() == 3);
    CHECK(ok.mask.size() == 3);
    CHECK(ok.mask[0] == true && ok.mask[1] == false && ok.mask[2] == true);
    CHECK(ok.bytes[0] == 0x7F && ok.bytes[1] == 0 && ok.bytes[2] == 0x90);
}

// ============================================================
// ParseValueToBytes (backs Scanner::ParseAndWrite)
// ============================================================
static void test_parse_value_to_bytes() {
    uint8_t buf[8];

    // ---- Byte ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "255", buf, 1, false));
    CHECK(buf[0] == 255);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "FF", buf, 1, true));   // hex
    CHECK(buf[0] == 0xFF);
    // Overflow truncation: 256 -> low byte 0
    memset(buf, 0xAB, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "256", buf, 1, false));
    CHECK(buf[0] == 0);

    // ---- Word ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Word, "65535", buf, 2, false));
    CHECK(ReadLE(buf, 2) == 65535);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Word, "1234", buf, 2, true));  // hex 0x1234
    CHECK(ReadLE(buf, 2) == 0x1234);
    // Overflow truncation: 0x10000 -> 0
    CHECK(ParseValueToBytes(ValueType::Word, "10000", buf, 2, true));
    CHECK(ReadLE(buf, 2) == 0);

    // ---- Dword ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Dword, "4294967295", buf, 4, false));
    CHECK(ReadLE(buf, 4) == 0xFFFFFFFFull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Dword, "DEADBEEF", buf, 4, true));
    CHECK(ReadLE(buf, 4) == 0xDEADBEEFull);

    // ---- Qword ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "18446744073709551615", buf, 8, false));
    CHECK(ReadLE(buf, 8) == 0xFFFFFFFFFFFFFFFFull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "100000000", buf, 8, true)); // hex
    CHECK(ReadLE(buf, 8) == 0x100000000ull);
    // Value above 2^53 round-trips exactly (no double precision loss)
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "9007199254740993", buf, 8, false));
    CHECK(ReadLE(buf, 8) == 9007199254740993ull);

    // ---- Float32 ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Float32, "1.5", buf, 4, false));
    {
        float f; memcpy(&f, buf, 4);
        CHECK(f == 1.5f);
    }

    // ---- Float64 ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Float64, "2.25", buf, 8, false));
    {
        double d; memcpy(&d, buf, 8);
        CHECK(d == 2.25);
    }

    // ---- Failure cases ----
    CHECK(!ParseValueToBytes(ValueType::Dword, "notanumber", buf, 4, false));
    CHECK(!ParseValueToBytes(ValueType::Float32, "xyz", buf, 4, false));
    // String/AOB are not numeric and must be rejected here
    CHECK(!ParseValueToBytes(ValueType::String, "abc", buf, 4, false));
    CHECK(!ParseValueToBytes(ValueType::AOB, "90 90", buf, 4, false));

    // ---- Edge cases ----
    // Empty string: std::stoul throws std::invalid_argument -> returns false.
    CHECK(!ParseValueToBytes(ValueType::Byte, "", buf, 1, false));
    CHECK(!ParseValueToBytes(ValueType::Word, "", buf, 2, false));
    CHECK(!ParseValueToBytes(ValueType::Dword, "", buf, 4, false));
    CHECK(!ParseValueToBytes(ValueType::Qword, "", buf, 8, false));
    // Empty string for float types (stof/stod also throw) -> false.
    CHECK(!ParseValueToBytes(ValueType::Float32, "", buf, 4, false));
    CHECK(!ParseValueToBytes(ValueType::Float64, "", buf, 8, false));

    // Whitespace-only: std::stoul finds no digits after skipping ws -> throws
    // std::invalid_argument -> returns false.
    CHECK(!ParseValueToBytes(ValueType::Dword, "   ", buf, 4, false));
    CHECK(!ParseValueToBytes(ValueType::Float32, "   ", buf, 4, false));

    // Leading "0x" prefix with hex=true: base 16 strtoul-style parsing accepts
    // the "0x" prefix, so "0x1A" -> 0x1A (26).
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Dword, "0x1A", buf, 4, true));
    CHECK(ReadLE(buf, 4) == 0x1Aull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Word, "0xBEEF", buf, 2, true));
    CHECK(ReadLE(buf, 2) == 0xBEEFull);

    // Negative decimal input is parsed with the signed counterpart (std::stoll)
    // and reinterpreted into the fixed-width unsigned target via two's-complement
    // truncation of the low N bytes. "-1" therefore yields all-ones at EVERY
    // width, consistently (independent of the platform's unsigned-long size).
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "-1", buf, 1, false));
    CHECK(buf[0] == 0xFF);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Word, "-1", buf, 2, false));
    CHECK(ReadLE(buf, 2) == 0xFFFFull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Dword, "-1", buf, 4, false));
    CHECK(ReadLE(buf, 4) == 0xFFFFFFFFull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "-1", buf, 8, false));
    CHECK(ReadLE(buf, 8) == 0xFFFFFFFFFFFFFFFFull);

    // Byte signed boundaries: -128 -> 0x80, 127 -> 0x7F, -127 -> 0x81.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "-128", buf, 1, false));
    CHECK(buf[0] == 0x80);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "127", buf, 1, false));
    CHECK(buf[0] == 0x7F);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Byte, "-127", buf, 1, false));
    CHECK(buf[0] == 0x81);

    // Word signed boundary: -32768 -> 0x8000.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Word, "-32768", buf, 2, false));
    CHECK(ReadLE(buf, 2) == 0x8000ull);

    // Dword negative: -256 -> 0xFFFFFF00 (two's complement of 256).
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Dword, "-256", buf, 4, false));
    CHECK(ReadLE(buf, 4) == 0xFFFFFF00ull);

    // Negative Qword: -2 -> 0xFFFFFFFFFFFFFFFE, and INT64_MIN -> 0x8000...0000.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "-2", buf, 8, false));
    CHECK(ReadLE(buf, 8) == 0xFFFFFFFFFFFFFFFEull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "-9223372036854775808", buf, 8, false));
    CHECK(ReadLE(buf, 8) == 0x8000000000000000ull);

    // Leading whitespace before the sign is tolerated (isspace skip).
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Dword, "  -1", buf, 4, false));
    CHECK(ReadLE(buf, 4) == 0xFFFFFFFFull);

    // A huge negative beyond int64 range: std::stoll throws std::out_of_range,
    // caught by the existing handler -> returns false (no crash).
    CHECK(!ParseValueToBytes(ValueType::Qword, "-99999999999999999999999", buf, 8, false));

    // Large positive Qword above INT64_MAX must still parse via the unsigned
    // path (not forced through signed stoll). 0xFFFFFFFFFFFFFFFF was already
    // checked above; re-confirm a value just over INT64_MAX round-trips.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseValueToBytes(ValueType::Qword, "9223372036854775809", buf, 8, false));
    CHECK(ReadLE(buf, 8) == 9223372036854775809ull);
}

// ============================================================
// ParseWriteValueString (backs WriteValueString)
//
// The write path must agree with the scanner's ParseValueToBytes contract:
// decimal by default, explicit "0x"/"0X" prefix -> hex, leading '-' handled
// as signed two's-complement at every width. The old base-0 stoul/stoull
// parsing read "010" as octal 8 and rejected "08"/"09" (silent write failure
// via the swallowed catch(...)).
// ============================================================
static void test_parse_write_value_string() {
    uint8_t buf[8];

    // ---- "010" is DECIMAL 10, never octal 8 ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Byte, "010", buf, sizeof(buf)));
    CHECK(buf[0] == 10);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Word, "010", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 2) == 10);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Dword, "010", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 4) == 10);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Qword, "010", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 8) == 10);

    // ---- "08" / "09": previously threw std::invalid_argument under base 0,
    // which catch(...) turned into a silent write failure. Now plain decimal.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Byte, "08", buf, sizeof(buf)));
    CHECK(buf[0] == 8);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Word, "09", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 2) == 9);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Dword, "08", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 4) == 8);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Qword, "09", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 8) == 9);

    // ---- Explicit "0x" prefix still selects hexadecimal ("0x1A" -> 26) ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Dword, "0x1A", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 4) == 26);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Qword, "0xDEADBEEF", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 8) == 0xDEADBEEFull);
    // Uppercase prefix variant.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Word, "0XFF", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 2) == 255);
    // Prefix detection tolerates surrounding whitespace and a sign.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Dword, "  0x10", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 4) == 16);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Byte, "-0x10", buf, sizeof(buf)));
    CHECK(buf[0] == 0xF0);   // -16 truncated to a byte

    // ---- Signed input agrees with the scanner: "-1" -> all-ones at EVERY width ----
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Byte, "-1", buf, sizeof(buf)));
    CHECK(buf[0] == 0xFF);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Word, "-1", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 2) == 0xFFFFull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Dword, "-1", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 4) == 0xFFFFFFFFull);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Qword, "-1", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 8) == 0xFFFFFFFFFFFFFFFFull);
    // Other signed values keep two's-complement truncation semantics.
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Byte, "-128", buf, sizeof(buf)));
    CHECK(buf[0] == 0x80);
    memset(buf, 0, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Dword, "-256", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 4) == 0xFFFFFF00ull);

    // ---- Garbage must fail cleanly (caller surfaces an error, no silent write) ----
    CHECK(!ParseWriteValueString(ValueType::Byte, "notanumber", buf, sizeof(buf)));
    CHECK(!ParseWriteValueString(ValueType::Dword, "zz", buf, sizeof(buf)));
    CHECK(!ParseWriteValueString(ValueType::Dword, "", buf, sizeof(buf)));
    CHECK(!ParseWriteValueString(ValueType::Qword, "   ", buf, sizeof(buf)));

    // ---- Overflow truncation matches the scanner (low N bytes kept) ----
    memset(buf, 0xAB, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Byte, "256", buf, sizeof(buf)));
    CHECK(buf[0] == 0);
    memset(buf, 0xAB, sizeof(buf));
    CHECK(ParseWriteValueString(ValueType::Word, "65536", buf, sizeof(buf)));
    CHECK(ReadLE(buf, 2) == 0);

    // ---- WriteValueString guard: with no process open nothing may be written ----
    {
        ProcessManager pm;
        CHECK(!pm.IsOpen());
        CHECK(!WriteValueString(pm, 0x1000, ValueType::Byte, "42"));
        CHECK(!WriteValueString(pm, 0x1000, ValueType::Dword, "010"));
    }
}

// ============================================================
// Address string parsing (backs ProcessManager::ParseAddressString)
// ============================================================
static void test_address_parsing() {
    // Plain hex, no 0x prefix
    CHECK(ParsePlainHexAddress("00400000") == 0x00400000ull);
    // Plain hex, with 0x prefix
    CHECK(ParsePlainHexAddress("0x400000") == 0x400000ull);
    // Larger 64-bit value
    CHECK(ParsePlainHexAddress("7FF612340000") == 0x7FF612340000ull);

    // module+offset splitting.
    // Cheat-Engine convention: module offsets are hexadecimal. A bare offset
    // is parsed as hex, and an explicit "0x" prefix is also honored.
    std::string mod; uintptr_t off = 0;
    CHECK(SplitModuleOffset("game.exe+1A2B", mod, off));
    CHECK(mod == "game.exe");
    CHECK(off == 0x1A2B);   // bare offset parsed as hex

    // With an explicit 0x prefix the offset is parsed as hex.
    mod.clear(); off = 0;
    CHECK(SplitModuleOffset("game.exe+0x1A2B", mod, off));
    CHECK(mod == "game.exe");
    CHECK(off == 0x1A2B);   // 0x prefix -> parsed as hex

    // Bare offset parsed as hex (4096 hex == 0x4096)
    mod.clear(); off = 0;
    CHECK(SplitModuleOffset("mod.dll+4096", mod, off));
    CHECK(mod == "mod.dll");
    CHECK(off == 0x4096);

    // Trailing whitespace on module name and leading whitespace on offset trimmed
    mod.clear(); off = 0;
    CHECK(SplitModuleOffset("kernel32.dll +  0x10", mod, off));
    CHECK(mod == "kernel32.dll");
    CHECK(off == 0x10);

    // No '+' -> not module-relative
    mod = "SENTINEL"; off = 999;
    CHECK(!SplitModuleOffset("00400000", mod, off));
    CHECK(mod == "SENTINEL");   // outputs untouched on false

    // ---- Edge cases ----
    // Empty module name before '+': find('+')==0, so module is "" and the
    // rest is parsed as a hex offset. Returns true (a '+' is present).
    mod = "SENTINEL"; off = 0;
    CHECK(SplitModuleOffset("+1A2B", mod, off));
    CHECK(mod == "");           // empty module name
    CHECK(off == 0x1A2Bull);    // offset parsed as hex

    // Multiple '+': split happens on the FIRST '+' (std::string::find).
    // offsetStr becomes "1A+2B"; strtoull(base 16) parses the leading hex
    // run "1A" and stops at the second '+', yielding 0x1A.
    mod.clear(); off = 0;
    CHECK(SplitModuleOffset("game.exe+1A+2B", mod, off));
    CHECK(mod == "game.exe");   // everything before the first '+'
    CHECK(off == 0x1Aull);      // strtoull stops at the second '+'

    // Trailing '+' with no offset: offsetStr is empty, strtoull("") -> 0.
    // Still returns true because a '+' is present.
    mod.clear(); off = 999;
    CHECK(SplitModuleOffset("game.exe+", mod, off));
    CHECK(mod == "game.exe");
    CHECK(off == 0ull);         // empty offset -> 0
}

// ============================================================
// ParsePlainHexAddress edge cases
// ============================================================
static void test_plain_hex_edge() {
    // Empty string: strtoull("") has no digits to convert -> returns 0.
    CHECK(ParsePlainHexAddress("") == 0ull);
    // Non-hex garbage: strtoull("zzz", base 16) converts nothing -> returns 0.
    CHECK(ParsePlainHexAddress("zzz") == 0ull);
    // Partial hex: leading hex run is consumed until the first non-hex char.
    // "1Fzz" -> 0x1F (strtoull stops at 'z').
    CHECK(ParsePlainHexAddress("1Fzz") == 0x1Full);
    // Whitespace-only -> no digits -> 0.
    CHECK(ParsePlainHexAddress("   ") == 0ull);
}

// ============================================================
// Custom scan range normalization (process-independent)
// ============================================================
static void test_scan_range_normalization() {
    NormalizedScanRange range;

    CHECK(NormalizeScanRange(0x1000, 0x2000, range));
    CHECK(range.base == 0x1000);
    CHECK(range.size == 0x1000);

    // Zero starts and non-increasing endpoints are never valid scan ranges.
    CHECK(!NormalizeScanRange(0, 0x2000, range));
    CHECK(!NormalizeScanRange(0x2000, 0x2000, range));
    CHECK(!NormalizeScanRange(0x3000, 0x2000, range));

    // The largest representable exclusive end remains valid: subtraction is
    // safe and no end-address addition is needed to normalize it.
    const uintptr_t max = std::numeric_limits<uintptr_t>::max();
    CHECK(NormalizeScanRange(max - 1, max, range));
    CHECK(range.base == max - 1);
    CHECK(range.size == 1);

    std::vector<MemoryRegion> regions = {{0x1800, 0x400, PAGE_READONLY, false}};
    CHECK(ScanRangeIntersectsRegions(NormalizedScanRange{0x1000, 0x1000}, regions));
    CHECK(!ScanRangeIntersectsRegions(NormalizedScanRange{0x1000, 0x400}, regions));

    // An endpoint calculation near uintptr_t's limit must saturate instead of
    // wrapping to a low address and spuriously rejecting the overlap.
    regions = {{max - 4, 4, PAGE_READONLY, false}};
    CHECK(ScanRangeIntersectsRegions(NormalizedScanRange{max - 8, 16}, regions));
}

// ============================================================
// ShouldRejectRelativeNextScan (cancel-corrupted prev-value guard)
// ============================================================
static void test_should_reject_relative_next_scan() {
    // Relative operators (4=changed, 5=unchanged, 6=increased, 7=decreased)
    // depend on the previous-value snapshot: with an invalid snapshot they
    // must be rejected so no verdict is made against zero-filled
    // placeholders.
    for (int op = 4; op <= 7; ++op) {
        CHECK(ShouldRejectRelativeNextScan(false, op));
        CHECK(!ShouldRejectRelativeNextScan(true, op));
    }

    // Absolute operators (0=exact, 1=bigger, 2=smaller, 3=between) never read
    // the previous-value snapshot, so they proceed regardless of validity.
    for (int op = 0; op <= 3; ++op) {
        CHECK(!ShouldRejectRelativeNextScan(false, op));
        CHECK(!ShouldRejectRelativeNextScan(true, op));
    }

    // Boundary sanity: just outside the relative-operator band nothing is
    // rejected (unknown operators fall through to "no matches" downstream).
    CHECK(!ShouldRejectRelativeNextScan(false, 8));
    CHECK(!ShouldRejectRelativeNextScan(false, -1));

    CHECK(NextScanNeedsPrevValues(4) && NextScanNeedsPrevValues(7));
    CHECK(!NextScanNeedsPrevValues(3) && !NextScanNeedsPrevValues(8));
}

// ============================================================
// Scanner::LastRejectReason (mutex-guarded refusal accessor)
//
// The refuse paths themselves need a live target process (the worker must
// have results before it reaches its parse/validation guards), so only the
// pure default-state contract is exercised here: a fresh scanner reports no
// refusal.
// ============================================================
static void test_last_reject_reason_default() {
    Scanner s;
    CHECK(s.LastRejectReason().empty());

    // Repeated reads stay stable (each takes the internal lock).
    CHECK(s.LastRejectReason() == s.LastRejectReason());
}

// ============================================================
// ComputeScanChunks (backs the chunked large-region scan)
// ============================================================

// Verify that a chunk layout covers every matchable element offset in the
// region exactly once, that no chunk emits past what it can fully read, and
// that read/emit stay within bounds.
static void verify_chunk_coverage(size_t regionSize, size_t chunkSize, size_t elemLen) {
    auto chunks = ComputeScanChunks(regionSize, chunkSize, elemLen);

    size_t expectedEmit = (regionSize >= elemLen) ? (regionSize - elemLen + 1) : 0;
    if (expectedEmit == 0) {
        CHECK(chunks.empty());
        return;
    }

    // Reconstruct the set of absolute element offsets emitted, checking for
    // duplicates and gaps.
    std::vector<char> covered(expectedEmit, 0);
    size_t totalEmit = 0;
    for (auto& c : chunks) {
        // Chunk must stay within the region.
        CHECK(c.offset + c.readLen <= regionSize);
        // A chunk must be able to fully read every element it emits.
        CHECK(c.readLen >= elemLen);
        size_t readable = c.readLen - elemLen + 1;
        CHECK(c.emitLen <= readable);
        // No chunk larger than chunkSize.
        CHECK(c.readLen <= chunkSize);

        for (size_t k = 0; k < c.emitLen; k++) {
            size_t absOff = c.offset + k;
            CHECK(absOff < expectedEmit);   // in matchable range
            if (absOff < expectedEmit) {
                CHECK(covered[absOff] == 0); // emitted exactly once (no dupes)
                covered[absOff] = 1;
            }
        }
        totalEmit += c.emitLen;
    }

    CHECK(totalEmit == expectedEmit);
    for (size_t i = 0; i < expectedEmit; i++) CHECK(covered[i] == 1); // no gaps
}

static void test_compute_scan_chunks() {
    // Degenerate inputs -> empty layout.
    CHECK(ComputeScanChunks(0, 64, 4).empty());
    CHECK(ComputeScanChunks(100, 0, 4).empty());
    CHECK(ComputeScanChunks(100, 64, 0).empty());
    CHECK(ComputeScanChunks(3, 64, 4).empty());       // region smaller than element
    CHECK(ComputeScanChunks(100, 2, 4).empty());      // chunk smaller than element

    // Region fits in a single chunk.
    {
        auto c = ComputeScanChunks(1000, 4096, 4);
        CHECK(c.size() == 1);
        CHECK(c[0].offset == 0);
        CHECK(c[0].readLen == 1000);
        CHECK(c[0].emitLen == 1000 - 4 + 1);
    }

    // The headline case from the task: a 300MB region with a 64MB chunk and a
    // 4-byte value must produce exactly 5 chunks, and a value straddling a
    // 64MB boundary must be emitted by exactly one chunk (and be fully
    // readable there). Coverage/no-dupe over the whole 300MB range is verified
    // separately via scaled analogues below to avoid multi-hundred-MB test
    // allocations — the chunk math is scale-independent.
    {
        const size_t MB = 1024 * 1024;
        auto c = ComputeScanChunks(300 * MB, 64 * MB, 4);
        CHECK(c.size() == 5);

        // Each internal 64MB boundary must be crossed by an element that lands
        // in exactly one chunk's emit range and is fully readable there.
        for (int b = 1; b <= 4; b++) {
            size_t straddle = (size_t)b * 64 * MB - 2; // element crosses the edge
            int hits = 0;
            for (auto& ch : c) {
                if (straddle >= ch.offset && straddle < ch.offset + ch.emitLen) {
                    hits++;
                    CHECK(straddle - ch.offset + 4 <= ch.readLen); // fully readable
                }
            }
            CHECK(hits == 1); // emitted exactly once
        }
    }

    // Scaled analogues of the large-region layout (chunkSize=64) plus small
    // sizes and element widths, including exact multiples and off-by-one
    // boundaries, all verified for exact single coverage with no gaps.
    verify_chunk_coverage(300, 64, 4);  // scaled 300MB/64MB/4 -> 5 chunks
    verify_chunk_coverage(64, 64, 4);   // exactly one chunk
    verify_chunk_coverage(65, 64, 4);   // spills one element past a chunk
    verify_chunk_coverage(128, 64, 8);
    verify_chunk_coverage(128, 64, 1);
    verify_chunk_coverage(100, 16, 4);
    verify_chunk_coverage(100, 16, 1);
    verify_chunk_coverage(17, 16, 4);   // spills just past one chunk
    verify_chunk_coverage(33, 16, 4);
    verify_chunk_coverage(16, 16, 16);  // element == chunk == region
}

// ============================================================
// Settings::Load / Save (settings.h)
//
// Pure, header-only INI-style persistence: auto_attach (string, CR/LF
// stripped), font_size (atoi, clamped 6..20), debugger_type (atoi,
// clamped 0..2). Defaults: autoAttach="", fontSize=9, debuggerType=2.
// ============================================================

// Write raw bytes to a file (used to craft malformed / hand-authored INI).
static void write_file(const char* path, const char* contents) {
    FILE* f = std::fopen(path, "wb");
    if (f) {
        std::fwrite(contents, 1, std::strlen(contents), f);
        std::fclose(f);
    }
}

static void test_settings() {
    const char* kPath = "mwe_test_settings.ini";
    const char* kMissing = "nonexistent_xyz.ini";

    // Make sure a stale file from a previous run can't taint the missing-file
    // check below.
    std::remove(kMissing);

    // ---- Defaults ----
    // Confirm the documented defaults before anything else so the missing-file
    // assertions below rest on verified ground truth.
    {
        Settings s;
        CHECK(s.autoAttach[0] == '\0');   // empty by default
        CHECK(s.fontSize == 9);
        CHECK(s.debuggerType == 2);
    }

    // ---- Round-trip Save -> Load ----
    {
        Settings out;
        std::strcpy(out.autoAttach, "game.exe");
        out.fontSize = 14;
        out.debuggerType = 1;
        out.Save(kPath);

        Settings in;
        in.Load(kPath);
        CHECK(std::strcmp(in.autoAttach, "game.exe") == 0);
        CHECK(in.fontSize == 14);
        CHECK(in.debuggerType == 1);
    }

    // ---- Missing file leaves defaults untouched ----
    {
        Settings s;
        s.Load(kMissing);   // fopen fails -> early return, no mutation
        CHECK(s.autoAttach[0] == '\0');
        CHECK(s.fontSize == 9);
        CHECK(s.debuggerType == 2);
    }

    // ---- Clamping: font_size below the floor -> 6 ----
    {
        write_file(kPath, "font_size=1\n");
        Settings s;
        s.Load(kPath);
        CHECK(s.fontSize == 6);
    }

    // ---- Clamping: font_size above the ceiling -> 20 ----
    {
        write_file(kPath, "font_size=99\n");
        Settings s;
        s.Load(kPath);
        CHECK(s.fontSize == 20);
    }

    // ---- Clamping: debugger_type below 0 -> 0 ----
    {
        write_file(kPath, "debugger_type=-5\n");
        Settings s;
        s.Load(kPath);
        CHECK(s.debuggerType == 0);
    }

    // ---- Clamping: debugger_type above 2 -> 2 ----
    {
        write_file(kPath, "debugger_type=7\n");
        Settings s;
        s.Load(kPath);
        CHECK(s.debuggerType == 2);
    }

    // ---- Malformed font_size: atoi("abc")==0 -> clamped up to floor 6 ----
    {
        write_file(kPath, "font_size=abc\n");
        Settings s;
        s.Load(kPath);
        CHECK(s.fontSize == 6);
    }

    // ---- CR/LF stripping on auto_attach ----
    // A CRLF-terminated value must load with no trailing control characters.
    {
        write_file(kPath, "auto_attach=test.exe\r\n");
        Settings s;
        s.Load(kPath);
        CHECK(std::strcmp(s.autoAttach, "test.exe") == 0);
        size_t n = std::strlen(s.autoAttach);
        CHECK(n == 8);                       // exactly "test.exe"
        CHECK(s.autoAttach[n] == '\0');      // NUL-terminated at the boundary
    }

    // Clean up the temp file.
    std::remove(kPath);
}

// ============================================================
// AddressTable::Save / Load (address_table.cpp)
//
// Tab-separated MWT2 format with a legacy space-separated fallback.
// Save writes:
//     "MWT2\t1\n"
//     <type>\t<address(dec)>\t<frozen 0|1>\t<editValue>\t<description>\n
// where control chars (\t \r \n) in editValue/description are replaced
// with spaces before writing. Load validates 0 <= type <= AOB and skips
// rows whose numeric fields fail to parse (try/catch). The legacy branch
// reads whitespace-separated "type addr frozen val desc".
// ============================================================
static void test_address_table() {
    const char* kPath = "mwe_test_addrtable.mwt";

    // ---- Round-trip: distinct types, frozen flags, values, descriptions ----
    {
        AddressTable out;
        out.Add(0x00400000, ValueType::Byte, "byte_entry");
        out.Add(0x140001000ull, ValueType::Dword, "dword_entry");
        out.Add(0x7FF612340000ull, ValueType::Qword, "qword_entry");
        out.Add(0xDEAD0000, ValueType::AOB, "aob_entry");

        auto& es = out.Entries();
        CHECK(es.size() == 4);
        std::strcpy(es[0].editValue, "42");
        es[0].frozen = true;
        std::strcpy(es[1].editValue, "1000");
        es[1].frozen = false;
        std::strcpy(es[2].editValue, "9007199254740993");
        es[2].frozen = true;
        std::strcpy(es[3].editValue, "90 90 CC ??");
        es[3].frozen = false;

        out.Save(kPath);

        AddressTable in;
        in.Load(kPath);
        CHECK(in.Count() == 4);
        auto& r = in.Entries();
        CHECK(r.size() == 4);

        CHECK(r[0].address == 0x00400000);
        CHECK(r[0].type == ValueType::Byte);
        CHECK(r[0].frozen == true);
        CHECK(std::strcmp(r[0].description, "byte_entry") == 0);
        CHECK(std::strcmp(r[0].editValue, "42") == 0);

        CHECK(r[1].address == 0x140001000ull);
        CHECK(r[1].type == ValueType::Dword);
        CHECK(r[1].frozen == false);
        CHECK(std::strcmp(r[1].description, "dword_entry") == 0);
        CHECK(std::strcmp(r[1].editValue, "1000") == 0);

        CHECK(r[2].address == 0x7FF612340000ull);
        CHECK(r[2].type == ValueType::Qword);
        CHECK(r[2].frozen == true);
        CHECK(std::strcmp(r[2].description, "qword_entry") == 0);
        CHECK(std::strcmp(r[2].editValue, "9007199254740993") == 0);

        CHECK(r[3].address == 0xDEAD0000);
        CHECK(r[3].type == ValueType::AOB);
        CHECK(r[3].frozen == false);
        CHECK(std::strcmp(r[3].description, "aob_entry") == 0);
        CHECK(std::strcmp(r[3].editValue, "90 90 CC ??") == 0);
    }

    // ---- Sanitization: embedded \t and \n become spaces, no field desync ----
    {
        AddressTable out;
        out.Add(0x1000, ValueType::Dword, "");   // desc auto-filled with "0x1000"
        auto& es = out.Entries();
        CHECK(es.size() == 1);
        // Embed a tab and a newline in the description; the writer must replace
        // them with spaces so the following field (none here) and the record
        // boundary do not desync.
        std::strcpy(es[0].description, "desc\twith\nctrl");
        std::strcpy(es[0].editValue, "val\there");
        es[0].frozen = true;

        out.Save(kPath);

        AddressTable in;
        in.Load(kPath);
        CHECK(in.Count() == 1);
        auto& r = in.Entries();
        CHECK(r.size() == 1);
        // Control characters replaced by spaces on the way out.
        CHECK(std::strcmp(r[0].description, "desc with ctrl") == 0);
        CHECK(std::strcmp(r[0].editValue, "val here") == 0);
        // Fields did not desync: address/type/frozen still intact.
        CHECK(r[0].address == 0x1000);
        CHECK(r[0].type == ValueType::Dword);
        CHECK(r[0].frozen == true);
    }

    // ---- Type-range validation: type 99 and -1 rows are skipped ----
    {
        // AOB == 7, so 99 and -1 are out of range and must be dropped, while
        // the two valid rows (type 0 Byte, type 2 Dword) survive in order.
        write_file(kPath,
            "MWT2\t1\n"
            "0\t4096\t0\t11\tvalid_byte\n"
            "99\t8192\t0\t22\tbad_high\n"
            "2\t12288\t1\t33\tvalid_dword\n"
            "-1\t16384\t0\t44\tbad_neg\n");
        AddressTable in;
        in.Load(kPath);
        CHECK(in.Count() == 2);
        auto& r = in.Entries();
        CHECK(r.size() == 2);
        CHECK(r[0].type == ValueType::Byte);
        CHECK(r[0].address == 4096);
        CHECK(std::strcmp(r[0].description, "valid_byte") == 0);
        CHECK(r[1].type == ValueType::Dword);
        CHECK(r[1].address == 12288);
        CHECK(r[1].frozen == true);
        CHECK(std::strcmp(r[1].description, "valid_dword") == 0);
    }

    // ---- Malformed lines: non-numeric address/type skipped via try/catch ----
    {
        // Row 2 has a non-numeric address, row 3 a non-numeric type; both throw
        // in std::stoi/std::stoull and are caught+skipped. The surrounding valid
        // rows must still load.
        write_file(kPath,
            "MWT2\t1\n"
            "0\t100\t0\tv1\tfirst\n"
            "2\tNOTHEX\t0\tv2\tbad_addr\n"
            "abc\t200\t0\tv3\tbad_type\n"
            "3\t300\t0\tv4\tlast\n");
        AddressTable in;
        in.Load(kPath);
        CHECK(in.Count() == 2);
        auto& r = in.Entries();
        CHECK(r.size() == 2);
        CHECK(r[0].address == 100);
        CHECK(std::strcmp(r[0].description, "first") == 0);
        CHECK(r[1].address == 300);
        CHECK(r[1].type == ValueType::Qword);
        CHECK(std::strcmp(r[1].description, "last") == 0);
    }

    // ---- Legacy format: file NOT starting with "MWT2\t" -> legacy branch ----
    {
        // Legacy layout is whitespace-separated: type addr frozen val desc.
        // The description runs to end-of-line (getline after >> ws).
        write_file(kPath,
            "2 1024 0 500 legacy dword entry\n"
            "0 2048 1 7 legacy byte\n");
        AddressTable in;
        in.Load(kPath);
        CHECK(in.Count() == 2);
        auto& r = in.Entries();
        CHECK(r.size() == 2);
        CHECK(r[0].type == ValueType::Dword);
        CHECK(r[0].address == 1024);
        CHECK(r[0].frozen == false);
        CHECK(std::strcmp(r[0].editValue, "500") == 0);
        CHECK(std::strcmp(r[0].description, "legacy dword entry") == 0);
        CHECK(r[1].type == ValueType::Byte);
        CHECK(r[1].address == 2048);
        CHECK(r[1].frozen == true);
        CHECK(std::strcmp(r[1].editValue, "7") == 0);
        CHECK(std::strcmp(r[1].description, "legacy byte") == 0);
    }

    // ---- Legacy format: out-of-range type is skipped ----
    {
        write_file(kPath,
            "9 1024 0 500 bad_type\n"
            "1 2048 0 3 good_word\n");
        AddressTable in;
        in.Load(kPath);
        CHECK(in.Count() == 1);
        auto& r = in.Entries();
        CHECK(r.size() == 1);
        CHECK(r[0].type == ValueType::Word);
        CHECK(r[0].address == 2048);
        CHECK(std::strcmp(r[0].description, "good_word") == 0);
    }

    // Clean up the temp file.
    std::remove(kPath);
}

// ============================================================
// AddressTable editing state
//
// The focused table value is tracked centrally rather than only while its row
// is rendered. Clearing the focused index must clear every stale entry so a
// frozen value can resume writing after its row leaves the viewport.
// ============================================================
static void test_address_table_editing_state() {
    AddressTable table;
    table.Add(0x1000, ValueType::Dword);
    table.Add(0x2000, ValueType::Dword);
    table.Add(0x3000, ValueType::Dword);

    table.SetEditingEntry(1);
    auto& entries = table.Entries();
    CHECK(!entries[0].isEditing);
    CHECK(entries[1].isEditing);
    CHECK(!entries[2].isEditing);

    // Equivalent to losing focus or scrolling the active virtualized row away.
    table.SetEditingEntry(-1);
    CHECK(!entries[0].isEditing);
    CHECK(!entries[1].isEditing);
    CHECK(!entries[2].isEditing);

    // Invalid indices must not leave a previous row marked as editing.
    table.SetEditingEntry(99);
    CHECK(!entries[0].isEditing);
    CHECK(!entries[1].isEditing);
    CHECK(!entries[2].isEditing);
}

// ============================================================
// AddressTable target transition state
// ============================================================
static void test_address_table_target_state() {
    AddressTable table;
    table.Add(0x1000, ValueType::Dword, "frozen");
    table.Add(0x2000, ValueType::Dword, "plain");
    auto& entries = table.Entries();
    std::strcpy(entries[0].editValue, "123");
    std::strcpy(entries[0].frozenValue, "123");
    entries[0].frozen = true;
    entries[0].isEditing = true;
    std::strcpy(entries[1].editValue, "456");
    std::strcpy(entries[1].frozenValue, "stale canonical value");

    table.ClearTargetState();

    CHECK(table.Count() == 2); // retained rows survive the transition
    CHECK(!entries[0].frozen);
    CHECK(entries[0].frozenValue[0] == '\0');
    CHECK(!entries[0].isEditing);
    CHECK(std::strcmp(entries[0].editValue, "123") == 0);
    CHECK(!entries[1].frozen);
    CHECK(entries[1].frozenValue[0] == '\0');
    CHECK(std::strcmp(entries[1].editValue, "456") == 0);
}

// ============================================================
// Pointer-chain parsing, arithmetic, and MWT3 persistence
// ============================================================
static void test_pointer_chains() {
    std::vector<int64_t> offsets;
    std::string error;
    CHECK(ParseSignedHexOffsetList("20, 18 -8 +0x10", AddressEntry::kMaxPointerDepth, offsets, &error));
    CHECK(offsets.size() == 4);
    CHECK(offsets[0] == 0x20 && offsets[1] == 0x18 && offsets[2] == -0x8 && offsets[3] == 0x10);
    CHECK(!ParseSignedHexOffsetList("20, nope", AddressEntry::kMaxPointerDepth, offsets, &error));
    CHECK(!ParseSignedHexOffsetList("", AddressEntry::kMaxPointerDepth, offsets, &error));
    CHECK(!ParseSignedHexOffsetList("1 2 3", 2, offsets, &error));
    CHECK(IsAddressExpressionSyntax("game.exe+1234"));
    CHECK(IsAddressExpressionSyntax("0x140001000"));
    CHECK(!IsAddressExpressionSyntax("game.exe+"));
    CHECK(!IsAddressExpressionSyntax("not an address"));

    uintptr_t address = 0;
    CHECK(AddSignedAddress(0x1000, -0x20, address) && address == 0xFE0);
    CHECK(!AddSignedAddress(0, -1, address));
    CHECK(!AddSignedAddress(std::numeric_limits<uintptr_t>::max(), 1, address));

    const char* kPath = "mwe_test_pointer_table.mwt";
    AddressTable out;
    const int64_t chain[] = {0x20, -0x18};
    CHECK(out.AddPointerChain("game.exe+1234", chain, 2, ValueType::Dword, "stable health"));
    out.Entries()[0].frozen = true;
    std::strcpy(out.Entries()[0].editValue, "99");
    out.Save(kPath);
    AddressTable in;
    in.Load(kPath);
    CHECK(in.Count() == 1);
    const auto& e = in.Entries()[0];
    CHECK(e.isPointerChain && e.pointerDepth == 2);
    CHECK(std::strcmp(e.pointerBase, "game.exe+1234") == 0);
    CHECK(e.pointerOffsets[0] == 0x20 && e.pointerOffsets[1] == -0x18);
    CHECK(e.frozen && std::strcmp(e.frozenValue, "99") == 0);
    std::remove(kPath);
}

// ============================================================
// Pointer scanner bounds/format helpers (no live process required)
// ============================================================
static void test_pointer_scanner_helpers() {
    // Inclusive range boundaries and saturating arithmetic near address limits.
    CHECK(PointerScanValueInRange(0x0FF0, 0x1000, 0x10));
    CHECK(PointerScanValueInRange(0x1010, 0x1000, 0x10));
    CHECK(!PointerScanValueInRange(0x0FEF, 0x1000, 0x10));
    CHECK(PointerScanValueInRange(std::numeric_limits<uintptr_t>::max(),
                                  std::numeric_limits<uintptr_t>::max(), 0x100));

    int64_t offset = 0;
    CHECK(PointerScanMakeOffset(0x0FF0, 0x1000, offset) && offset == 0x10);
    CHECK(PointerScanMakeOffset(0x1010, 0x1000, offset) && offset == -0x10);
    CHECK(PointerScanMakeOffset(0x1000, 0x1000, offset) && offset == 0);

    CHECK(PointerScanCanExpand(1, 3, 9, 10));
    CHECK(!PointerScanCanExpand(3, 3, 0, 10));
    CHECK(!PointerScanCanExpand(1, 3, 10, 10));
    CHECK(PointerScanHasCycle({0x1000, 0x2000}, 0x2000));
    CHECK(!PointerScanHasCycle({0x1000, 0x2000}, 0x3000));

    std::vector<PointerScanModule> modules = {{0x140000000ull, 0x2000, "game.exe"}};
    CHECK(PointerScanFormatBase(0x140000123ull, modules) == "game.exe+123");
    CHECK(PointerScanFormatBase(0x5000, modules) == "5000");
}

// ============================================================
// PatchHistory (pure undo/redo state transitions)
// ============================================================
static PatchRecord make_patch(uintptr_t address, uint8_t before, uint8_t after, const char* label = "patch") {
    PatchRecord patch;
    patch.address = address;
    patch.original = {before};
    patch.replacement = {after};
    patch.label = label;
    return patch;
}

static void test_patch_history() {
    PatchHistory history(2, 16);
    history.Record(make_patch(0x1000, 1, 2, "first"));
    history.Record(make_patch(0x2000, 3, 4, "second"));
    CHECK(history.CanUndo());
    CHECK(history.UndoCandidate()->address == 0x2000); // newest first
    CHECK(history.UndoMatches({4}));
    CHECK(!history.UndoMatches({3}));                  // mismatch refusal

    history.CompleteUndo();
    CHECK(history.RedoCandidate()->address == 0x2000);
    CHECK(history.RedoMatches({3}));
    CHECK(!history.RedoMatches({4}));                  // mismatch refusal
    history.CompleteRedo();
    CHECK(history.UndoCandidate()->address == 0x2000);

    history.CompleteUndo();
    history.Record(make_patch(0x3000, 5, 6, "third"));
    CHECK(!history.CanRedo());                         // new edit invalidates redo
    CHECK(history.UndoCandidate()->address == 0x3000);

    history.Record(make_patch(0x4000, 7, 8, "fourth"));
    history.Record(make_patch(0x5000, 9, 10, "fifth"));
    CHECK(history.UndoCount() == 2);                   // cap evicts oldest
    CHECK(history.UndoCandidate()->address == 0x5000);
    history.CompleteUndo();
    CHECK(history.UndoCandidate()->address == 0x4000);
}

static PatchRecord make_sized_patch(uintptr_t address, size_t originalSize,
                                    size_t replacementSize, const char* label) {
    PatchRecord patch;
    patch.address = address;
    patch.original.assign(originalSize, 0xAA);
    patch.replacement.assign(replacementSize, 0xBB);
    patch.label = label;
    return patch;
}

static void test_patch_history_byte_budget() {
    // 1) A single oversized edit is kept even though it exceeds the budget
    //    (eviction requires more than one retained record).
    {
        PatchHistory history(100, 10);
        history.Record(make_sized_patch(0x1000, 10, 10, "oversized")); // 20 retained bytes
        CHECK(history.CanUndo());
        CHECK(history.UndoCandidate()->address == 0x1000);
        CHECK(history.RetainedBytes() == 20);
    }

    // 2) Oldest records are evicted until the retained bytes fit the budget.
    {
        PatchHistory history(100, 12);
        history.Record(make_sized_patch(0x2000, 3, 2, "p1")); // 5 bytes
        history.Record(make_sized_patch(0x2001, 3, 2, "p2")); // 10 bytes total
        CHECK(history.UndoCount() == 2);
        history.Record(make_sized_patch(0x2002, 3, 2, "p3")); // 15 > 12 → evict p1
        CHECK(history.UndoCount() == 2);
        CHECK(history.UndoCandidate()->address == 0x2002);    // newest survivor
        CHECK(history.RetainedBytes() == 10);
    }

    // 3) Redo-stack bytes count toward the budget; new edits evict the oldest
    //    completed edit first (see RecountAndEvict comment in patch_history.h).
    {
        PatchHistory history(100, 16);
        history.Record(make_sized_patch(0x3000, 3, 2, "p1")); // 5 bytes
        history.Record(make_sized_patch(0x3001, 3, 2, "p2")); // 10 bytes
        history.Record(make_sized_patch(0x3002, 3, 2, "p3")); // 15 bytes
        history.CompleteUndo();
        CHECK(history.RedoCandidate()->address == 0x3002);
        CHECK(history.RetainedBytes() == 15);                 // done(10) + redo(5)
        history.Record(make_sized_patch(0x3003, 3, 2, "p4")); // redo dropped, 15 bytes
        CHECK(!history.CanRedo());                            // new edit invalidates redo
        CHECK(history.RetainedBytes() == 15);
        history.Record(make_sized_patch(0x3004, 3, 2, "p5")); // 20 > 16 → evict 0x3000
        CHECK(history.UndoCount() == 3);
        CHECK(history.UndoCandidate()->address == 0x3004);
        CHECK(history.RetainedBytes() == 15);
        // Drain the undo stack to prove 0x3000 was the evicted (oldest) record.
        history.CompleteUndo();
        history.CompleteUndo();
        history.CompleteUndo();
        CHECK(!history.CanUndo());
        CHECK(history.RedoCandidate()->address == 0x3001);    // oldest survivor
    }

    // 4) Clear() empties both stacks and resets the byte counter.
    {
        PatchHistory history(100, 64);
        history.Record(make_sized_patch(0x4000, 3, 2, "p1"));
        history.Record(make_sized_patch(0x4001, 3, 2, "p2"));
        history.CompleteUndo();
        CHECK(history.CanUndo() && history.CanRedo());
        history.Clear();
        CHECK(!history.CanUndo());
        CHECK(!history.CanRedo());
        CHECK(history.UndoCount() == 0);
        CHECK(history.RedoCount() == 0);
        CHECK(history.RetainedBytes() == 0);
        CHECK(!history.UndoMatches({1}));                  // no undo candidate
        CHECK(!history.RedoMatches({2}));                  // no redo candidate
    }
}

int main() {
    test_parse_aob();
    test_parse_value_to_bytes();
    test_parse_write_value_string();
    test_address_parsing();
    test_plain_hex_edge();
    test_scan_range_normalization();
    test_should_reject_relative_next_scan();
    test_last_reject_reason_default();
    test_compute_scan_chunks();
    test_settings();
    test_address_table();
    test_address_table_editing_state();
    test_address_table_target_state();
    test_pointer_chains();
    test_pointer_scanner_helpers();
    test_patch_history();
    test_patch_history_byte_budget();

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    if (g_failures == 0) {
        std::printf("ALL TESTS PASSED\n");
        return 0;
    }
    std::printf("TESTS FAILED\n");
    return 1;
}
