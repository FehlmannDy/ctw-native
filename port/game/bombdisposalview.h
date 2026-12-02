// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cBombDisposalApp view: the sprite rendering + mouse input for the "defuse the bomb" PDA minigame. It owns the
// headless puzzle state machine (BombDisposal, bombdisposal.cpp) and drives it from real loaded assets each frame,
// mirroring DrugVanSlashView / SafeCrackingView (drugvanslashview.cpp / safecrackingview.cpp).
//
// Asset pipeline (confirmed from analysis/libGame.so, not assumed):
//   * cBombDisposalApp::Init (0x007e6a28) makes two cContainerWnd::AddBgWindow calls (0x007e6acc id 3, 0x007e6af8
//     id 5): the two PDA theme-background table entries (gGameDir u16[26]), loaded as textures by resource id the
//     same way DrugVanSlashView loads the van backgrounds 0xe1/0xe2. REAL bomb-panel art.
//   * cBombDisposalApp::Init builds a cSpriteDataSet from "SS_BombDisposal.bin" (the name string at 0x471355,
//     0x007e6a84); the sheet texture resolves through the gGameDir u16[23] slot table, exactly as the sibling
//     minigames load their loose sheets. If the .bin is absent the pieces degrade to flat quads and the missing
//     asset is reported; nothing is fabricated.
//
// Sprite SET indices and app-space anchors (all OBSERVATION, from InitSprites 0x007e6ce8 AddSpriteWindow args):
//   - four faceplate screws : sprites 0x18/0x13/0x18/0x13 at (681,525)/(1120,533)/(672,752)/(1123,754) [0x190..0x193]
//   - three wires           : sprites 0x24/0x26/0x25 at (752,668)/(892,668)/(1032,668) [0x1a5..0x1a7], the selected
//                             one highlighted by SelectWire (0x007e7f6c)
//   - the wire cutter marker : sprite 0x12 at (696,200) [0x1a1]
//   - a left-screen diagram  : sprite 0x11 at (192,244) [0x1a8]
// The SCREW full-turn threshold is 0xc000 and the quarter is 0x4000 (ProcessRotatingSprite 0x007e8fbc/0x007e92c4);
// turning the current screw through a full 0xc000 pops it (BombDisposal::turnScrew). GXT help ids 0x17e (unscrew,
// Init 0x007e6c64) and 0x17f (cut the wire, Process 0x007e8778) are shown as plain Hud chrome labels here.
//
// Not ported: the exact on-screen window origin. The original places every sprite relative to a runtime x-origin
// ([this+0x17a], a .bss value SetupBgIPhone fills) that is absent from the file image, so the absolute placement
// cannot be reproduced 1:1. The REAL relative layout (every anchor above, straight from the binary) is fitted to the
// view instead; only that one unknowable offset is replaced. The depth-only clip masks (RenderBGMask 0x007e9d38 /
// RenderSpriteMask 0x007e9e50 write no colour) and the per-cut frame swaps in SelectWireCut are cosmetic and left out.
#pragma once

#include "bombdisposal.h"
#include "gfx/spriteset.h"

#include <cstdint>
#include <functional>
#include <string>

class BombDisposalView {
public:
    // Load the two bomb-panel backgrounds (game.pak ids 3/5) and, if present, SS_BombDisposal.bin + its sheet.
    // Returns true if the sprite sheet loaded (the pieces draw as real art); call once before start.
    bool load(const std::string& dataDir);
    bool loaded() const { return sheetOk_; }
    bool backgroundsLoaded() const { return bgOk_; }
    const char* missingAsset() const { return sheetOk_ ? nullptr : "SS_BombDisposal.bin"; }

    // cBombDisposalApp::Init: arm a fresh puzzle. rand3 picks the correct wire (Rand32NonCritical(3)); done(success)
    // is the completion hook (success == the correct wire was cut). Forwards playSfx to the logic.
    void start(const std::function<int()>& rand3, std::function<void(bool success)> done = {});
    void stop();
    bool active() const { return on_; }

    // One 30 Hz Process frame: advances the screwdriver->cutter reveal (cBombDisposalApp::Process +0x1b4 stepping).
    void process();

    void render(int W, int H);

    // The mouse as cTouchScreen's touch (window pixels). While unscrewing, a drag turns the current screw about its
    // anchor; a full 0xc000 turn pops it. Once cutting, a click on a wire selects and cuts it.
    void onMouseDown(int x, int y, int W, int H);
    void onMouseMove(int x, int y, int W, int H);
    void onMouseUp(int x, int y, int W, int H);

    BombDisposal& game() { return game_; }
    const BombDisposal& game() const { return game_; }

    // Forwarded to the logic's playSfx by start(); set before start().
    std::function<void(int sample, int volume)> playSfx;

    // ---- pure input mapping (no GL; defined in bombdisposalview_input.cpp so a headless test can drive it) -------
    // window pixel -> the fitted content space (the real AddSpriteWindow coordinate system).
    void windowToContent(int x, int y, int W, int H, float& cx, float& cy) const;
    // The current screw's real anchor (screwsOut() indexes [0x190..0x193]); false once all four are out.
    bool currentScrewAnchor(float& x, float& y) const;
    // The wire whose anchor is nearest (cx,cy) within the pick radius, or -1 (used by onMouseDown while cutting).
    int pickWire(float cx, float cy) const;

private:
    // ---- GL drawing (bombdisposalview.cpp) -----------------------------------------------------------------------
    void contentToView(float cx, float cy, int W, int H, float& vx, float& vy) const;
    void drawSprite(int setIndex, float cx, float cy, uint16_t rotation, uint32_t rgba, int W, int H) const;
    void drawBackground(unsigned texture, int W, int H) const;

    BombDisposal game_;

    // assets
    SpriteSet sprites_;
    unsigned sheet_ = 0;
    int sheetW_ = 1, sheetH_ = 1;
    bool sheetOk_ = false;
    int bgBody_ = 0, bgOverlay_ = 0;   // texture ids from backgrounds[3] / backgrounds[5]
    bool bgOk_ = false;
    std::string dataDir_;

    bool on_ = false;

    // screw-turn drag (window->content space); the current screw accumulates a 16-bit turn like ProcessRotatingSprite
    bool dragging_ = false;
    float dragAngle_ = 0.f;       // the cursor's angle about the current screw anchor at the previous event (radians)
    int screwTurn_ = 0;           // accumulated turn of the current screw in 16-bit units; a full 0xc000 pops it
};
