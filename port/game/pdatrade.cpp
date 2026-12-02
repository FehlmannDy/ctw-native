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
#include "guiwnd.h"   // Gui::PlayHudSfx
#include <string>

namespace pdatrade {

namespace {
// Layout in the PDA 1024x768 content space (below the title bar the shell draws at y 10..58). The row hit-test
// geometry (kX/kW/kRowY/kRowH) is TradeApp's public contract; the column offsets below are local to the renderer.
constexpr float kX = TradeApp::kListX, kW = TradeApp::kListW, kRowY = TradeApp::kRowTop, kRowH = TradeApp::kRowHeight;
constexpr float kColName = 0.f, kColPrice = 540.f, kColHeld = 760.f;   // column offsets from kX
constexpr uint32_t kText = 0xE6ECF2FFu, kDim = 0x9AAAB4FFu, kSel = 0x203040FFu,
                   kBuy = 0x6FD08AFFu, kSell = 0xE07A6AFFu, kHdr = 0xB8BEC4FFu;

void sfx(int id, int vol = 0x7F) { if (Gui::PlayHudSfx) Gui::PlayHudSfx(id, vol); }

// A small profit/loss triangle (cTradeApp::SetProfitLoss's +0xb0 "up" / +0xa0 "down" sprite): apex-up for a profit,
// apex-down for a loss. Drawn from 6 stacked bars so it needs no font glyph.
void marker(float x, float y, bool up, uint32_t col) {
    for (int r = 0; r < 6; ++r) {
        const float w = (up ? (float)(r + 1) : (float)(6 - r)) * 2.f;
        Hud_Rect(x + 6.f - w * 0.5f, y + r * 2.f, w, 2.f, col);
    }
}

std::u16string u16num(long v) {
    std::string s = std::to_string(v);
    return std::u16string(s.begin(), s.end());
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
        Hud_Text16(kX, 74.f, 1.4f, kText, u"$" + u16num(money));
        Hud_Text16(kX + kColName, 118.f, 1.05f, kHdr, u"DRUG");
        Hud_Text16(kX + kColPrice, 118.f, 1.05f, kHdr, u"PRICE");
        Hud_Text16(kX + kColHeld, 118.f, 1.05f, kHdr, u"BUY");
        Hud_Rect(kX, 142.f, kW, 2.f, kHdr);
        for (int i = 0; i < (int)offers.size(); ++i) {
            const ctw::TradeOffer& o = offers[i];
            const ctw::Commodity& c = market_->commodity(o.idx);
            const float y = kRowY + i * kRowH;
            if (i == sel_) Hud_Rect(kX - 6.f, y - 2.f, kW + 12.f, kRowH - 6.f, kSel);
            const std::u16string name = name_ ? name_(c.textTagId) : u16num(c.textTagId);
            const uint32_t rowCol = o.quantity > 0 ? kText : kDim;   // dim a sold-out offer
            // The drug name carries its real-palette accent colour (dimmed when the offer is sold out).
            Hud_Text16(kX + kColName, y + 8.f, 1.2f, nameColour(o.idx, kText, o.quantity == 0), name);
            Hud_Text16(kX + kColPrice, y + 8.f, 1.2f, rowCol, u"$" + u16num(o.price));
            Hud_Text16(kX + kColHeld, y + 8.f, 1.2f, rowCol, u16num(o.quantity) + u" left");
            if (o.quantity > 0) Hud_Text16(kX + kColName, y + 36.f, 0.85f, kBuy, u"< BUY");
        }
        return;
    }

    // Header: wallet + held-unit total against the inventory cap.
    Hud_Text16(kX, 74.f, 1.4f, kText, u"$" + u16num(money));
    Hud_Text16(kX + kColHeld - 120.f, 74.f, 1.2f, kDim,
               u16num(market_->heldTotal()) + u" / " + u16num(ctw::DrugMarket::kInventoryUnitCap));

    // Column headings + separator.
    Hud_Text16(kX + kColName, 118.f, 1.05f, kHdr, u"DRUG");
    Hud_Text16(kX + kColPrice, 118.f, 1.05f, kHdr, u"PRICE");
    Hud_Text16(kX + kColHeld, 118.f, 1.05f, kHdr, u"HELD");
    Hud_Rect(kX, 142.f, kW, 2.f, kHdr);

    const int n = market_->commodityCount();
    for (int i = 0; i < n; ++i) {
        const ctw::Commodity& c = market_->commodity(i);
        const float y = kRowY + i * kRowH;
        if (i == sel_) Hud_Rect(kX - 6.f, y - 2.f, kW + 12.f, kRowH - 6.f, kSel);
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
        Hud_Text16(kX + kColName, y + 36.f, 0.85f, kBuy, u"< BUY");
        Hud_Text16(kX + kColHeld - 30.f, y + 36.f, 0.85f, kSell, u"SELL >");
    }
}

}  // namespace pdatrade
