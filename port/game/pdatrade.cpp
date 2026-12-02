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
#include "gfx/assets.h"   // Assets_Texture / Assets_TextureSize: the real trade art from game.pak (0xBEEF PNG pages)
#include <glad/gl.h>      // textured-quad blit for the dealer head / drug bags (same path as Pda's frame sprite)
#include <algorithm>
#include <string>

namespace pdatrade {

namespace {
// Layout in the PDA 1024x768 content space (below the title bar the shell draws at y 10..58). The row hit-test
// geometry (kX/kW/kRowY/kRowH) is TradeApp's public contract; the column offsets below are local to the renderer.
constexpr float kX = TradeApp::kListX, kW = TradeApp::kListW, kRowY = TradeApp::kRowTop, kRowH = TradeApp::kRowHeight;
// Column offsets from kX: a drug-bag thumbnail, then the name, the price and the held/quantity column.
constexpr float kColThumb = 0.f, kColName = 64.f, kColPrice = 560.f, kColHeld = 760.f;
constexpr uint32_t kText = 0xE6ECF2FFu, kDim = 0x9AAAB4FFu, kSel = 0x203040FFu,
                   kBuy = 0x6FD08AFFu, kSell = 0xE07A6AFFu, kHdr = 0xB8BEC4FFu;

// The real trade art, by game.pak resource id (see pdatrade.h). Assets_Texture decodes these to GL textures.
constexpr int kTexBags = 0xb3b;   // the drug-bag sprite sheet (per-drug bagged products)
constexpr int kTexFace = 0xf94;   // a dealer portrait (the head); per-dealer variant is runtime -> one default
constexpr int kTexBg   = 0xfb3;   // the open bin heaped with drug packages (the "open bag with the drugs")
// Sub-rects (pixels) within the 1024x1024 textures, read off the decoded sheets.
constexpr float kBgRect[4]   = {4.f, 4.f, 424.f, 456.f};     // the open bin of drugs in kTexBg
constexpr float kFaceRect[4] = {34.f, 126.f, 528.f, 462.f};  // the dealer's head+torso in kTexFace
// Each commodity's bagged-product rect in kTexBags, commodity order 0=Weed,1=Downers,2=Ecstasy,3=Acid,4=Heroin,5=Coke.
// Which bag art the game pairs with which drug is a runtime/texture detail (like the name tints); this pairing is the
// port's own, chosen from the distinct bagged products on the sheet, and is documented as such -- not the original's.
constexpr float kDrugRect[6][4] = {
    {322.f, 308.f, 170.f, 152.f},  // 0 Weed    -- green herb bag
    {  0.f, 468.f, 132.f, 108.f},  // 1 Downers -- taped brick
    {892.f, 308.f, 110.f, 152.f},  // 2 Ecstasy -- small green bag
    {138.f, 468.f,  88.f, 108.f},  // 3 Acid    -- small white pouch
    {312.f, 200.f,  98.f,  92.f},  // 4 Heroin  -- red-strapped brick
    {  5.f, 308.f, 155.f, 152.f},  // 5 Coke    -- white powder bag
};

void sfx(int id, int vol = 0x7F) { if (Gui::PlayHudSfx) Gui::PlayHudSfx(id, vol); }

std::u16string u16num(long v) {
    std::string s = std::to_string(v);
    return std::u16string(s.begin(), s.end());
}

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

// Blit src centred inside the box (bx,by,bw,bh), scaled to fit while preserving its aspect (the bagged products and the
// bin have different proportions, so a fixed box would squash them).
void drawTexFit(int texId, const float src[4], float bx, float by, float bw, float bh, float alpha = 1.f) {
    if (src[2] <= 0.f || src[3] <= 0.f) return;
    const float s = std::min(bw / src[2], bh / src[3]);
    const float dw = src[2] * s, dh = src[3] * s;
    drawTex(texId, src, bx + (bw - dw) * 0.5f, by + (bh - dh) * 0.5f, dw, dh, alpha);
}

// The deal "scene" both modes draw across the top: the open bin of drugs on the left, the dealer's head on the right,
// and the wallet + bag total between them. heldStr is the mode-specific held/cap (or offer) line.
void drawScene(long money, const std::u16string& heldStr) {
    drawTexFit(kTexBg, kBgRect, 28.f, 62.f, 246.f, 252.f);     // "a gauche le sac ouvert avec les drogues"
    drawTexFit(kTexFace, kFaceRect, 752.f, 58.f, 244.f, 258.f);// "la tete du dealer"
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

void TradeApp::init(ctw::DrugMarket* market, NameFn name, MoneyFn money, SpendFn spend, EarnFn earn,
                    const uint32_t* drugColours) {
    market_ = market;
    name_ = std::move(name);
    wallet_.m = std::move(money);
    wallet_.sp = std::move(spend);
    wallet_.ea = std::move(earn);
    drugColours_ = drugColours;
    sel_ = 0;
}

// The real trade palette accent for commodity i (Game::loadDrugColours), or `neutral` when no colour is available.
// A sold-out offer row is dimmed by halving each RGB channel (the alpha is kept).
uint32_t TradeApp::nameColour(int i, uint32_t neutral, bool dim) const {
    uint32_t c = neutral;
    if (drugColours_ && i >= 0 && i < 6 && drugColours_[i] != 0)
        c = drugColours_[i];
    if (dim) {
        const uint32_t r = ((c >> 24) & 0xFF) >> 1, g = ((c >> 16) & 0xFF) >> 1, b = ((c >> 8) & 0xFF) >> 1;
        c = (r << 24) | (g << 16) | (b << 8) | (c & 0xFF);
    }
    return c;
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
            if (o.idx >= 0 && o.idx < 6)
                drawTexFit(kTexBags, kDrugRect[o.idx], kX + kColThumb, y + 4.f, 52.f, 52.f,
                           o.quantity > 0 ? 1.f : 0.45f);   // the drug's own bag image (dimmed when sold out)
            const std::u16string name = name_ ? name_(c.textTagId) : u16num(c.textTagId);
            const uint32_t rowCol = o.quantity > 0 ? kText : kDim;   // dim a sold-out offer
            // The drug name carries its real-palette accent colour (dimmed when the offer is sold out).
            Hud_Text16(kX + kColName, y + 8.f, 1.2f, nameColour(o.idx, kText, o.quantity == 0), name);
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
            drawTexFit(kTexBags, kDrugRect[i], kX + kColThumb, y + 4.f, 52.f, 52.f);   // the drug's own bag image
        const std::u16string name = name_ ? name_(c.textTagId) : u16num(c.textTagId);
        // The drug name carries its real-palette accent colour (Game::loadDrugColours); neutral if unavailable.
        Hud_Text16(kX + kColName, y + 8.f, 1.2f, nameColour(i, kText, false), name);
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
