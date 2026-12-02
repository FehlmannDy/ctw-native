// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Synthetic tests for the Scratch Cards minigame logic (port/game/scratchcards.cpp). No game data: a scripted RNG
// drives SetupCard down chosen paths and the asserts are on player state (money) and the prize table, mirroring the
// real buy -> scratch -> award flow (Process state 2 buy, CheckCard, AwardPrize).
#include "scratchcards.h"
#include <cstdio>
#include <vector>

using namespace scratchcards;

static int failures = 0;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// Scripted RNG: returns queued values for the tier-selection rolls, then falls back to a cycling value (which still
// respects the bound) so the box-fill reroll loop drains and terminates.
struct ScriptRng {
    std::vector<uint32_t> q16, q32;
    size_t i16 = 0, i32 = 0;
    uint32_t c = 0;
    uint32_t r16(uint32_t b) { if (i16 < q16.size()) return q16[i16++]; return b ? (c++ % b) : c++; }
    uint32_t r32(uint32_t b) { if (i32 < q32.size()) return q32[i32++]; return b ? (c++ % b) : c++; }
    Rng rng() { return Rng{[this](uint32_t b){ return r16(b); }, [this](uint32_t b){ return r32(b); }}; }
};

// A stand-in for the player's wallet + scratch-card stats, as the Game wiring injects them.
struct Player {
    int money = 0;
    int spent = 0, made = 0;
    void give(int n) { money += n; }
    void take(int n) { money -= n; }
};

// Play a whole card: charge the price, set it up, scratch every panel, then pay out a cash win. Returns the card.
static ScratchCards playCard(Player& p, int level, ScriptRng& srng, SaveState& save) {
    ScratchCards card;
    ScratchCards::buy(level, [&](int n){ p.take(n); }, [&](int n){ p.spent += n; });
    Rng r = srng.rng();
    card.setupCard(level, r, save);
    for (int i = 0; i < kBoxes; ++i) { card.revealBox(i); card.checkCard(); }
    if (card.state() == ScratchCards::State::Won) {
        Prize prize = card.awardPrize();
        if (prize.kind == PrizeKind::Cash) { p.give(prize.amount); p.made += prize.amount; }
    }
    return card;
}

int main() {
    // --- Test 1: level 1 jackpot (symbol 11 -> $1000) via the residual final gate on a losing roll. ---
    {
        Player p; p.money = 500;
        SaveState save; save.lossStreak = 0;               // losing win-roll -> fall through to final gate
        ScriptRng s;
        s.q32 = {0};                                       // Rand32(3)=0 -> 3 >= 0 -> losing roll
        s.q16 = {1, 1, 0, 10};                             // gateA rA=1 fail, gateB rB=1 fail, final=0 -> special,
                                                           //   special drop Rand16(100)=10 (<50)
        ScratchCards card = playCard(p, 1, s, save);
        check(card.isWinningCard(), "T1 level1 jackpot should be a winning board");
        check(card.matchSymbol() == 11, "T1 match symbol should be 11");
        check(card.state() == ScratchCards::State::Won, "T1 revealing all panels should win");
        check(card.awardPrize().kind == PrizeKind::Cash && card.awardPrize().amount == 1000, "T1 prize $1000");
        check(p.money == 500 - 10 + 1000, "T1 money = start - price(10) + win(1000)");
        check(p.made == 1000, "T1 made-on-cards records $1000");
        check(save.lossStreak == 0, "T1 win resets the pity counter");
    }

    // --- Test 2: pity path. A high loss streak makes the win roll succeed; w25=1 routes to region B (tier 1). ---
    {
        Player p; p.money = 1000;
        SaveState save; save.lossStreak = 100;             // (Rand32(3)+3) < 100 -> winning roll
        ScriptRng s;
        s.q32 = {0};                                       // Rand32(3)=0
        s.q16 = {0,                                        // Rand16(2)=0 -> w25=1, w26=0
                 1,                                         // gateA rA=1 -> gA=(1!=0)?w26(0):1 = 0 -> fail
                 1,                                         // gateB rB=1 -> gB=(1!=0)?w25(1):1 = 1 -> region B
                 10};                                       // region B drop Rand16(100)=10 (<50) -> counts[2]=1
        ScratchCards card = playCard(p, 1, s, save);
        check(card.matchSymbol() == 4, "T2 region B on level 1 -> symbol 4");
        check(card.state() == ScratchCards::State::Won, "T2 win");
        check(card.awardPrize().amount == 100, "T2 level1 symbol4 -> $100");
        check(p.money == 1000 - 10 + 100, "T2 money = start - price(10) + win(100)");
        check(save.lossStreak == 0, "T2 win resets pity");
    }

    // --- Test 3: a losing card. All gates fail and the final gate misses: no 3-of-a-kind, no award, pity++. ---
    {
        Player p; p.money = 300;
        SaveState save; save.lossStreak = 0;
        ScriptRng s;
        s.q32 = {0};
        s.q16 = {1, 1, 5};                                 // gateA fail, gateB fail, final Rand16(30)=5 (!=0) -> none
        ScratchCards card = playCard(p, 1, s, save);
        check(!card.isWinningCard(), "T3 non-winning board");
        check(card.state() == ScratchCards::State::Lost, "T3 all revealed, no match -> Lost");
        check(card.awardPrize().kind == PrizeKind::None, "T3 no prize");
        check(p.money == 300 - 10, "T3 money only reduced by the price");
        check(save.lossStreak == 1, "T3 loss increments the pity counter");
    }

    // --- Test 4: CalculatePercentageRemoved on a synthetic 32x32 panel, left half scratched (alpha 0). ---
    {
        auto alpha = [](int x, int /*y*/) -> uint8_t { return x < 16 ? 0 : 0xff; };  // 16 of 32 cols removed
        int pct = ScratchCards::calculatePercentageRemoved(alpha, 0, 0, 32, 32);
        check(pct == 50, "T4 half-scratched panel reads 50%");
        auto none = [](int, int) -> uint8_t { return 0xff; };
        check(ScratchCards::calculatePercentageRemoved(none, 0, 0, 32, 32) == 0, "T4 untouched panel reads 0%");
        auto all = [](int, int) -> uint8_t { return 0; };
        check(ScratchCards::calculatePercentageRemoved(all, 0, 0, 10, 10) == 100, "T4 fully scratched reads 100%");
    }

    // --- Test 5: buy() charges the real per-level price and records the spend stat. ---
    {
        Player p; p.money = 50;
        ScratchCards::buy(4, [&](int n){ p.take(n); }, [&](int n){ p.spent += n; });
        check(p.money == 50 - 15, "T5 level 4 costs $15");
        check(p.spent == 15, "T5 spend stat records $15");
        check(ScratchCards::priceOf(0) == 4 && ScratchCards::priceOf(3) == 5, "T5 price table matches binary");
    }

    // --- Test 6: non-cash prizes from the AwardPrize table. ---
    {
        check(ScratchCards::awardFor(4, 13).kind == PrizeKind::Safehouse, "T6 level4 symbol13 -> safehouse");
        check(ScratchCards::awardFor(4, 4).amount == 200, "T6 level4 symbol4 -> $200");
        check(ScratchCards::awardFor(3, 12).kind == PrizeKind::WeaponRandom, "T6 level3 symbol12 -> random weapon");
        check(ScratchCards::awardFor(3, 2).kind == PrizeKind::WeaponFixed, "T6 level3 symbol2 -> fixed weapon");
        check(ScratchCards::awardFor(0, 3).kind == PrizeKind::ArmourFull, "T6 level0 symbol3 -> full armour");
        check(ScratchCards::awardFor(2, 4).amount == 50, "T6 level2 symbol4 -> $50");
    }

    if (failures == 0) std::printf("scratchcards: all tests passed\n");
    return failures ? 1 : 0;
}
