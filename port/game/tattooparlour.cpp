// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// cTattooParlour reward logic: see tattooparlour.h for what is and is not ported. 1:1 with cTattooParlour::DoReward
// (0x00c9699c) and the persistent upgrades in cTattooParlour::Finished (0x00c96804).
#include "tattooparlour.h"

namespace tattooparlour {

Reward computeReward(int passes) {
    Reward r;
    // DoReward 0xc969b0: w8 = passes (+0x238). The threshold compares are signed (b.lt), falling through to the next.
    if (passes >= 20)      { r.medal = 3; r.multiplier = 4; }   // 0xc969b8 cmp #0x14: gold,   x4
    else if (passes >= 15) { r.medal = 2; r.multiplier = 3; }   // 0xc969d0 cmp #0xf:  silver, x3
    else if (passes >= 10) { r.medal = 1; r.multiplier = 2; }   // 0xc969e8 cmp #0xa:  bronze, x2
    else                   { r.medal = 0; r.multiplier = 1; }   // 0xc96a00:           none,   x1 (str wzr at +0x230)
    // reward = base(5) * passes * multiplier (0xc96a18 mul w8,w10,w8 ; 0xc96a1c mul w8,w8,w9), stored at +0x240.
    r.amount = kBaseReward * passes * r.multiplier;
    return r;
}

Reward finish(int passes, const Hooks& h) {
    const Reward r = computeReward(passes);
    // DoReward: pay the cash reward and credit it to the "made from activities" stat (0xc96b54 / 0xc96b64).
    if (h.giveMoney) h.giveMoney(r.amount);
    if (h.addMadeFromActivities) h.addMadeFromActivities(r.amount);
    // Finished: raise the saved best score only when this run beat it (0xc968cc cmp w20(passes),w0(best) / b.le skip).
    if (h.bestScore && h.setBestScore && passes > h.bestScore()) h.setBestScore(passes);
    // Finished: award the medal only when it beats the stored one (0xc968f8 cmp w20(medal),w0(current) / b.le skip).
    if (h.medalAwarded && h.awardMedal && r.medal > h.medalAwarded()) h.awardMedal(r.medal);
    return r;
}

}  // namespace tattooparlour
