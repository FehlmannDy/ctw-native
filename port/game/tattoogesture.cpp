// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Tattoo stylus-tracing judge: see tattoogesture.h for what is and is not ported. The arithmetic here is 1:1 with
// the engine recogniser cGestureManager that Gui::cTattooingGesture drives (ConvertToTemplateCoords 0x006e69d4,
// Score 0x006e6ee4, the point gate + best-match + threshold in UpdateReading 0x006e70a4), and the pass count is the
// one cTattoo::UpdateGesture keeps (0x008327c4). Every call/branch/constant maps to code or a cited boundary.
#include "tattoogesture.h"
#include <cmath>
#include <cstring>
#include <utility>

namespace tattoogesture {
namespace {

// Reconstruct a float from its exact IEEE-754 bits (the recogniser's immediates are kept bit-exact; C++17, so no
// std::bit_cast).
inline float f32(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

// Saturate to signed 16-bit, as cGestureManager does after every fcvtzs: min(v,0x7fff) then max(.,-0x8000)
// (ConvertToTemplateCoords 0x006e6c38/0x006e6c44 etc.).
inline int clampI16(int v) {
    if (v > 0x7fff) v = 0x7fff;
    if (v < -0x8000) v = -0x8000;
    return v;
}

}  // namespace

bool TattooGesture::addStylusPoint(int16_t x, int16_t y) {
    // Point cap: recording stops at kMaxSamples (UpdateReading 0x006e7498 cmp w8,#0x3c).
    if (stroke_.size() >= static_cast<size_t>(kMaxSamples)) return false;
    // Keep a sample only when it is far enough from the previous kept one. The previous sample is held <<12
    // (UpdateReading stores lastX/lastY at +0x1048/+0x104c shifted left 12); the distance is computed in that
    // fixed-point space and compared against 0xf000 = 15<<12 (0x006e7440..0x006e745c). The first sample (no prior)
    // is always kept -- the engine's last-point sentinel (cGestureManager::Start 0x006e695c sets it to 0xfffff000).
    if (haveLast_) {
        const int32_t dx = lastX_ - (static_cast<int32_t>(x) << 12);
        const int32_t dy = lastY_ - (static_cast<int32_t>(y) << 12);
        const int64_t sq = static_cast<int64_t>(dx) * dx + static_cast<int64_t>(dy) * dy;
        const uint32_t dist = static_cast<uint32_t>(std::sqrt(static_cast<double>(sq)));  // ucvtf d0 / fsqrt / fcvtzu
        if (dist < (static_cast<uint32_t>(kMinSampleSpacing) << 12)) return false;        // cmp #0xf,lsl#12; b.lt skip
    }
    stroke_.push_back({x, y});
    lastX_ = static_cast<int32_t>(x) << 12;
    lastY_ = static_cast<int32_t>(y) << 12;
    haveLast_ = true;
    return true;
}

void TattooGesture::resetStroke() {
    stroke_.clear();
    haveLast_ = false;
    lastX_ = lastY_ = 0;
}

std::vector<Point> TattooGesture::convertToTemplateCoords(const std::vector<Point>& raw, uint32_t n) {
    // in = raw (R samples), out = n points. cGestureManager::ConvertToTemplateCoords(in, out, R) resamples the
    // stroke to the template's point count, recentres it on the bounding box origin and scales each axis to the
    // reference box -- the normalised space both the player stroke and the templates are scored in.
    const uint32_t R = static_cast<uint32_t>(raw.size());
    std::vector<Point> out(n);
    if (n == 0) return out;
    if (R == 0) return out;

    // Step 1: per-segment lengths + total path length (0x006e69fc loop; euclidean on sxth component diffs).
    std::vector<float> seg(R > 0 ? R - 1 : 0);
    float total = 0.0f;
    for (uint32_t i = 0; i + 1 < R; ++i) {
        const int dx = static_cast<int>(raw[i + 1].x) - static_cast<int>(raw[i].x);
        const int dy = static_cast<int>(raw[i + 1].y) - static_cast<int>(raw[i].y);
        const float d = std::sqrt(static_cast<float>(dx * dx) + static_cast<float>(dy * dy));
        seg[i] = d;
        total += d;
    }

    if (n == 1) {
        // Degenerate: the single output point is the last input sample (0x006e6b68 ldr w9,[x1,(R-1)*4]).
        out[0] = raw[R - 1];
    } else {
        // Step 2: resample to n points at equal arc-length spacing D = total/(n-1) (0x006e6ba0 onward).
        const float D = total / static_cast<float>(n - 1);
        uint32_t outIdx = 0, j = 0;
        float acc = 0.0f;  // distance budget into segment j (s1); starts 0 so out[0] == raw[0]
        for (;;) {
            float sd = (j < seg.size()) ? seg[j] : 0.0f;         // s3 = seg[j]
            const Point& p0 = raw[j < R ? j : R - 1];
            const Point& p1 = raw[(j + 1) < R ? j + 1 : R - 1];
            const float frac = (sd != 0.0f) ? acc / sd : 0.0f;   // s4 = acc/seg[j]  (fdiv)
            acc = D + acc;                                       // s1 = D + s1 (after computing frac)
            const float t = 1.0f - frac;                         // s5 = 1 - frac
            // Each of the four products is truncated toward zero (fcvtzs) and int16-saturated, THEN summed, and only
            // the low 16 bits are stored (bfi) -- matching 0x006e6c1c..0x006e6c90 exactly.
            const int ox = clampI16(static_cast<int>(t * p0.x)) + clampI16(static_cast<int>(frac * p1.x));
            const int oy = clampI16(static_cast<int>(t * p0.y)) + clampI16(static_cast<int>(frac * p1.y));
            out[outIdx].x = static_cast<int16_t>(ox);
            out[outIdx].y = static_cast<int16_t>(oy);
            // Advance segments while the budget overran the current one (0x006e6c84/0x006e6c98 loop).
            while (acc > sd) {
                acc -= sd;
                ++j;
                if (j >= seg.size()) { sd = 0.0f; break; }  // guard past the last segment (float rounding tail)
                sd = seg[j];
            }
            ++outIdx;
            if (outIdx == n - 1) { out[n - 1] = raw[R - 1]; break; }  // last output point is the last sample
        }
    }

    // Step 3: bounding box of the resampled points (0x006e6d68 scalar path; min init 0x7fff, max init 0x8001).
    int minX = 0x7fff, minY = 0x7fff, maxX = -0x7fff, maxY = -0x7fff;
    for (uint32_t i = 0; i < n; ++i) {
        const int px = out[i].x, py = out[i].y;
        if (px < minX) minX = px;
        if (px > maxX) maxX = px;
        if (py < minY) minY = py;
        if (py > maxY) maxY = py;
    }

    // Step 4: translate to the box origin and scale each axis to kTemplateBoxSize, unless the axis spans less than
    // kMinScaleExtent (then scale 1.0) (0x006e6dbc..0x006e6e6c).
    const int width = maxX - minX;
    const int height = maxY - minY;
    const float ref = f32(kTemplateBoxBits);  // 300.0
    const float scaleX = (width < kMinScaleExtent) ? 1.0f : ref / static_cast<float>(width);
    const float scaleY = (height < kMinScaleExtent) ? 1.0f : ref / static_cast<float>(height);
    for (uint32_t i = 0; i < n; ++i) {
        const int xx = static_cast<int16_t>(out[i].x - minX);
        const int yy = static_cast<int16_t>(out[i].y - minY);
        out[i].x = static_cast<int16_t>(clampI16(static_cast<int>(static_cast<float>(xx) * scaleX)));
        out[i].y = static_cast<int16_t>(clampI16(static_cast<int>(static_cast<float>(yy) * scaleY)));
    }
    return out;
}

float TattooGesture::score(const std::vector<Point>& a, const std::vector<Point>& b, uint32_t n) {
    // cGestureManager::Score: sum of per-index euclidean point distances, divided by n (mean), divided by the
    // negative half-diagonal normaliser, plus 1.0 -> similarity in (-inf, 1] (0x006e6ee4..0x006e70a0).
    if (n == 0) return 1.0f;  // defensive: callers guarantee n == pointCount > 0 (engine n==0 path is unreached)
    float sum = 0.0f;
    for (uint32_t i = 0; i < n; ++i) {
        const int dx = static_cast<int>(a[i].x) - static_cast<int>(b[i].x);
        const int dy = static_cast<int>(a[i].y) - static_cast<int>(b[i].y);
        sum += std::sqrt(static_cast<float>(dx * dx) + static_cast<float>(dy * dy));  // scvtf per term, fadd, fsqrt
    }
    float s = sum / static_cast<float>(n);  // mean distance (fdiv by ucvtf(n))
    s = s / f32(kScoreNormBits);            // divide by -424.264 (fdiv by 0xC3D421CD)
    s = s + 1.0f;                           // +1.0 -> 1.0 - mean/424.264
    return s;
}

Result TattooGesture::endStroke() {
    Result r;
    // A released stroke with 3 or fewer samples cannot pass (UpdateReading 0x006e7108 cmp w3,#3; b.ls -> fail), and
    // without a target definition there is nothing to score. Both leave the gesture failed (state 5/3), no pass.
    if (stroke_.size() <= static_cast<size_t>(kMinValidSamples - 1)) return r;
    if (target_.pointCount == 0 || target_.definitions.empty()) return r;

    const std::vector<Point> resampled = convertToTemplateCoords(stroke_, target_.pointCount);
    // Best match over every definition: similarity updated only on a strictly greater score (UpdateReading
    // 0x006e7418 fcmp s0,s8; b.le skip), best index at +0x34 (init 0, 0x006e7128).
    float best = 0.0f;
    int bestIdx = 0;
    for (size_t i = 0; i < target_.definitions.size(); ++i) {
        const float sim = score(resampled, target_.definitions[i], target_.pointCount);
        if (sim > best) { best = sim; bestIdx = static_cast<int>(i); }
    }
    r.similarity = best;
    r.bestDefinition = bestIdx;
    // Pass iff the best similarity strictly exceeds kPassThreshold (UpdateReading 0x006e7504 fcmp s8,0.88; b.le ->
    // GestureFailed, else GestureCompleted). On a pass cTattoo::UpdateGesture bumps its pass counter (0x008327c4
    // ldrb [x19,#0x3b]; add #1; strb) -- the count the reward (tattooparlour::finish) consumes.
    if (best > f32(kPassThresholdBits)) {
        r.passed = true;
        ++passes_;
    }
    return r;
}

}  // namespace tattoogesture
