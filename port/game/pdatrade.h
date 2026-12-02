// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// Gui::cTradeApp, the PDA drug-trade screen (ePdaApp 0x10), hosted in the PDA shell. Ported against the Android
// ARM64 libGame.so: the buy/sell transaction core is cTradeManager::DoTrade (0x8c3508), reproduced by the port's
// ctw::DrugMarket (dealer.h) which this app drives; the commodity set (6 drugs) is cStockMarket::AddCommodityItems
// (0xcefe64) / the cTradeItem[6] master table (0x10803dc), wired in Game::init. The real screen is a drag-and-drop
// bag/bar UI (cBaseTradeApp: RenderBags/RenderBars, draggable buttons, swipe, quantity dialog); the port renders the
// same model as a tap list in its own 2D layer (documented deviation, like the other PDA apps): each drug row shows
// its GXT name (GlobalText 0x448/0x44a/0x44c/0x44e/0x450/0x452 = Weed/Downers/Ecstasy/Acid/Heroin/Coke), current
// market price and the quantity held; tapping the left of a row BUYS one unit, the right SELLS one, against the
// player's money and the DrugMarket inventory. The header shows the wallet and the bag (held / 200 unit cap, Init's
// SetPlayerCommodityCapacity is 50 for a dealer visit). SFX reuse the PDA open/scroll cues.
//
// The screen draws the original's trade ART, found in game.pak by resource id (the game's filename->id map is runtime,
// so a name search misses it; the pixels live at fixed ids, decoded by Assets_Texture -- 0xBEEF PNG pages):
//   - 0x1038: a Liberty City skyline, the deal backdrop behind the dealer;
//   - 0xf94:  a dealer portrait (the head) over the skyline -- the per-dealer ethnic variant is a runtime pick, so one
//             portrait stands in (a documented default, like the dealer-ped model stand-in);
//   - 0x1047: the open player bag (a RenderBg 512x1024 container texture), drawn on the left;
//   - 0xafe:  the drug-icon sheet -- each drug's own icon (leaf/capsules/pressed-pills/blotter/syringe/razor) is the
//             row's thumbnail; the drug names are drawn neutral (the icon carries the identity).
// Nothing is hand-drawn, tinted or invented: these are the game's own textures. The container/portrait/skyline are
// RenderBg textures whose cResHandle ids resolve at runtime (not in the .so), and the per-commodity icon index is
// likewise runtime, so the specific ids + the drug->icon pairing are documented defaults from decoding game.pak.
#pragma once
#include "pda.h"
#include "dealer.h"
#include <cstdint>
#include <functional>
#include <string>

namespace pdatrade {

class TradeApp : public pda::PdaApp {
public:
    using NameFn = std::function<std::u16string(uint16_t textTagId)>;   // GlobalText drug name
    using MoneyFn = std::function<int32_t()>;
    using SpendFn = std::function<void(uint32_t)>;   // Game::takeMoney
    using EarnFn = std::function<void(uint32_t)>;    // Game::giveMoney

    explicit TradeApp(int appId) : pda::PdaApp(appId) {}

    // The deal flows through modes like the original: a landing screen (the dealer's portrait + his line, with a Sell
    // choice top-left and a Buy choice top-right), then one grid at a time -- Sell shows YOUR bag + the drugs you hold,
    // Buy shows the DEALER's open bag + the drugs he offers -- with the quantity overlay on top when a drug is picked.
    enum class Mode { Landing, Buy, Sell };

    // Real cBaseTradeApp layout in the 1024x768 trade space, recovered from the binary (cBaseTradeApp 0x74e744 /
    // cTradeApp::Init 0x7cd624): two cDraggableButtonBox grids, each 2 columns x 3 rows of 180x152 cells. The LEFT box
    // (origin x=90) = the dealer's offers (buy); the RIGHT box (origin x=655) = the player's held inventory (sell).
    // Public so the test can aim a Touch at a drug cell; tapping a cell opens the quantity overlay for that drug.
    static constexpr float kBoxY = 192.f, kCellW = 180.f, kCellH = 152.f;
    static constexpr float kDealerX = 90.f, kPlayerX = 655.f;
    static constexpr int kCols = 2, kRows = 3, kBoxCells = kCols * kRows;
    // Centre of drug-slot d (0..5) within the box whose left edge is boxX.
    static constexpr float cellCX(float boxX, int d) { return boxX + (d % kCols) * kCellW + kCellW * 0.5f; }
    static constexpr float cellCY(int d) { return kBoxY + (d / kCols) * kCellH + kCellH * 0.5f; }
    // The quantity overlay's +/- and confirm/cancel hit rects (1024x768 space; from cTradeQuantity 0x7d2334). {x,y,w,h}.
    static constexpr float kMinusRect[4] = {278.f, 130.f, 70.f, 60.f};   // sprite idx1 (cTradeQuantity Minus)
    static constexpr float kPlusRect[4]  = {278.f, 193.f, 70.f, 60.f};   // sprite idx0 (cTradeQuantity Plus)
    static constexpr float kConfirmRect[4] = {96.f, 430.f, 110.f, 60.f}; // sprite idx34 (Confirm -> Transfer/DoTrade)
    static constexpr float kCancelRect[4]  = {235.f, 430.f, 110.f, 60.f};// sprite idx35 (Cancel)

    // Landing-screen hit rects (1024x768 space): Sell top-left, Buy top-right; Back (to the landing) in buy/sell.
    static constexpr float kSellBtn[4] = {40.f, 66.f, 320.f, 64.f};
    static constexpr float kBuyBtn[4]  = {664.f, 66.f, 320.f, 64.f};
    static constexpr float kBackBtn[4] = {24.f, 16.f, 150.f, 52.f};

    // Bind the market (owned by the orchestrator so prices/inventory persist), the name resolver and the wallet.
    void init(ctw::DrugMarket* market, NameFn name, MoneyFn money, SpendFn spend, EarnFn earn);
    // The dealer's greeting line on the landing screen (a GXT string the caller resolves). Empty = draw none.
    void setDealerLine(std::u16string line) { dealerLine_ = std::move(line); }
    bool onLoad() override { mode_ = Mode::Landing; closeOverlay(); return market_ != nullptr; }
    void onInput(const pda::Touch& t) override;
    void onRender(int width, int height) const override;
    bool fullScreen() const override { return true; }   // the deal takes the whole screen, no PDA taskbar/chrome

private:
    // ctw::IWallet adapter over the bound money callbacks (cTradeManager::DoTrade needs a wallet reference).
    struct Wallet : ctw::IWallet {
        MoneyFn m;
        SpendFn sp;
        EarnFn ea;
        int32_t money() const override { return m ? m() : 0; }
        void giveMoney(uint32_t a) override { if (ea) ea(a); }
        void takeMoney(uint32_t a) override { if (sp) sp(a); }
    };

    ctw::DrugMarket* market_ = nullptr;
    NameFn name_;
    Wallet wallet_;
    Mode mode_ = Mode::Landing;   // the landing / buy-grid / sell-grid screen
    std::u16string dealerLine_;   // the dealer's greeting (GXT string set by the caller); empty = none
    int sel_ = 0;   // highlighted cell (visual)

    // The cTradeQuantity overlay state: tapping a drug cell opens it to choose how many units to trade before Confirm
    // commits (cTradeQuantity 0x7d2334 / QuantityConfirm_OnClick 0x74eb88 -> Transfer -> DoTrade). -1 = no overlay.
    int overlayIdx_ = -1;      // the commodity index the overlay is trading
    int overlayOffer_ = -1;    // the dealer-offer slot (>=0) in offer mode, else -1 (free-market)
    bool overlaySell_ = false; // the overlay is a SELL (player box) vs a BUY (dealer box)
    int qty_ = 1;              // the chosen quantity (clamped to [1, maxQty])
    int maxQty() const;        // the Transfer clamp: money / bag capacity / dealer stock (buy) or held (sell)
    void commitOverlay();      // run the buy/sell for qty_ units, then close
    void closeOverlay() { overlayIdx_ = overlayOffer_ = -1; qty_ = 1; }
};

}  // namespace pdatrade
