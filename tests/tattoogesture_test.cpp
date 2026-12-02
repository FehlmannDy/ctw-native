// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Synthetic tests for the tattoo stylus-tracing judge (port/game/tattoogesture.cpp). No game data: targets are built
// from synthetic polylines normalised through the same ConvertToTemplateCoords the judge uses, and strokes are fed
// point-by-point. The asserts are on the game-visible effect -- whether a gesture passes and the running pass count
// that the parlour reward consumes -- plus the exact recogniser constants (min samples, sample-spacing gate, point
// cap, and the 0.88 similarity threshold over the -424.264 normaliser).
#include "tattoogesture.h"
#include <cstdio>
#include <cmath>
#include <cstring>

using namespace tattoogesture;

static int failures = 0;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

static float f32(uint32_t bits) { float f; std::memcpy(&f, &bits, sizeof f); return f; }

// A straight stroke from (x0,y0) to (x1,y1) sampled in `count` steps (>= kMinSampleSpacing apart for our ranges).
static std::vector<Point> lineStroke(int x0, int y0, int x1, int y1, int count) {
    std::vector<Point> s;
    for (int i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1);
        s.push_back({static_cast<int16_t>(x0 + (x1 - x0) * t),
                     static_cast<int16_t>(y0 + (y1 - y0) * t)});
    }
    return s;
}

static void feed(TattooGesture& g, const std::vector<Point>& s) {
    for (const Point& p : s) g.addStylusPoint(p.x, p.y);
}

int main() {
    constexpr uint32_t kN = 16;  // points per definition (what a real gesture definition would carry)

    // Target: a main-diagonal line, normalised to template space, used as the one definition.
    const std::vector<Point> diagRaw = lineStroke(100, 100, 400, 400, 12);
    TattooGestureTarget target;
    target.pointCount = kN;
    target.definitions.push_back(TattooGesture::convertToTemplateCoords(diagRaw, kN));

    // --- Constants are the ones read from the binary. ---
    check(std::fabs(f32(kPassThresholdBits) - 0.88f) < 1e-6f, "pass threshold is 0.88");
    check(f32(kScoreNormBits) < -424.0f && f32(kScoreNormBits) > -425.0f, "score normaliser is -424.264");
    check(f32(kTemplateBoxBits) == 300.0f, "template box is 300");

    // --- score(): identical paths -> similarity 1.0; the exact threshold edge. ---
    {
        const std::vector<Point>& t = target.definitions[0];
        check(std::fabs(TattooGesture::score(t, t, kN) - 1.0f) < 1e-5f, "score of a path against itself is 1.0");
        // A constant per-index offset d gives mean distance d, so similarity = 1 - d/424.264. d=50 -> ~0.882 (pass),
        // d=52 -> ~0.877 (fail): straddles the 0.88 threshold, proving the normaliser + threshold are 1:1.
        std::vector<Point> a(kN, Point{0, 0}), b50(kN, Point{50, 0}), b52(kN, Point{52, 0});
        check(TattooGesture::score(a, b50, kN) > 0.88f, "mean-distance 50 scores above threshold");
        check(TattooGesture::score(a, b52, kN) < 0.88f, "mean-distance 52 scores below threshold");
    }

    // --- A stroke that follows the target PASSES and counts; a miss FAILS and does not. ---
    {
        TattooGesture g(target);
        feed(g, diagRaw);  // trace the same shape
        const Result r = g.endStroke();
        check(r.passed, "stroke following the target passes");
        check(r.similarity > 0.88f, "passing similarity exceeds threshold");
        check(r.bestDefinition == 0, "best definition is the single target def");
        check(g.passes() == 1, "a pass increments the pass counter");
    }
    {
        TattooGesture g(target);
        feed(g, lineStroke(100, 400, 400, 100, 12));  // anti-diagonal: wrong shape
        const Result r = g.endStroke();
        check(!r.passed, "a stroke missing the target fails");
        check(r.similarity < 0.88f, "failing similarity is below threshold");
        check(g.passes() == 0, "a failed gesture does not increment the pass counter");
    }

    // --- Jitter within tolerance still passes. ---
    {
        TattooGesture g(target);
        std::vector<Point> jittered = diagRaw;
        for (size_t i = 0; i < jittered.size(); ++i)
            jittered[i].x = static_cast<int16_t>(jittered[i].x + ((i % 2) ? 4 : -4));
        feed(g, jittered);
        const Result r = g.endStroke();
        check(r.passed, "a slightly jittered trace still passes");
        check(g.passes() == 1, "jittered pass counts once");
    }

    // --- A stroke with too few samples cannot pass (needs > 3). ---
    {
        TattooGesture g(target);
        g.addStylusPoint(100, 100);
        g.addStylusPoint(200, 200);
        g.addStylusPoint(300, 300);  // only 3 samples
        check(g.rawStroke().size() == 3, "three well-spaced samples are all kept");
        const Result r = g.endStroke();
        check(!r.passed, "three samples cannot pass");
        check(r.bestDefinition == -1, "too-few-samples result reports no definition");
        check(g.passes() == 0, "too-few-samples does not count");
    }

    // --- Sample-spacing gate: samples closer than kMinSampleSpacing (15px) are dropped. ---
    {
        TattooGesture g(target);
        check(g.addStylusPoint(100, 100), "first sample always kept");
        check(!g.addStylusPoint(105, 100), "a 5px move is dropped (< 15px)");
        check(!g.addStylusPoint(109, 100), "a 9px move from the first kept is dropped");
        check(g.addStylusPoint(120, 100), "a 20px move from the first kept is taken");
        check(g.rawStroke().size() == 2, "only the two far-enough samples are kept");
    }

    // --- Point cap: recording stops at kMaxSamples (60). ---
    {
        TattooGesture g(target);
        for (int i = 0; i < 100; ++i) g.addStylusPoint(static_cast<int16_t>(20 * i), 0);  // all > 15px apart
        check(g.rawStroke().size() == static_cast<size_t>(kMaxSamples), "stroke is capped at 60 samples");
    }

    // --- Pass counter accumulates across gestures (resetStroke between traces). ---
    {
        TattooGesture g(target);
        feed(g, diagRaw);
        g.endStroke();
        g.resetStroke();
        feed(g, diagRaw);
        g.endStroke();
        check(g.passes() == 2, "two passed gestures accumulate to a count of 2");
    }

    if (failures == 0) std::printf("tattoo_gesture: all checks passed\n");
    return failures ? 1 : 0;
}
