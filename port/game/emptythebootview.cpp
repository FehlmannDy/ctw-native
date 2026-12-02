// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Rendering + mouse input for Gui::cEmptyTheBootApp. The state machine lives, headless, in emptytheboot.cpp; this
// view draws it from the real SS_Boot.bin sheet and feeds it the mouse as cTouchScreen's touch, like
// drugvanslashview.cpp / safecrackingview.cpp.
//
// Asset pipeline (confirmed from cEmptyTheBootApp::Init 0x7fb1dc, not assumed):
//   * Init builds a cSpriteDataSet from "SS_Boot.bin" (name string 0x470abe). Its sheet texture resolves through the
//     gGameDir u16[23] slot table, the same loose-sheet path SS_SinkingCar.bin / SS_DrugVanSlashing.bin use. Absent
//     from the data dir -> the minigame still plays, the sprites degrade to flat markers, and the miss is reported.
//   * Init's one cContainerWnd::AddBgWindow (0x7fb330) uses background-table id 9 (gGameDir[26][9]); loaded by
//     resource id exactly like DrugVanSlashView's van backgrounds.
//
// The sprite indices are in emptythebootview.h (observed from Init; idx = set-entry offset / 0x10). The per-item
// app-space positions below are Init's SetPosition / AddSpriteWindow arguments (observation). The exact ortho is
// cPdaApp::CalcOrthoMatrix (0x7a6280), UNPORTED and shared with the sibling PDA minigames; Init's positions run
// negative (centre-relative), so app -> screen goes through a centre origin (kOriginX/Y below), an ASSUMPTION about
// the shared placement -- the indices and positions themselves are observed.
#include "emptythebootview.h"

#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"

#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
// The app-space origin for this view's app -> screen map (ASSUMPTION: the shared cPdaApp centre placement; see the
// file header). Init's positions run from x=-245 (fire glow) to ~+280, y=-115 to +407.
constexpr float kOriginX = 512.f;
constexpr float kOriginY = 120.f;

// cEmptyTheBootApp::Init paper layout (observation): X table @0x4856c4, Y table @0x4856ac. Both are 6 entries.
constexpr int kPaperX[etb::EmptyTheBoot::kPapers] = {29, 47, 70, 106, 150, 175};
constexpr int kPaperY[etb::EmptyTheBoot::kPapers] = {138, 141, 133, 122, 117, 113};

// Per-item positions (observation; Init SetPosition args).
constexpr float kBootOpenX = 0.f,   kBootOpenY = 0.f;
constexpr float kDragBootX = 148.f, kDragBootY = 147.f;
constexpr float kMatchX = -175.f,   kMatchY = 130.f;
constexpr float kMatchboxX = 70.f,  kMatchboxY = 130.f;
constexpr float kScrapeLX = 35.f,   kScrapeLY = 165.f;
constexpr float kScrapeRX = 280.f,  kScrapeRY = 165.f;
constexpr float kFlameX = 117.f,    kFlameY = 196.f;
constexpr float kFireGlowX = -245.f, kFireGlowY = -115.f;
constexpr float kFireX = 157.f,     kFireY = 407.f;
constexpr float kExitX = 300.f,     kExitY = 10.f;   // the cButton's rect is {0,0,0,0} in Init; position assumed

// A paper slot's sprite / outline. Init picks each from a Rand32NonCritical(4) index into {18,20,22,24} /
// {19,21,23,25}; the exact per-paper roll is not reproducible headlessly, so the slot index is used (cosmetic).
int paperSprite(int slot) { return EmptyTheBootView::kSprPaper0 + 2 * (slot & 3); }
int paperOutline(int slot) { return EmptyTheBootView::kSprPaper0 + 1 + 2 * (slot & 3); }

uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}
}  // namespace

bool EmptyTheBootView::load(const std::string& dataDir) {
    dataDir_ = dataDir;
    sheetOk_ = bgOk_ = loaded_ = false;
    sheet_ = 0;
    bgTex_ = 0;

    // The background: gGameDir[26] theme table from resource 0, then its id-9 entry, loaded as a texture by resource
    // id. Mirrors DrugVanSlashView::load reading gGameDir[26].
    std::vector<uint8_t> directory, backgrounds, slots;
    if (Assets_Pak().read(0, directory) && directory.size() >= 27 * 2 &&
        Assets_Pak().read(tableEntry(directory, 26), backgrounds)) {
        bgTex_ = tableEntry(backgrounds, kBgId);
        bgOk_ = bgTex_ != 0 && bgTex_ != 0xFFFF && Assets_Texture(bgTex_) != 0;
    }

    // SS_Boot.bin + its sheet texture through the gGameDir[23] slot table, exactly as the sibling views load theirs.
    GameFs fs;
    std::vector<uint8_t> defs;
    if (!directory.empty() && Assets_Pak().read(tableEntry(directory, 23), slots) && fs.open(dataDir) &&
        fs.read("SS_Boot.bin", defs) && sprites_.parse(defs) && !sprites_.sprites().empty()) {
        const int sheet = tableEntry(slots, sprites_.sprites()[0].sheetSlot + 1);
        sheet_ = Assets_Texture(sheet);
        sheetOk_ = sheet_ != 0 && Assets_TextureSize(sheet, &sheetW_, &sheetH_);
    }

    loaded_ = sheetOk_;
    return sheetOk_;
}

void EmptyTheBootView::start(std::function<void(bool)> done) {
    game_.playSfx = playSfx;
    game_.start(std::move(done));
    dragging_ = false;
    flameTick_ = 0;
}

void EmptyTheBootView::stop() {
    game_.stop();
    dragging_ = false;
}

void EmptyTheBootView::process() {
    if (!game_.active()) return;
    game_.process();
    // UpdateFlame (0x7fd4bc) cycles the 3 flame frames every 4 ticks while the match is in flight; cosmetic here.
    if (game_.state() == etb::State::MatchThrow) ++flameTick_;
}

// ---- input ------------------------------------------------------------------------------------------------------
void EmptyTheBootView::onMouseDown(int x, int y, int W, int H) {
    if (!game_.active() || W <= 0 || H <= 0) return;
    dragging_ = true;
    startX_ = lastX_ = (float)x;
    startY_ = lastY_ = (float)y;
}

void EmptyTheBootView::onMouseMove(int x, int y, int W, int H) {
    if (!game_.active() || !dragging_ || W <= 0 || H <= 0) return;
    // While scraping, each move offers the frame-to-frame match travel to the scrape gate (travel > 15px, DirX>=1).
    if (game_.state() == etb::State::MatchScrape) {
        const int dist = etbview::dragMagnitude(lastX_, lastY_, (float)x, (float)y);
        const int dirX = etbview::dragDirX(lastX_, (float)x);
        game_.scrapeMatch(dist, dirX);
    }
    lastX_ = (float)x;
    lastY_ = (float)y;
}

void EmptyTheBootView::onMouseUp(int x, int y, int W, int H) {
    if (!game_.active() || W <= 0 || H <= 0) { dragging_ = false; return; }
    if (!dragging_) return;
    const float cx = (float)x, cy = (float)y;
    switch (game_.state()) {
        case etb::State::Closed: {
            // The finishing swipe: offer it to OpenBoot's gate (DragMagnitude>=0x29, DragDirection.y>=1). The third
            // gate, the cTouchScreen +0x0 word (<=0x1ff), is a platform touch-driver field a PC mouse has no
            // equivalent of; the view passes 0, which satisfies it.
            // Not ported: the cTouchScreen +0x0 gesture word (no mouse analog; see emptythebootinput.h).
            const int mag = etbview::dragMagnitude(startX_, startY_, cx, cy);
            const int dirY = etbview::dragDirY(startY_, cy);
            game_.swipeOpen(mag, dirY, 0);
            break;
        }
        case etb::State::Papers:
            // Paper_OnTarget: dragging a paper off the stack removes the top one. A real drag (not a stray tap).
            if (etbview::dragMagnitude(startX_, startY_, cx, cy) > 20) game_.dropPaper();
            break;
        case etb::State::MatchScrape: {
            const int dist = etbview::dragMagnitude(lastX_, lastY_, cx, cy);
            const int dirX = etbview::dragDirX(lastX_, cx);
            game_.scrapeMatch(dist, dirX);
            break;
        }
        default:
            break;
    }
    dragging_ = false;
}

// ---- drawing ----------------------------------------------------------------------------------------------------
void EmptyTheBootView::drawBackground(int texture, int W, int H) const {   // cBg::Render, full window
    const unsigned gl = texture ? Assets_Texture(texture) : 0;
    if (!gl) return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, gl);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f((float)W, 0);
    glTexCoord2f(1, 1); glVertex2f((float)W, (float)H);
    glTexCoord2f(0, 1); glVertex2f(0, (float)H);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// One SS_Boot sprite about its own offX/offY handle at app (appX,appY), like DrugVanSlashView::drawSheetSprite.
void EmptyTheBootView::drawSprite(int index, float appX, float appY, float alpha, int W, int H) const {
    if (!sheetOk_ || index < 0 || index >= (int)sprites_.sprites().size()) return;
    const SpriteDef& d = sprites_.sprites()[index];
    const float kx = W / 1024.f, ky = H / 768.f;
    const float w = d.w + 1.f, h = d.h + 1.f;
    const float px = appX + kOriginX, py = appY + kOriginY;
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float u[4] = {(float)d.x, d.x + w, d.x + w, (float)d.x};
    const float v[4] = {(float)d.y, (float)d.y, d.y + h, d.y + h};
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glColor4f(1, 1, 1, alpha);
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        glTexCoord2f(u[i] / sheetW_, v[i] / sheetH_);
        glVertex2f((px + vx[i]) * kx, (py + vy[i]) * ky);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void EmptyTheBootView::render(int W, int H) const {
    if (!game_.active() || W <= 0 || H <= 0) return;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Hud_Rect(0.f, 0.f, (float)W, (float)H, 0x000000FFu);   // opaque backdrop so the live world never shows through
    if (bgOk_) drawBackground(bgTex_, W, H);

    const etb::State st = game_.state();
    switch (st) {
        case etb::State::Closed:
            drawSprite(kSprDragBoot, kDragBootX, kDragBootY, 1.f, W, H);   // the lid to flick open
            break;
        case etb::State::Opening:
            drawSprite(kSprBootOpen, kBootOpenX, kBootOpenY, 1.f, W, H);
            break;
        case etb::State::Papers: {
            drawSprite(kSprBootOpen, kBootOpenX, kBootOpenY, 1.f, W, H);
            // The papers still in the boot: the first papersLeft slots (outline under paper). Top of the stack is
            // the lowest-index slot still present, the next to drag out.
            const int left = game_.papersLeft();
            for (int i = 0; i < left && i < etb::EmptyTheBoot::kPapers; ++i) {
                drawSprite(paperOutline(i), (float)kPaperX[i], (float)kPaperY[i], 1.f, W, H);
                drawSprite(paperSprite(i), (float)kPaperX[i], (float)kPaperY[i], 1.f, W, H);
            }
            break;
        }
        case etb::State::MatchSetup:
        case etb::State::MatchScrape:
            drawSprite(kSprBootOpen, kBootOpenX, kBootOpenY, 1.f, W, H);
            drawSprite(kSprScrapeL, kScrapeLX, kScrapeLY, 1.f, W, H);
            drawSprite(kSprScrapeR, kScrapeRX, kScrapeRY, 1.f, W, H);
            drawSprite(kSprMatchbox, kMatchboxX, kMatchboxY, 1.f, W, H);
            drawSprite(kSprMatch, kMatchX, kMatchY, 1.f, W, H);
            break;
        case etb::State::MatchThrow:
            drawSprite(kSprBootOpen, kBootOpenX, kBootOpenY, 1.f, W, H);
            drawSprite(kSprFireGlow, kFireGlowX, kFireGlowY, 0.6f, W, H);
            drawSprite(kSprMatch, kMatchX, kMatchY, 1.f, W, H);
            drawSprite(kSprFlame0 + (flameTick_ / 4) % 3, kFlameX, kFlameY, 1.f, W, H);
            break;
        case etb::State::Fire: {
            drawSprite(kSprBootOpen, kBootOpenX, kBootOpenY, 1.f, W, H);
            const int stage = std::min(game_.fireStage(), etb::EmptyTheBoot::kFireStages - 1);
            drawSprite(kSprFire0 + stage, kFireX, kFireY, 1.f, W, H);   // 6 frames by stage (crossfade not exposed)
            break;
        }
    }

    // The back/give-up button (SS_Boot sprite 3). Esc fires quit() (wired in game.cpp); drawn here as the cue.
    drawSprite(kSprExitIcon, kExitX, kExitY, 1.f, W, H);

    // Chrome: the instruction line (Hud_Text is primitive chrome, allowed). Help id 0x19e / 0x1a9 in the binary.
    const char* label =
        st == etb::State::Closed ? "Flick up to open the boot" :
        st == etb::State::Papers ? "Drag the papers out" :
        (st == etb::State::MatchSetup || st == etb::State::MatchScrape) ? "Scrape the match to light it" :
        st == etb::State::MatchThrow ? "..." : "Burning...";
    Hud_Text(24.f, 24.f, 1.f, 0xFFFFFFFFu, label);
    if (st == etb::State::Papers) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "Papers left: %d", game_.papersLeft());
        Hud_Text(24.f, 48.f, 1.f, 0xFFFFFFFFu, buf);
    }
    Hud_Text(24.f, (float)H - 32.f, 1.f, 0xB0B0B0FFu, "Esc: give up");
    if (!sheetOk_)
        Hud_Text(24.f, 72.f, 1.f, 0xFFB0B0FFu, "SS_Boot.bin not loaded - sprites unavailable");

    Hud_End();
}
