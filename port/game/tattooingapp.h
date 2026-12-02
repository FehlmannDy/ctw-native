// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cTattooingApp / Gui::cTattoo app loop, ported as a self-contained, engine-free view of ONE tattoo design: it
// shows the design to trace, routes stylus input into the ported gesture recogniser (tattoogesture.{h,cpp}), advances
// gesture-by-gesture across the design's 4x4 grid (tattoodata.{h,cpp}), counts passes, decides whether the design was
// traced flawlessly, and finishes -- the pass/count/complete state machine the integrator wires into Game + the dev
// menu. The three foundations it consumes (the judge, the gesture templates, the per-design grid) are not re-ported.
//
// == What this reproduces (Android 4.4.243 libGame.so, all observation unless marked) ==
// The heart is the per-gesture pass/fail + advance loop. In the original it is spread over:
//   cTattoo::UpdateGesture  0x008323b0  each frame drives the current gesture's cTattooingGesture::Update (the stylus
//                                       into cGestureManager); when the gesture terminates it reads its state and:
//                                         state 4 GesturePassed -> ++pass count  (0x008327c4 ldrb [x19,#0x3b]; add #1;
//                                                                  strb) + pass SFX 0x23a
//                                         state 3 GestureFailed -> pain SFX 0x239 + cTattoo::IncreasePain
//                                       then cTattoo::IncGesture (0x00832a64), and at a piece boundary IncPiece.
//   cTattoo::IncGesture     0x00832a64  advance the gesture index +0x39 within the piece (col 0..3); a piece ends when
//                                       the next column is empty/null -> returns 0 (IncPiece then runs).
//   cTattoo::IncPiece       0x00832c2c  advance the piece index +0x3c (row 0..3) and re-init the next piece's gestures
//                                       (cTattooingGesture::Init); returns 0 when there is no next piece -> design done
//                                       (that is the single `true` cTattoo::UpdateGesture returns, at 0x00832774).
//   cTattoo::Init           0x0082f298  builds the design's gestures from gestureSequences(design+1) into the grid at
//                                       cTattoo+0x40 ([piece*0x20 + col*8]); +0x3a counts every gesture built (init 0,
//                                       0x0082f4a0 strh wzr; per-build 0x0082f810 add #1) == total gestures.
//   cTattooingApp::Process  0x00833af0  the app/phase machine around it; when a design finishes it checks the ratio
//                                       +0x3b/+0x3a == 1.0 (0x00833be8) -> "won", and on a won design bumps the
//                                       session "tattoos done" counter +0x1a8 (0x00833d28) that cTattooingApp::GetPasses
//                                       (0x00834620 ldr [x0,#0x1a8]) returns and cTattooParlour::DoReward consumes
//                                       (PDAImpl::GetTattoosDone 0x008b2320). EndGame (0x008344b0) sets the finished
//                                       flag +0x1ad (IsFinished 0x00834610) and reports the result to the task.
//   cTattooingApp::Init     0x00832f88  cGestureManager::LoadGestureFile("gestures.tpl") (0x00832fcc) -> the templates;
//                                       cTattooingApp::SetupTattooSequence (0x00833620) builds the session's random
//                                       sequence of up to 20 designs into +0x1b8[].
// The on-screen gesture anchor (x = 0x100 + col*0x1e, y = 0x80) is cited in tattoodata (tattooparlour::gesturePosX/Y).
//
// == Scope: one design (the family cTattooingApp / cTattoo app flow) ==
// This view plays ONE design (a 4x4 grid, tattooparlour::designGestures). `tattoosDone()` (== GetPasses == +0x1a8) is
// the session counter the reward consumes; it is NOT reset by start(), so the integrator calls resetSession() once and
// start()/plays each design of the sequence, then feeds tattoosDone() to tattooparlour::finish (see awardReward()).
//
// Not ported: cTattooingApp::SetupTattooSequence (0x00833620) -- the random 20-design session sequence (+0x1b8[] /
// +0x258); the integrator drives one design per start() instead. Not ported: cTattoo design-mask GL reveal
// (DrawCircularMask 0x008347f8 / RenderSpriteMask 0x008346d0 / cTattooingApp::Render 0x008349c8 are depth-mask GL that
// cannot be built or verified here) -- render() emits a functional stand-in (the current target polyline + progress)
// through injected hooks so the minigame is fully playable without the mask; the pass/fail, counting and completion
// below are real and drive game state. Not ported: the pain/ink/scream SFX, the medal/outro animation
// (cTattooingApp::ShowMedalAwarded 0x00834100), and the parlour's cutscene wrapper -- none change the pass count.
#pragma once
#include "tattoodata.h"
#include "tattoogesture.h"
#include "tattoogesturedata.h"
#include "tattooparlour.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace tattoo {

// One gesture of the design's traversal: its eGesture code and where in the 4x4 grid it came from (piece = row,
// column = position in the row), with the on-screen anchor cTattoo::Init computes (tattooparlour::gesturePosX/Y).
struct WalkStep {
    int code = 0;     // eGesture 0..29 (selects the target template the judge scores against)
    int piece = 0;    // cTattoo+0x3c (row 0..3)
    int column = 0;   // cTattoo+0x39 (col 0..3)
    int anchorX = 0;  // tattooparlour::gesturePosX(column)
    int anchorY = 0;  // tattooparlour::gesturePosY()
};

// The self-contained cTattooingApp view for one design. No engine includes: stylus input and rendering are plain
// calls / injected hooks, so it drives in a headless test and the integrator hosts it the way Game hosts the other
// minigame views (start/process/input/render/isDone).
class TattooingApp {
public:
    TattooingApp() = default;

    // cTattooingApp::Init + cTattoo::Init for one design (0..kTattooDesignCount-1): resolve the design's ordered
    // gesture walk (tattoodata grid) and pre-fetch each gesture's target template (GestureTemplates::targetForGesture,
    // the LoadGestureFile("gestures.tpl") data). Resets the per-design state (gesture passes, current step, won,
    // finished) but NOT the session tattoosDone() counter. After start() the app is awaiting the first stroke.
    void start(int design, const tattoogesturedata::GestureTemplates& templates);

    // cTattooingApp+0x1a8 is a session counter: zero it before the first design of a sequence.
    void resetSession() { tattoosDone_ = 0; }

    // ---- stylus input: one gesture's stroke is pen-down .. moves .. pen-up (cTattooingGesture::Update feeds the
    //      finger into cGestureManager; release judges it). Coordinates are window pixels (the recogniser's space).
    void onPenDown(int x, int y);           // begin the current gesture's stroke (start a fresh reading)
    void onPenMove(int x, int y);           // add a sample while the finger is down
    void onPenUp();                         // judge the released stroke, count a pass/fail, and advance the gesture

    // cTattooingApp::Process (0x00833af0): one 30 Hz frame. Here only the post-completion finish delay ticks (the
    // original's +0x19c reveal/outro timer); the pass/count work is input-driven in onPenUp, as in UpdateGesture.
    void process();

    // A functional stand-in for cTattooingApp::Render / the GL mask reveal (see the file header). Emits the current
    // target gesture's polyline (at its grid anchor) and the progress through onDrawPolyline / onDrawProgress, so the
    // player can see the shape to trace and how far they are. Draws nothing once finished or without hooks set.
    void render() const;

    // cTattooingApp::IsFinished (0x00834610 ldrb [x0,#0x1ad]): the design's gestures are all attempted.
    bool isDone() const { return finished_; }

    // cTattooingApp::GetPasses (0x00834620) == PDAImpl::GetTattoosDone (0x008b2320) == the +0x1a8 counter the reward
    // consumes: the number of designs traced flawlessly (incremented once per won design, Process 0x00833d28).
    int passes() const { return tattoosDone_; }
    int tattoosDone() const { return tattoosDone_; }

    // Per-design detail (cTattoo+0x3b / +0x3a and the Process 0x00833be8 win test):
    int gesturePasses() const { return gesturePasses_; }     // cTattoo+0x3b: gestures passed in THIS design
    int totalGestures() const { return total_; }             // cTattoo+0x3a: gestures the design requires
    bool isWon() const { return won_; }                      // ratio +0x3b/+0x3a == 1.0 (flawless)
    float percentageScore() const {                          // cTattoo::PercentageScore (0x00832e14): +0x3b/+0x3a
        return total_ > 0 ? static_cast<float>(gesturePasses_) / static_cast<float>(total_) : 0.0f;
    }

    // The gesture the next stroke will be judged against, or nullptr once finished.
    const WalkStep* currentStep() const {
        return (!finished_ && current_ < static_cast<int>(walk_.size())) ? &walk_[current_] : nullptr;
    }
    int currentIndex() const { return current_; }
    const std::vector<WalkStep>& walk() const { return walk_; }
    bool penDown() const { return penDown_; }

    // Hand the session's flawless-tattoo count to the reward (cTattooParlour::DoReward / Finished, via
    // tattooparlour::finish). Convenience over the integrator calling tattooparlour::finish(passes(), h) itself.
    tattooparlour::Reward awardReward(const tattooparlour::Hooks& h) const {
        return tattooparlour::finish(passes(), h);
    }

    // Render stand-in hooks (injected by the host; absent in a headless test unless it wants to observe draws).
    // onDrawPolyline: the current target gesture's template polyline, translated to its grid anchor (window pixels).
    std::function<void(const std::vector<tattoogesture::Point>& poly)> onDrawPolyline;
    // onDrawProgress: gestures passed / total so far, and the current step index (for a progress indicator / text).
    std::function<void(int gesturePasses, int totalGestures, int currentStep)> onDrawProgress;

    // Per-event hooks the host maps to the real SFX / pain (cAudio::PlaySfx 0x23a/0x239, cTattoo::IncreasePain). The
    // app stays engine-free; these fire exactly where UpdateGesture plays them.
    std::function<void()> onGesturePassed;   // state 4 (0x008327a0 pass SFX + 0x008327c4 ++pass)
    std::function<void()> onGestureFailed;   // state 3 (0x008327d4 pain SFX + IncreasePain)
    std::function<void()> onDesignComplete;  // all gestures attempted (cTattooingApp::EndGame 0x008344b0)

private:
    // cTattoo::Init's grid walk: the ordered, non-empty gestures, row by row, each row's gestures up to its first
    // empty column, as IncGesture/IncPiece visit them. Fills anchors from tattooparlour::gesturePosX/Y.
    void buildWalk(int design);
    // Arm the judge for walk_[current_] (its pre-fetched target). No-op (finished) once the walk is exhausted.
    void beginStep();
    // After a stroke is judged: advance current_ (IncGesture/IncPiece); at the end set finished_ + the win result.
    void advance();

    std::vector<WalkStep> walk_;                               // the design's ordered gestures (cTattoo grid)
    std::vector<tattoogesture::TattooGestureTarget> targets_;  // one per walk_ step (targetForGesture)
    tattoogesture::TattooGesture judge_{tattoogesture::TattooGestureTarget{}};  // the current gesture's judge
    int current_ = 0;          // index into walk_ (the live gesture)
    int total_ = 0;            // cTattoo+0x3a
    int gesturePasses_ = 0;    // cTattoo+0x3b
    int tattoosDone_ = 0;      // cTattooingApp+0x1a8 (GetPasses) -- session, not reset by start()
    bool won_ = false;         // Process 0x00833be8 ratio == 1.0
    bool finished_ = false;    // cTattooingApp+0x1ad (IsFinished)
    bool penDown_ = false;     // a stroke is in progress
    bool started_ = false;
    int finishDelay_ = 0;      // cTattooingApp+0x19c reveal/outro frames left after completion (stand-in)
};

}  // namespace tattoo
