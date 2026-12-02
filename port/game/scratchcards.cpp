// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Scratch Cards minigame logic: 1:1 port of Gui::cScratchCardApp's board/reveal/prize routines. See scratchcards.h
// for the routine map and evidence. No engine includes.
#include "scratchcards.h"

namespace scratchcards {

// cScratchCardApp::CalculatePercentageRemoved (0x00822940).
// Counts bitmap pixels whose alpha is 0 (scratched off) inside the w*h rect at (x,y), then returns the percentage.
// The original walks y in [x+2 .. x+2+w)  -- its args are (bmp,x1,y1,width,height); here (x,y,w,h) with the same
// row/column order -- sampling alpha at (col, row) and counting alpha==0. The percentage is
//   (removed << 12) / (w*h) * 100 >> 12
// kept in the same <<12 fixed point and truncating division/shift as the ARM (lsl #0xc / sdiv / mul / lsr #0xc).
int ScratchCards::calculatePercentageRemoved(const std::function<uint8_t(int, int)>& alphaAt,
                                             int x, int y, int w, int h) {
    // 0x0082295c: w25 = h + y (end row); if end <= y nothing to scan (0x82296c b.le -> 0% at 0x8229d4).
    int endRow = h + y;
    long removed = 0;   // w26
    if (endRow > y) {
        // 0x822984: outer over columns [x .. x+w), inner over rows [y .. y+h); BmpGetPixelAlphaValue(1, col, row).
        for (int row = y; row < endRow; ++row) {               // x21 from w2(=y) to w25
            int endCol = w + x;                                 // w27 = w20(width) + w22(x)
            for (int col = x; col < endCol; ++col) {            // w24 from w22(=x), w28 = width countdown
                if ((alphaAt(col, row) & 0xff) == 0) ++removed; // 0x8229bc tst #0xff / cinc eq
            }
        }
    }
    // 0x8229dc: percent = (((removed << 12) / (h * w)) * 100) >> 12.  (w19=h, w20=w in the ARM; product order h*w.)
    long denom = (long)h * (long)w;
    if (denom == 0) return 0;
    int32_t frac = (int32_t)((removed << 12) / denom);
    return (int32_t)(((int64_t)frac * 100) >> 12);
}

// SetupCard's tier selection tree (libGame.so 0x823754 level 4, 0x8237b4 level 1, 0x8237e4 levels 0/2/3).
// The three share two "region" gates (A -> tier 2, B -> tier 1) and a final jackpot gate (-> tier 0); they differ
// only in the final gate. w25/w26 are the two win sub-flags from the win roll (exactly one set on a winning roll,
// both 0 on a losing roll). counts[] starts {2,2,2}; a winning tier bumps one symbol to 3 and drops another to 1.
int ScratchCards::selectTier(int level, int w25, int w26, const Rng& rng, int counts[kIconsPerLevel],
                             const SaveState& save) const {
    counts[0] = counts[1] = counts[2] = 2;   // sp+4/+5/+6 = 0x02 each

    // Gate A (0x8237e4/0x8237b4/0x823754): r=Rand16(5); take region A iff ((r!=0)? w26 : 1) & 1.
    uint32_t rA = rng.rand16(5);
    int gA = (rA != 0) ? w26 : 1;
    if (gA & 1) {                            // region A -> tier 2 (0x8237f8): counts[2]=3, counts[0|1]=1
        counts[2] = 3;
        if ((int)(rng.rand16(100) & 0xffff) < 0x32) counts[1] = 1;   // <50 -> drop symbol 1 (0x82385c)
        else counts[0] = 1;                                           // else drop symbol 0 (0x823814)
        return 2;
    }
    // Gate B (0x823820/.../0x8237c8): r=Rand16(10); take region B iff ((r!=0)? w25 : 1) & 1.
    uint32_t rB = rng.rand16(10);
    int gB = (rB != 0) ? w25 : 1;
    if (gB & 1) {                            // region B -> tier 1 (0x823834): counts[1]=3, counts[0|2]=1
        counts[1] = 3;
        if ((int)(rng.rand16(100) & 0xffff) < 0x32) counts[2] = 1;   // <50 -> drop symbol 2 (0x823890)
        else counts[0] = 1;                                           // else drop symbol 0 (0x823854)
        return 1;
    }
    // Final jackpot gate.
    auto doSpecial = [&]() -> int {          // 0x823964: tier 0 (best prize): counts[0]=3, counts[1|2]=1
        if (level == 4 && save.safehouseOwned) return kIconsPerLevel;  // 0x823970: safehouse owned -> no win
        counts[0] = 3;
        if ((int)(rng.rand16(100) & 0xffff) < 0x32) counts[2] = 1;   // <50 -> drop symbol 2 (0x8239a8)
        else counts[1] = 1;                                           // else drop symbol 1 (0x823998)
        return 0;
    };
    if (level == 1) {                        // 0x8237dc: Rand16(30)==0 -> special else no win
        return (rng.rand16(30) == 0) ? doSpecial() : kIconsPerLevel;
    }
    if (level == 4) {                        // 0x82377c: Rand16(30)==0 -> (made>=1000 ? special : region B) else none
        if (rng.rand16(30) != 0) return kIconsPerLevel;
        if (save.madeOnCards >= 0x3e8) return doSpecial();
        counts[1] = 3;                       // 0x823834 region B reached directly
        if ((int)(rng.rand16(100) & 0xffff) < 0x32) counts[2] = 1;
        else counts[0] = 1;
        return 1;
    }
    // levels 0, 2, 3 (0x82386c): Rand16(20)==0 -> special else no win
    return (rng.rand16(20) == 0) ? doSpecial() : kIconsPerLevel;
}

// cScratchCardApp::SetupCard (0x00823650).
void ScratchCards::setupCard(int level, const Rng& rng, SaveState& save) {
    if (level < 0 || level >= kLevels) level = 1;    // InitScratchCard 0x821348 clamp
    level_ = level;
    matchSymbol_ = -1;
    winningCard_ = false;
    loseLatched_ = false;
    wonLatched_ = false;
    for (int i = 0; i < kBoxes; ++i) { boxSymbol_[i] = 0; revealed_[i] = false; }

    // Win roll (0x8236f8): r=Rand32(3); if (r+3 >= lossStreak) it is a losing roll (w25=w26=0), else a winning roll
    // with exactly one of w25/w26 set 50/50 (Rand16(2)).
    int w25 = 0, w26 = 0;
    uint32_t r = rng.rand32(3);
    if ((r + 3u) < (uint32_t)save.lossStreak) {       // b.hs is unsigned; lossStreak is a byte 0..255, r+3 small
        uint32_t s = rng.rand16(2);
        w25 = (s == 0) ? 1 : 0;                       // 0x823710 cset eq
        w26 = (s != 0) ? 1 : 0;                       // 0x823718 cset ne
    }

    int counts[kIconsPerLevel];
    int tier = selectTier(level, w25, w26, rng, counts, save);

    if (tier < kIconsPerLevel) {                      // winning board (0x823894): w25=1, set match symbol
        winningCard_ = true;
        matchSymbol_ = kWinningIcons[level][tier];
        save.lossStreak = 0;                          // 0x82389c w8=0 -> strb (reset pity on win)
    } else {                                          // non-winning board (0x823880): increment pity
        save.lossStreak = (uint8_t)(save.lossStreak + 1);
    }

    // Box fill (0x8238bc): for each of the six panels, pick a symbol index with remaining count, decrement it, and
    // write kWinningIcons[level][idx]. On a winning board, panels showing the match symbol are the winning panels.
    for (int box = 0; box < kBoxes; ++box) {
        uint32_t idx;
        do { idx = rng.rand16(3) & 0xffff; } while (counts[idx] == 0);   // 0x8238dc reroll empty symbols
        --counts[idx];
        boxSymbol_[box] = kWinningIcons[level][idx];
        revealed_[box] = false;
    }
}

void ScratchCards::revealBox(int box) {
    if (box < 0 || box >= kBoxes) return;
    revealed_[box] = true;
}

// cScratchCardApp::CheckCard (0x00820d10) match counting (0x820d9c .. 0x820ec4).
ScratchCards::State ScratchCards::checkCard() {
    int matchCount = 0;      // w23
    int revealedCount = 0;   // w10
    for (int box = 0; box < kBoxes; ++box) {
        if (!revealed_[box]) continue;                 // only revealed panels count (view set the flag at 40%)
        ++revealedCount;
        if (boxSymbol_[box] == matchSymbol_) ++matchCount;   // 0x820dd8 cmp / cinc eq
    }
    if (matchCount > (kMatchesToWin - 1)) {            // 0x820e84 cmp #2 / b.ls -> win when > 2
        wonLatched_ = true;
        state_ = State::Won;
    } else if ((revealedCount & 0xff) >= kBoxes && !loseLatched_) {   // 0x820ec0 all six revealed -> lose
        loseLatched_ = true;
        state_ = State::Lost;
    } else {
        state_ = State::Scratching;
    }
    return state_;
}

// cScratchCardApp::AwardPrize (0x00822bf4): the per-level symbol switch, with the immediate prize amounts as in the
// binary. The symbol ids are exactly kWinningIcons[level].
Prize ScratchCards::awardFor(int level, int symbol) {
    Prize p;
    switch (level) {
    case 0:
    case 2:                                            // 0x822cd8 (level 0 and 2 share this block)
        if (symbol == 3) p = {PrizeKind::ArmourFull, 0x7f};        // 0x822e04 GiveArmour full (strb 0x7f)
        else if (symbol == 4) p = {PrizeKind::Cash, 0x32};         // 0x822dfc $50
        else if (symbol == 10) p = {PrizeKind::ArmourPartial, 0};  // 0x822cf4 partial armour top-up
        break;
    case 1:                                            // 0x822ca8 w8==1
        if (symbol == 4) p = {PrizeKind::Cash, 0x64};              // 0x822fe0 $100
        else if (symbol == 11) p = {PrizeKind::Cash, 0x3e8};       // 0x822fd0 $1000
        else if (symbol == 9) p = {PrizeKind::Cash, 0xa};          // 0x822cd0 $10
        break;
    case 3:                                            // 0x822d70
        if (symbol == 12) p = {PrizeKind::WeaponRandom, 0};        // 0x822f9c random weapon
        else if (symbol == 2) p = {PrizeKind::WeaponFixed, 0x14};  // 0x822e70 weapon eWeaponType 0x14
        else if (symbol == 1) p = {PrizeKind::ArmourFull, 0x7f};   // 0x822d8c GiveArmour full
        break;
    case 4:                                            // 0x822c7c w8==4
        if (symbol == 4) p = {PrizeKind::Cash, 0xc8};              // 0x822fd8 $200
        else if (symbol == 13) p = {PrizeKind::Safehouse, 0};      // 0x822f20 PurchaseSafehouse
        else if (symbol == 9) p = {PrizeKind::Cash, 0xf};          // 0x822ca0 $15
        break;
    default:
        break;
    }
    return p;
}

// Process state 2 buy (0x00820ffc): TakeMoney(price) then AddSpentOnScratchCards(price).
void ScratchCards::buy(int level, const std::function<void(int)>& takeMoney,
                       const std::function<void(int)>& addSpent) {
    int price = priceOf(level);
    if (takeMoney) takeMoney(price);
    if (addSpent) addSpent(price);
}

}  // namespace scratchcards
