// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Per-design gesture TABLE data for the Tattoo parlour minigame, reversed 1:1 from the per-design setup loops in
// Gui::cTattoo::Init (libGame.so 0x0082f298, Android 4.4.243). This is the FOUNDATION data the gesture evaluator
// (Gui::cTattooingGesture) consumes: it lists, per tattoo design, which gestures the player must trace and in what
// order. The evaluation geometry itself (the target polyline of each eGesture shape, hit tolerance and pass test)
// lives in cTattooingGesture and is ported separately; this TU only provides the design->gesture layout it reads.
//
// == What cTattoo::Init does with this data (evidence) ==
// Init switches on the design id (eTattooDesign, field cTattoo+0x10) and, for each design, loads one static .rodata
// table `gestureSequencesN` through the GOT and loops over it building cTattooingGesture objects:
//
//   0x0082f7b4  adrp x8,#0xdce000 ; ldr x8,[x8,#0x790]   ; x8 = &gestureSequences5 (ABS64 reloc -> named symbol)
//   0x0082f7c0  add  x21,x8,#8                           ; row cursor
//   loop: w23 = 0x58, += 0x20 each row, until w23 == 0xd8 (4 rows); x21 += 0x10 (4 int32) each row
//     per row it reads 4 int32 gesture codes at [x21-8],[x21-4],[x21],[x21+4]
//     0x0082f7dc  cmp w20,#0x1e ; b.eq <skip>            ; code 0x1e (30) == empty slot, no gesture built
//     0x0082f804  bl cTattooingGesture::cTattooingGesture(wnd, spriteSet, eGesture=w20, x=w4, y=w5)
//     each built gesture bumps the piece counter cTattoo+0x3a; the pointer is stored into cTattoo+0x40.. (16 slots).
//
// == Table format (read from the binary, not the listing) ==
// 10 designs. Design d (0..9) uses gestureSequences(d+1). The 10 tables are a contiguous .rodata block:
//   gestureSequences1  0x00e05e7c   gestureSequences6  0x00e05fbc
//   gestureSequences2  0x00e05ebc   gestureSequences7  0x00e05ffc
//   gestureSequences3  0x00e05efc   gestureSequences8  0x00e0603c
//   gestureSequences4  0x00e05f3c   gestureSequences9  0x00e0607c
//   gestureSequences5  0x00e05f7c   gestureSequences10 0x00e060bc
// Each table is exactly 64 bytes = 16 little-endian int32, a 4x4 ROW-MAJOR grid:
//   row  = a tattoo "piece" (cTattoo::IncPiece advances rows); 4 pieces.
//   col  = a gesture within the piece, drawn left-to-right; up to 4 gestures per piece.
//   value = eGesture code 0..29 (selects the target shape AND its mask sprite in cTattooingGesture), or
//           kNoGesture (30 / 0x1e) = empty slot (skipped; no gesture object, piece counter not bumped).
// Design -> table slot map was resolved from Init's switch/sub-switches (0x0082f49c cmp #4 / 0x0082f8fc cmp #6 /
// 0x0082fd4c cbz w8 / 0x00830254 cmp #5): it is exactly design d -> gestureSequences(d+1).
//
// == Gesture placement (layout, NOT per-design data) ==
// The two shorts passed to the ctor are the on-screen position, computed from the column index, not stored in the
// table: x = 0x100 + col*0x1e, y = 0x80 (e.g. d1 cols -> 0x100,0x11e,0x13c,0x15a at 0x0083017c.. ; 0x1e == 30 px
// spacing), in the 0x400 x 0x300 (1024x768) window space. Exposed here via gesturePosX/gesturePosY for completeness.
//
// == Where this data lives ==
// gestureSequences1..10 are immediate .rodata inside libGame.so (ABS64 relocations to named symbols); nothing reads
// them from game.pak. Per the porting protocol they are embedded here as CITED CONSTANTS (the scratch-cards pattern),
// not added to scripts/extract_tables.py / porter/core/src/tables.rs (those are for tables the port loads at setup).
//
// Not ported: in cTattooingApp / cTattooingGesture -- the gesture geometry (target polyline per eGesture code, the
// hit tolerance and the pass/fail test), the GL mask rendering and the stylus input. This TU is the data only.
#pragma once

namespace tattooparlour {

// eGesture sentinel: a slot holding 30 (0x1e) is empty -- Init's loop skips it (0x0082f7dc cmp w20,#0x1e ; b.eq).
// The real gesture shapes are eGesture 0..29.
inline constexpr int kNoGesture = 30;

// 10 tattoo designs (eTattooDesign 0..9); each maps to gestureSequences(design+1).
inline constexpr int kTattooDesignCount = 10;
// Each table is a 4x4 row-major grid: 4 pieces (rows) x up to 4 gestures (columns) = 16 int32 slots (0x40 bytes).
inline constexpr int kTattooPieces = 4;
inline constexpr int kTattooGesturesPerPiece = 4;
inline constexpr int kTattooSlots = kTattooPieces * kTattooGesturesPerPiece;  // 16

// One design's raw gesture grid plus the count of real (non-sentinel) gestures. `slots` is row-major and holds the
// bytes exactly as read from gestureSequences(design+1); empty slots are kNoGesture. `gestureCount` is the number of
// cTattooingGesture objects Init builds for the design == the target pass count for a flawless trace.
struct DesignGestures {
    int slots[kTattooSlots];
    int gestureCount;
};

// The gesture grid for a design (0..kTattooDesignCount-1). Out-of-range returns design 0. Cited from
// gestureSequences(design+1) in libGame.so .rodata.
const DesignGestures& designGestures(int design);

// Number of real gestures the design requires (non-kNoGesture slots). Convenience over designGestures(d).gestureCount.
int tattooGestureCount(int design);

// The on-screen placement Init computes for the gesture in column `col` (0..3): x = 0x100 + col*0x1e, y = 0x80,
// in 1024x768 window space. Layout, not per-design data; provided so the evaluator can place the mask sprites.
int gesturePosX(int col);
int gesturePosY();

}  // namespace tattooparlour
