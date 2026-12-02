// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Synthetic tests for the Tattoo parlour reward logic (port/game/tattooparlour.cpp). No game data: a chosen pass
// count drives cTattooParlour::DoReward + Finished, and the asserts are on the game state they change -- the player's
// money, the "made from activities" stat, the tattoo best score and the ambient medal -- mirroring the real
// end-of-minigame flow. The stand-in medal/best-score setters are upgrade-only, matching SaveGameImpl.
#include "tattooparlour.h"
#include <cstdio>

using namespace tattooparlour;

static int failures = 0;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// A stand-in for the live state the Game wiring injects: wallet, activities stat, tattoo best score and ambient
// medal. setBest/awardMedal are upgrade-only (SaveGameImpl::TattooBestScore / SetAmbientMissionMedal), and count
// their calls so a test can prove finish() wrote only when the run improved on the save.
struct State {
    int money = 0;
    int madeFromActivities = 0;
    int best = 0;
    int medal = 0;
    int setBestCalls = 0, awardCalls = 0;
    Hooks hooks() {
        Hooks h;
        h.giveMoney = [this](int a) { money += a; };
        h.addMadeFromActivities = [this](int a) { madeFromActivities += a; };
        h.bestScore = [this] { return best; };
        h.setBestScore = [this](int s) { ++setBestCalls; if (s > best) best = s; };
        h.medalAwarded = [this] { return medal; };
        h.awardMedal = [this](int m) { ++awardCalls; if (m > medal) medal = m; };
        return h;
    }
};

int main() {
    // --- Test 1: DoReward's tier table (medal, multiplier, reward = 5 * passes * mult). ---
    {
        Reward none = computeReward(8);    // < 10 -> none, x1 -> 5*8*1 = 40
        check(none.medal == 0 && none.multiplier == 1 && none.amount == 40, "8 passes -> no medal, $40");
        Reward bronze = computeReward(10); // >= 10 -> bronze, x2 -> 5*10*2 = 100
        check(bronze.medal == 1 && bronze.multiplier == 2 && bronze.amount == 100, "10 passes -> bronze, $100");
        Reward silver = computeReward(15); // >= 15 -> silver, x3 -> 5*15*3 = 225
        check(silver.medal == 2 && silver.multiplier == 3 && silver.amount == 225, "15 passes -> silver, $225");
        Reward gold = computeReward(20);   // >= 20 -> gold, x4 -> 5*20*4 = 400
        check(gold.medal == 3 && gold.multiplier == 4 && gold.amount == 400, "20 passes -> gold, $400");
        // Threshold edges (just below each cut): 9 -> none, 14 -> bronze, 19 -> silver.
        check(computeReward(9).medal == 0 && computeReward(9).amount == 45, "9 passes -> none, $45");
        check(computeReward(14).medal == 1 && computeReward(14).amount == 140, "14 passes -> bronze, $140");
        check(computeReward(19).medal == 2 && computeReward(19).amount == 285, "19 passes -> silver, $285");
        // Zero gestures passed -> nothing earned.
        check(computeReward(0).amount == 0 && computeReward(0).medal == 0, "0 passes -> $0, no medal");
    }

    // --- Test 2: finish() applies the full effect on a fresh save (gold run). ---
    {
        State s;
        s.money = 500;
        Reward r = finish(22, s.hooks());   // gold: 5*22*4 = $440, best 22, medal 3
        check(r.amount == 440, "gold reward is 5*22*4 = $440");
        check(s.money == 940, "money 500 + 440 = 940 (GiveMoney)");
        check(s.madeFromActivities == 440, "made-from-activities credited $440");
        check(s.best == 22 && s.setBestCalls == 1, "best score raised 0 -> 22");
        check(s.medal == 3 && s.awardCalls == 1, "medal raised none -> gold");
    }

    // --- Test 3: Finished's upgrades are strictly-greater -- a worse run leaves best/medal untouched. ---
    {
        State s;
        s.best = 25;     // an earlier better run
        s.medal = 3;     // already gold
        Reward r = finish(12, s.hooks());   // bronze: $120
        check(r.amount == 120 && s.money == 120, "bronze reward still paid ($120)");
        check(s.madeFromActivities == 120, "activities still credited on a non-improving run");
        check(s.best == 25 && s.setBestCalls == 0, "best score NOT lowered (12 <= 25, no write)");
        check(s.medal == 3 && s.awardCalls == 0, "medal NOT downgraded (bronze <= gold, no award)");
    }

    // --- Test 4: a run that beats the score but not the medal upgrades only the score. ---
    {
        State s;
        s.best = 10;     // beatable
        s.medal = 2;     // silver already
        finish(14, s.hooks());   // bronze medal, score 14
        check(s.best == 14 && s.setBestCalls == 1, "best score raised 10 -> 14");
        check(s.medal == 2 && s.awardCalls == 0, "medal stays silver (bronze does not beat silver)");
    }

    if (failures == 0) std::printf("tattoo parlour: all checks passed\n");
    return failures ? 1 : 0;
}
