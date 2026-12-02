// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// BombDisposalView input wiring (bombdisposalview_input.cpp) over the ported puzzle (bombdisposal.cpp): proves that
// simulated MOUSE input drives the real game state to a defuse / a boom, i.e. the view actually makes the minigame
// playable, not just that the helper arithmetic is correct. No GL/asset context is linked (the rendering half,
// bombdisposalview.cpp, is not compiled here); the view's coordinate mapping and screw/wire interaction are pure.
//
// The window is sized to the view's own content box (932 x 554) so a window pixel (px,py) maps 1:1 to content
// (191+px, 200+py) -- windowToContent's fit is then the identity shift, letting the test aim at the real anchors.
#include "bombdisposalview.h"

#include <cmath>
#include <cstdio>
#include <vector>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

namespace {
constexpr int   kW = 932, kH = 554;                 // kContentMax - kContentMin on each axis
constexpr float kMinX = 191.f, kMinY = 200.f;
constexpr float kTwoPi = 6.2831853f;

// A window pixel that lands on content point (cx,cy).
void toWindow(float cx, float cy, int& x, int& y) { x = (int)std::lround(cx - kMinX); y = (int)std::lround(cy - kMinY); }

// Drag a full circle about the current screw's anchor until it pops (a full 0xc000 turn), in 30-degree steps.
bool turnCurrentScrew(BombDisposalView& v) {
    float sx, sy;
    if (!v.currentScrewAnchor(sx, sy)) return false;
    const int before = v.game().screwsOut();
    const float R = 40.f;
    int x, y;
    toWindow(sx + R, sy, x, y);
    v.onMouseDown(x, y, kW, kH);
    for (int k = 1; k <= 24 && v.game().screwsOut() == before; ++k) {
        const float a = k * (kTwoPi / 12.f);   // 30 deg per step
        toWindow(sx + R * std::cos(a), sy + R * std::sin(a), x, y);
        v.onMouseMove(x, y, kW, kH);
    }
    v.onMouseUp(x, y, kW, kH);
    return v.game().screwsOut() == before + 1;
}

// The real anchors (mirrored from the view, for aiming the wire click).
constexpr float kWireX[3] = {752.f, 892.f, 1032.f};
constexpr float kWireY = 668.f;

void clickWire(BombDisposalView& v, int wire) {
    int x, y; toWindow(kWireX[wire], kWireY, x, y);
    v.onMouseDown(x, y, kW, kH);
}

// Unscrew all four, then pump the reveal until cutting is enabled.
void unscrewAndReveal(BombDisposalView& v) {
    for (int i = 0; i < BombDisposal::kScrews; ++i) turnCurrentScrew(v);
    for (int i = 0; i < 6 && !v.game().cutting(); ++i) v.process();
}
}  // namespace

int main() {
    // --- a full playthrough: turn the screws by dragging, then cut the CORRECT wire -> DEFUSED ---
    {
        BombDisposalView v;
        std::vector<int> sfx;
        v.playSfx = [&](int s, int) { sfx.push_back(s); };
        int wins = 0; bool result = false;
        v.start([] { return 1; }, [&](bool ok) { ++wins; result = ok; });   // correct wire = 1
        check(v.active(), "view active after start");
        check(v.game().phase() == BombDisposal::kUnscrewing, "starts in the unscrew phase");

        // Clicking a wire while unscrewing must do nothing (cutting is gated on +0x1b4 == 3).
        clickWire(v, 1);
        check(!v.game().completed(), "wire click ignored before the cut phase");
        check(v.game().screwsOut() == 0, "no screws out yet");

        // A short partial turn (one 30-degree nudge) must NOT pop a screw.
        {
            float sx, sy; v.currentScrewAnchor(sx, sy);
            int x, y; toWindow(sx + 40.f, sy, x, y);
            v.onMouseDown(x, y, kW, kH);
            toWindow(sx + 40.f * std::cos(kTwoPi / 12.f), sy + 40.f * std::sin(kTwoPi / 12.f), x, y);
            v.onMouseMove(x, y, kW, kH);
            v.onMouseUp(x, y, kW, kH);
            check(v.game().screwsOut() == 0, "a quarter-ish nudge does not pop a screw (needs a full 0xc000 turn)");
        }

        check(turnCurrentScrew(v), "dragging a full turn pops screw 1");
        check(turnCurrentScrew(v), "pops screw 2");
        check(turnCurrentScrew(v), "pops screw 3");
        check(turnCurrentScrew(v), "pops screw 4");
        check(v.game().screwsOut() == BombDisposal::kScrews, "all four screws out");
        check(v.game().phase() == BombDisposal::kRevealing1, "last screw begins the reveal");
        check(!v.game().cutting(), "cutting still locked during the reveal");

        v.process();
        check(v.game().phase() == BombDisposal::kRevealing2, "process advances reveal 1 -> 2");
        v.process();
        check(v.game().cutting(), "process advances reveal 2 -> cutting (+0x1b4 == 3)");

        // Aim and cut the correct wire by clicking on it.
        clickWire(v, 1);
        check(v.game().success(), "clicking the correct wire sets success (+0x20f)");
        check(v.game().isFinished(), "the minigame finished (+0x20d)");
        check(wins == 1 && result == true, "done(true) fired exactly once -> DEFUSED");

        bool sawScrew = false, sawCut = false;
        for (int s : sfx) { sawScrew = sawScrew || s == BombDisposal::kSfxScrewPop; sawCut = sawCut || s == BombDisposal::kSfxWireCut; }
        check(sawScrew, "screw-pop SFX 0x189 played while unscrewing");
        check(sawCut, "wire-cut SFX 0x152 played on the cut");
    }

    // --- cutting the WRONG wire ends the game as a failure (BOOM; no timer, no retry) ---
    {
        BombDisposalView v;
        int calls = 0; bool result = true;
        v.start([] { return 0; }, [&](bool ok) { ++calls; result = ok; });   // correct wire = 0
        unscrewAndReveal(v);
        check(v.game().cutting(), "reached the cut phase");
        clickWire(v, 2);                                                       // the wrong wire
        check(!v.game().success(), "wrong wire clears success");
        check(v.game().isFinished(), "wrong cut still ends the game");
        check(calls == 1 && result == false, "done(false) fired exactly once -> BOOM");
    }

    // --- clicking between the wires (outside any pick radius) cuts nothing ---
    {
        BombDisposalView v;
        bool called = false;
        v.start([] { return 1; }, [&](bool) { called = true; });
        unscrewAndReveal(v);
        int x, y; toWindow((kWireX[0] + kWireX[1]) * 0.5f, kWireY, x, y);       // midway between wires 0 and 1
        v.onMouseDown(x, y, kW, kH);
        check(!v.game().completed(), "a click that misses every wire cuts nothing");
        check(!called, "no completion from a missed click");
        // ... and a following click on a real wire still works.
        clickWire(v, 1);
        check(v.game().success() && called, "a subsequent click on the correct wire defuses it");
    }

    // --- stop() deactivates the view so the orchestrator can tear it down ---
    {
        BombDisposalView v;
        v.start([] { return 0; });
        check(v.active(), "active after start");
        v.stop();
        check(!v.active(), "inactive after stop");
    }

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("all bomb-disposal view checks passed\n");
    return 0;
}
