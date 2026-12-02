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
// The screen now draws the original's trade ART, found in game.pak by resource id (the game's filename->id map is
// runtime, so a name search misses it; the pixels live at fixed ids, decoded by Assets_Texture -- 0xBEEF PNG pages):
//   - 0xfb3: the open bin heaped with drug packages (the "open bag with the drugs"), drawn on the left;
//   - 0xf94: a dealer portrait (the head), drawn on the right -- the per-dealer ethnic variant is a runtime pick, so
//            one portrait stands in (a documented default, like the dealer-ped model stand-in);
//   - 0xb3b: the drug-bag sprite sheet -- each drug's bagged product is cropped from it as the row's thumbnail.
// Nothing is hand-drawn or invented: these are the game's own textures. Which bag image pairs with which drug is a
// runtime/texture detail (like the name tints), so that one pairing is the port's own and is documented as such.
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

    // Row hit-test geometry in the PDA 1024x768 content space (below the title bar and the deal "scene" banner -- the
    // bin of drugs + the dealer's head -- the renderer draws across the top). Public so tests can aim a Touch at a
    // known row; the left half of a row buys, the right half sells.
    static constexpr float kListX = 70.f, kListW = 884.f, kRowTop = 346.f, kRowHeight = 68.f;

    // Bind the market (owned by the orchestrator so prices/inventory persist), the name resolver and the wallet.
    // drugColours (optional, may be null) points to 6 per-commodity accent colours from the real trade palette
    // (Game::loadDrugColours); a 0 entry or a null pointer means "draw the drug name neutral".
    void init(ctw::DrugMarket* market, NameFn name, MoneyFn money, SpendFn spend, EarnFn earn,
              const uint32_t* drugColours = nullptr);
    bool onLoad() override { return market_ != nullptr; }
    void onInput(const pda::Touch& t) override;
    void onRender(int width, int height) const override;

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
    const uint32_t* drugColours_ = nullptr;   // 6 per-commodity accent colours (or null); see init()
    int sel_ = 0;   // highlighted row (for keyboard/visual; touch acts on the row under the cursor)

    // The drug name colour for commodity index i: its real-palette accent (drugColours_[i]) if available, else neutral.
    // dim=true halves it for a sold-out offer row.
    uint32_t nameColour(int i, uint32_t neutral, bool dim) const;
};

}  // namespace pdatrade
