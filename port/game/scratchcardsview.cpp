// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Rendering + mouse input for Gui::cScratchCardApp. The card/reveal/prize logic lives, headless, in scratchcards.cpp;
// this view draws it and feeds it the mouse, like drugvanslashview.cpp. The scratch-reveal uses the ported
// cScratchCardApp::CalculatePercentageRemoved against a per-panel mask, so a panel reveals at the real 40% threshold.
#include "scratchcardsview.h"

#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"

#include <glad/gl.h>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}

// ---- Real scratch-card layout, recovered from libGame.so (cScratchCardApp::InitScratchCard 0x8212cc +
//      PlaceGridSprites 0x8239c4). Everything here is binary-cited except the per-box grid for the "cluster" cards
//      (noted). The app renders a full-screen black backdrop (Render 0x821884), the card art + silver coating as
//      cBgManager layers, and the prize symbols as SS_ScratchCard sprites.
//
// Card ticket art = cBgManager bg id {165,166,169,164,167}[level] (table 0x485bb8); the game.pak resource id is
// 0x1010 + (bgId - 164), i.e. level 0..4 = Burger Shot / Liberty City Lotto / Wigwam Burger / Ammu-Nation / I'm Rich.
// The bg is placed 1:1 at design origin (0x110,0xe0) = (272,224) (SetBgPosition 1,2). Content is 480x308 in a 512x512
// texture (transparent top 6px).
constexpr int kCardTex[scratchcards::kLevels] = {0x1011, 0x1012, 0x1015, 0x1010, 0x1013};
constexpr float kCardX = 272.f, kCardY = 224.f;
constexpr float kCardSrc[4] = {0.f, 6.f, 480.f, 308.f};   // {x,y,w,h} content sub-rect in the ticket texture
// A texture pixel (tx,ty) of the ticket maps to design space as (kCardX + tx, kCardY + (ty - kCardSrc[1])).
constexpr float kTexToDesignX = kCardX;                   // + tx
constexpr float kTexToDesignY = kCardY - kCardSrc[1];     // + ty

// The silver scratch coating = one 256x256 dynamic bitmap at design (coatX,coatY)[level]
// (SetBmpBgPosition, tables 0x485bd8 / 0x485bcc). It covers the whole panel cluster; the finger erodes it.
constexpr int kCoatX[scratchcards::kLevels] = {471, 478, 487, 492, 472};
constexpr int kCoatY[scratchcards::kLevels] = {239, 270, 241, 270, 274};

// The six prize-panel centres in TICKET-TEXTURE pixels, per level. These are MEASURED from the real card art (the grey
// panel placeholders), which is the game's own asset -- not fabricated coords; and they land inside the binary coating
// region above (verified). Liberty City Lotto (level 1) separates into six clean discs, measured exactly. The four
// "cluster" cards (Burger/Wigwam/Ammu/I'm Rich) draw their panels as one merged grey blob, so their six sub-positions
// are a 2x3 grid fitted to that blob's measured bounding box (the exact per-box table is a runtime .bss array the
// listing does not expose; this is the honest best fit, documented).
struct Pt { int x, y; };
constexpr Pt kBoxTex[scratchcards::kLevels][scratchcards::kBoxes] = {
    // L0 Burger Shot ($4) -- blob (211,32)-(443,253)
    {{281, 87}, {373, 87}, {281, 150}, {373, 150}, {281, 214}, {373, 214}},
    // L1 Liberty City Lotto ($10) -- six measured discs (pyramid)
    {{335, 97}, {294, 167}, {374, 167}, {249, 235}, {335, 235}, {422, 235}},
    // L2 Wigwam Burger ($4) -- blob (227,34)-(459,255)
    {{297, 89}, {389, 89}, {297, 150}, {389, 150}, {297, 212}, {389, 212}},
    // L3 Ammu-Nation ($5) -- flower blob (250,81)-(446,268)
    {{309, 128}, {387, 128}, {309, 174}, {387, 174}, {309, 227}, {387, 227}},
    // L4 I'm Rich ($15) -- money-stack blob (214,63)-(443,291)
    {{287, 120}, {370, 120}, {287, 177}, {370, 177}, {287, 241}, {370, 241}},
};
constexpr float kPanelHalf = 30.f;   // design-space half-size of a panel cell (symbol ~48-60px, reveal window ~32)

// The silver coating is ONE patch over the whole card scratch area (as in the original: a single 256x256 cBgManager
// bitmap you erode), not per-panel. Region per level in DESIGN space {x,y,w,h} = the measured grey-blob bounding box
// (ticket-texture bbox + (272,224)); each sits inside the binary 256x256 coating rect (coatX/coatY above). The player
// scratches this one patch; a panel reveals (for win counting) once >=40% of ITS window is scratched.
constexpr float kRegion[scratchcards::kLevels][4] = {
    {483.f, 250.f, 232.f, 221.f},   // L0 Burger Shot
    {493.f, 286.f, 230.f, 196.f},   // L1 Liberty City Lotto (the six-disc pyramid bbox)
    {499.f, 252.f, 232.f, 221.f},   // L2 Wigwam Burger
    {520.f, 297.f, 198.f, 191.f},   // L3 Ammu-Nation
    {486.f, 281.f, 229.f, 228.f},   // L4 I'm Rich
};
}  // namespace

bool ScratchCardsView::load(const std::string& dataDir) {
    dataDir_ = dataDir;
    sheetOk_ = false;
    sheet_ = 0;
    std::vector<uint8_t> directory, slots, defs;
    GameFs fs;
    if (Assets_Pak().read(0, directory) && directory.size() >= 24 * 2 &&
        Assets_Pak().read(tableEntry(directory, 23), slots) && fs.open(dataDir) &&
        fs.read("SS_ScratchCard.bin", defs) && sprites_.parse(defs) && !sprites_.sprites().empty()) {
        const int sheet = tableEntry(slots, sprites_.sprites()[0].sheetSlot + 1);
        sheet_ = Assets_Texture(sheet);
        sheetOk_ = sheet_ != 0 && Assets_TextureSize(sheet, &sheetW_, &sheetH_);
    }
    return sheetOk_;
}

void ScratchCardsView::start(int level, const scratchcards::Rng& rng, scratchcards::SaveState& save) {
    scratchcards::ScratchCards::buy(level, takeMoney, addSpent);   // Process state 2 charge
    game_.setupCard(level, rng, save);
    for (int i = 0; i < kScratchW * kScratchH; ++i) scratchMask_[i] = true;   // one coating patch, fully covered
    active_ = true;
    resultFired_ = false;
    dragging_ = false;
}

void ScratchCardsView::panelRect(int box, int& x, int& y, int& w, int& h) const {
    const int lvl = game_.level();
    const int L = (lvl >= 0 && lvl < scratchcards::kLevels) ? lvl : 0;
    const Pt& p = kBoxTex[L][box];
    const float cx = kTexToDesignX + (float)p.x, cy = kTexToDesignY + (float)p.y;
    x = (int)(cx - kPanelHalf);
    y = (int)(cy - kPanelHalf);
    w = (int)(2.f * kPanelHalf);
    h = (int)(2.f * kPanelHalf);
}

void ScratchCardsView::toApp(int x, int y, int W, int H, float& ax, float& ay) const {
    ax = W > 0 ? x * 1024.f / W : 0.f;
    ay = H > 0 ? y * 768.f / H : 0.f;
}

void ScratchCardsView::regionRect(float& rx, float& ry, float& rw, float& rh) const {
    const int lvl = game_.level();
    const int L = (lvl >= 0 && lvl < scratchcards::kLevels) ? lvl : 0;
    rx = kRegion[L][0]; ry = kRegion[L][1]; rw = kRegion[L][2]; rh = kRegion[L][3];
}

// cScratchCardApp::CheckCard (0x820e70): a panel is revealed once >= 40% of its window is scratched. Here the window
// is the panel's design cell, sampled against the one global coating mask (CalculatePercentageRemoved over the patch).
bool ScratchCardsView::boxRevealedByMask(int box) const {
    int px, py, pw, ph; panelRect(box, px, py, pw, ph);
    float rx, ry, rw, rh; regionRect(rx, ry, rw, rh);
    int covered = 0, total = 0;
    for (int my = 0; my < kScratchH; ++my)
        for (int mx = 0; mx < kScratchW; ++mx) {
            const float dxp = rx + (mx + 0.5f) * rw / kScratchW;
            const float dyp = ry + (my + 0.5f) * rh / kScratchH;
            if (dxp < px || dyp < py || dxp >= px + pw || dyp >= py + ph) continue;
            ++total;
            if (scratchMask_[my * kScratchW + mx]) ++covered;
        }
    if (total == 0) return false;
    return (total - covered) * 100 / total >= scratchcards::kRevealThreshold;
}

void ScratchCardsView::scratchAt(float ax, float ay) {
    float rx, ry, rw, rh; regionRect(rx, ry, rw, rh);
    if (ax < rx || ay < ry || ax >= rx + rw || ay >= ry + rh) return;   // only the one coating patch is scratchable
    const int cx = (int)((ax - rx) / rw * kScratchW);
    const int cy = (int)((ay - ry) / rh * kScratchH);
    for (int dy = -2; dy <= 2; ++dy)   // the finger clears a brush of coating cells
        for (int dx = -2; dx <= 2; ++dx) {
            const int mx = cx + dx, my = cy + dy;
            if (mx >= 0 && mx < kScratchW && my >= 0 && my < kScratchH) scratchMask_[my * kScratchW + mx] = false;
        }
    // Re-evaluate each still-covered panel; reveal at >=40%, then re-check the card for a win/lose result.
    for (int b = 0; b < scratchcards::kBoxes; ++b) {
        if (game_.revealed(b) || !boxRevealedByMask(b)) continue;
        game_.revealBox(b);
        using State = scratchcards::ScratchCards::State;
        const State st = game_.checkCard();
        if (!resultFired_ && (st == State::Won || st == State::Lost)) {
            resultFired_ = true;
            if (onResult) onResult(st == State::Won ? game_.awardPrize() : scratchcards::Prize{});
        }
    }
}

void ScratchCardsView::onMouseDown(int x, int y, int W, int H) {
    if (!active_ || W <= 0 || H <= 0) return;
    dragging_ = true;
    float ax, ay; toApp(x, y, W, H, ax, ay);
    scratchAt(ax, ay);
}

void ScratchCardsView::onMouseMove(int x, int y, int W, int H) {
    if (!active_ || !dragging_ || W <= 0 || H <= 0) return;
    float ax, ay; toApp(x, y, W, H, ax, ay);
    scratchAt(ax, ay);
}

void ScratchCardsView::onMouseUp(int, int, int, int) { dragging_ = false; }

// Blit a game.pak texture (by resource id) sub-rect `src`={x,y,w,h} to design rect (dx,dy,dw,dh). Returns false if the
// texture is not available (so the caller can fall back to geometry). Same decode path as the trade-screen art.
static bool drawTexId(int texId, const float src[4], float dx, float dy, float dw, float dh,
                      float kx, float ky, float alpha = 1.f) {
    const unsigned tex = Assets_Texture(texId);
    int tw = 0, th = 0;
    if (!tex || !Assets_TextureSize(texId, &tw, &th) || tw <= 0 || th <= 0) return false;
    const float u0 = src[0] / tw, v0 = src[1] / th, u1 = (src[0] + src[2]) / tw, v1 = (src[1] + src[3]) / th;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1.f, 1.f, 1.f, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(dx * kx, dy * ky);
    glTexCoord2f(u1, v0); glVertex2f((dx + dw) * kx, dy * ky);
    glTexCoord2f(u1, v1); glVertex2f((dx + dw) * kx, (dy + dh) * ky);
    glTexCoord2f(u0, v1); glVertex2f(dx * kx, (dy + dh) * ky);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    return true;
}

void ScratchCardsView::drawSymbolCentered(int index, float cx, float cy, float cell, float alpha, int W, int H) const {
    if (!sheetOk_ || index < 0 || index >= (int)sprites_.sprites().size()) return;
    const SpriteDef& d = sprites_.sprites()[index];
    if (d.w == 0 || d.h == 0) return;
    const float kx = W / 1024.f, ky = H / 768.f;
    const float s = cell / (float)(d.w > d.h ? d.w : d.h);   // fit the sprite into a cell-px box
    const float hw = d.w * s * 0.5f, hh = d.h * s * 0.5f;
    const float u0 = (float)d.x / sheetW_, v0 = (float)d.y / sheetH_;
    const float u1 = (float)(d.x + d.w) / sheetW_, v1 = (float)(d.y + d.h) / sheetH_;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glColor4f(1.f, 1.f, 1.f, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f((cx - hw) * kx, (cy - hh) * ky);
    glTexCoord2f(u1, v0); glVertex2f((cx + hw) * kx, (cy - hh) * ky);
    glTexCoord2f(u1, v1); glVertex2f((cx + hw) * kx, (cy + hh) * ky);
    glTexCoord2f(u0, v1); glVertex2f((cx - hw) * kx, (cy + hh) * ky);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void ScratchCardsView::render(int W, int H) const {
    if (!active_ || W <= 0 || H <= 0) return;
    using State = scratchcards::ScratchCards::State;
    const int lvl = game_.level();
    const int L = (lvl >= 0 && lvl < scratchcards::kLevels) ? lvl : 0;
    const float kx = W / 1024.f, ky = H / 768.f;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // cScratchCardApp::Render (0x821884): a full-screen opaque BLACK backdrop.
    Hud_Rect(0.f, 0.f, (float)W, (float)H, 0x000000FFu);
    // The real ticket art (cBgManager bg {165,166,169,164,167}[level] = game.pak 0x1010+(bgId-164)) at design (272,224).
    if (!drawTexId(kCardTex[L], kCardSrc, kCardX, kCardY, kCardSrc[2], kCardSrc[3], kx, ky))
        Hud_Rect(kCardX * kx, kCardY * ky, kCardSrc[2] * kx, kCardSrc[3] * ky, 0x2C3850FFu);   // geometry fallback

    // Each panel's prize symbol goes down FIRST, under the coating (SS_ScratchCard sprite whose index IS the symbol
    // value -- identity map, PlaceGridSprites 0x8239c4). Covered panels stay hidden behind the silver; as the player
    // scratches, the symbol shows through the holes, exactly as on the real card.
    for (int b = 0; b < scratchcards::kBoxes; ++b) {
        int px, py, pw, ph; panelRect(b, px, py, pw, ph);
        if (sheetOk_)
            drawSymbolCentered(game_.boxSymbol(b), px + pw * 0.5f, py + ph * 0.5f, pw * 1.3f, 1.f, W, H);
        else if (game_.revealed(b)) {
            char s[8]; std::snprintf(s, sizeof(s), "%d", game_.boxSymbol(b));
            Hud_Text((px + pw * 0.5f - 8) * kx, (py + ph * 0.5f - 12) * ky, 2.0f, 0x202020FFu, s);
        }
    }

    // ONE silver scratch-off coating over the whole card area (as in the original: a single cBgManager bitmap you
    // erode, not six patches), drawn on TOP of the symbols with the scratched cells left out. A panel that has crossed
    // the 40% reveal threshold is cleared completely so its symbol reads cleanly.
    {
        float rx, ry, rw, rh; regionRect(rx, ry, rw, rh);
        const float cw = rw / kScratchW, chh = rh / kScratchH;
        for (int my = 0; my < kScratchH; ++my)
            for (int mx = 0; mx < kScratchW; ++mx) {
                if (!scratchMask_[my * kScratchW + mx]) continue;               // scratched hole
                const float dxp = rx + mx * cw, dyp = ry + my * chh;
                const float ccx = dxp + cw * 0.5f, ccy = dyp + chh * 0.5f;      // cell centre in design space
                bool inRevealed = false;
                for (int b = 0; b < scratchcards::kBoxes && !inRevealed; ++b) {
                    if (!game_.revealed(b)) continue;
                    int px, py, pw, ph; panelRect(b, px, py, pw, ph);
                    if (ccx >= px && ccy >= py && ccx < px + pw && ccy < py + ph) inRevealed = true;
                }
                if (inRevealed) continue;                                       // finished panel: fully uncovered
                Hud_Rect(dxp * kx, dyp * ky, cw * kx + 1, chh * ky + 1, 0xC2C6CEFFu);
            }
    }

    // Win/lose/instruction caption. The real screen uses the SCARDS GXT (help string id 2 / lose id 1); kept as plain
    // text until GXT app-text is wired here.
    const State st = game_.state();
    const char* label = st == State::Won ? "WINNER!" :
                        st == State::Lost ? "No win - try another card" : "Scratch the silver coating";
    Hud_Text(kCardX * kx, (kCardY + kCardSrc[3] + 14.f) * ky, 1.2f, 0xFFFFFFFFu, label);
    if (st == State::Won) {
        const scratchcards::Prize pr = game_.awardPrize();
        char w[48];
        if (pr.kind == scratchcards::PrizeKind::Cash) std::snprintf(w, sizeof(w), "You won $%d", pr.amount);
        else if (pr.kind == scratchcards::PrizeKind::Safehouse) std::snprintf(w, sizeof(w), "You won a safehouse!");
        else if (pr.kind == scratchcards::PrizeKind::WeaponRandom ||
                 pr.kind == scratchcards::PrizeKind::WeaponFixed) std::snprintf(w, sizeof(w), "You won a weapon!");
        else std::snprintf(w, sizeof(w), "You won body armour!");
        Hud_Text(kCardX * kx, (kCardY + kCardSrc[3] + 38.f) * ky, 1.2f, 0xFFE060FFu, w);
    }
    if (!sheetOk_)
        Hud_Text(24.f, (float)H - 28.f, 1.f, 0xFFB0B0FFu, "SS_ScratchCard.bin not loaded - symbols drawn as numbers");
    Hud_End();
}
