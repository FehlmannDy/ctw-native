// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The tattoo-parlour stylus-tracing JUDGE, ported 1:1 as a pure, engine-free subsystem: the pass/fail logic that
// decides whether one traced gesture was "passed", and the running pass count that end-of-minigame reward
// (tattooparlour::finish, see tattooparlour.h) consumes.
//
// What produces a pass in the original (Android 4.4.243 libGame.so):
//   Gui::cTattooingGesture (0x0082e9dc..0x0082f074) is a thin per-gesture state machine. When the player starts a
//   gesture it hands a target gesture-filter + completion callbacks to the engine's generic $1-style recogniser
//   cGestureManager (cTattooingGesture::Update 0x0082ecb8: cGestureManager::Start/SetFilters/SetWindow/
//   SetCompletionCallBacks). cGestureManager does all the arithmetic; on stylus release it fires
//   cTattooingGesture::GesturePassed (0x0082ec38 -> gesture state 4) or GestureFailed (0x0082ec78 -> state 3).
//   cTattoo::UpdateGesture (0x008323b0) then reads that terminal state: state 4 increments the pass counter
//   (0x008327c4 ldrb [x19,#0x3b]; add #1; strb), state 3 plays the pain SFX + IncreasePain. That per-gesture pass
//   count is what cTattooingApp surfaces (GetPasses, the +0x1a8 counter) and what the parlour turns into a reward.
//
// The actual comparison arithmetic lives in cGestureManager (an engine family, not tattoo-specific):
//   cGestureManager::UpdateReading       0x006e70a4  point collection gate + best-match loop + pass threshold
//   cGestureManager::ConvertToTemplateCoords 0x006e69d4  resample stroke to the template's point count, scale to box
//   cGestureManager::Score               0x006e6ee4  mean per-index point distance -> similarity
//   cGestureManager::Start               0x006e695c  (resets point count; sentinel last-point)
// This TU ports exactly that decision math (the only thing that makes a gesture pass), keeping the player's stylus
// points compared to the target path by the real metric, tolerances and threshold.
//
// Not ported: in cGestureManager -- the engine recogniser as a whole (gesture-file loading cGestureManager::
// LoadGestureFile, the full state machine Update/UpdateWaiting/UpdateWaitUntilNotTouched, Render, the named-
// definition string lookup GetIndexOfDefintions), and in cTattooingApp / Gui::cTattoo -- all GL/sprite rendering,
// the pain/ink/scream SFX and the per-design sprite layout (cTattoo::Init ~12 KB). None affect pass/fail. The target
// gesture path is an INPUT here: a separate gesture-data agent extracts the template polyline(s) from the game's
// gesture definitions into TattooGestureTarget (already in cGestureManager normalized template space).
//
// Evidence is cited by address/offset; everything is observation of the listing.
#pragma once
#include <cstdint>
#include <vector>

namespace tattoogesture {

// A screen/template point. Matches the engine's cShortVector: two signed 16-bit components, x in the low half-word,
// y in the high half-word (packed as one 32-bit word in the recogniser's point array at cGestureManager+0x38, and
// read back as interleaved .8h lanes in Score 0x006e6f20).
struct Point {
    int16_t x = 0;
    int16_t y = 0;
};

// Recogniser tolerances/constants, read straight from cGestureManager (all observation):
//   kMinSampleSpacing  UpdateReading 0x006e745c  cmp w11,#0xf,lsl#12 -> a new sample is kept only when it is at
//                      least 15 (0xf000 in the <<12 fixed-point distance) pixels from the previous kept sample.
//   kMaxSamples        UpdateReading 0x006e7498  cmp w8,#0x3c -> point recording stops at 60 samples.
//   kMinValidSamples   UpdateReading 0x006e7108  cmp w3,#3; b.ls fail -> a released stroke with 3 or fewer samples
//                      cannot pass (needs > 3, i.e. >= 4).
//   kTemplateBoxSize   ConvertToTemplateCoords 0x006e6dc4  0x43960000 = 300.0: resampled points are scaled so each
//                      axis spans this box (unless that axis is < kMinScaleExtent wide, then scale 1.0).
//   kMinScaleExtent    ConvertToTemplateCoords 0x006e6dd4 / 0x006e6de8  cmp #0x14 = 20.
//   kScoreNormaliser   Score 0x006e6ee4 / UpdateReading 0x006e740c  float 0xC3D421CD = -424.2640686: similarity =
//                      1.0 + meanDistance / kScoreNormaliser (i.e. 1.0 - meanDistance/424.264; 424.264 is the
//                      half-diagonal 0.5*sqrt(600^2+600^2) of the reference box).
//   kPassThreshold     UpdateReading 0x006e7504  float 0x3F6147AE = 0.88: the best similarity must be strictly
//                      greater than this (fcmp s8,0.88; b.le fail) for the gesture to pass.
inline constexpr int      kMinSampleSpacing = 15;
inline constexpr int      kMaxSamples       = 60;
inline constexpr int      kMinValidSamples  = 4;
inline constexpr int      kMinScaleExtent   = 20;
inline constexpr uint32_t kTemplateBoxBits  = 0x43960000u;  // 300.0f
inline constexpr uint32_t kScoreNormBits    = 0xC3D421CDu;  // -424.2640686f
inline constexpr uint32_t kPassThresholdBits= 0x3F6147AEu;  // 0.88f

// The target gesture the player must trace, in cGestureManager's normalized template space. A gesture may carry
// several alternative definitions (cGestureManager loops every template/definition and keeps the best match,
// UpdateReading 0x006e7138..0x006e7424); the player's stroke is resampled once to `pointCount` and scored against
// each. Supplied by the gesture-data extraction agent; not design data this TU invents.
struct TattooGestureTarget {
    uint32_t pointCount = 0;                           // points per definition (cGestureManager::GetNumPointsInDefintions, [[+8]+4])
    std::vector<std::vector<Point>> definitions;       // each sized pointCount, already normalized to the 300-box
};

// The outcome of judging one released stroke.
struct Result {
    bool  passed = false;      // best similarity > kPassThreshold (0.88) and the stroke had enough samples
    float similarity = 0.0f;   // best similarity over the target's definitions (1.0 - meanDist/424.264)
    int   bestDefinition = -1; // which definition matched best (cGestureManager+0x34), -1 if none/too few samples
};

// One per-gesture judge. Feed raw stylus samples while the finger is down, then endStroke() on release.
class TattooGesture {
public:
    explicit TattooGesture(TattooGestureTarget target) : target_(std::move(target)) {}

    // Feed one raw stylus sample (screen coordinates). Mirrors cGestureManager::UpdateReading's point gate: the
    // first sample is always kept; later samples are kept only when >= kMinSampleSpacing pixels from the previously
    // kept sample, and recording stops at kMaxSamples. Returns true if the sample was kept.
    bool addStylusPoint(int16_t x, int16_t y);

    // Judge the released stroke: resample it to the target's pointCount (ConvertToTemplateCoords), score it against
    // every definition (Score), and pass iff the best similarity exceeds kPassThreshold. A pass increments passes().
    // Mirrors the release branch of UpdateReading + the pass-count increment in cTattoo::UpdateGesture (0x008327c4).
    Result endStroke();

    // Clear the collected stroke for the next gesture (cGestureManager::Start 0x006e695c resets the point count).
    void resetStroke();

    int passes() const { return passes_; }
    const std::vector<Point>& rawStroke() const { return stroke_; }

    // The normalized resample of `raw` to `n` points, exactly as cGestureManager::ConvertToTemplateCoords. Exposed
    // so the data agent can normalize extracted template polylines into the same space the judge compares in.
    static std::vector<Point> convertToTemplateCoords(const std::vector<Point>& raw, uint32_t n);
    // Mean per-index point distance -> similarity, exactly as cGestureManager::Score.
    static float score(const std::vector<Point>& a, const std::vector<Point>& b, uint32_t n);

private:
    TattooGestureTarget target_;
    std::vector<Point>  stroke_;
    bool  haveLast_ = false;
    int32_t lastX_ = 0, lastY_ = 0;  // previous kept sample, <<12 fixed point (UpdateReading [+0x1048]/[+0x104c])
    int   passes_ = 0;
};

}  // namespace tattoogesture
