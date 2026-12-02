// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cEmptyTheBootApp view: rendering + mouse input for the empty-the-boot PDA minigame. It owns the headless
// state machine (etb::EmptyTheBoot, emptytheboot.cpp) and draws it with the game's OWN sprites, loaded at run
// time from the user's data, mirroring DrugVanSlashView / SafeCrackingView (drugvanslashview.cpp / safecrackingview.cpp).
//
// Assets (confirmed from cEmptyTheBootApp::Init 0x7fb1dc):
//   * The sprite sheet is the cSpriteDataSet "SS_Boot.bin" (name string at 0x470abe). It is loaded the same way the
//     shipped minigames load theirs (SinkingCar / HotWiring): the sprite definitions come from ROM.WAD through
//     GameFs, and the sheet texture from the game.pak sprite-slot table (gGameDir[23]) via Assets_Texture -- no art
//     is embedded or fabricated. If SS_Boot.bin is absent the minigame still plays; the missing asset is reported.
//   * Init's single cContainerWnd::AddBgWindow (0x7fb330) uses background-table id 9 (gGameDir[26][9]); it is loaded
//     by resource id exactly like DrugVanSlashView's van backgrounds.
//
// The sprite SET indices + app-space positions below are all observations from Init (idx = the set entry's byte
// offset / 0x10). The exact ortho tuple is cPdaApp::CalcOrthoMatrix (0x7a6280), which is UNPORTED and shared with
// the other PDA minigames; the app-space origin is screen-centre (Init's positions run negative, e.g. the match at
// x=-175), so this view maps app -> screen through a documented centre origin (ASSUMPTION: the shared cPdaApp
// placement; the sprite indices and positions themselves are observed).
#pragma once
#include "emptytheboot.h"
#include "emptythebootinput.h"
#include "gfx/spriteset.h"

#include <functional>
#include <string>

class EmptyTheBootView {
public:
    // SS_Boot.bin sprite SET indices (observation; cEmptyTheBootApp::Init 0x7fb1dc). idx = entry offset / 0x10.
    static constexpr int kSprDragBoot   = 0;    // the shakeable lid flicked open in state 0, pos (148,147)
    static constexpr int kSprScrapeL    = 1;    // left match-strike overlay, pos (35,165)
    static constexpr int kSprScrapeR    = 2;    // right match-strike overlay, pos (280,165)
    static constexpr int kSprExitIcon   = 3;    // the cButton icon (field 0x1e8); the back/give-up button
    static constexpr int kSprFire0      = 4;    // fire stages 0..5 are sprites 4..9, all at (157,407)
    static constexpr int kSprFlame0     = 10;   // match flame, 3 frames 10..12, all at (117,196)
    static constexpr int kSprMatch      = 13;   // the draggable match stick, pos (-175,130)
    static constexpr int kSprFireGlow   = 14;   // the throw-match glow, pos (-245,-115)
    static constexpr int kSprMatchbox   = 15;   // the matchbox, pos (70,130)
    static constexpr int kSprBootOpen   = 17;   // the open boot, pos (0,0)
    static constexpr int kSprPaper0     = 18;   // the papers are 18,20,22,24; outlines 19,21,23,25 (pick by rand)

    static constexpr int kBgId = 9;             // AddBgWindow (0x7fb330) background-table id (gGameDir[26][9])

    // Load SS_Boot.bin + its sheet and the id-9 background. Returns true if the sheet loaded (the minigame draws
    // with real art); the backgrounds are optional chrome. Call once before start.
    bool load(const std::string& dataDir);
    bool loaded() const { return loaded_; }

    // cEmptyTheBootApp::Init: arm a fresh attempt and hand the logic its sfx hook. done(success): the fire burned
    // (true) or the player quit (false).
    void start(std::function<void(bool success)> done = {});
    void stop();
    bool active() const { return game_.active(); }

    void process();                         // one 30 Hz frame: steps the logic + the cosmetic flame cycle
    void render(int W, int H) const;

    // The mouse as cTouchScreen's touch (window pixels). A press starts a drag; release in state Closed offers the
    // swipe to OpenBoot; a drag while on the papers removes the top paper; a horizontal scrape lights the match.
    void onMouseDown(int x, int y, int W, int H);
    void onMouseMove(int x, int y, int W, int H);
    void onMouseUp(int x, int y, int W, int H);

    bool spriteSheetLoaded() const { return sheetOk_; }
    const char* missingAsset() const { return sheetOk_ ? nullptr : "SS_Boot.bin"; }

    etb::EmptyTheBoot& game() { return game_; }
    const etb::EmptyTheBoot& game() const { return game_; }

    std::function<void(int sample, int volume)> playSfx;   // forwarded to the logic by start()

private:
    void drawBackground(int texture, int W, int H) const;
    void drawSprite(int index, float appX, float appY, float alpha, int W, int H) const;

    etb::EmptyTheBoot game_;

    // assets
    SpriteSet sprites_;
    unsigned sheet_ = 0;
    int sheetW_ = 1, sheetH_ = 1;
    bool sheetOk_ = false;
    int bgTex_ = 0;
    bool bgOk_ = false;
    bool loaded_ = false;
    std::string dataDir_;

    // input accumulation (window pixels, as the OS delivers the mouse)
    bool dragging_ = false;
    float startX_ = 0, startY_ = 0;   // the press's origin
    float lastX_ = 0, lastY_ = 0;     // the previous move, for the per-move scrape travel

    int flameTick_ = 0;               // cosmetic flame-frame cycle (UpdateFlame steps every 4 ticks)
};
