// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cMagneticCraneApp view: rendering + mouse input for the scrapyard magnetic-crane minigame. It owns the headless
// control logic (ctw::crane::MagneticCrane, crane.cpp/.h) and drives it from the game's OWN loaded sprites each frame,
// mirroring DrugVanSlashView / EmptyTheBootView (drugvanslashview.cpp / emptythebootview.cpp).
//
// Assets (confirmed from cMagneticCraneApp::Init 0x80d214 + SetupControlSprites 0x80d390, not assumed):
//   * The sprite sheet is the cSpriteDataSet "SS_MagneticCrane.bin" (name string 0x46d39a), the one and only crane
//     art set. Its sheet texture resolves through the gGameDir u16[23] slot table, the same loose-sheet path
//     SS_Boot.bin / SS_DrugVanSlashing.bin use. Absent from the data dir -> the minigame still plays with flat
//     markers and the miss is reported; no art is fabricated.
//   * Init's single cContainerWnd::AddBgWindow (0x80d318) fills the full 1024x768 screen with background-table id 15
//     (gGameDir[26][15]); loaded by resource id exactly like the sibling views' backgrounds.
//
// The sprite SET indices + app-space positions below are observations from SetupControlSprites (idx = the set entry's
// byte offset / 0x10; each argument traced from AddSpriteImpl). The crane's control constants (crane.h) live in the
// plain 1024x768 app space the AddBgWindow call establishes, so this view uses the plain 1024x768 stretch the sibling
// cSinkingCar-style views use -- no centre origin. Semantic roles beyond the joystick (0x190) and magnet button
// (0x1b8) are inferred from position (ASSUMPTION); the indices and positions themselves are observed.
#pragma once

#include "crane.h"
#include "gfx/spriteset.h"

#include <functional>
#include <string>

class CraneView {
public:
    // SS_MagneticCrane.bin sprite SET indices (observation; SetupControlSprites 0x80d390). idx = entry offset / 0x10.
    static constexpr int kSprJoystick   = 13;   // joystick handle (field 0x190), init pos (611,598), the arm centre
    static constexpr int kSprArmHead    = 21;   // arm/claw head (field 0x1d0), init pos (609,596); rides the column
    static constexpr int kSprButtonOff  = 7;    // magnet button (field 0x1b8) OFF art; runtime toggle paints this off
    static constexpr int kSprButtonOn   = 6;    // magnet button ON art painted by the runtime toggle (Process/OnPress
                                                // SetSpriteData idx 6 @0x80e14c; idx 3 is only the setup start-on cell)
    // Lever (field 0x190) tilt frames, reassigned by column in Process (0x80dea4): 5 frames, NON-monotonic l->r.
    static constexpr int kSprLeverFarL  = 12;   // col <= 598
    static constexpr int kSprLeverNearL = 11;   // 598 < col < 608
    static constexpr int kSprLeverMid   = 13;   // 608 <= col < 615 (rest, centre 611)
    static constexpr int kSprLeverNearR = 14;   // 615 <= col < 624
    static constexpr int kSprLeverFarR  = 15;   // col >= 624
    static constexpr int kSprPanelHi    = 17;   // decorative panel (field 0x198), pos (376,198)
    static constexpr int kSprPanelLo    = 16;   // decorative panel (field 0x1a0), pos (376,198)
    static constexpr int kSprGauge      = 8;    // gauge/plate (field 0x1a8), pos (841,552)
    static constexpr int kSprSideA      = 18;   // decorative (field 0x1b0), pos (203,87)
    static constexpr int kSprBtnPlate0  = 23;   // button plate (field 0x1c0), pos (837,639)
    static constexpr int kSprBtnPlate1  = 22;   // button plate (field 0x1c8), pos (837,635)
    static constexpr int kSprSideB      = 19;   // decorative (field 0x1d8), pos (26,96)
    static constexpr int kSprSideC      = 20;   // decorative (field 0x1e0), pos (87,96)
    // Magnet-on only (the 0x220!=0 conditional block in SetupControlSprites).
    static constexpr int kSprMagFx0     = 4;    // (field 0x228) pos (435,183)
    static constexpr int kSprMagFx1     = 0;    // (field 0x230) pos (435,220)
    static constexpr int kSprMagFx2     = 25;   // (field 0x238) pos (392,197)
    static constexpr int kSprMagFx3     = 24;   // (field 0x240) pos (444,185)
    static constexpr int kSprMagFx4     = 26;   // (field 0x248) pos (444,222)

    static constexpr int kBgId = 15;            // AddBgWindow (0x80d318) background-table id (gGameDir[26][15])

    // Load SS_MagneticCrane.bin + its sheet and the id-15 background. Returns true if the sheet loaded (real art);
    // the background is optional chrome. Call once before start.
    bool load(const std::string& dataDir);
    bool loaded() const { return loaded_; }

    // Arm a fresh crane (cMagneticCraneApp::cMagneticCraneApp pose) and hand it the sfx hook. The crane has no self
    // finish condition (the mission script ends it); the dev-menu version runs until Esc, so there is no done cb.
    void start();
    void stop();
    bool active() const { return active_; }

    void process();                         // one 30 Hz frame: ProcessMagnetLoop bookkeeping + loop sfx
    void render(int W, int H) const;

    // The mouse as cTouchScreen's touch (window pixels). A press on the magnet button toggles the magnet; a press on
    // the joystick handle (IsHoldingJoystick) begins a drag whose relative motion walks the arm column (OnDrag).
    void onMouseDown(int x, int y, int W, int H);
    void onMouseMove(int x, int y, int W, int H);
    void onMouseUp(int x, int y, int W, int H);

    bool spriteSheetLoaded() const { return sheetOk_; }
    const char* missingAsset() const { return sheetOk_ ? nullptr : "SS_MagneticCrane.bin"; }

    ctw::crane::MagneticCrane& game() { return crane_; }
    const ctw::crane::MagneticCrane& game() const { return crane_; }

    std::function<void(int sample, int volume)> playSfx;   // forwarded the crane's requestedSfx() each frame

private:
    void emitSfx();                         // forward crane_.requestedSfx() to playSfx, then clear it
    int handleWidth() const;                // sprite-13 width when loaded, else craneinput::kFallbackHandleWidth
    void drawBackground(int texture, int W, int H) const;
    void drawSprite(int index, float appX, float appY, float alpha, int W, int H) const;
    void drawMarker(float appX, float appY, float halfW, float halfH, uint32_t rgba, int W, int H) const;

    ctw::crane::MagneticCrane crane_;
    ctw::crane::EventLog ev_;

    // assets
    SpriteSet sprites_;
    unsigned sheet_ = 0;
    int sheetW_ = 1, sheetH_ = 1;
    bool sheetOk_ = false;
    int bgTex_ = 0;
    bool bgOk_ = false;
    bool loaded_ = false;
    bool active_ = false;
    std::string dataDir_;

    // input accumulation
    bool dragging_ = false;
};
