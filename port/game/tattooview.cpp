// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// See tattooview.h for the evidence map. Loads the real SS_Tattooing / SS_Tattoo{n} / SS_TattooGesture{n} sheets from
// rom.wad via the gGameDir[23] slot table and the body-area background from game.pak, and composites the scene for the
// app's current gesture progress.
#include "tattooview.h"

#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"

#include <glad/gl.h>
#include <cstdio>
#include <cstring>

namespace {
uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}

// Blit a whole game.pak texture (by resource id) to design rect (dx,dy,dw,dh). Returns false if unavailable.
bool drawTexFull(int texId, float dx, float dy, float dw, float dh, float kx, float ky, float alpha = 1.f) {
    const unsigned tex = Assets_Texture(texId);
    int tw = 0, th = 0;
    if (!tex || !Assets_TextureSize(texId, &tw, &th) || tw <= 0 || th <= 0) return false;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1.f, 1.f, 1.f, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(0.f, 0.f); glVertex2f(dx * kx, dy * ky);
    glTexCoord2f(1.f, 0.f); glVertex2f((dx + dw) * kx, dy * ky);
    glTexCoord2f(1.f, 1.f); glVertex2f((dx + dw) * kx, (dy + dh) * ky);
    glTexCoord2f(0.f, 1.f); glVertex2f(dx * kx, (dy + dh) * ky);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    return true;
}
}  // namespace

bool TattooView::load(const std::string& dataDir) {
    dataDir_ = dataDir;
    std::vector<uint8_t> directory;
    slotsOk_ = Assets_Pak().read(0, directory) && directory.size() >= 24 * 2 &&
               Assets_Pak().read(tableEntry(directory, 23), slots_);
    uiOk_ = loadSheet("SS_Tattooing.bin", ui_);
    return uiOk_;
}

bool TattooView::loadSheet(const std::string& name, Sheet& out) const {
    out = Sheet{};
    if (!slotsOk_) return false;
    GameFs fs;
    std::vector<uint8_t> defs;
    if (!fs.open(dataDir_) || !fs.read(name, defs) || !out.defs.parse(defs) || out.defs.sprites().empty()) return false;
    const int sheet = tableEntry(slots_, out.defs.sprites()[0].sheetSlot + 1);
    out.tex = Assets_Texture(sheet);
    out.ok = out.tex != 0 && Assets_TextureSize(sheet, &out.w, &out.h);
    return out.ok;
}

void TattooView::setDesign(int design, int area) {
    design_ = design;
    char name[32];
    std::snprintf(name, sizeof(name), "SS_Tattoo%d.bin", design + 1);
    loadSheet(name, art_);
    std::snprintf(name, sizeof(name), "SS_TattooGesture%d.bin", design + 1);
    loadSheet(name, guide_);
    const int bgId = 0xBF + ((area >= 0 && area <= 2) ? area : 0);   // cTattoo::Init: bg = 0xBF + eTattooArea
    bgPak_ = 0x1010 + (bgId - 164);                                   // bg id -> game.pak resource (as scratch-card art)
}

void TattooView::drawSprite(const Sheet& s, int index, float dx, float dy, int W, int H, float scale, float alpha) const {
    if (!s.ok || index < 0 || index >= s.count()) return;
    const SpriteDef& d = s.defs.sprites()[index];
    if (d.w == 0 || d.h == 0) return;
    const float kx = W / 1024.f, ky = H / 768.f;
    const float w = d.w * scale, h = d.h * scale;
    const float u0 = (float)d.x / s.w, v0 = (float)d.y / s.h;
    const float u1 = (float)(d.x + d.w) / s.w, v1 = (float)(d.y + d.h) / s.h;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    glColor4f(1.f, 1.f, 1.f, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(dx * kx, dy * ky);
    glTexCoord2f(u1, v0); glVertex2f((dx + w) * kx, dy * ky);
    glTexCoord2f(u1, v1); glVertex2f((dx + w) * kx, (dy + h) * ky);
    glTexCoord2f(u0, v1); glVertex2f(dx * kx, (dy + h) * ky);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void TattooView::render(const tattoo::TattooingApp& app, int W, int H) const {
    if (W <= 0 || H <= 0) return;
    const float kx = W / 1024.f, ky = H / 768.f;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // (1) The body-area skin background, full screen (bg 0xBF+area).
    if (!drawTexFull(bgPak_, 0.f, 0.f, 1024.f, 768.f, kx, ky))
        Hud_Rect(0.f, 0.f, (float)W, (float)H, 0x24201CFFu);

    // (2) The design art, revealed piece by piece as gestures pass. Each SS_Tattoo{n} piece is a full-screen layer
    //     (cTattoo::Init adds them 1024x768, ShowSprite(false) until its gesture passes); show pieces [0..revealed).
    const int pieces = art_.count();
    if (pieces > 0) {
        const int total = app.totalGestures() > 0 ? app.totalGestures() : 1;
        // Reveal piece by piece as gestures pass (cTattoo::IncPiece ShowSprite toggle), all pieces once the design is
        // done. The exact gesture->piece mapping is the runtime .bss sequence (0xdd0790), not statically known, so the
        // pieces are revealed in proportion to gestures passed -- the design still inks in as the player succeeds.
        const int revealed = app.isDone() ? pieces : (int)((long)app.gesturePasses() * pieces / total);
        // Place the tattoo in the guide box (the chest spot the player traces): anchor (256,128), fit the 279px piece
        // to the 511px guide size.
        const float gscale = 511.f / (art_.defs.sprites()[0].w ? art_.defs.sprites()[0].w : 1);
        for (int p = 0; p < revealed && p < pieces; ++p)
            drawSprite(art_, p, 256.f, 128.f, W, H, gscale, 1.f);
    }

    // (3) The current gesture's guide shape (SS_TattooGesture{n}) at the app base anchor (256,128).
    if (const tattoo::WalkStep* step = app.currentStep()) {
        const int gi = guide_.count() > 0 ? (app.currentIndex() % guide_.count()) : -1;
        (void)step;
        if (gi >= 0) drawSprite(guide_, gi, 256.f, 128.f, W, H, 1.f, 0.9f);
    }

    // (4) Progress text (stand-in for the TATS app-text / corner progress arc).
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Tattoo  gesture %d/%d   passed %d",
                  app.currentIndex() + 1, app.totalGestures(), app.gesturePasses());
    Hud_Text(40.f * kx, 40.f * ky, 1.3f, 0xFFFFFFFFu, app.isDone() ? "Tattoo complete" : buf);

    Hud_End();
}
