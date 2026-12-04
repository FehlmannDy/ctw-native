// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Faithful rendering for the tattoo-parlour stylus minigame (Gui::cTattooingApp / cTattoo), recovered from libGame.so.
// cTattoo::Init draws, bottom-to-top:
//   (1) a full-screen cBgManager body-area background, bg id 0xBF + eTattooArea (191..193);
//   (2) the per-design art sheet SS_Tattoo{design+1}.bin -- several design pieces, hidden at first and revealed as
//       gestures pass (ShowSprite toggles via IncPiece 0x00832c2c);
//   (3) the per-design gesture guide sheet SS_TattooGesture{design+1}.bin -- one guide sprite per gesture, anchored at
//       the app base (0x100,0x80) = (256,128) -- the SHAPE the player traces;
//   (4) the common UI sheet SS_Tattooing.bin (needle / frame) + the task-bar exit sprite (id 0x52).
// All art is real SS_*.bin sprite sheets pulled from rom.wad + the gGameDir[23] slot table (loaded exactly as
// scratchcardsview loads SS_ScratchCard.bin); nothing is invented. The exact per-gesture guide-sprite index and the
// per-piece reveal order live in a runtime .bss table (0xdd0790) the static image does not expose, so those are driven
// from the app's own gesture progress and documented as such -- not fabricated coordinates.
#pragma once

#include "gfx/spriteset.h"
#include "tattooingapp.h"

#include <cstdint>
#include <string>
#include <vector>

class TattooView {
public:
    // Open the pak slot table + the common SS_Tattooing.bin sheet. Playable regardless (bg/sprites degrade if absent).
    bool load(const std::string& dataDir);
    // Load the chosen design's art + gesture-guide sheets (SS_Tattoo{n}.bin / SS_TattooGesture{n}.bin). area 0..2 picks
    // the body-area background bg (191..193). Call from startTattooTracing before the first render.
    void setDesign(int design, int area = 0);

    // Draw the whole scene for the app's current state (background, revealed design pieces, current guide, UI).
    void render(const tattoo::TattooingApp& app, int W, int H) const;

    bool ready() const { return uiOk_; }

private:
    // One SS_*.bin sprite sheet: its defs + the GL texture of the sheet page it lives on.
    struct Sheet {
        SpriteSet defs;
        unsigned tex = 0;
        int w = 1, h = 1;
        bool ok = false;
        int count() const { return (int)defs.sprites().size(); }
    };
    bool loadSheet(const std::string& name, Sheet& out) const;
    // Blit sheet sprite `index` with its top-left at design-space (dx,dy), scaled by (sheetW==design scale). `scale`
    // multiplies the sprite's natural size. alpha fades it.
    void drawSprite(const Sheet& s, int index, float dx, float dy, int W, int H, float scale = 1.f,
                    float alpha = 1.f) const;

    std::string dataDir_;
    std::vector<uint8_t> slots_;   // the gGameDir[23] sheet-slot -> pak-resource table
    bool slotsOk_ = false;

    Sheet ui_;        // SS_Tattooing.bin (common needle/frame/UI)
    Sheet art_;       // SS_Tattoo{design+1}.bin (design pieces, revealed progressively)
    Sheet guide_;     // SS_TattooGesture{design+1}.bin (per-gesture guide shapes)
    bool uiOk_ = false;
    int design_ = 0;
    int bgPak_ = 0;   // game.pak resource id for the body-area background (0x1010 + (bgId-164))
};
