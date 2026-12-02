// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cBombDisposalApp view, the rendering half. The puzzle state machine lives headless in bombdisposal.cpp and the
// mouse/lifecycle mapping in bombdisposalview_input.cpp; this draws the puzzle with the game's OWN loaded sprites,
// like safecrackingview.cpp / drugvanslashview.cpp. Asset pipeline and evidence: see bombdisposalview.h.
#include "bombdisposalview.h"

#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"

#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
constexpr float kTwoPi = 6.2831853f;

constexpr int kSlotTableEntry = 23;   // gGameDir[23]: the sprite-sheet slot table (as the siblings use)
constexpr int kBgTableEntry   = 26;   // gGameDir[26]: the PDA theme background table
constexpr int kBgBodyId       = 3;    // Init 0x007e6acc: AddBgWindow theme id for the bomb panel body (observation)
constexpr int kBgOverlayId    = 5;    // Init 0x007e6af8: AddBgWindow theme id for the overlay (observation)

// The real content-box extents (must match bombdisposalview_input.cpp).
constexpr float kContentMinX = 191.f, kContentMaxX = 1123.f;
constexpr float kContentMinY = 200.f, kContentMaxY = 754.f;

// Sprite SET indices + anchors from InitSprites (observation; see header).
constexpr int   kScrewSprite[BombDisposal::kScrews] = {0x18, 0x13, 0x18, 0x13};
constexpr float kScrewX[BombDisposal::kScrews] = {681.f, 1120.f, 672.f, 1123.f};
constexpr float kScrewY[BombDisposal::kScrews] = {525.f, 533.f, 752.f, 754.f};
constexpr int   kWireSprite[BombDisposal::kWireCount] = {0x24, 0x26, 0x25};
constexpr float kWireX[BombDisposal::kWireCount] = {752.f, 892.f, 1032.f};
constexpr float kWireY        = 668.f;
constexpr int   kCutterSprite = 0x12;  // [0x1a1] wire cutter, anchor (696,200)
constexpr float kCutterX = 696.f, kCutterY = 200.f;
constexpr int   kDiagramSprite = 0x11; // [0x1a8] left-screen diagram, anchor (192,244)
constexpr float kDiagramX = 192.f, kDiagramY = 244.f;

constexpr uint32_t kWhite = 0xFFFFFFFFu;
constexpr uint32_t kDim   = 0x60FFFFFFu;   // an un-selected / spent piece

uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}
}  // namespace

bool BombDisposalView::load(const std::string& dataDir) {
    dataDir_ = dataDir;
    sheetOk_ = false;
    bgOk_ = false;
    bgBody_ = bgOverlay_ = 0;
    sheet_ = 0;

    // The two bomb-panel backgrounds: the gGameDir[26] theme table from resource 0, then its ids 3/5, loaded as
    // textures by resource id -- the same path DrugVanSlashView uses for van backgrounds 0xe1/0xe2.
    std::vector<uint8_t> directory, backgrounds, slots;
    if (Assets_Pak().read(0, directory) && directory.size() >= 27 * 2 &&
        Assets_Pak().read(tableEntry(directory, kBgTableEntry), backgrounds)) {
        bgBody_ = tableEntry(backgrounds, kBgBodyId);
        bgOverlay_ = tableEntry(backgrounds, kBgOverlayId);
        bgOk_ = bgBody_ != 0 && bgBody_ != 0xFFFF && Assets_Texture(bgBody_) != 0;
    }

    // The piece sheet: SS_BombDisposal.bin + its sheet texture through the gGameDir[23] slot table, exactly as the
    // siblings load their loose sheets. Absent in a minimal data dir -> degrade to flat quads and report it.
    GameFs fs;
    std::vector<uint8_t> defs;
    if (!directory.empty() && Assets_Pak().read(tableEntry(directory, kSlotTableEntry), slots) && fs.open(dataDir) &&
        fs.read("SS_BombDisposal.bin", defs) && sprites_.parse(defs) && !sprites_.sprites().empty()) {
        const int sheet = tableEntry(slots, sprites_.sprites()[0].sheetSlot + 1);
        sheet_ = Assets_Texture(sheet);
        sheetOk_ = sheet_ != 0 && Assets_TextureSize(sheet, &sheetW_, &sheetH_);
    }

    return sheetOk_;
}

// content -> window pixel (the inverse of windowToContent): the fitted real layout.
void BombDisposalView::contentToView(float cx, float cy, int W, int H, float& vx, float& vy) const {
    vx = (cx - kContentMinX) * (float)W / (kContentMaxX - kContentMinX);
    vy = (cy - kContentMinY) * (float)H / (kContentMaxY - kContentMinY);
}

// cSprite::CalculateVerts, as SafeCrackingView::drawSprite: the set sprite (w+1 by h+1) about its stored offX/offY
// handle, turned by the 16-bit rotation, scaled by the content->window fit.
void BombDisposalView::drawSprite(int setIndex, float cx, float cy, uint16_t rotation, uint32_t rgba,
                                  int W, int H) const {
    const float A = ((rgba >> 24) & 0xFF) / 255.f;
    if (!sheetOk_ || setIndex < 0 || setIndex >= (int)sprites_.sprites().size() || A <= 0.f) return;
    const float R = ((rgba >> 16) & 0xFF) / 255.f, G = ((rgba >> 8) & 0xFF) / 255.f, B = (rgba & 0xFF) / 255.f;
    const SpriteDef& d = sprites_.sprites()[setIndex];
    const float kx = (float)W / (kContentMaxX - kContentMinX), ky = (float)H / (kContentMaxY - kContentMinY);
    float ax, ay;
    contentToView(cx, cy, W, H, ax, ay);
    const float w = d.w + 1.f, h = d.h + 1.f;
    const float a = rotation * kTwoPi / 65536.f, c = std::cos(a), sn = std::sin(a);
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float u[4] = {(float)d.x, d.x + w, d.x + w, (float)d.x};
    const float v[4] = {(float)d.y, (float)d.y, d.y + h, d.y + h};
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glColor4f(R, G, B, A);
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        const float px = vx[i] * c + vy[i] * sn, py = -vx[i] * sn + vy[i] * c;
        glTexCoord2f(u[i] / sheetW_, v[i] / sheetH_);
        glVertex2f(ax + px * kx, ay + py * ky);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// cContainerWnd::AddBgWindow's full-screen panel background (cBg::Render), like SafeCrackingView::drawBackground.
void BombDisposalView::drawBackground(unsigned texture, int W, int H) const {
    int tw = 1, th = 1;
    const unsigned gl = texture ? Assets_Texture(texture) : 0;
    if (!gl || !Assets_TextureSize(texture, &tw, &th)) return;
    (void)tw; (void)th;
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

void BombDisposalView::render(int W, int H) {
    if (!on_ || W <= 0 || H <= 0) return;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Hud_Rect(0.f, 0.f, (float)W, (float)H, 0x000000FFu);   // opaque backdrop so the live world never shows through

    if (bgOk_) drawBackground(bgBody_, W, H);
    if (bgOverlay_ && bgOverlay_ != 0xFFFF) drawBackground(bgOverlay_, W, H);

    // A flat-quad fallback so the puzzle is still legible and playable when the sheet is absent.
    auto marker = [&](float cx, float cy, float r, uint32_t rgba) {
        float vx, vy; contentToView(cx, cy, W, H, vx, vy);
        const float kx = (float)W / (kContentMaxX - kContentMinX), ky = (float)H / (kContentMaxY - kContentMinY);
        Hud_Rect(vx - r * kx, vy - r * ky, 2 * r * kx, 2 * r * ky, rgba);
    };

    const int phase = game_.phase();

    if (sheetOk_) {
        drawSprite(kDiagramSprite, kDiagramX, kDiagramY, 0, kWhite, W, H);   // left-screen instruction diagram
        // Screws still in: the current one (screwsOut()) turned by the live drag, the rest at rest.
        for (int i = game_.screwsOut(); i < BombDisposal::kScrews; ++i) {
            const uint16_t rot = (i == game_.screwsOut()) ? (uint16_t)(screwTurn_ & 0xFFFF) : 0;
            drawSprite(kScrewSprite[i], kScrewX[i], kScrewY[i], rot, kWhite, W, H);
        }
        if (phase == BombDisposal::kCutting) {
            drawSprite(kCutterSprite, kCutterX, kCutterY, 0, kWhite, W, H);
            for (int i = 0; i < BombDisposal::kWireCount; ++i)
                drawSprite(kWireSprite[i], kWireX[i], kWireY, 0, i == game_.selected() ? kWhite : kDim, W, H);
        }
    } else {
        for (int i = game_.screwsOut(); i < BombDisposal::kScrews; ++i) marker(kScrewX[i], kScrewY[i], 14.f, 0xFFB0B0B0u);
        if (phase == BombDisposal::kCutting)
            for (int i = 0; i < BombDisposal::kWireCount; ++i)
                marker(kWireX[i], kWireY, 10.f, i == game_.selected() ? 0xFF40FF40u : 0xFFF03030u);
    }

    // Chrome: the title, the phase's GXT help (0x17e unscrew / 0x17f cut wire) as plain text, and the result.
    Hud_Text(24.f, 24.f, 1.f, kWhite, "BOMB DISPOSAL");
    const char* help =
        game_.isFinished() ? (game_.success() ? "DEFUSED" : "BOOM - wrong wire") :
        phase == BombDisposal::kCutting ? "Cut the correct wire" : "Unscrew the four corner screws";
    Hud_Text(24.f, 48.f, 1.f, game_.isFinished() ? (game_.success() ? 0xFF40FF40u : 0xFFFF4040u) : kWhite, help);
    if (phase == BombDisposal::kUnscrewing) {
        char line[32];
        std::snprintf(line, sizeof line, "Screws %d / %d", game_.screwsOut(), BombDisposal::kScrews);
        Hud_Text(24.f, 72.f, 1.f, kWhite, line);
    }
    if (!sheetOk_)
        Hud_Text(24.f, 96.f, 1.f, 0xFFB0B0FFu, "SS_BombDisposal.bin not loaded - pieces drawn as markers");

    Hud_End();
}
