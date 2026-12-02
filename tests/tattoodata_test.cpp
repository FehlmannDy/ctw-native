// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Consistency test for the Tattoo parlour per-design gesture tables (port/game/tattoodata.cpp). No game data: the
// expected values are the raw bytes read from gestureSequences1..10 in libGame.so (.rodata, Android 4.4.243),
// hardcoded here, and the test asserts the ported tables, their gesture counts and the layout math still match what
// cTattoo::Init reads from the binary.
#include "tattoodata.h"
#include <cstdio>

using namespace tattooparlour;

static int failures = 0;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// The 10 gesture grids exactly as read from libGame.so (gestureSequences1..10 @0x00e05e7c, 64 bytes each), 4x4
// row-major, 30 == empty slot.
static const int kExpected[kTattooDesignCount][kTattooSlots] = {
    { 19, 30, 30, 30,  19, 30, 30, 30,  17, 30, 30, 30,  30, 30, 30, 30 },  // gestureSequences1
    { 15, 30, 30, 30,  14, 30, 30, 30,   9, 30, 30, 30,  11, 30, 30, 30 },  // gestureSequences2
    {  3, 30, 30, 30,   3, 30, 30, 30,  18, 30, 30, 30,  30, 30, 30, 30 },  // gestureSequences3
    { 28, 30, 30, 30,  28, 30, 30, 30,  29, 30, 30, 30,  30, 30, 30, 30 },  // gestureSequences4
    {  2, 30, 30, 30,   2, 30, 30, 30,  20, 30, 30, 30,  30, 30, 30, 30 },  // gestureSequences5
    {  8, 30, 30, 30,   8, 30, 30, 30,  13, 30, 30, 30,  30, 30, 30, 30 },  // gestureSequences6
    {  7, 30, 30, 30,   4, 30, 30, 30,  12, 30, 30, 30,  16, 30, 30, 30 },  // gestureSequences7
    {  0, 21, 22, 30,   1, 26, 27, 30,   1, 26, 27, 30,  30, 30, 30, 30 },  // gestureSequences8
    {  0, 22, 30, 30,   0, 21, 26, 30,   1, 26, 27, 30,   1, 26, 27, 30 },  // gestureSequences9
    {  6,  5, 30, 30,   6,  5, 30, 30,  23, 24, 25, 30,  30, 30, 30, 30 },  // gestureSequences10
};

// The number of real gestures Init builds per design (count of non-30 slots above).
static const int kExpectedCount[kTattooDesignCount] = { 3, 4, 3, 3, 3, 3, 4, 9, 11, 7 };

int main() {
    check(kTattooDesignCount == 10, "10 tattoo designs");
    check(kTattooSlots == 16 && kTattooPieces == 4 && kTattooGesturesPerPiece == 4, "4x4 grid layout");
    check(kNoGesture == 30, "empty-slot sentinel is 0x1e");

    for (int d = 0; d < kTattooDesignCount; ++d) {
        const DesignGestures& g = designGestures(d);
        for (int i = 0; i < kTattooSlots; ++i) {
            if (g.slots[i] != kExpected[d][i]) {
                std::fprintf(stderr, "FAIL: design %d slot %d: got %d want %d\n", d, i, g.slots[i], kExpected[d][i]);
                ++failures;
            }
        }
        check(g.gestureCount == kExpectedCount[d], "gestureCount matches binary");
        check(tattooGestureCount(d) == kExpectedCount[d], "tattooGestureCount matches binary");
    }

    // Spot-check a few known gesture codes individually (the shape/sprite selector cTattoo::Init passes as eGesture).
    check(designGestures(0).slots[0] == 19, "design 0 first gesture code 19");
    check(designGestures(6).slots[12] == 16, "design 6 fourth piece gesture code 16");
    check(designGestures(8).gestureCount == 11, "design 8 is the longest at 11 gestures");
    check(designGestures(2).slots[3] == kNoGesture, "design 2 slot 3 is empty");

    // Out-of-range design clamps to design 0 (Init's switch default exits; the port just falls back safely).
    check(&designGestures(-1) == &designGestures(0), "negative design clamps to 0");
    check(&designGestures(99) == &designGestures(0), "overflow design clamps to 0");

    // Layout math from Init (x = 0x100 + col*0x1e, y = 0x80).
    check(gesturePosX(0) == 0x100, "col 0 x = 0x100");
    check(gesturePosX(1) == 0x11e, "col 1 x = 0x11e");
    check(gesturePosX(2) == 0x13c, "col 2 x = 0x13c");
    check(gesturePosX(3) == 0x15a, "col 3 x = 0x15a");
    check(gesturePosY() == 0x80, "y = 0x80");

    if (failures == 0) std::printf("tattoodata: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
