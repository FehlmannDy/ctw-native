// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Per-design gesture tables for the Tattoo parlour, cited from libGame.so .rodata (gestureSequences1..10). See
// tattoodata.h for the full table-format write-up and the cTattoo::Init evidence. Every value below was read from
// the binary with GameBinary.read-style raw reads (the listing hides trailing/sentinel bytes), 64 bytes per table.
#include "tattoodata.h"

namespace tattooparlour {

namespace {

// Count the non-sentinel slots == gestures Init actually builds for the design.
constexpr int countGestures(const int (&s)[kTattooSlots]) {
    int n = 0;
    for (int i = 0; i < kTattooSlots; ++i)
        if (s[i] != kNoGesture) ++n;
    return n;
}

// gestureSequences1..10, 4x4 row-major eGesture grids. Addresses are the libGame.so .rodata symbol addresses; the
// four int32 of each row are the bytes at that address, little-endian, as read from the binary.
constexpr int N = kNoGesture;  // 30 / 0x1e == empty slot
const int kDesignSlots[kTattooDesignCount][kTattooSlots] = {
    // design 0 -> gestureSequences1  @0x00e05e7c : 19,30,30,30 | 19,30,30,30 | 17,30,30,30 | 30,30,30,30
    { 19, N, N, N,  19, N, N, N,  17, N, N, N,   N, N, N, N },
    // design 1 -> gestureSequences2  @0x00e05ebc : 15,.. | 14,.. | 9,.. | 11,..
    { 15, N, N, N,  14, N, N, N,   9, N, N, N,  11, N, N, N },
    // design 2 -> gestureSequences3  @0x00e05efc : 3,.. | 3,.. | 18,.. | 30,..
    {  3, N, N, N,   3, N, N, N,  18, N, N, N,   N, N, N, N },
    // design 3 -> gestureSequences4  @0x00e05f3c : 28,.. | 28,.. | 29,.. | 30,..
    { 28, N, N, N,  28, N, N, N,  29, N, N, N,   N, N, N, N },
    // design 4 -> gestureSequences5  @0x00e05f7c : 2,.. | 2,.. | 20,.. | 30,..
    {  2, N, N, N,   2, N, N, N,  20, N, N, N,   N, N, N, N },
    // design 5 -> gestureSequences6  @0x00e05fbc : 8,.. | 8,.. | 13,.. | 30,..
    {  8, N, N, N,   8, N, N, N,  13, N, N, N,   N, N, N, N },
    // design 6 -> gestureSequences7  @0x00e05ffc : 7,.. | 4,.. | 12,.. | 16,..
    {  7, N, N, N,   4, N, N, N,  12, N, N, N,  16, N, N, N },
    // design 7 -> gestureSequences8  @0x00e0603c : 0,21,22,30 | 1,26,27,30 | 1,26,27,30 | 30,30,30,30
    {  0, 21, 22, N,   1, 26, 27, N,   1, 26, 27, N,   N, N, N, N },
    // design 8 -> gestureSequences9  @0x00e0607c : 0,22,30,30 | 0,21,26,30 | 1,26,27,30 | 1,26,27,30
    {  0, 22, N, N,   0, 21, 26, N,   1, 26, 27, N,   1, 26, 27, N },
    // design 9 -> gestureSequences10 @0x00e060bc : 6,5,30,30 | 6,5,30,30 | 23,24,25,30 | 30,30,30,30
    {  6, 5, N, N,   6, 5, N, N,  23, 24, 25, N,   N, N, N, N },
};

// Built once from kDesignSlots so gestureCount always matches the cited grid.
DesignGestures makeDesign(int d) {
    DesignGestures g{};
    for (int i = 0; i < kTattooSlots; ++i) g.slots[i] = kDesignSlots[d][i];
    g.gestureCount = countGestures(kDesignSlots[d]);
    return g;
}

const DesignGestures kDesigns[kTattooDesignCount] = {
    makeDesign(0), makeDesign(1), makeDesign(2), makeDesign(3), makeDesign(4),
    makeDesign(5), makeDesign(6), makeDesign(7), makeDesign(8), makeDesign(9),
};

}  // namespace

const DesignGestures& designGestures(int design) {
    if (design < 0 || design >= kTattooDesignCount) design = 0;
    return kDesigns[design];
}

int tattooGestureCount(int design) {
    return designGestures(design).gestureCount;
}

// cTattoo::Init: x = 0x100 + col*0x1e (0x0083017c: cols 0x100,0x11e,0x13c,0x15a), y = 0x80, in 1024x768 window space.
int gesturePosX(int col) { return 0x100 + col * 0x1e; }
int gesturePosY() { return 0x80; }

}  // namespace tattooparlour
