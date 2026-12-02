// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Tests for the gesture TEMPLATE data (port/game/tattoogesturedata.cpp) that feeds the stylus judge
// (port/game/tattoogesture.cpp). The always-on part needs no game data: it builds a gestures.tpl image in the exact
// cGestureManager::LoadGestureFile layout with distinct shapes, parses it, and then feeds a template's OWN points
// back through the REAL judge -- a strong end-to-end check that the recovered templates make the right gesture PASS
// for its own code and FAIL for a clearly different one, and that multi-definition best-match works. A second part,
// gated on the CTW_GESTURE_DATA env var, loads the real "gestures.tpl" from a data dir and asserts the counts match
// what was read from the asset (30 templates, 32 points) and that gesture 0 vs gesture 26 behave as the data says.
#include "tattoogesturedata.h"
#include "tattoogesture.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using tattoogesture::Point;
using tattoogesture::TattooGesture;
using tattoogesturedata::GestureTemplates;

static int failures = 0;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// --- Build a gestures.tpl image in the LoadGestureFile layout. ---
static void putU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff); b.push_back((v >> 16) & 0xff); b.push_back((v >> 24) & 0xff);
}
static void putPts(std::vector<uint8_t>& b, const std::vector<Point>& poly) {
    for (const Point& p : poly) {
        b.push_back(static_cast<uint16_t>(p.x) & 0xff); b.push_back((static_cast<uint16_t>(p.x) >> 8) & 0xff);
        b.push_back(static_cast<uint16_t>(p.y) & 0xff); b.push_back((static_cast<uint16_t>(p.y) >> 8) & 0xff);
    }
}
// numPoints points evenly along (x0,y0)->(x1,y1), in 300-box template space (pre-normalized, as the asset stores).
static std::vector<Point> line(int x0, int y0, int x1, int y1, uint32_t n) {
    std::vector<Point> s(n);
    for (uint32_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        s[i] = {static_cast<int16_t>(x0 + (x1 - x0) * t), static_cast<int16_t>(y0 + (y1 - y0) * t)};
    }
    return s;
}

// Feed a polyline's points as a stylus stroke, scaled up to real-screen pixels so each step clears the judge's 15px
// sample-spacing gate (the asset's 300-box coords are closer than that). Scale 4 keeps all points (validated: a
// template's own points then self-score ~0.99, cross-score ~0.51).
static void feedScaled(TattooGesture& g, const std::vector<Point>& poly, int scale, int ox, int oy) {
    for (const Point& p : poly) g.addStylusPoint(static_cast<int16_t>(ox + p.x * scale),
                                                  static_cast<int16_t>(oy + p.y * scale));
}

int main() {
    constexpr uint32_t kN = 8;  // points per definition in the synthetic file

    // A 3-template file: t0 = vertical line, t1 = horizontal line, t2 = TWO definitions (main + anti diagonal).
    // defCount = {1,1,2} exercises GetPointsFromIndex's running per-template offset and the multi-definition path.
    const std::vector<Point> vert  = line(0, 0, 0, 300, kN);
    const std::vector<Point> horiz = line(0, 0, 300, 0, kN);
    const std::vector<Point> diag  = line(0, 0, 300, 300, kN);
    const std::vector<Point> anti  = line(0, 300, 300, 0, kN);

    std::vector<uint8_t> file;
    putU32(file, 3);      // numTemplates
    putU32(file, kN);     // numPointsPerDef
    putU32(file, 1);      // defCount[0]
    putU32(file, 1);      // defCount[1]
    putU32(file, 2);      // defCount[2]
    putPts(file, vert);   // t0 def0
    putPts(file, horiz);  // t1 def0
    putPts(file, diag);   // t2 def0
    putPts(file, anti);   // t2 def1
    for (const char* nm : {"va", "ho", "di"}) { for (const char* c = nm; *c; ++c) file.push_back(*c); file.push_back(0); }

    // --- Parse recovers exactly the structure written. ---
    GestureTemplates gt;
    check(gt.parse(file), "parse accepts a well-formed gestures.tpl image");
    check(gt.numTemplates() == 3, "numTemplates == 3 (word[0])");
    check(gt.pointsPerDefinition() == kN, "pointsPerDefinition == 8 (word[1])");
    check(gt.numDefinitions(0) == 1 && gt.numDefinitions(1) == 1 && gt.numDefinitions(2) == 2,
          "defCount recovered as {1,1,2}");
    check(std::string(gt.gestureName(0)) == "va" && std::string(gt.gestureName(2)) == "di",
          "names region parsed (va/ho/di)");

    // --- targetForGesture returns the right point count and definition count per code. ---
    const tattoogesture::TattooGestureTarget t0 = gt.targetForGesture(0);
    const tattoogesture::TattooGestureTarget t1 = gt.targetForGesture(1);
    const tattoogesture::TattooGestureTarget t2 = gt.targetForGesture(2);
    check(t0.pointCount == kN && t0.definitions.size() == 1, "gesture 0 target: 8 pts, 1 definition");
    check(t2.definitions.size() == 2, "gesture 2 target carries both definitions");
    check(t0.definitions[0][kN - 1].y == 300 && t0.definitions[0][kN - 1].x == 0,
          "gesture 0's stored polyline is the vertical template, point-for-point");
    check(gt.targetForGesture(99).definitions.empty() && gt.targetForGesture(-1).pointCount == 0,
          "out-of-range eGesture code yields an empty target");

    // --- END TO END: a template's own shape, fed through the real judge, PASSES for its code and FAILS for a
    //     clearly different code. This is what makes a tattoo gesture pass in-game. ---
    {
        TattooGesture judge(t0);                 // target = vertical
        feedScaled(judge, vert, 4, 1000, 1000);  // trace a vertical stroke
        const tattoogesture::Result r = judge.endStroke();
        check(r.passed && r.similarity > 0.88f, "vertical stroke passes against the vertical template");
        check(judge.passes() == 1, "a pass increments the judge's pass counter");
    }
    {
        TattooGesture judge(t1);                 // target = horizontal
        feedScaled(judge, vert, 4, 1000, 1000);  // the SAME vertical stroke
        const tattoogesture::Result r = judge.endStroke();
        check(!r.passed && r.similarity < 0.88f, "vertical stroke fails against the horizontal template");
    }
    // --- Multi-definition best-match: a diagonal stroke passes gesture 2 and picks its diagonal definition. ---
    {
        TattooGesture judge(t2);                 // target = {diagonal, anti-diagonal}
        feedScaled(judge, diag, 4, 1000, 1000);
        const tattoogesture::Result r = judge.endStroke();
        check(r.passed, "diagonal stroke passes gesture 2 (best over its two definitions)");
        check(r.bestDefinition == 0, "best definition is the matching (diagonal) one, index 0");
    }

    // --- parse rejects malformed buffers (port-side bounds, not a behaviour change for a valid file). ---
    {
        GestureTemplates bad;
        check(!bad.parse(std::vector<uint8_t>{1, 2, 3}), "parse rejects a buffer shorter than the header");
        std::vector<uint8_t> trunc = file;
        trunc.resize(12);  // header + one def count, no point data
        check(!bad.parse(trunc), "parse rejects a buffer too short for the point data its counts imply");
        check(bad.numTemplates() == 0, "a rejected parse leaves the object empty");
    }

    // --- Gated real-asset check: if a data dir is provided, the recovered counts must match the real gestures.tpl
    //     and gesture 0 (vertical) vs gesture 26 (horizontal) must behave as the asset's shapes dictate.
    //     Compile-GATED on CTW_GESTURE_DATA_ASSET because it calls GestureTemplates::load, which pulls in the engine
    //     file system (os/gamefs + wad + datafile). The default build omits it so the synthetic end-to-end checks
    //     above run WITHOUT the engine FS (which cannot load standalone in the CI sandbox -> 0xc0000139). The
    //     real-asset path is exercised in a CTW_GESTURE_DATA_ASSET build and in-game. ---
#ifdef CTW_GESTURE_DATA_ASSET
    const char* dataDir = std::getenv("CTW_GESTURE_DATA");
    if (dataDir && dataDir[0]) {
        GestureTemplates real;
        if (real.load(dataDir)) {
            check(real.numTemplates() == 30, "real gestures.tpl has 30 templates (eGesture 0..29)");
            check(real.pointsPerDefinition() == 32, "real gestures.tpl has 32 points per definition");
            check(real.numDefinitions(0) == 1, "each retail gesture has one definition");
            check(std::string(real.gestureName(0)) == "a", "first retail gesture is named \"a\"");
            const tattoogesture::TattooGestureTarget g0 = real.targetForGesture(0);   // vertical
            const tattoogesture::TattooGestureTarget g26 = real.targetForGesture(26); // horizontal
            check(g0.definitions.size() == 1 && g0.definitions[0].size() == 32, "gesture 0 polyline is 32 points");
            {
                TattooGesture judge(g0);
                feedScaled(judge, g0.definitions[0], 4, 1000, 1000);  // gesture 0's own points
                check(judge.endStroke().passed, "gesture 0's own shape passes gesture 0");
            }
            {
                TattooGesture judge(g26);
                feedScaled(judge, g0.definitions[0], 4, 1000, 1000);  // same stroke, different target
                check(!judge.endStroke().passed, "gesture 0's shape fails the (horizontal) gesture 26");
            }
            std::printf("tattoo_gesture_data: real gestures.tpl checks ran\n");
        } else {
            std::printf("tattoo_gesture_data: CTW_GESTURE_DATA set but gestures.tpl not loadable - skipped\n");
        }
    } else {
        std::printf("tattoo_gesture_data: no CTW_GESTURE_DATA - real-asset check skipped (synthetic checks ran)\n");
    }
#else
    std::printf("tattoo_gesture_data: real-asset check not built (CTW_GESTURE_DATA_ASSET off); synthetic checks ran\n");
#endif

    if (failures == 0) std::printf("tattoo_gesture_data: all checks passed\n");
    return failures ? 1 : 0;
}
