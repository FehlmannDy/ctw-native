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
constexpr uint32_t kText = 0xE6ECF2FFu, kDim = 0x9AAAB4FFu, kSel = 0x203040FFu,
                   kBuy = 0x6FD08AFFu, kSell = 0xE07A6AFFu, kHdr = 0xB8BEC4FFu;
// Short geometry aliases to the public contract (the real cBaseTradeApp 2x3 boxes, see pdatrade.h).
constexpr float kBoxY = TradeApp::kBoxY, kCellW = TradeApp::kCellW, kCellH = TradeApp::kCellH;
constexpr float kDealerX = TradeApp::kDealerX, kPlayerX = TradeApp::kPlayerX;
constexpr int kCols = TradeApp::kCols, kRows = TradeApp::kRows;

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

constexpr float kBoxBg[4] = {0.f, 0.f, 359.f, 455.f};   // SS_Trade id36: the cDraggableButtonBox frame texture

// The deal backdrop behind the two boxes: the city skyline (dimmed by a scrim) with the dealer's head up top, like the
// original RenderBg layers. The two trade boxes (dealer offers / player inventory) draw over this.
void drawBackdrop(long money, const std::u16string& bagStr) {
    drawTex(kTexCity, kCityRect, 0.f, 58.f, 1024.f, 710.f);
    Hud_Rect(0.f, 58.f, 1024.f, 710.f, 0x0C1016D2u);
    drawTexFit(kTexFace, kFaceRect, 430.f, 60.f, 168.f, 120.f);   // the dealer's head, centred up top
    Hud_Text16(kDealerX, 96.f, 1.5f, kText, u"$" + u16num(money));
    Hud_Text16(kPlayerX, 110.f, 1.0f, kDim, bagStr);
    Hud_Text16(kDealerX, 152.f, 1.05f, kHdr, u"DEALER");         // left box = buy from the dealer
    Hud_Text16(kPlayerX, 152.f, 1.05f, kHdr, u"YOU");            // right box = sell from your bag
}

// Draw drug-slot `slot` (0..5) inside the 2x3 box whose left edge is boxX: the drug's own icon (0xafe) centred in the
// cell, a top line (price) and a bottom line (stock/held). alpha dims an empty/unavailable cell.
void drawCell(int drugIdx, float boxX, int slot, const std::u16string& top, const std::u16string& bot,
              uint32_t topCol, uint32_t botCol, float alpha) {
    const float cx = boxX + (slot % kCols) * kCellW, cy = kBoxY + (slot / kCols) * kCellH;
    if (drugIdx >= 0 && drugIdx < 6)
        drawTexFit(kTexDrugs, kDrugIcon[drugIdx], cx + 24.f, cy + 12.f, kCellW - 48.f, kCellH - 62.f, alpha);
    if (!top.empty()) Hud_Text16(cx + 14.f, cy + kCellH - 48.f, 0.95f, topCol, top);
    if (!bot.empty()) Hud_Text16(cx + 14.f, cy + kCellH - 26.f, 0.8f, botCol, bot);
}

// Map a touch to a (box, cell): returns the 0..5 slot in the box at boxX, or -1 if the touch misses that box.
int cellAt(float boxX, float tx, float ty) {
    if (tx < boxX || tx >= boxX + kCols * kCellW || ty < kBoxY || ty >= kBoxY + kRows * kCellH) return -1;
    const int col = (int)((tx - boxX) / kCellW), row = (int)((ty - kBoxY) / kCellH);
    return row * kCols + col;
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
    const auto& offers = market_->tradeOffers();
    const int dealerCell = cellAt(kDealerX, t.x, t.y);
    const int playerCell = cellAt(kPlayerX, t.x, t.y);
    if (dealerCell >= 0) {            // the dealer box: BUY one unit of that offer / commodity
        sel_ = dealerCell;
        if (!offers.empty()) {
            if (dealerCell < (int)offers.size()) {
                if (market_->buyOffer(wallet_, offers[dealerCell].idx)) sfx(0x145);   // bought from the offer
                else sfx(0x24d);                                                      // refused
            }
        } else if (dealerCell < market_->commodityCount()) {
            const ctw::Commodity& c = market_->commodity(dealerCell);
            if (market_->buy(wallet_, dealerCell, 1, c.standardPrice)) sfx(0x145);    // bought one
            else sfx(0x24d);                                                          // refused (no money / cap)
        }
    } else if (playerCell >= 0 && offers.empty() && playerCell < market_->commodityCount()) {
        sel_ = kBoxCells + playerCell;   // the player box: SELL one unit you hold
        const ctw::Commodity& c = market_->commodity(playerCell);
        if (market_->sell(wallet_, playerCell, 1, c.standardPrice) > 0) sfx(0x145);
        else sfx(0x24d);                                                              // nothing held
    }
}

void TradeApp::onRender(int width, int height) const {
    (void)width;
    (void)height;
    if (!market_) return;

    const long money = wallet_.m ? wallet_.m() : 0;
    const auto& offers = market_->tradeOffers();
    const bool offerMode = !offers.empty();

    drawBackdrop(money, u16num(market_->heldTotal()) + u" / " +
                        u16num(ctw::DrugMarket::kInventoryUnitCap) + u" bag");
    // The two cDraggableButtonBox frames (SS_Trade id36): dealer offers on the left, your inventory on the right.
    drawTex(kTexDrugs, kBoxBg, kDealerX, kBoxY, kCols * kCellW, kRows * kCellH);
    drawTex(kTexDrugs, kBoxBg, kPlayerX, kBoxY, kCols * kCellW, kRows * kCellH);

    // LEFT box = the dealer's offers (buy). Free-market mode: all 6 commodities at the market price. Dealer-offer mode
    // (a mission's DrugMarket::addTrade): one cell per offer with its remaining stock, dimmed when sold out.
    const int nBuy = offerMode ? (int)offers.size() : market_->commodityCount();
    for (int i = 0; i < nBuy && i < kBoxCells; ++i) {
        const int idx = offerMode ? offers[i].idx : i;
        const int price = offerMode ? offers[i].price : market_->commodity(idx).standardPrice;
        const bool avail = !offerMode || offers[i].quantity > 0;
        const std::u16string bot = offerMode ? (u16num(offers[i].quantity) + u" left") : std::u16string();
        drawCell(idx, kDealerX, i, u"$" + u16num(price), bot, avail ? kBuy : kDim, kDim, avail ? 1.f : 0.4f);
    }
    // RIGHT box = your inventory (sell). One cell per commodity, showing the quantity held (dim when you hold none);
    // the sell price shows under a drug you actually have.
    const int nOwn = market_->commodityCount();
    for (int i = 0; i < nOwn && i < kBoxCells; ++i) {
        const int held = market_->quantityOf(i);
        const int price = market_->commodity(i).standardPrice;
        drawCell(i, kPlayerX, i, u"x" + u16num(held), held > 0 ? (u"$" + u16num(price)) : std::u16string(),
                 held > 0 ? kText : kDim, kSell, held > 0 ? 1.f : 0.4f);
    }
}

}  // namespace pdatrade
