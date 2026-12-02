// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// DealerMap discovery state machine (the flag tick() reads to pick a dealer's blip: none / proximity dot / bag).
// Synthetic data only, no game assets and no engine link -- the parse + discovery methods are Game-free (inline in
// dealermap.h). This asserts the effect the player sees: an undiscovered dealer (shows the blue dot when near) turns
// into a discovered contact (the permanent bag icon) once discover() runs, which is what the trade-prompt tap does.
#include "dealermap.h"
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
// Build a dealer_tables.bin image: magic "CTWDLR01" + one {x,y,z} int32 triple per dealer (Q20.12, as extracted).
std::vector<uint8_t> table(const std::vector<std::array<int32_t, 3>>& dealers) {
    std::vector<uint8_t> b(8);
    std::memcpy(b.data(), "CTWDLR01", 8);
    for (const auto& d : dealers)
        for (int k = 0; k < 3; ++k) {
            const int32_t v = d[k];
            for (int by = 0; by < 4; ++by) b.push_back((uint8_t)(v >> (by * 8)));   // little-endian, as stored
        }
    return b;
}

int checks = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); std::abort(); }
    ++checks;
}
}  // namespace

int main() {
    DealerMap m;

    // Parse: rejects junk, accepts the real magic + 3 dealers.
    check(!m.load(std::vector<uint8_t>{1, 2, 3}), "rejects non-CTWDLR01 bytes");
    const int32_t Q = 4096;   // Q20.12: 1.0 world unit (avoid shifting negative signed values -- UB)
    check(m.load(table({{{211 * Q, 466 * Q, 0}}, {{528 * Q, -561 * Q, 0}}, {{701 * Q, -400 * Q, 0}}})),
          "loads a valid table");
    check(m.count() == 3, "count == 3");
    check(m.position(1)[0] == 528 * Q && m.position(1)[1] == -561 * Q, "position round-trips Q20.12");

    // All start undiscovered (every dealer shows only the proximity dot, never the bag, until met).
    check(m.discoveredCount() == 0, "nobody discovered initially");
    check(!m.found(0) && !m.found(2), "found() false before discovery");

    // discover() marks exactly one -- the effect of tapping that dealer's trade prompt (DealerFound). This is the
    // flag tick() turns from a blue dot into the permanent bag contact.
    m.discover(1);
    check(m.found(1), "dealer 1 is discovered after discover(1)");
    check(!m.found(0) && !m.found(2), "discover(1) does not touch the others");
    check(m.discoveredCount() == 1, "exactly one discovered");
    m.discover(1);
    check(m.discoveredCount() == 1, "discover() is idempotent");

    // Out-of-range indices are ignored, not a crash or a stray flag.
    m.discover(-1);
    m.discover(99);
    check(m.discoveredCount() == 1, "out-of-range discover() is a no-op");

    // Dev reveal/clear flips every dealer (what --show-dealers / the devmenu toggle do).
    m.revealAll(true);
    check(m.discoveredCount() == 3, "revealAll(true) discovers all");
    m.revealAll(false);
    check(m.discoveredCount() == 0 && !m.found(1), "revealAll(false) clears all");

    std::printf("dealermap_discovery: %d checks passed\n", checks);
    return 0;
}
