// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The Tattoo parlour's end-of-minigame REWARD + persistence, ported 1:1 from tattooparlour::cTattooParlour in
// libGame.so (cTattooParlour::DoReward 0x00c9699c and the medal / best-score upgrades in cTattooParlour::Finished
// 0x00c96804).
//
// What the tattoo parlour is: an ambient-mission skill minigame (eAmbientMission 0x54). The player traces a tattoo
// design gesture-by-gesture with the stylus (Gui::cTattoo / Gui::cTattooingGesture / Gui::cTattooingApp), and the app
// counts how many gestures were "passed" (cTattooingApp::GetPasses, the +0x1a8 counter; surfaced as
// PDAImpl::GetTattoosDone 0x008b2320). When the minigame ends the parlour turns that pass count into a cash reward, a
// medal and a best score -- the part ported here. The pass count is the only input.
//
// Not ported: the gesture-tracing minigame that produces the pass count, and the parlour's world script. The minigame
// is a large GL + stylus-input feature (Gui::cTattoo::Init is ~12 KB of per-design gesture/sprite setup;
// cTattooingApp::Process/Render + DrawCircularMask/RenderSpriteMask are GL; cTattooingGesture::Update is the
// path-follow geometry), and the parlour wraps it in cutscene / door / camera in-and-out sequences
// (cTattooParlour::Init/StartMiniGame/EndInSequence/EndMiniGame/StartOutSeq). Both are far beyond this task and are
// reported, not faked. This TU is engine-free (every game edge is an injected hook) so the reward is testable on
// synthetic pass counts.
//
// Original routines ported here (addresses in libGame.so, Android 4.4.243):
//   cTattooParlour::DoReward   0x00c9699c  passes -> medal + cash multiplier + reward; GiveMoney + AddMadeFromActivities
//   cTattooParlour::Finished   0x00c96804  (reward half) TattooBestScore + AwardMedal upgrades (the persistent writes)
//   base reward 5              0x00c96438  (cTattooParlour::EndInSequence: mov w9,#5 ; str at +0x234)
//
// Evidence is cited by address/offset; everything is observation.
#pragma once
#include <functional>

namespace tattooparlour {

// The tattoo parlour's ambient-mission id, used for its medal and MissionFinished (Finished 0xc968ec / 0xc96908).
inline constexpr int kAmbientMission = 0x54;
// The cash paid per gesture passed: EndInSequence stores the constant 5 into the reward-base field (0xc96438
// mov w9,#5 ; str x9,[x19,#0x234]).
inline constexpr int kBaseReward = 5;

// cTattooParlour::DoReward (0xc9699c): the pass count mapped to a medal, a cash multiplier and the reward amount.
struct Reward {
    int medal = 0;        // eMedal: 0 none / 1 bronze / 2 silver / 3 gold   (stored at +0x230)
    int multiplier = 1;   // cash multiplier 1..4                            (stored at +0x23c)
    int amount = 0;       // kBaseReward * passes * multiplier                (stored at +0x240)
};

// DoReward's thresholds and multipliers (signed compares, 0xc969b8 cmp #0x14 / 0xc969d0 cmp #0xf / 0xc969e8 cmp #0xa):
//   passes >= 20 -> gold(3),   x4
//   passes >= 15 -> silver(2), x3
//   passes >= 10 -> bronze(1), x2
//   else         -> none(0),   x1
// reward = kBaseReward * passes * multiplier (0xc96a18 mul w8,w10(base),w8(passes) ; mul w8,w8,w9(mult)).
Reward computeReward(int passes);

// The live game-state edges DoReward and Finished touch, injected so the reward stays engine-free and testable.
struct Hooks {
    std::function<void(int amount)> giveMoney;              // ScriptPlayer::GiveMoney            (DoReward 0xc96b54)
    std::function<void(int amount)> addMadeFromActivities;  // StatsImpl::AddMadeFromActivities    (DoReward 0xc96b64)
    std::function<int()>     bestScore;                     // SaveGameImpl::TattooBestScore()     (Finished 0xc968c8)
    std::function<void(int)> setBestScore;                  // SaveGameImpl::TattooBestScore(i)    (Finished 0xc968e0)
    std::function<int()>     medalAwarded;                  // SaveGameImpl::GetAmbientMissionMedal (Finished 0xc968f4)
    std::function<void(int medal)> awardMedal;              // HUDText::AwardMedal -> SetAmbientMissionMedal (Finished 0xc96910)
};

// Apply the end-of-minigame outcome for `passes` gestures passed: DoReward's cash payout and "made from activities"
// stat credit, then Finished's best-score and medal upgrades (each strictly-greater: 0xc968cc / 0xc968f8 b.le skip).
// Returns the computed reward. Missing hooks are simply skipped.
Reward finish(int passes, const Hooks& h);

}  // namespace tattooparlour
