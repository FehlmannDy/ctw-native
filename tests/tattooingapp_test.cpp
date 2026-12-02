// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Tests for the tattoo minigame app/view (port/game/tattooingapp.cpp): the per-design pass/count/advance loop
// (cTattoo::UpdateGesture + IncGesture/IncPiece) surfaced by cTattooingApp (GetPasses / won). Synthetic, no game
// assets: it builds a gestures.tpl image in the exact cGestureManager::LoadGestureFile layout (30 distinct line
// templates, one per eGesture code), parses it with the REAL GestureTemplates, then drives real stylus strokes into
// the app and asserts the EFFECT ON GAME STATE -- gesture passes accumulate, the design completes, a flawless trace
// marks a tattoo done (the count the reward consumes) and a single bad stroke does not, and the reward hooks see that
// count. Every design (0..9) is walked in the grid's order to prove the traversal.
#include "tattooingapp.h"
#include "tattoodata.h"
#include "tattoogesture.h"
#include "tattoogesturedata.h"
#include "tattooparlour.h"
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using tattoo::TattooingApp;
using tattoogesture::Point;
using tattoogesturedata::GestureTemplates;

static int failures = 0;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// --- Build a gestures.tpl image (LoadGestureFile layout), 30 templates, one definition each. ---
static void putU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff); b.push_back((v >> 16) & 0xff); b.push_back((v >> 24) & 0xff);
}
static void putPts(std::vector<uint8_t>& b, const std::vector<Point>& poly) {
    for (const Point& p : poly) {
        b.push_back(static_cast<uint16_t>(p.x) & 0xff); b.push_back((static_cast<uint16_t>(p.x) >> 8) & 0xff);
        b.push_back(static_cast<uint16_t>(p.y) & 0xff); b.push_back((static_cast<uint16_t>(p.y) >> 8) & 0xff);
    }
}
// n points evenly along (x0,y0)->(x1,y1) in 300-box template space (pre-normalised, as the asset stores).
static std::vector<Point> line(int x0, int y0, int x1, int y1, uint32_t n) {
    std::vector<Point> s(n);
    for (uint32_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        s[i] = {static_cast<int16_t>(x0 + (x1 - x0) * t), static_cast<int16_t>(y0 + (y1 - y0) * t)};
    }
    return s;
}
// A distinct shape per eGesture code 0..29: a line at a code-dependent angle across the 300 box. Distinct enough that
// each code's own shape passes its own template and a clearly different code's shape does not.
static std::vector<Point> shapeForCode(int code, uint32_t n) {
    switch (code % 4) {
        case 0:  return line(0, 0, 0, 300, n);        // vertical
        case 1:  return line(0, 0, 300, 0, n);        // horizontal
        case 2:  return line(0, 0, 300, 300, n);      // diagonal
        default: return line(0, 300, 300, 0, n);      // anti-diagonal
    }
}
static GestureTemplates buildTemplates(uint32_t n) {
    std::vector<uint8_t> file;
    putU32(file, 30);   // numTemplates (retail count)
    putU32(file, n);    // numPointsPerDef
    for (int i = 0; i < 30; ++i) putU32(file, 1);           // one definition each
    for (int i = 0; i < 30; ++i) putPts(file, shapeForCode(i, n));
    for (int i = 0; i < 30; ++i) { file.push_back('g'); file.push_back(0); }  // names region
    GestureTemplates gt;
    gt.parse(file);
    return gt;
}

// Trace a code's own shape (scale 4 clears the 15px sample gate, offset into real-screen pixels), as one gesture.
static void traceCode(TattooingApp& app, int code, uint32_t n) {
    const std::vector<Point> poly = shapeForCode(code, n);
    app.onPenDown(1000 + poly[0].x * 4, 1000 + poly[0].y * 4);
    for (uint32_t i = 1; i < poly.size(); ++i) app.onPenMove(1000 + poly[i].x * 4, 1000 + poly[i].y * 4);
    app.onPenUp();
}
// A deliberately wrong (tiny, too-few-samples) stroke that cannot pass any template.
static void traceBad(TattooingApp& app) {
    app.onPenDown(100, 100);
    app.onPenUp();
}

int main() {
    constexpr uint32_t kN = 16;
    const GestureTemplates gt = buildTemplates(kN);
    check(gt.numTemplates() == 30 && gt.pointsPerDefinition() == kN, "synthetic gestures.tpl parsed (30 templates)");

    // --- Every design: its gesture walk matches the grid order, and tracing each gesture's own shape passes all of
    //     them -> a flawless tattoo. This proves the traversal AND that passes accumulate. ---
    for (int d = 0; d < tattooparlour::kTattooDesignCount; ++d) {
        TattooingApp app;
        app.start(d, gt);
        const int total = tattooparlour::tattooGestureCount(d);
        check(app.totalGestures() == total, "walk length == tattooGestureCount(design)");
        check(static_cast<int>(app.walk().size()) == total, "walk holds one step per non-empty grid slot");
        // The walk visits rows in order, each row's leading non-empty columns, matching IncGesture/IncPiece.
        const tattooparlour::DesignGestures& g = tattooparlour::designGestures(d);
        int wi = 0;
        bool orderOk = true;
        for (int piece = 0; piece < tattooparlour::kTattooPieces; ++piece)
            for (int col = 0; col < tattooparlour::kTattooGesturesPerPiece; ++col) {
                const int code = g.slots[piece * tattooparlour::kTattooGesturesPerPiece + col];
                if (code == tattooparlour::kNoGesture) break;
                if (wi >= total || app.walk()[wi].code != code || app.walk()[wi].piece != piece
                    || app.walk()[wi].column != col) orderOk = false;
                ++wi;
            }
        check(orderOk && wi == total, "walk order == grid row-major, leading non-empty columns");

        for (int i = 0; i < total; ++i) {
            check(!app.isDone(), "design not finished until the last gesture is attempted");
            check(app.gesturePasses() == i, "gesture passes accumulate one per passed stroke");
            traceCode(app, app.currentStep()->code, kN);
        }
        check(app.isDone(), "design completes after the last gesture");
        check(app.gesturePasses() == total, "all gestures passed in a flawless trace");
        check(app.isWon(), "a flawless trace is won (ratio +0x3b/+0x3a == 1.0)");
        check(app.passes() == 1, "a won design increments tattoosDone (+0x1a8 / GetPasses)");
        app.process();  // the outro timer ticks; isDone stays true
        check(app.isDone(), "finished stays finished across process()");
    }

    // --- A single bad stroke: the design still completes (gestures always advance), but it is NOT flawless, so no
    //     tattoo is credited -- the game-state effect that denies the reward. ---
    {
        const int d = 7;  // {0,21,22 | 1,26,27 | 1,26,27}, 9 gestures
        TattooingApp app;
        app.start(d, gt);
        const int total = tattooparlour::tattooGestureCount(d);
        traceBad(app);                                   // fail the first gesture
        for (int i = 1; i < total; ++i) traceCode(app, app.currentStep()->code, kN);
        check(app.isDone(), "design completes even with a failed gesture (gestures always advance)");
        check(app.gesturePasses() == total - 1, "the failed gesture did not count; the rest did");
        check(!app.isWon(), "one failed gesture -> not flawless");
        check(app.passes() == 0, "a flawed design credits no tattoo done (no reward credit)");
    }

    // --- The tattoosDone count reaches the reward (tattooparlour::finish via awardReward). A single flawless design
    //     is 1 tattoo -> base reward 5, no medal (needs >= 10); the hooks see that pass count. ---
    {
        TattooingApp app;
        app.resetSession();
        app.start(0, gt);
        const int total = tattooparlour::tattooGestureCount(0);
        for (int i = 0; i < total; ++i) traceCode(app, app.currentStep()->code, kN);
        int givenMoney = 0, finishPasses = -1;
        tattooparlour::Hooks h;
        h.giveMoney = [&](int amt) { givenMoney = amt; };
        h.bestScore = [&]() { return 0; };
        h.setBestScore = [&](int v) { finishPasses = v; };
        h.medalAwarded = [&]() { return 0; };
        const tattooparlour::Reward rw = app.awardReward(h);
        check(app.passes() == 1, "one flawless design => tattoosDone == 1");
        check(rw.amount == tattooparlour::kBaseReward * 1 * 1 && rw.medal == 0,
              "reward = base*1*1 with no medal for 1 tattoo (DoReward thresholds)");
        check(givenMoney == rw.amount, "the reward money hook saw the computed amount");
        check(finishPasses == 1, "the best-score hook saw the tattoosDone count");
    }

    // --- Session accumulation: tattoosDone persists across start() so a whole sequence feeds one count to finish. ---
    {
        TattooingApp app;
        app.resetSession();
        for (int d : {0, 1, 2}) {
            app.start(d, gt);
            const int total = tattooparlour::tattooGestureCount(d);
            for (int i = 0; i < total; ++i) traceCode(app, app.currentStep()->code, kN);
        }
        check(app.passes() == 3, "tattoosDone accumulates across designs (not reset by start)");
    }

    if (failures == 0) std::printf("tattooing_app: all checks passed\n");
    return failures ? 1 : 0;
}
