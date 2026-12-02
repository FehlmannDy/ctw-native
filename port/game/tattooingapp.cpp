// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cTattooingApp / Gui::cTattoo app loop for one design. See tattooingapp.h for the full evidence map and what is
// and is not ported. The pass/count/advance arithmetic here is 1:1 with cTattoo::UpdateGesture (0x008323b0) +
// IncGesture (0x00832a64) + IncPiece (0x00832c2c), and the win/pass-count surfaced to the reward is exactly
// cTattooingApp's (+0x3b/+0x3a ratio at Process 0x00833be8, the +0x1a8 counter GetPasses 0x00834620 returns).
#include "tattooingapp.h"
#include <utility>

namespace tattoo {

using tattoogesture::Point;
using tattoogesture::Result;
using tattoogesture::TattooGesture;
using tattoogesture::TattooGestureTarget;

void TattooingApp::buildWalk(int design) {
    walk_.clear();
    // cTattoo::Init stores each row's non-empty gestures by column into the grid at cTattoo+0x40 ([piece*0x20+col*8]),
    // and IncGesture/IncPiece visit them row by row, each row up to its first empty column (a null slot ends the
    // piece, 0x00832a9c/0x00832ab0; a null first slot ends the design, IncPiece 0x00832c94). The cited grids only ever
    // leave empties trailing, so the visit order is each row's leading non-empty gestures, left to right.
    const tattooparlour::DesignGestures& g = tattooparlour::designGestures(design);
    for (int piece = 0; piece < tattooparlour::kTattooPieces; ++piece) {
        for (int col = 0; col < tattooparlour::kTattooGesturesPerPiece; ++col) {
            const int code = g.slots[piece * tattooparlour::kTattooGesturesPerPiece + col];
            if (code == tattooparlour::kNoGesture) break;   // piece ends at its first empty column
            WalkStep s;
            s.code = code;
            s.piece = piece;
            s.column = col;
            s.anchorX = tattooparlour::gesturePosX(col);    // cTattoo::Init x = 0x100 + col*0x1e
            s.anchorY = tattooparlour::gesturePosY();        // y = 0x80
            walk_.push_back(s);
        }
    }
}

void TattooingApp::start(int design, const tattoogesturedata::GestureTemplates& templates) {
    buildWalk(design);
    // Pre-fetch each gesture's target template (cGestureManager's loaded "gestures.tpl" shape for the eGesture code),
    // so the app is self-contained after start(). A code with no template yields an empty target -> that gesture can
    // never pass (judge returns failed), matching a missing definition.
    targets_.clear();
    targets_.reserve(walk_.size());
    for (const WalkStep& s : walk_) targets_.push_back(templates.targetForGesture(s.code));

    // cTattoo::Init: +0x3a = number of gestures built; +0x3b = 0 (strh wzr at 0x0082f4a0). Per-design state resets;
    // the session +0x1a8 (tattoosDone_) does not (resetSession does that).
    total_ = static_cast<int>(walk_.size());
    gesturePasses_ = 0;
    current_ = 0;
    won_ = false;
    finished_ = false;
    penDown_ = false;
    finishDelay_ = 0;
    started_ = true;
    beginStep();
}

void TattooingApp::beginStep() {
    if (current_ < static_cast<int>(targets_.size()))
        judge_ = TattooGesture(targets_[current_]);   // cGestureManager::Start resets the reading for the new filter
}

void TattooingApp::onPenDown(int x, int y) {
    if (finished_ || current_ >= static_cast<int>(walk_.size())) return;
    // A fresh gesture reading (cTattooingGesture::Update hands a new filter to cGestureManager::Start). The first
    // sample is always kept (the recogniser's last-point sentinel).
    judge_.resetStroke();
    penDown_ = true;
    judge_.addStylusPoint(static_cast<int16_t>(x), static_cast<int16_t>(y));
}

void TattooingApp::onPenMove(int x, int y) {
    if (!penDown_ || finished_) return;
    // cGestureManager::UpdateReading's point gate (>= 15 px from the last kept sample, cap 60) is inside the judge.
    judge_.addStylusPoint(static_cast<int16_t>(x), static_cast<int16_t>(y));
}

void TattooingApp::onPenUp() {
    if (!penDown_ || finished_) return;
    penDown_ = false;
    // Release judges the stroke (cGestureManager fires GesturePassed/GestureFailed; cTattoo::UpdateGesture reads the
    // terminal state). A pass is gesture state 4 -> ++pass count (0x008327c4) + pass SFX 0x23a; a fail is state 3 ->
    // pain SFX 0x239 + IncreasePain. Either way the gesture advances (IncGesture runs unconditionally, 0x00832808).
    const Result r = judge_.endStroke();
    if (r.passed) {
        ++gesturePasses_;                      // cTattoo+0x3b
        if (onGesturePassed) onGesturePassed();
    } else {
        if (onGestureFailed) onGestureFailed();
    }
    advance();
}

void TattooingApp::advance() {
    // IncGesture/IncPiece: step to the next gesture in the walk. When the walk is exhausted the design is done.
    ++current_;
    if (current_ < static_cast<int>(walk_.size())) {
        beginStep();                           // cTattooingGesture::Init for the next piece's gesture(s)
        return;
    }
    // Design complete. Process phase 3 (0x00833be8) computes the ratio +0x3b/+0x3a == 1.0 -> won, and on a won design
    // bumps the session "tattoos done" counter +0x1a8 (0x00833d28). EndGame (0x008344b0) sets the finished flag
    // +0x1ad and reports the result. won requires EVERY gesture passed (one failed gesture -> no reward credit).
    finished_ = true;
    won_ = (total_ > 0 && gesturePasses_ == total_);
    if (won_) ++tattoosDone_;                  // cTattooingApp+0x1a8 (GetPasses / GetTattoosDone)
    finishDelay_ = 0x64;                        // +0x19c reveal/outro frames (cosmetic stand-in; does not gate isDone)
    if (onDesignComplete) onDesignComplete();
}

void TattooingApp::process() {
    // cTattooingApp::Process one frame. The pass/count/advance work is input-driven (onPenUp, as UpdateGesture is
    // frame-driven off the stylus); here only the post-completion outro timer ticks down (the GL reveal is a boundary).
    if (finished_ && finishDelay_ > 0) --finishDelay_;
}

void TattooingApp::render() const {
    // Functional stand-in for cTattooingApp::Render / the GL design-mask reveal (boundary, see the header): show the
    // current target gesture's template polyline at its grid anchor plus the running progress, so the design to trace
    // and how far the player is are both visible. Nothing to draw once finished.
    if (finished_ || current_ >= static_cast<int>(walk_.size())) return;
    if (onDrawPolyline) {
        const TattooGestureTarget& t = targets_[current_];
        std::vector<Point> poly;
        if (!t.definitions.empty()) {
            const WalkStep& s = walk_[current_];
            poly.reserve(t.definitions[0].size());
            for (const Point& p : t.definitions[0])     // template space (300-box) translated to the on-screen anchor
                poly.push_back({static_cast<int16_t>(s.anchorX + p.x), static_cast<int16_t>(s.anchorY + p.y)});
        }
        onDrawPolyline(poly);
    }
    if (onDrawProgress) onDrawProgress(gesturePasses_, total_, current_);
}

}  // namespace tattoo
