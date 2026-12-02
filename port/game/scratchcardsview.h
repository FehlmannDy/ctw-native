// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cScratchCardApp view: rendering + mouse input for the Scratch Cards minigame. It owns the headless card logic
// (scratchcards::ScratchCards) and drives it from the mouse each frame, mirroring drugvanslashview.cpp.
//
// The card runs in the app's plain 1024 x 768 ortho space (y down), as the PDA apps do. The six scratch panels are
// laid out as a 3 x 2 grid of 160 x 120 cells (geometry: the exact per-level panel positions live in a runtime .bss
// meta table built by cScratchCardApp::PlaceGridSprites (0x008239c4) from cardPosition (0xe05bc2), not statically
// resolvable, so the grid here is drawn geometry, not fabricated art). Each panel holds a scratch mask; dragging the
// mouse over a panel clears mask cells, and once CalculatePercentageRemoved reports >= 40% the panel is revealed
// (cScratchCardApp::CheckCard's threshold) and its symbol shown. Three matching revealed symbols win.
//
// Assets: SS_ScratchCard.bin (the sprite sheet named in rom.wad) + its sheet texture through the gGameDir[23] slot
// table, loaded exactly as drugvanslash loads SS_DrugVanSlashing.bin. If absent, panels/symbols degrade to geometry
// and numbers and the missing asset is reported; nothing is fabricated.
#pragma once

#include "scratchcards.h"
#include "gfx/spriteset.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class ScratchCardsView {
public:
    // Load the SS_ScratchCard sprite sheet if present. Always playable (geometry fallback); returns sheetOk_.
    bool load(const std::string& dataDir);

    // Charge the player for a card of `level` (the injected takeMoney/addSpent), roll it, and begin scratching.
    void start(int level, const scratchcards::Rng& rng, scratchcards::SaveState& save);
    void stop() { active_ = false; }
    bool active() const { return active_; }

    void render(int W, int H) const;

    void onMouseDown(int x, int y, int W, int H);
    void onMouseMove(int x, int y, int W, int H);
    void onMouseUp(int x, int y, int W, int H);

    bool spriteSheetLoaded() const { return sheetOk_; }
    const char* missingAsset() const { return sheetOk_ ? nullptr : "SS_ScratchCard.bin"; }

    scratchcards::ScratchCards& game() { return game_; }
    const scratchcards::ScratchCards& game() const { return game_; }

    // Charge-the-player and pay-out hooks, set before start() (the Game wiring moves real money + stats here).
    std::function<void(int price)> takeMoney;   // Process state 2 TakeMoney
    std::function<void(int price)> addSpent;    // AddSpentOnScratchCards
    std::function<void(const scratchcards::Prize& prize)> onResult;   // AwardPrize payout, fired once on win/lose

private:
    // The panel rectangle in app (1024x768) space.
    void panelRect(int box, int& x, int& y, int& w, int& h) const;
    // Blit SS_ScratchCard sprite `index` centred at design (cx,cy), scaled to fit a `cell`-px box (the revealed prize
    // symbol). No-op if the sheet is missing.
    void drawSymbolCentered(int index, float cx, float cy, float cell, float alpha, int W, int H) const;
    // Scratch the mask cell under app-space (ax,ay) for whatever panel contains it, then re-check that panel.
    void scratchAt(float ax, float ay);
    void toApp(int x, int y, int W, int H, float& ax, float& ay) const;

    scratchcards::ScratchCards game_;
    bool active_ = false;
    bool resultFired_ = false;
    bool dragging_ = false;

    // The real scratch coating: the per-card SC_scratch_area*.raw themed cover (256x256 RGBA8888, alpha = the scratch
    // shape), loaded verbatim from rom.wad. The finger clears its alpha; the prize symbols sit underneath and emerge.
    static constexpr int kCoatDim = 256;
    std::vector<uint8_t> coatTpl_[4];       // pristine templates: burger / lotto / ammo / rich (each 256*256*4 or empty)
    std::vector<uint8_t> coat_;             // the active card's coating, eroded in place
    mutable unsigned coatTex_ = 0;          // GL texture mirroring coat_ (re-uploaded when dirty)
    mutable bool coatDirty_ = false;
    bool coatOk_ = false;
    int coatOX_ = 0, coatOY_ = 0;           // design-space top-left of the active 256x256 coating
    bool boxRevealedByMask(int box) const;  // >= 40% of the box's coating window scratched away

    SpriteSet sprites_;
    unsigned sheet_ = 0;
    int sheetW_ = 1, sheetH_ = 1;
    bool sheetOk_ = false;
    std::string dataDir_;
};
