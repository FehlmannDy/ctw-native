// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Tests for pdatrade::TradeApp (the PDA drug buy/sell screen): a tap on a row's buy/sell zone drives
// ctw::DrugMarket through the bound wallet, moving the player's money and the commodity inventory -- the real
// game-state effect of the screen. Synthetic data only; no game assets. TradeApp::onInput is the ported vtable
// entry (cPdaApp +0xe0), so the test aims a Touch at a known row via the app's public row geometry.
#include "../port/game/pdatrade.h"
#include "../port/game/dealer.h"
#include "../port/game/hud.h"
#include "../port/game/guiwnd.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>

// Stubs for the few engine symbols TradeApp references, so the test is self-contained (no engine/SDL/renderer
// runtime, like dealertest): the render text/rect helpers draw nothing, and the HUD-SFX callback is left unset
// (TradeApp::onInput guards `if (Gui::PlayHudSfx)`), so the buy/sell effect is exercised without any audio/graphics.
void Hud_Text16(float, float, float, uint32_t, const std::u16string&) {}
void Hud_Rect(float, float, float, float, uint32_t) {}
float Hud_TextWidth(const std::string&, float) { return 0.f; }
namespace Gui { std::function<void(int, int)> PlayHudSfx; }

using namespace pdatrade;

namespace {
// A tap at the centre of drug `d`'s cell in the single 2x3 grid (which sits at the dealer-box origin in both the Buy
// and the Sell screen), using the app's public grid geometry (the real cBaseTradeApp layout).
pda::Touch cellTap(int d) {
    pda::Touch t;
    t.down = t.pressed = true;
    t.x = TradeApp::cellCX(TradeApp::kDealerX, d);
    t.y = TradeApp::cellCY(d);
    return t;
}
// A tap at the centre of a named rect (a landing choice, Back, or an overlay +/-/confirm/cancel button).
pda::Touch rectTap(const float r[4]) {
    pda::Touch t;
    t.down = t.pressed = true;
    t.x = r[0] + r[2] * 0.5f;
    t.y = r[1] + r[3] * 0.5f;
    return t;
}
}  // namespace

int main() {
    // A synthetic market: a cheap drug (id 0x448 @ 15) and a mid drug (id 0x44c @ 175), the real tiers/prices.
    ctw::DrugMarket market;
    const int cheap = market.addCommodity(0x448, ctw::DrugTier::Cheap, 15);
    const int mid = market.addCommodity(0x44c, ctw::DrugTier::Mid, 175);
    assert(cheap == 0 && mid == 1);

    // Wallet backed by a plain int the callbacks move (cPlayer clamps: take floors at 0, give caps at 99,999,999).
    int32_t cash = 1000;
    TradeApp app(0x4c /* placeholder ePdaApp id; onInput does not use it */);
    app.init(&market,
             [](uint16_t) { return std::u16string(u"drug"); },
             [&] { return cash; },
             [&](uint32_t a) { int64_t v = (int64_t)cash - (int64_t)a; cash = v < 0 ? 0 : (int32_t)v; },
             [&](uint32_t a) { int64_t v = (int64_t)cash + (int64_t)a; cash = v > 99999999 ? 99999999 : (int32_t)v; });

    // --- The screen opens on the landing (portrait + Sell/Buy choice): a grid tap there does nothing until a side is
    //     chosen. Tapping Buy opens the dealer grid. ---
    app.onInput(cellTap(cheap));
    assert(cash == 1000 && market.quantityOf(cheap) == 0);   // still on the landing, no grid yet
    app.onInput(rectTap(TradeApp::kBuyBtn));                  // -> Buy grid

    // --- Tapping the cheap drug opens the quantity overlay; Confirm buys the chosen amount. Open+Confirm at the
    //     default quantity 1 debits 15 and adds one to the bag. ---
    app.onInput(cellTap(cheap));
    assert(cash == 1000 && market.quantityOf(cheap) == 0);   // opening the overlay buys nothing yet
    app.onInput(rectTap(TradeApp::kConfirmRect));
    assert(cash == 985);
    assert(market.quantityOf(cheap) == 1);
    assert(market.heldTotal() == 1);

    // --- The +/- buttons change the quantity: buy TWO mid units (open, +1, Confirm) debits 350. ---
    app.onInput(cellTap(mid));
    app.onInput(rectTap(TradeApp::kPlusRect));    // quantity 1 -> 2
    app.onInput(rectTap(TradeApp::kConfirmRect));
    assert(cash == 985 - 350);
    assert(market.quantityOf(mid) == 2);
    assert(market.heldTotal() == 3);

    // --- Back to the landing, then Sell: tapping the cheap drug + Confirm credits 15 and empties that slot. ---
    app.onInput(rectTap(TradeApp::kBackBtn));
    app.onInput(rectTap(TradeApp::kSellBtn));     // -> Sell grid
    app.onInput(cellTap(cheap));
    app.onInput(rectTap(TradeApp::kConfirmRect));
    assert(cash == 985 - 350 + 15);
    assert(market.quantityOf(cheap) == 0);
    assert(market.heldTotal() == 2);

    // --- Selling a drug you hold none of does not even open the overlay (a following Confirm is a no-op). ---
    int32_t before = cash;
    app.onInput(cellTap(cheap));
    app.onInput(rectTap(TradeApp::kConfirmRect));
    assert(cash == before);
    assert(market.quantityOf(cheap) == 0);

    // --- Cancel discards the overlay without trading (Buy mode). ---
    app.onInput(rectTap(TradeApp::kBackBtn));
    app.onInput(rectTap(TradeApp::kBuyBtn));
    app.onInput(cellTap(cheap));
    app.onInput(rectTap(TradeApp::kPlusRect));
    app.onInput(rectTap(TradeApp::kCancelRect));
    assert(cash == before);
    assert(market.quantityOf(cheap) == 0);

    // --- A buy the wallet can't afford never opens the overlay (max quantity 0); a Confirm then does nothing. ---
    cash = 10;  // < 175
    const uint16_t midQ = market.quantityOf(mid);
    app.onInput(cellTap(mid));
    app.onInput(rectTap(TradeApp::kConfirmRect));
    assert(cash == 10);
    assert(market.quantityOf(mid) == midQ);

    // --- A release (not a press) does nothing; a touch outside the grid is ignored. ---
    pda::Touch release = cellTap(cheap);
    release.pressed = false;
    int32_t c0 = cash;
    app.onInput(release);
    assert(cash == c0);

    pda::Touch outside;
    outside.pressed = true;
    outside.x = TradeApp::kDealerX + 10.f;
    outside.y = TradeApp::kBoxY - 50.f;   // above the grid, below the Back control
    app.onInput(outside);
    assert(cash == c0);

    std::printf("pdatrade_test OK\n");
    return 0;
}
