// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cBombDisposalApp view, the input/lifecycle half: it maps the mouse onto the ported BombDisposal state machine
// and advances its reveal transition. It touches no GL/assets so a headless ctest can drive it (bombdisposalview.cpp
// holds the rendering). See bombdisposalview.h for the evidence map.
#include "bombdisposalview.h"

#include <cmath>

namespace {
constexpr float kTwoPi = 6.2831853f;

// The real AddSpriteWindow coordinate extents of the pieces this view draws (InitSprites 0x007e6ce8). The absolute
// window origin ([this+0x17a]) is a runtime .bss value absent from the file, so the real RELATIVE layout is fitted
// into the view from these bounds; see the header's "Not ported" note. Pure observation (leftmost/topmost/right/bottom
// AddSpriteWindow anchors): left diagram 191,244; right screws out to 1123,754; wire cutter top at y=200.
constexpr float kContentMinX = 191.f, kContentMaxX = 1123.f;
constexpr float kContentMinY = 200.f, kContentMaxY = 754.f;

// Four faceplate-screw anchors [0x190..0x193] (observation, InitSprites 0x007e73f8/43c/480/4c4).
constexpr float kScrewX[BombDisposal::kScrews] = {681.f, 1120.f, 672.f, 1123.f};
constexpr float kScrewY[BombDisposal::kScrews] = {525.f, 533.f, 752.f, 754.f};

// Three wire anchors [0x1a5..0x1a7] (observation, InitSprites 0x007e7948/98c/9d4); 140 px apart, so half-spacing is
// a natural pick radius (a click nearer one wire than its neighbours selects it).
constexpr float kWireX[BombDisposal::kWireCount] = {752.f, 892.f, 1032.f};
constexpr float kWireY = 668.f;
constexpr float kWirePickRadius = 70.f;

// shortest signed difference b - a wrapped to (-pi, pi]
float angleDelta(float a, float b) {
    float d = b - a;
    while (d > 3.14159265f) d -= kTwoPi;
    while (d < -3.14159265f) d += kTwoPi;
    return d;
}
}  // namespace

void BombDisposalView::start(const std::function<int()>& rand3, std::function<void(bool)> done) {
    game_.playSfx = playSfx;
    game_.start(rand3, std::move(done));
    on_ = true;
    dragging_ = false;
    dragAngle_ = 0.f;
    screwTurn_ = 0;
}

void BombDisposalView::stop() {
    on_ = false;
    dragging_ = false;
}

// cBombDisposalApp::Process steps the screwdriver->cutter reveal (+0x1b4: 1 -> 2 -> 3) across frames once the last
// screw is out; advance one step per 30 Hz frame here.
void BombDisposalView::process() {
    if (!on_) return;
    if (game_.phase() == BombDisposal::kRevealing1 || game_.phase() == BombDisposal::kRevealing2)
        game_.processReveal();
}

// Fit the real content box (kContentMin/Max) to the window: the same independent-axis stretch the siblings use for
// their 1024x768 app space (DrugVanSlashView::toApp), here over the bomb's own coordinate extents.
void BombDisposalView::windowToContent(int x, int y, int W, int H, float& cx, float& cy) const {
    cx = W > 0 ? kContentMinX + (float)x * (kContentMaxX - kContentMinX) / (float)W : kContentMinX;
    cy = H > 0 ? kContentMinY + (float)y * (kContentMaxY - kContentMinY) / (float)H : kContentMinY;
}

bool BombDisposalView::currentScrewAnchor(float& x, float& y) const {
    const int i = game_.screwsOut();
    if (i < 0 || i >= BombDisposal::kScrews) return false;   // all four already out
    x = kScrewX[i];
    y = kScrewY[i];
    return true;
}

int BombDisposalView::pickWire(float cx, float cy) const {
    int best = -1;
    float bestD2 = kWirePickRadius * kWirePickRadius;   // exclusive bound: the wires are 2*radius apart, so a click
    for (int i = 0; i < BombDisposal::kWireCount; ++i) {  // exactly on the midpoint (radius from both) selects neither
        const float dx = cx - kWireX[i], dy = cy - kWireY;
        const float d2 = dx * dx + dy * dy;
        if (d2 < bestD2) { bestD2 = d2; best = i; }
    }
    return best;
}

void BombDisposalView::onMouseDown(int x, int y, int W, int H) {
    if (!on_ || W <= 0 || H <= 0) return;
    float cx, cy;
    windowToContent(x, y, W, H, cx, cy);

    if (game_.phase() == BombDisposal::kUnscrewing) {
        // Arm the current screw (cBombDisposalApp::SelectScrew) and start integrating the turn about its anchor.
        float sx, sy;
        if (currentScrewAnchor(sx, sy)) {
            dragAngle_ = std::atan2(cy - sy, cx - sx);
            screwTurn_ = 0;
            dragging_ = true;
        }
    } else if (game_.cutting()) {
        // A touch on a wire sets the selected wire and cuts it (HandleControllerInput's touch -> +0x1ae -> Process
        // dispatches SelectWireCut). Either outcome ends the minigame.
        const int w = pickWire(cx, cy);
        if (w >= 0) { game_.setSelected(w); game_.cutSelected(); }
    }
}

// ProcessRotatingSprite (0x007e8f74) integrates the swept angle into a 16-bit screw rotation; a full 0xc000 completes
// the screw. Accumulate |swept angle| (in 16-bit units, 65536 = one turn) and pop the screw when it reaches 0xc000.
void BombDisposalView::onMouseMove(int x, int y, int W, int H) {
    if (!on_ || !dragging_ || W <= 0 || H <= 0) return;
    if (game_.phase() != BombDisposal::kUnscrewing) { dragging_ = false; return; }
    float cx, cy, sx, sy;
    windowToContent(x, y, W, H, cx, cy);
    if (!currentScrewAnchor(sx, sy)) { dragging_ = false; return; }
    const float now = std::atan2(cy - sy, cx - sx);
    const float d = angleDelta(dragAngle_, now);
    dragAngle_ = now;
    screwTurn_ += (int)std::lround(std::fabs(d) * 65536.f / kTwoPi);
    if (screwTurn_ >= 0xc000) {       // one full-turn threshold (0x007e92c4): this screw pops
        game_.turnScrew();
        screwTurn_ = 0;               // re-arm for the next screw under the same drag
    }
}

void BombDisposalView::onMouseUp(int, int, int, int) {
    dragging_ = false;
    screwTurn_ = 0;
}
