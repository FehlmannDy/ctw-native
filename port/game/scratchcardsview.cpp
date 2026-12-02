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
// Panel grid geometry in app 1024x768 space (see header: the exact meta positions are runtime .bss).
constexpr int kGridX = 112, kGridY = 160, kCellW = 160, kCellH = 120, kCols = 3;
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
    for (int b = 0; b < scratchcards::kBoxes; ++b)
        for (int i = 0; i < kMaskW * kMaskH; ++i) mask_[b][i] = true;   // fully covered
    active_ = true;
    resultFired_ = false;
    dragging_ = false;
}

void ScratchCardsView::panelRect(int box, int& x, int& y, int& w, int& h) const {
    x = kGridX + (box % kCols) * kCellW;
    y = kGridY + (box / kCols) * kCellH;
    w = kCellW - 16;
    h = kCellH - 16;
}

void ScratchCardsView::toApp(int x, int y, int W, int H, float& ax, float& ay) const {
    ax = W > 0 ? x * 1024.f / W : 0.f;
    ay = H > 0 ? y * 768.f / H : 0.f;
}

void ScratchCardsView::scratchAt(float ax, float ay) {
    for (int b = 0; b < scratchcards::kBoxes; ++b) {
        if (game_.revealed(b)) continue;
        int px, py, pw, ph;
        panelRect(b, px, py, pw, ph);
        if (ax < px || ay < py || ax >= px + pw || ay >= py + ph) continue;
        // Clear a small brush of mask cells around the finger.
        const int cx = (int)((ax - px) / pw * kMaskW);
        const int cy = (int)((ay - py) / ph * kMaskH);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int mx = cx + dx, my = cy + dy;
                if (mx >= 0 && mx < kMaskW && my >= 0 && my < kMaskH) mask_[b][my * kMaskW + mx] = false;
            }
        // The ported CalculatePercentageRemoved over the mask; reveal at the 40% threshold, then re-check the card.
        auto alpha = [this, b](int mx, int my) -> uint8_t {
            if (mx < 0 || mx >= kMaskW || my < 0 || my >= kMaskH) return 0xff;
            return mask_[b][my * kMaskW + mx] ? 0xff : 0;
        };
        const int pct = scratchcards::ScratchCards::calculatePercentageRemoved(alpha, 0, 0, kMaskW, kMaskH);
        if (pct >= scratchcards::kRevealThreshold) {
            game_.revealBox(b);
            using State = scratchcards::ScratchCards::State;
            const State st = game_.checkCard();
            // AwardPrize fires once the card resolves: a win pays the prize (the Game wiring moves money + stats),
            // a loss pays nothing.
            if (!resultFired_ && (st == State::Won || st == State::Lost)) {
                resultFired_ = true;
                if (onResult) onResult(st == State::Won ? game_.awardPrize() : scratchcards::Prize{});
            }
        }
        return;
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

void ScratchCardsView::render(int W, int H) const {
    if (!active_ || W <= 0 || H <= 0) return;
    using State = scratchcards::ScratchCards::State;
    const float kx = W / 1024.f, ky = H / 768.f;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Hud_Rect(0.f, 0.f, (float)W, (float)H, 0x101828FFu);                 // opaque backdrop
    Hud_Rect(kGridX * kx - 20 * kx, (kGridY - 60) * ky, (kCols * kCellW + 40) * kx, (2 * kCellH + 120) * ky,
             0x2C3850FFu);                                               // the card backing (geometry)
    Hud_Text(kGridX * kx, (kGridY - 44) * ky, 1.2f, 0xFFD040FFu, "LOTTO SCRATCH CARD");

    for (int b = 0; b < scratchcards::kBoxes; ++b) {
        int px, py, pw, ph; panelRect(b, px, py, pw, ph);
        const bool rev = game_.revealed(b);
        // The revealed symbol (sheet sprite when loaded, else its id as a number on a panel).
        Hud_Rect(px * kx, py * ky, pw * kx, ph * ky, rev ? 0xF4ECD8FFu : 0x8898B0FFu);
        if (rev) {
            char s[8]; std::snprintf(s, sizeof(s), "%d", game_.boxSymbol(b));
            Hud_Text((px + pw * 0.5f - 8) * kx, (py + ph * 0.5f - 12) * ky, 2.0f, 0x202020FFu, s);
        }
        // The still-covered scratch cells drawn as the silver coating, so scratching visibly erodes it.
        if (!rev) {
            const float cw = (float)pw / kMaskW, chh = (float)ph / kMaskH;
            for (int my = 0; my < kMaskH; ++my)
                for (int mx = 0; mx < kMaskW; ++mx)
                    if (mask_[b][my * kMaskW + mx])
                        Hud_Rect((px + mx * cw) * kx, (py + my * chh) * ky, cw * kx + 1, chh * ky + 1, 0xAAB0BCFFu);
        }
    }

    const State st = game_.state();
    const char* label = st == State::Won ? "WINNER! Three of a kind!" :
                        st == State::Lost ? "No win - try another card" : "Scratch the panels";
    Hud_Text(kGridX * kx, (kGridY + 2 * kCellH + 24) * ky, 1.3f, 0xFFFFFFFFu, label);
    if (st == State::Won) {
        const scratchcards::Prize pr = game_.awardPrize();
        char w[48];
        if (pr.kind == scratchcards::PrizeKind::Cash) std::snprintf(w, sizeof(w), "You won $%d", pr.amount);
        else if (pr.kind == scratchcards::PrizeKind::Safehouse) std::snprintf(w, sizeof(w), "You won a safehouse!");
        else if (pr.kind == scratchcards::PrizeKind::WeaponRandom ||
                 pr.kind == scratchcards::PrizeKind::WeaponFixed) std::snprintf(w, sizeof(w), "You won a weapon!");
        else std::snprintf(w, sizeof(w), "You won body armour!");
        Hud_Text(kGridX * kx, (kGridY + 2 * kCellH + 48) * ky, 1.3f, 0xFFE060FFu, w);
    }
    if (!sheetOk_)
        Hud_Text(24.f, (float)H - 28.f, 1.f, 0xFFB0B0FFu, "SS_ScratchCard.bin not loaded - panels drawn as geometry");
    Hud_End();
}
