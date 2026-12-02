// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The Scratch Cards / lottery PDA minigame, ported 1:1 from Gui::cScratchCardApp in libGame.so. Buy a card at a
// lottery shop, scratch six panels to reveal their symbols, and if three panels show the winning symbol you win the
// prize (cash, armour, a weapon, or a safehouse).
//
// This TU is the engine-free LOGIC half: the card model, the RNG-driven board setup, the scratch-reveal maths and
// the win/prize determination. No GL/Assets/world includes -- every engine edge is injected. The GL sprite drawing,
// scratch bitmap and the shop/dispenser/door world-script (scratchcards::cScratchCards, walk-in/out) live in the
// view TU and are reported there, not here.
//
// Original routines ported here (addresses in libGame.so, Android 4.4.243):
//   cScratchCardApp::SetupCard                  0x00823650  board + win roll + tier + box fill
//   cScratchCardApp::CheckCard                  0x00820d10  match counting -> win/lose (pixel threshold is view-side)
//   cScratchCardApp::CalculatePercentageRemoved 0x00822940  scratched-percentage of a panel rect
//   cScratchCardApp::AwardPrize                 0x00822bf4  (level,symbol) -> prize; cash via GiveMoney
//   Process state 2 buy (0x00820ffc)            TakeMoney(price) + AddSpentOnScratchCards(price); level = card type
//
// Evidence is cited by address/offset; everything is observation unless marked ASSUMPTION.
#pragma once
#include <cstdint>
#include <functional>

namespace scratchcards {

// The five scratch-card levels (eScratchCardType, the shop dispenser kinds). The level indexes both the price table
// and the winning-icon table. InitScratchCard (0x008212cc) clamps a level >= 5 back to 1.
inline constexpr int kLevels = 5;
inline constexpr int kBoxes = 6;        // six scratch panels per card (CheckCard loops x24 0..5)
inline constexpr int kIconsPerLevel = 3;// three distinct symbols per level (SetupCard counts[3])
inline constexpr int kRevealThreshold = 40;  // CheckCard: a panel counts as revealed at >= 40% scratched (cmp #0x28)
inline constexpr int kMatchesToWin = 3;      // CheckCard: matchCount > 2 -> win (cmp #2 / b.ls)

// scratchCardWinningIcons (libGame.so .rodata 0x00e05b94, 30 bytes = 5*3 int16). The three symbol ids each level can
// show. Embedded here with its bytes cited, like AwardPrize's own immediate prize amounts -- it is a small .rodata
// logic constant, not a game.pak data table. Verified via GameBinary.read against the pointer relocated into
// 0x00dd06c0. Each row aligns with AwardPrize's per-level symbol switch (see awardFor()).
//   level 0: {4,3,10}  level 1: {11,4,9}  level 2: {4,3,10}  level 3: {2,12,1}  level 4: {13,4,9}
inline constexpr int16_t kWinningIcons[kLevels][kIconsPerLevel] = {
    {4, 3, 10}, {11, 4, 9}, {4, 3, 10}, {2, 12, 1}, {13, 4, 9},
};

// scratchCardPrice (libGame.so .rodata 0x00e05b08, 20 bytes = 5 int32), the card cost by level, read by
// ProcessScratchCardShop (0x00821280) and charged in Process state 2 (0x00820ffc TakeMoney).
inline constexpr int32_t kPrice[kLevels] = {4, 10, 4, 5, 15};

// The kind of prize a winning card pays out (AwardPrize 0x00822bf4). Cash is applied to player money; the others are
// reported to the host through the award hooks.
enum class PrizeKind : int { None = 0, Cash, ArmourFull, ArmourPartial, WeaponFixed, WeaponRandom, Safehouse };

struct Prize {
    PrizeKind kind = PrizeKind::None;
    int amount = 0;      // Cash: dollars; WeaponFixed: eWeaponType; ArmourFull: armour byte written (0x7f)
};

// Rand16NonCritical / Rand32NonCritical (0x006e17e0 / 0x006e172c): both return a value in [0, bound) for bound > 0.
// Injected so SetupCard is deterministic in tests; real play passes the engine RNG (random.h).
struct Rng {
    std::function<uint32_t(uint32_t bound)> rand16;
    std::function<uint32_t(uint32_t bound)> rand32;
};

// External state SetupCard reads/writes, held by the player/save in the original and surfaced here so the host owns
// persistence.
//   lossStreak: the pity counter at saveData+0x1142. The win roll succeeds when (Rand32(3)+3) < lossStreak; a win
//               resets it to 0, a non-winning card increments it (SetupCard 0x8236f0 / 0x823880 / 0x8238b8).
//   madeOnCards: cStatsManager made-on-scratch-cards total (+0x64), the level-4 jackpot gate (>= 1000, 0x823798).
//   safehouseOwned: the level-4 safehouse-already-bought flag (saveSection+0x35 bit0, 0x823974); blocks the jackpot.
struct SaveState {
    uint8_t lossStreak = 0;
    int32_t madeOnCards = 0;
    bool safehouseOwned = false;
};

class ScratchCards {
public:
    enum class State : int { Idle = 0, Scratching = 1, Won = 2, Lost = 3 };

    // cScratchCardApp::SetupCard (0x00823650): roll the card for `level`, filling the six panel symbols, the match
    // (winning) symbol and the winning panel positions. `save` carries and receives the pity/stats/safehouse state.
    // After setup the board is face-down (no panels revealed) and State is Scratching.
    void setupCard(int level, const Rng& rng, SaveState& save);

    // cScratchCardApp::CalculatePercentageRemoved (0x00822940): percentage (0..100) of the w*h panel rectangle at
    // (x,y) whose bitmap alpha has been scratched to 0. `alphaAt(x,y)` returns the current alpha byte (0 == removed),
    // mirroring cBgManager::BmpGetPixelAlphaValue. Pure integer maths, kept bit-exact (<<12 fixed point).
    static int calculatePercentageRemoved(const std::function<uint8_t(int x, int y)>& alphaAt,
                                          int x, int y, int w, int h);

    // Mark panel `box` revealed. The view calls this once a panel crosses kRevealThreshold (CheckCard 0x00820e70),
    // then calls checkCard(). No-op if already revealed or out of range.
    void revealBox(int box);
    bool revealed(int box) const { return box >= 0 && box < kBoxes && revealed_[box]; }

    // cScratchCardApp::CheckCard (0x00820d10) match logic: count revealed panels whose symbol equals the match
    // symbol; >= kMatchesToWin wins. If all six are revealed without a win it is a loss. Returns the resulting State
    // and latches Won/Lost. The pixel sampling / 40%-threshold that decides which panels are revealed is view-side.
    State checkCard();

    // cScratchCardApp::AwardPrize (0x00822bf4): the prize for the current card, from its level and match symbol. Only
    // meaningful after a win. Cash prizes should be applied to the player (giveMoney + addMadeOnScratchCards).
    Prize awardPrize() const { return awardFor(level_, matchSymbol_); }

    // The static (level, symbol) -> prize table extracted from AwardPrize's per-level switch. Exposed for testing.
    static Prize awardFor(int level, int symbol);

    // Charge the player for a card of `level`: the price and the stat spend (Process state 2, 0x00820ffc). The actual
    // money move is the injected `takeMoney`; `addSpent` records cStatsManager::AddSpentOnScratchCards.
    static void buy(int level, const std::function<void(int)>& takeMoney,
                    const std::function<void(int)>& addSpent);
    static int priceOf(int level) { return (level >= 0 && level < kLevels) ? kPrice[level] : 0; }

    State state() const { return state_; }
    int level() const { return level_; }
    int boxSymbol(int box) const { return (box >= 0 && box < kBoxes) ? boxSymbol_[box] : 0; }
    int matchSymbol() const { return matchSymbol_; }
    bool isWinningCard() const { return winningCard_; }   // the board holds three of the match symbol

private:
    // SetupCard's per-level tier selection (0x823754 / 0x8237b4 / 0x8237e4). Fills counts[3] (panels per symbol) and
    // returns the winning tier 0..2, or kIconsPerLevel (3) for a non-winning board.
    int selectTier(int level, int w25, int w26, const Rng& rng, int counts[kIconsPerLevel],
                   const SaveState& save) const;

    int level_ = 0;                      // +0x280
    int boxSymbol_[kBoxes] = {};         // +0x2d0 (int16 each)
    int matchSymbol_ = -1;               // +0x2e8
    bool revealed_[kBoxes] = {};         // +0x2ea (byte each)
    bool winningCard_ = false;           // board holds a 3-of-a-kind (w25 in SetupCard)
    State state_ = State::Idle;
    bool loseLatched_ = false;           // +0x2f0 != 0 (lose text already shown)
    bool wonLatched_ = false;            // +0x620 (won flag already set)
};

}  // namespace scratchcards
