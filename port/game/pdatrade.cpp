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
// cTradeQuantity overlay sprites in 0xafe (SS_Trade indices from the binary): the panel + the +/- and confirm/cancel.
constexpr float kOverlayBg[4] = {360.f, 0.f, 319.f, 391.f};   // id37 panel
constexpr float kSpPlus[4]    = {975.f, 188.f, 31.f, 31.f};   // id0  (cTradeQuantity Plus)
constexpr float kSpMinus[4]   = {992.f, 292.f, 31.f, 31.f};   // id1  (cTradeQuantity Minus)
constexpr float kSpConfirm[4] = {987.f,  33.f, 32.f, 28.f};   // id34 (Confirm)
constexpr float kSpCancel[4]  = {975.f, 148.f, 47.f, 39.f};   // id35 (Cancel)

// The bag art behind the grid is its own RenderBg texture, NOT an afe sprite: selling shows the player's own tan bag
// (kTexBag 0x1047, kBagRect), buying shows the dealer's teal duffel bag (0x1045). Both are 512x1024 with the open bag
// body in the top ~0..615 band and the closed/folded view below.
constexpr int   kTexDealerBag = 0x1045;
constexpr float kDealerBagRect[4] = {4.f, 4.f, 502.f, 612.f};

bool inRect(const float r[4], float x, float y) {
    return x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3];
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

int TradeApp::maxQty() const {
    if (!market_ || overlayIdx_ < 0) return 0;
    if (overlaySell_) return (int)market_->quantityOf(overlayIdx_);   // you can sell at most what you hold
    // Buy: the cTradeQuantity clamp = min(money/price, bag capacity remaining, dealer stock).
    const int price = overlayOffer_ >= 0 ? market_->tradeOffers()[overlayOffer_].price
                                         : market_->commodity(overlayIdx_).standardPrice;
    const long money = wallet_.m ? wallet_.m() : 0;
    int lim = price > 0 ? (int)(money / price) : 0;
    const int cap = ctw::DrugMarket::kInventoryUnitCap - (int)market_->heldTotal();
    if (cap < lim) lim = cap;
    if (overlayOffer_ >= 0) {
        const int stock = market_->tradeOffers()[overlayOffer_].quantity;
        if (stock < lim) lim = stock;
    }
    return lim < 0 ? 0 : lim;
}

void TradeApp::commitOverlay() {
    if (overlayIdx_ < 0 || !market_) { closeOverlay(); return; }
    const int q = qty_;
    bool ok = false;
    if (overlaySell_) {
        ok = market_->sell(wallet_, overlayIdx_, q, market_->commodity(overlayIdx_).standardPrice) > 0;
    } else if (overlayOffer_ >= 0) {               // dealer-offer mode buys a unit at a time until the offer runs out
        int done = 0;
        for (int i = 0; i < q && market_->buyOffer(wallet_, overlayIdx_); ++i) ++done;
        ok = done > 0;
    } else {
        ok = market_->buy(wallet_, overlayIdx_, q, market_->commodity(overlayIdx_).standardPrice);
    }
    sfx(ok ? 0x145 : 0x24d);
    closeOverlay();
}

void TradeApp::onInput(const pda::Touch& t) {
    if (!t.pressed || !market_) return;

    // While the quantity overlay is open it captures all input: +/- adjust, Confirm commits, Cancel closes.
    if (overlayIdx_ >= 0) {
        if (inRect(TradeApp::kMinusRect, t.x, t.y))      { if (qty_ > 1) { --qty_; sfx(0x144); } }
        else if (inRect(TradeApp::kPlusRect, t.x, t.y))  { if (qty_ < maxQty()) { ++qty_; sfx(0x144); } }
        else if (inRect(TradeApp::kConfirmRect, t.x, t.y)) commitOverlay();
        else if (inRect(TradeApp::kCancelRect, t.x, t.y)) { sfx(0x24d); closeOverlay(); }
        return;
    }

    // The landing screen: choose Sell (top-left) or Buy (top-right).
    if (mode_ == Mode::Landing) {
        if (inRect(TradeApp::kSellBtn, t.x, t.y))      { mode_ = Mode::Sell; sfx(0x145); }
        else if (inRect(TradeApp::kBuyBtn, t.x, t.y))  { mode_ = Mode::Buy;  sfx(0x145); }
        return;
    }

    // A buy/sell grid: Back returns to the landing; a drug cell opens its quantity overlay. The single grid sits at the
    // dealer-box origin.
    if (inRect(TradeApp::kBackBtn, t.x, t.y)) { mode_ = Mode::Landing; sfx(0x144); return; }
    const int cell = cellAt(kDealerX, t.x, t.y);
    if (cell < 0) return;
    sel_ = cell;
    const auto& offers = market_->tradeOffers();
    if (mode_ == Mode::Buy) {
        if (!offers.empty()) {
            if (cell < (int)offers.size() && offers[cell].quantity > 0) {
                overlayIdx_ = offers[cell].idx; overlayOffer_ = cell; overlaySell_ = false; qty_ = 1;
                if (maxQty() < 1) { closeOverlay(); sfx(0x24d); } else sfx(0x145);
            } else sfx(0x24d);
        } else if (cell < market_->commodityCount()) {
            overlayIdx_ = cell; overlayOffer_ = -1; overlaySell_ = false; qty_ = 1;
            if (maxQty() < 1) { closeOverlay(); sfx(0x24d); } else sfx(0x145);   // can't afford / bag full
        }
    } else {   // Mode::Sell: only a drug you actually hold opens the overlay
        if (cell < market_->commodityCount() && market_->quantityOf(cell) > 0) {
            overlayIdx_ = cell; overlayOffer_ = -1; overlaySell_ = true; qty_ = 1; sfx(0x145);
        } else sfx(0x24d);
    }
}

void TradeApp::onRender(int width, int height) const {
    (void)width;
    (void)height;
    if (!market_) return;

    const long money = wallet_.m ? wallet_.m() : 0;
    const auto& offers = market_->tradeOffers();

    // The common deal backdrop: the city skyline, dimmed by a scrim, like the original's RenderBg layer. The deal is a
    // full-screen app (no PDA chrome), so it covers the whole 1024x768 screen.
    drawTex(kTexCity, kCityRect, 0.f, 0.f, 1024.f, 768.f);
    Hud_Rect(0.f, 0.f, 1024.f, 768.f, 0x0C1016D2u);

    // The landing screen: the dealer fills the view and "speaks" (his line is a runtime GXT string); the player picks
    // Sell (the left choice) or Buy (the right choice). Choosing one slides the portrait aside and opens that grid.
    if (mode_ == Mode::Landing) {
        // The dealer fills the view. His greeting line sits top-left; it is a runtime GXT string (the dealer's dialogue),
        // bound via setDealerLine() -- not drawn when unset (no invented text).
        drawTexFit(kTexFace, kFaceRect, 270.f, 96.f, 484.f, 584.f);   // bigger, near full-height portrait
        if (!dealerLine_.empty()) Hud_Text16(40.f, 150.f, 1.15f, kText, dealerLine_);
        Hud_Rect(kSellBtn[0], kSellBtn[1], kSellBtn[2], kSellBtn[3], 0x18324BC8u);
        Hud_Rect(kBuyBtn[0],  kBuyBtn[1],  kBuyBtn[2],  kBuyBtn[3],  0x18324BC8u);
        Hud_Text16(kSellBtn[0] + 20.f, kSellBtn[1] + 20.f, 1.5f, kSell, u"< SELL");
        Hud_Text16(kBuyBtn[0]  + 150.f, kBuyBtn[1] + 20.f, 1.5f, kBuy,  u"BUY >");
        Hud_Text16(kDealerX, 700.f, 1.1f, kDim, u"$" + u16num(money));
        return;
    }

    const bool buy = mode_ == Mode::Buy;
    const bool offerMode = buy && !offers.empty();

    // A chosen mode: the open bag art behind the grid (your own open bag when selling, the dealer's open green bin when
    // buying), the single 2x3 grid frame (SS_Trade id36) on the left, and the dealer portrait slid to the right.
    if (buy) drawTexFit(kTexDealerBag, kDealerBagRect, kDealerX - 40.f, kBoxY - 48.f,
                        kCols * kCellW + 80.f, kRows * kCellH + 96.f, 0.9f);
    else     drawTexFit(kTexBag, kBagRect, kDealerX - 40.f, kBoxY - 48.f,
                        kCols * kCellW + 80.f, kRows * kCellH + 96.f, 0.9f);
    drawTex(kTexDrugs, kBoxBg, kDealerX, kBoxY, kCols * kCellW, kRows * kCellH);
    drawTexFit(kTexFace, kFaceRect, 700.f, 150.f, 300.f, 360.f);

    // Header: a Back control (returns to the landing), the wallet + bag, and which side is open.
    Hud_Rect(kBackBtn[0], kBackBtn[1], kBackBtn[2], kBackBtn[3], 0x18324BC8u);
    Hud_Text16(kBackBtn[0] + 10.f, kBackBtn[1] + 16.f, 1.1f, kText, u"< BACK");
    Hud_Text16(560.f, 96.f, 1.4f, kText, u"$" + u16num(money));
    Hud_Text16(560.f, 140.f, 1.0f, kDim, u16num(market_->heldTotal()) + u" / " +
                                         u16num(ctw::DrugMarket::kInventoryUnitCap) + u" bag");
    Hud_Text16(kDealerX, 152.f, 1.2f, kHdr, buy ? u"BUY" : u"SELL");

    if (buy) {
        // Buy: the dealer's offers. Free-market mode = all 6 commodities at the market price; dealer-offer mode (a
        // mission's DrugMarket::addTrade) = one cell per offer with its remaining stock, dimmed when sold out.
        const int nBuy = offerMode ? (int)offers.size() : market_->commodityCount();
        for (int i = 0; i < nBuy && i < kBoxCells; ++i) {
            const int idx = offerMode ? offers[i].idx : i;
            const int price = offerMode ? offers[i].price : market_->commodity(idx).standardPrice;
            const bool avail = !offerMode || offers[i].quantity > 0;
            const std::u16string bot = offerMode ? (u16num(offers[i].quantity) + u" left") : std::u16string();
            drawCell(idx, kDealerX, i, u"$" + u16num(price), bot, avail ? kBuy : kDim, kDim, avail ? 1.f : 0.4f);
        }
    } else {
        // Sell: your own inventory. One cell per commodity with the quantity held (dim when you hold none); the sell
        // price shows under a drug you actually have.
        const int nOwn = market_->commodityCount();
        for (int i = 0; i < nOwn && i < kBoxCells; ++i) {
            const int held = market_->quantityOf(i);
            const int price = market_->commodity(i).standardPrice;
            drawCell(i, kDealerX, i, u"x" + u16num(held), held > 0 ? (u"$" + u16num(price)) : std::u16string(),
                     held > 0 ? kText : kDim, kSell, held > 0 ? 1.f : 0.4f);
        }
    }

    // The cTradeQuantity overlay, when a drug cell has been tapped: pick a quantity with +/-, see the cost (and the
    // profit when selling), then Confirm (-> DoTrade) or Cancel. Positions are the real SS_Trade button rects.
    if (overlayIdx_ >= 0 && overlayIdx_ < 6) {
        Hud_Rect(0.f, 0.f, 1024.f, 768.f, 0x000000AAu);             // dim the grid behind
        drawTex(kTexDrugs, kOverlayBg, 48.f, 104.f, 340.f, 404.f);  // the id37 quantity panel
        drawTexFit(kTexDrugs, kDrugIcon[overlayIdx_], 150.f, 120.f, 120.f, 96.f);
        Hud_Text16(96.f, 236.f, 2.0f, kText, u"x" + u16num(qty_));  // the chosen quantity, big

        const int price = overlayOffer_ >= 0 ? offers[overlayOffer_].price
                                             : market_->commodity(overlayIdx_).standardPrice;
        const long total = (long)price * qty_;
        Hud_Text16(96.f, 316.f, 1.3f, overlaySell_ ? kSell : kBuy,
                   (overlaySell_ ? u"+$" : u"-$") + u16num(total));
        if (overlaySell_) {   // the profit/loss vs the average price paid (cTradeApp::SetProfitLoss)
            const long profit = ((long)price - market_->averagePaid(overlayIdx_)) * qty_;
            Hud_Text16(96.f, 360.f, 1.0f, profit >= 0 ? kBuy : kSell,
                       (profit >= 0 ? u"profit +$" : u"loss -$") + u16num(profit < 0 ? -profit : profit));
        } else {
            Hud_Text16(96.f, 360.f, 1.0f, kDim, u"max " + u16num(maxQty()));
        }

        // The +/- step buttons (sprites idx0/idx1) and Confirm/Cancel (idx34/idx35) at their real hit rects.
        drawTexFit(kTexDrugs, kSpMinus, TradeApp::kMinusRect[0], TradeApp::kMinusRect[1], TradeApp::kMinusRect[2], TradeApp::kMinusRect[3]);
        drawTexFit(kTexDrugs, kSpPlus,  TradeApp::kPlusRect[0],  TradeApp::kPlusRect[1],  TradeApp::kPlusRect[2],  TradeApp::kPlusRect[3]);
        drawTexFit(kTexDrugs, kSpConfirm, TradeApp::kConfirmRect[0], TradeApp::kConfirmRect[1], TradeApp::kConfirmRect[2], TradeApp::kConfirmRect[3]);
        drawTexFit(kTexDrugs, kSpCancel,  TradeApp::kCancelRect[0],  TradeApp::kCancelRect[1],  TradeApp::kCancelRect[2],  TradeApp::kCancelRect[3]);
        Hud_Text16(TradeApp::kConfirmRect[0] + 4.f, TradeApp::kConfirmRect[1] + TradeApp::kConfirmRect[3] + 2.f, 0.85f,
                   kBuy, overlaySell_ ? u"SELL" : u"BUY");
        Hud_Text16(TradeApp::kCancelRect[0] + 4.f, TradeApp::kCancelRect[1] + TradeApp::kCancelRect[3] + 2.f, 0.85f,
                   kDim, u"CANCEL");
    }
}

}  // namespace pdatrade
