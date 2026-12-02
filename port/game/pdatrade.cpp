// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cTradeApp hosted in the PDA shell. See pdatrade.h for the per-routine evidence and the deviation from the
// original drag-and-drop bag/bar UI. This drives the port's ctw::DrugMarket (dealer.h = the port of
// cTradeManager::DoTrade / cStockMarket) as a tap list: one row per commodity (the 6 drugs the market was populated
// with in Game::init), each showing the GXT name, current market price and quantity held. Tapping the left of a row
// buys one unit (DrugMarket::buy -> TakeMoney + AddCommodity); tapping the right sells one (DrugMarket::sell ->
// GiveMoney). Money moves through the bound wallet (Game::money / giveMoney / takeMoney). The header shows the
// wallet and the held-unit total against the inventory cap.
#include "pdatrade.h"
#include "hud.h"
#include "guiwnd.h"       // Gui::PlayHudSfx
#include <algorithm>
#include <string>
// The texture blit for the deal art needs the engine's GL + resource loader. The self-contained unit test compiles this
// TU without those include paths (no engine/SDL/renderer), so the art drawing is guarded on glad being reachable: the
// game build draws the real textures; the test build compiles the same onRender as text-only (helpers become no-ops).
#if __has_include(<glad/gl.h>)
#include "gfx/assets.h"   // Assets_Texture / Assets_TextureSize: the real trade art from game.pak (0xBEEF PNG pages)
#include <glad/gl.h>      // textured-quad blit for the dealer head / drug icons (same path as Pda's frame sprite)
#define PDATRADE_HAS_GFX 1
#endif

namespace pdatrade {

namespace {
// Layout in the PDA 1024x768 content space (below the title bar the shell draws at y 10..58). The row hit-test
// geometry (kX/kW/kRowY/kRowH) is TradeApp's public contract; the column offsets below are local to the renderer.
constexpr float kX = TradeApp::kListX, kW = TradeApp::kListW, kRowY = TradeApp::kRowTop, kRowH = TradeApp::kRowHeight;
// Column offsets from kX: a drug-bag thumbnail, then the name, the price and the held/quantity column.
constexpr float kColThumb = 0.f, kColName = 64.f, kColPrice = 560.f, kColHeld = 760.f;
constexpr uint32_t kText = 0xE6ECF2FFu, kDim = 0x9AAAB4FFu, kSel = 0x203040FFu,
                   kBuy = 0x6FD08AFFu, kSell = 0xE07A6AFFu, kHdr = 0xB8BEC4FFu;

// The real trade art, by game.pak resource id (see pdatrade.h). Assets_Texture decodes these 0xBEEF PNG pages to GL
// textures. The container bag + dealer portrait + skyline are RenderBg textures (RenderBags at 0x7518a0 blits 512x1024
// cResHandle textures); the cResHandle ids resolve at runtime (not in the .so), so the exact per-dealer pick is a
// documented default -- these are the real candidate textures found by decoding game.pak.
constexpr int kTexBag   = 0x1047;  // the open player bag (512x1024; the RenderBg container art)
constexpr int kTexDrugs = 0xafe;   // the drug-icon sheet (the real per-drug icons + the trade buttons)
constexpr int kTexFace  = 0xf94;   // a dealer portrait (the head)
constexpr int kTexCity  = 0x1038;  // a Liberty City skyline (the deal backdrop behind the dealer)
// Sub-rects (pixels) within the textures, read off the decoded sheets.
constexpr float kBagRect[4]  = {6.f, 6.f, 474.f, 612.f};     // the open bag in kTexBag (above its detached flap)
constexpr float kFaceRect[4] = {34.f, 126.f, 528.f, 462.f};  // the dealer's head+torso in kTexFace
constexpr float kCityRect[4] = {0.f, 150.f, 1024.f, 650.f};  // the skyline band of kTexCity
// Each commodity's icon rect in kTexDrugs (0xafe), commodity order 0=Weed,1=Downers,2=Ecstasy,3=Acid,4=Heroin,5=Coke.
// These ARE the game's own drug icons; the drug->icon pairing is the obvious visual one (leaf/capsules/pressed-pills/
// blotter/syringe/razor) -- the exact per-commodity sprite index in the sheet resolves at runtime, so it is documented.
constexpr float kDrugIcon[6][4] = {
    {556.f, 596.f,  74.f, 62.f},  // 0 Weed    -- cannabis leaf
    {426.f, 590.f,  86.f, 70.f},  // 1 Downers -- blue/white capsules
    {686.f, 306.f,  80.f, 48.f},  // 2 Ecstasy -- pressed pills (gold discs)
    {908.f, 314.f,  82.f, 74.f},  // 3 Acid    -- blotter (red star tab)
    {428.f, 686.f,  78.f, 76.f},  // 4 Heroin  -- syringe
    {652.f, 594.f, 100.f, 46.f},  // 5 Coke    -- razor blade
};

void sfx(int id, int vol = 0x7F) { if (Gui::PlayHudSfx) Gui::PlayHudSfx(id, vol); }

std::u16string u16num(long v) {
    std::string s = std::to_string(v);
    return std::u16string(s.begin(), s.end());
}

#ifdef PDATRADE_HAS_GFX
// Blit a sub-rect of a game.pak texture as a screen quad (dst in the PDA content space). Mirrors drawAlwaysLoadedSprite
// in pda.cpp: bind the engine-cached GL texture, draw a UV quad; nothing is uploaded or drawn by hand here.
void drawTex(int texId, const float src[4], float dx, float dy, float dw, float dh, float alpha = 1.f) {
    const unsigned tex = Assets_Texture(texId);
    int tw = 0, th = 0;
    if (!tex || !Assets_TextureSize(texId, &tw, &th) || tw <= 0 || th <= 0) return;
    const float u0 = src[0] / tw, v0 = src[1] / th, u1 = (src[0] + src[2]) / tw, v1 = (src[1] + src[3]) / th;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1.f, 1.f, 1.f, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(dx, dy);
    glTexCoord2f(u1, v0); glVertex2f(dx + dw, dy);
    glTexCoord2f(u1, v1); glVertex2f(dx + dw, dy + dh);
    glTexCoord2f(u0, v1); glVertex2f(dx, dy + dh);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.f, 1.f, 1.f, 1.f);
}

// Blit src centred inside the box (bx,by,bw,bh), scaled to fit while preserving its aspect (the icons and the bag have
// different proportions, so a fixed box would squash them).
void drawTexFit(int texId, const float src[4], float bx, float by, float bw, float bh, float alpha = 1.f) {
    if (src[2] <= 0.f || src[3] <= 0.f) return;
    const float s = std::min(bw / src[2], bh / src[3]);
    const float dw = src[2] * s, dh = src[3] * s;
    drawTex(texId, src, bx + (bw - dw) * 0.5f, by + (bh - dh) * 0.5f, dw, dh, alpha);
}
#else
// Headless unit-test build (no engine GL / resource loader): the art blits are no-ops; onRender draws its text only.
inline void drawTex(int, const float*, float, float, float, float, float = 1.f) {}
inline void drawTexFit(int, const float*, float, float, float, float, float = 1.f) {}
#endif

// The deal "scene" both modes draw across the top: the open bin of drugs on the left, the dealer's head on the right,
// and the wallet + bag total between them. heldStr is the mode-specific held/cap (or offer) line.
void drawScene(long money, const std::u16string& heldStr) {
    // The city skyline backdrop behind everything, dimmed by a scrim so the list text stays legible.
    drawTex(kTexCity, kCityRect, 0.f, 58.f, 1024.f, 710.f);
    Hud_Rect(0.f, 58.f, 1024.f, 710.f, 0x0A0E12C8u);
    drawTexFit(kTexBag, kBagRect, 22.f, 60.f, 280.f, 300.f);     // "a gauche le sac ouvert" (the open player bag)
    drawTexFit(kTexFace, kFaceRect, 742.f, 56.f, 252.f, 262.f);  // "la tete du dealer" over the skyline
    Hud_Text16(352.f, 120.f, 1.7f, kText, u"$" + u16num(money));
    Hud_Text16(352.f, 176.f, 1.1f, kDim, heldStr);
}

// A small profit/loss triangle (cTradeApp::SetProfitLoss's +0xb0 "up" / +0xa0 "down" sprite): apex-up for a profit,
// apex-down for a loss. Drawn from 6 stacked bars so it needs no font glyph.
void marker(float x, float y, bool up, uint32_t col) {
    for (int r = 0; r < 6; ++r) {
        const float w = (up ? (float)(r + 1) : (float)(6 - r)) * 2.f;
        Hud_Rect(x + 6.f - w * 0.5f, y + r * 2.f, w, 2.f, col);
    }
}
}  // namespace

void TradeApp::init(ctw::DrugMarket* market, NameFn name, MoneyFn money, SpendFn spend, EarnFn earn) {
    market_ = market;
    name_ = std::move(name);
    wallet_.m = std::move(money);
    wallet_.sp = std::move(spend);
    wallet_.ea = std::move(earn);
    sel_ = 0;
}

void TradeApp::onInput(const pda::Touch& t) {
    if (!t.pressed || !market_) return;
    // Dealer-offer mode (a mission opened the trade with cTradeManager::AddTrade offers): the screen is the dealer's
    // BUY list, one row per offer, buy-only -- the whole row buys one unit (cTradeManager::DoTrade type-1).
    const auto& offers = market_->tradeOffers();
    if (!offers.empty()) {
        if (t.x < kX || t.x > kX + kW) return;
        const int row = (int)((t.y - kRowY) / kRowH);
        if (row < 0 || row >= (int)offers.size()) return;
        sel_ = row;
        if (market_->buyOffer(wallet_, offers[row].idx)) sfx(0x145);   // bought one from the offer
        else sfx(0x24d);                                               // refused (offer empty / no money / cap)
        return;
    }
    const int n = market_->commodityCount();
    if (n <= 0) return;
    if (t.x < kX || t.x > kX + kW) return;
    const int row = (int)((t.y - kRowY) / kRowH);
    if (row < 0 || row >= n) return;
    sel_ = row;
    const ctw::Commodity& c = market_->commodity(row);
    const int price = c.standardPrice;
    const bool buy = t.x < kX + kW * 0.5f;   // left half buys, right half sells
    if (buy) {
        if (market_->buy(wallet_, row, 1, price)) sfx(0x145);   // bought (PDA open/confirm cue)
        else sfx(0x24d);                                        // refused (no money / cap)
    } else {
        if (market_->sell(wallet_, row, 1, price) > 0) sfx(0x145);
        else sfx(0x24d);
    }
}

void TradeApp::onRender(int width, int height) const {
    (void)width;
    (void)height;
    if (!market_) return;

    const long money = wallet_.m ? wallet_.m() : 0;

    // Dealer-offer mode: render the dealer's BUY list (name, offer price, quantity still on offer). A mission sets
    // these via DrugMarket::addTrade; tapping a row buys one unit until the offer runs out (the mission's gate).
    const auto& offers = market_->tradeOffers();
    if (!offers.empty()) {
        drawScene(money, u16num((long)offers.size()) + u" on offer");   // the bin of drugs + the dealer's head
        Hud_Text16(kX + kColName, 318.f, 1.05f, kHdr, u"DRUG");
        Hud_Text16(kX + kColPrice, 318.f, 1.05f, kHdr, u"PRICE");
        Hud_Text16(kX + kColHeld, 318.f, 1.05f, kHdr, u"BUY");
        Hud_Rect(kX, 340.f, kW, 2.f, kHdr);
        for (int i = 0; i < (int)offers.size(); ++i) {
            const ctw::TradeOffer& o = offers[i];
            const ctw::Commodity& c = market_->commodity(o.idx);
            const float y = kRowY + i * kRowH;
            if (i == sel_) Hud_Rect(kX - 6.f, y - 2.f, kW + 12.f, kRowH - 6.f, kSel);
            const uint32_t rowCol = o.quantity > 0 ? kText : kDim;   // dim a sold-out offer
            if (o.idx >= 0 && o.idx < 6)
                drawTexFit(kTexDrugs, kDrugIcon[o.idx], kX + kColThumb, y + 4.f, 52.f, 52.f,
                           o.quantity > 0 ? 1.f : 0.45f);   // the drug's real icon (dimmed when sold out)
            const std::u16string name = name_ ? name_(c.textTagId) : u16num(c.textTagId);
            Hud_Text16(kX + kColName, y + 8.f, 1.2f, rowCol, name);   // neutral: the icon carries the drug identity
            Hud_Text16(kX + kColPrice, y + 8.f, 1.2f, rowCol, u"$" + u16num(o.price));
            Hud_Text16(kX + kColHeld, y + 8.f, 1.2f, rowCol, u16num(o.quantity) + u" left");
            if (o.quantity > 0) Hud_Text16(kX + kColName, y + 38.f, 0.85f, kBuy, u"< BUY");
        }
        return;
    }

    // The deal scene (bin of drugs + dealer head) and the wallet / bag total against the inventory cap.
    drawScene(money, u16num(market_->heldTotal()) + u" / " + u16num(ctw::DrugMarket::kInventoryUnitCap) + u" bag");

    // Column headings + separator.
    Hud_Text16(kX + kColName, 318.f, 1.05f, kHdr, u"DRUG");
    Hud_Text16(kX + kColPrice, 318.f, 1.05f, kHdr, u"PRICE");
    Hud_Text16(kX + kColHeld, 318.f, 1.05f, kHdr, u"HELD");
    Hud_Rect(kX, 340.f, kW, 2.f, kHdr);

    const int n = market_->commodityCount();
    for (int i = 0; i < n; ++i) {
        const ctw::Commodity& c = market_->commodity(i);
        const float y = kRowY + i * kRowH;
        if (i == sel_) Hud_Rect(kX - 6.f, y - 2.f, kW + 12.f, kRowH - 6.f, kSel);
        if (i < 6)
            drawTexFit(kTexDrugs, kDrugIcon[i], kX + kColThumb, y + 4.f, 52.f, 52.f);   // the drug's real icon (0xafe)
        const std::u16string name = name_ ? name_(c.textTagId) : u16num(c.textTagId);
        Hud_Text16(kX + kColName, y + 8.f, 1.2f, kText, name);   // neutral: the icon carries the drug identity
        // Profit/loss marker + price tint for a held commodity: compare the current sell price against the average
        // price paid (cTradeApp::SetProfitLoss: cOffer+0 vs ccTradeInventory slot +0xa). Above cost = profit (green,
        // up), below = loss (red, down), equal or not held = neutral.
        uint32_t priceCol = kText;
        if (market_->quantityOf(i) > 0) {
            const int avg = market_->averagePaid(i);
            if (c.standardPrice > avg)      { priceCol = kBuy;  marker(kX + kColPrice - 30.f, y + 10.f, true,  kBuy); }
            else if (c.standardPrice < avg) { priceCol = kSell; marker(kX + kColPrice - 30.f, y + 10.f, false, kSell); }
        }
        Hud_Text16(kX + kColPrice, y + 8.f, 1.2f, priceCol, u"$" + u16num(c.standardPrice));
        Hud_Text16(kX + kColHeld, y + 8.f, 1.2f, kText, u16num(market_->quantityOf(i)));
        // The two tap zones, tinted so the buy/sell split is visible.
        Hud_Text16(kX + kColName, y + 38.f, 0.85f, kBuy, u"< BUY");
        Hud_Text16(kX + kColHeld - 30.f, y + 38.f, 0.85f, kSell, u"SELL >");
    }
}

}  // namespace pdatrade
