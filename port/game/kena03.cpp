// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena03::cKEN_A03, the Kenny Lee first drug-deal mission. Ground truth from the Android ARM64 libGame.so
// (cKEN_A03::Init 0x00acbc70, InitMissionText "KEN_A03" @0x477897). The mission is a multi-deal loop keyed on
// dealIndex (object +0x13cc, 0 at the first deal). This port implements the FIRST deal (dealIndex 0) end-to-end:
//   Init (0x00acbc70, verified): InitMissionText; SetWantedMultiplier(10); SetMaxWantedLevel(1);
//     SetAmbientCopPercentageMultiplier(0); SuppressContextHelp(1); clear the deal drugs from player + stash
//     (RemoveCommodityFrom{Player,Stash}Inventory 0x448/0x44a/0x44c/0x44e); AddCommodityToStashInventory(0x44e, 5,
//     0x14=20); SetStandardPrice(0x44e, 0x19=25); FreezeStockMarket(1).
//   SetupDrugDeal (0x00ace68c) -> GoToDeal: cMissionDealer::CreateDealer (0x00ace884) spawns the dealer --
//     WorldImpl::CreatePed(ePedType 7, 0) at deal-location table[0] (0x004963c0 = 211.0, 466.0, 0), heading 0;
//     cMissionDealer::SetDealerBlip (0x00ace280) AddBlip rep 4 + SetBlipSprite 0x17 + ChangeBlipStyle(9,..) and a
//     PlotGPSRoute (colour 0x4d).
//   CheckIfInCar (0x00acef24): on foot -> ArrivedAtDeal (0x00acf388); in a car -> LeaveCar (0x00acf138, objective
//     0x54c) then WhenExitsVehicle -> ArrivedAtDeal.
//   ArrivedAtDeal: reach the 8.0u (0x8000) circular area on foot -> DisplayHelp 0x164 ("Touch here to trade with
//     this dealer.") with a persistent callback -> StartTrade.
//   StartTrade (0x00acf6c0): SetActivePdaTutorial(9); PDAImpl::ActivateTradeApp(cb, 0x409, eDealerStyle 2) -- the
//     0x37 trade screen. The first deal sells commodity 0x44e (Acid), seeded into the stash in Init.
//   CheckWhetherTradingDone (0x00acf9f8): GetPlayerInventoryCommodityInfo(0x44e); when the held quantity hits 0 the
//     first deal is complete -> DoMidtro1 (0x00acfc7c).
//   MidtroFinished (0x00ad0b18): SetMaxWantedLevel(6); dealer WalkAway; dealIndex=1.
//   SECOND deal (dealIndex 1, Coke 0x452): SetupDrugDeal spawns the dealer at deal-table[1] (619.59, 436.01);
//     StartTrade (0x00acf6c0): AddTradeCommodity(0x452, qty = GetMoney>24?5:1, price 5) + ActivateTradeApp(style 1);
//     the dealer OFFERS the Coke (cDealer type-1 BUY offer -- ported in DrugMarket::addTrade). Done when the offer is
//     bought out (GetTradeCommodityInfo(0x452) qty == 0) -> DoMidtro2 (0x00acfe94).
//   EndMidtro2 (0x00ad10a0): SetWantedLevel(2) + the "get to the safehouse" objective.
//   GotoSafehouse (0x00ad25b8): PlotGPSRoute + blip to the safehouse (376.84, 22.48); reach the 40u area ->
//     EnterSafehouse -> PlayerExitingSafehouseAtEnd clears the wanted level -> CheckPlayerHasStashedTheDrugs (Coke
//     0x452 == 0) -> Passed (0x00ad2c2c): MissionFinished(true). The full mission now completes.
//
// NOT PORTED (boundaries, documented -- not faked):
//   - The two .seq cutscenes: DoMidtro1 Midtro1a.seq (security camera) and DoMidtro2 Midtro2.seq. `playSeq` is
//     kena10-local, and the hash-keyed .seq cannot be confirmed present for kena03, so they are skipped (the state
//     changes they bracket -- SetMaxWantedLevel(6), the EndMidtro2 wanted level -- are applied).
//   - Kenny's email interlude between the deals: ShowEmail / WaitForEmailToBeRead / EmailNowRead. Game::sendEmail
//     exists but the HasEmailBeenRead read-gate is not ported, so the email + UnlockTradeStatsApp(1) are skipped.
//   - The DoMidtro2 cop AMBUSH's cinematic (cMissionCop: scripted armed cop cars) is a boundary; its gameplay
//     outcome -- 2 stars and the pursuing cops -- IS ported via EndMidtro2's SetWantedLevel(2) + the wanted system.
//   - The safehouse drug-stash app (0x36): reaching the safehouse deposits the deal's Coke (clearHeld) rather than
//     the player stashing it through the stash UI -- the CheckPlayerHasStashedTheDrugs effect, UI not ported.
//   - The exact dealer model behind WorldImpl::CreatePed(7,0)/CreatePed(1,2) (chosen inside CreatePed; not traced) --
//     a generic male puppet stands in at the right spot.
//   - SetAmbientCopPercentageMultiplier(0) and SuppressContextHelp(1) (no port API). The "go to the dealer" objective
//     GXT (the GPS route + bag blip + the 0x164 prompt guide the player instead).
#include "mission.h"
#include "game.h"
#include "dealer.h"   // DrugMarket::addStock / quantityOf: the stash seed + the sell-off completion check
#include "pda.h"      // pda::kAppTrade (the 0x37 trade screen)
#include <cstdint>
#include <memory>

namespace {
constexpr int32_t fx(float v) { return (int32_t)(v * 4096.f); }

enum { kDealerBlip = 1, kSafehouseBlip = 2 };   // our blip ids (distinct), not game values

// eMission id 0x3B3 (inferred, cKEN_A03). Save slot 39 (inferred: KEN_A01=0x3B1/slot37, A02=0x3B2/slot38 series).
constexpr int kKenA03Id   = 0x3B3;
constexpr int kKenA03Slot = 39;

// Deal-location table @0x004963c0 (4 x {x,y,z} Q20.12, z=0). Deal 0 uses entry [0], deal 1 (Coke) entry [1].
const int32_t kDeal0[3] = {fx(211.0f), fx(466.0f), 0};                 // 0x000d3000, 0x001d2000 = (211.0, 466.0)
const int32_t kDeal1[3] = {0x0026b970, 0x001b4028, 0};                 // (619.59, 436.01): the Coke dealer

constexpr int kAcid              = 3;   // commodity 0x44e = Acid = drug index 3 (game.cpp market order)
constexpr int kCoke              = 5;   // commodity 0x452 = Coke = drug index 5
constexpr int kStashQty          = 5;   // AddCommodityToStashInventory(0x44e, 5, ...) -- verified in Init
constexpr int kAcidSeedPrice     = 20;  // AddCommodityToStashInventory price 0x14=20: the stash cost basis
constexpr int kAcidStandardPrice = 25;  // SetStandardPrice(0x44e, 0x19=25): Acid's pinned sell price for the deal
constexpr int kCokeOfferPrice    = 5;   // AddTradeCommodity(0x452, qty, 5): the dealer's Coke offer price
constexpr int kMaxWantedMidtro   = 6;   // MidtroFinished SetMaxWantedLevel(6)
constexpr int kForcedWanted      = 2;   // EndMidtro2 SetWantedLevel(2, false, true, true)
constexpr int kObjSafehouse      = 0x542;   // GotoSafehouse DisplayObjective

// EndMidtro2 (0x00ad10a0) -> GotoSafehouse (0x00ad25b8): the safehouse (apartment). Raw Q20.12 from the binary:
const int32_t kSafehouse[3]    = {0x00178d70, 0x000167ae, 0};   // area centre @0x47e768 = (376.84, 22.48)
const int32_t kSafehouseGps[3] = {0x00173599, 0x00018400, 0};   // PlotGPSRoute dest @0x47a040 = (371.35, 24.25)
constexpr float kSafehouseRadius = 40.0f;   // GoToApartment WhenEnters area 0x28000 = 40.0u

constexpr int   kHelpTrade        = 0x164;    // DisplayHelp "Touch here to trade with this dealer."
constexpr int   kObjLeaveCar      = 0x54c;    // LeaveCar DisplayObjective
constexpr float kDealRadius       = 8.0f;     // ArrivedAtDeal circular area 0x8000 = 8.0u
constexpr int   kDealerBagSprite  = 0x17;     // SetBlipSprite 0x17 (the same drug-bag icon as the ambient dealer)
constexpr int   kDealerBlipPalette = 9;       // ChangeBlipStyle(9,..): palette 9 -> blue (marker_tables.bin colour 4)
constexpr int   kObjFrames        = 0x20000;  // a persistent objective line (as kena10/kena02 use)
}  // namespace

// cKEN_A03: the first drug deal, reachable via the dev menu (Missions page).
class KenA03 : public Mission {
public:
    void start(Game& game) override {
        g_ = &game;
        loadText(game.dataDir, "KEN_A03");       // InitMissionText("KEN_A03")
        g_->wanted.setMultiplier(10);            // ScriptPlayer::SetWantedMultiplier(10)
        g_->wanted.setMaxLevel(1);               // SetMaxWantedLevel(1)
        // cKEN_A03::Init (verified @0x00acbc70): clear the deal drugs, seed 5 Acid at cost 20, pin Acid to 25 and
        // freeze the market. RemoveCommodityFrom{Player,Stash}Inventory clears 0x448/0x44a/0x44c/0x44e (slots 0..3);
        // AddCommodityToStashInventory(0x44e, 5, 0x14); SetStandardPrice(0x44e, 0x19); FreezeStockMarket(1).
        auto& market = g_->drugMarket();
        // RemoveCommodityFrom{Player,Stash}Inventory for 0x448/0x44a/0x44c/0x44e (indices 0..3): clear the deal drugs
        // from BOTH the held bag and the persistent stash (so a prior run's stashed deal drugs do not carry over).
        for (int i = 0; i <= kAcid; ++i) { market.clearHeld(i); market.removeStash(i, 0xFFFF); }
        market.addStock(kAcid, kStashQty, kAcidSeedPrice);      // seed 5 Acid, cost basis 20
        market.setStandardPrice(kAcid, kAcidStandardPrice);     // pin Acid's sell price to 25
        market.freezeMarket(true);                              // FreezeStockMarket(1): prices held for the deal
        setupDrugDeal();
    }
    ~KenA03() override { if (g_) cleanup(); }    // dev "Stop the mission" tears the dealer down

    int id() const override { return kKenA03Id; }

private:
    bool onFoot() const { return g_->playerCar < 0; }
    bool nearPt(const int32_t p[3], float units) const {
        const float dx = (g_->player.pos[0] - p[0]) / 4096.f, dy = (g_->player.pos[1] - p[1]) / 4096.f;
        return dx * dx + dy * dy <= units * units;
    }

    void setupDrugDeal() {   // SetupDrugDeal 0x00ace68c -> CreateDealer + SetDealerBlip + the GPS route.
        dealerUid_ = g_->peds.spawnPuppet(*g_, kDeal0, 0, 0, 4, 4);   // a male puppet at deal[0] (exact model: boundary)
        if (Pedestrians::Ped* p = g_->peds.find(dealerUid_)) {
            p->puppet.target[0] = kDeal0[0]; p->puppet.target[1] = kDeal0[1]; p->puppet.target[2] = kDeal0[2];
        }
        g_->addBlip(kDeal0, 0xFFFFFFFFu, kDealerBlip, 4);   // AddBlip rep 4
        for (RadarBlip& b : g_->blips)
            if (b.id == kDealerBlip) {
                b.sprite = kDealerBagSprite; b.palette = kDealerBlipPalette;
                b.markerColour = (uint8_t)(kDealerBlipPalette - 5); b.longRange = false;
                break;
            }
        g_->gps.plot(*g_, kDeal0, false);   // PlotGPSRoute (gps.plot default colour 0x4d)
        checkIfInCar();
    }

    void checkIfInCar() {   // CheckIfInCar 0x00acef24: on foot -> deal; in a car -> leave it first.
        if (onFoot()) { arrivedAtDeal(); return; }
        g_->showObjective(text(kObjLeaveCar), kObjFrames);               // 0x54c
        when([this] { return onFoot(); }, [this] { arrivedAtDeal(); });   // WhenExitsVehicle
    }

    void arrivedAtDeal() {   // ArrivedAtDeal 0x00acf388: reach the 8.0u area on foot -> the trade prompt.
        when([this] { return onFoot() && nearPt(kDeal0, kDealRadius); }, [this] {
            // DisplayHelp(0x164) with the persistent StartTrade callback (fires when the player taps the prompt).
            // 0x164 is an E_MAIN id (< 0x52F), so it resolves through mainText, not the mission's own text table.
            g_->hudText.displayHelp(g_->mainText(kHelpTrade), 0, true, false, [this] { startTrade(); });
        });
    }

    void startTrade() {   // StartTrade 0x00acf6c0: ActivateTradeApp(0x409, style 2) -> the 0x37 trade screen.
        g_->hudText.clearHelp();
        g_->openPda((int)pda::kAppTrade);
        // CheckWhetherTradingDone 0x00acf9f8: the first deal completes when the player's Acid (0x44e) inventory is 0.
        when([this] { return g_->drugMarket().quantityOf(kAcid) == 0; }, [this] { firstDealDone(); });
    }

    void firstDealDone() {   // the first deal is sold off -> MidtroFinished (the midtro1 cutscene is a boundary).
        g_->closePda();      // the deal ends: the trade screen closes (the original fades to the DoMidtro1 cutscene)
        g_->removeBlip(kDealerBlip);
        g_->gps.clearScripted(true);
        if (dealerUid_) { g_->peds.removePuppet(*g_, dealerUid_); dealerUid_ = 0; }   // cMissionDealer::WalkAway
        dealDone_ = true;
        g_->wanted.setMaxLevel(kMaxWantedMidtro);   // MidtroFinished (0x00ad0b18): SetMaxWantedLevel(6)
        // Not ported (boundaries): DoMidtro1 Midtro1a.seq security-camera cutscene; Kenny's email (ShowEmail /
        // WaitForEmailToBeRead -- the HasEmailBeenRead read-gate is not ported) + UnlockTradeStatsApp(1). The port
        // continues to the second deal (dealIndex 1), the next portable beat.
        setupSecondDeal();
    }

    void setupSecondDeal() {   // SetupDrugDeal 0x00ace68c (dealIndex 1): the Coke dealer at deal-table[1].
        dealerUid_ = g_->peds.spawnPuppet(*g_, kDeal1, 0, 0, 4, 4);
        if (Pedestrians::Ped* p = g_->peds.find(dealerUid_)) {
            p->puppet.target[0] = kDeal1[0]; p->puppet.target[1] = kDeal1[1]; p->puppet.target[2] = kDeal1[2];
        }
        g_->addBlip(kDeal1, 0xFFFFFFFFu, kDealerBlip, 4);
        for (RadarBlip& b : g_->blips)
            if (b.id == kDealerBlip) {
                b.sprite = kDealerBagSprite; b.palette = kDealerBlipPalette;
                b.markerColour = (uint8_t)(kDealerBlipPalette - 5); b.longRange = false;
                break;
            }
        g_->gps.plot(*g_, kDeal1, false);
        // Reach the 8.0u area on foot -> the trade prompt (same 0x164 help as the first deal).
        when([this] { return onFoot() && nearPt(kDeal1, kDealRadius); }, [this] {
            g_->hudText.displayHelp(g_->mainText(kHelpTrade), 0, true, false, [this] { startCokeTrade(); });
        });
    }

    void startCokeTrade() {   // StartTrade 0x00acf6c0 (dealIndex 1): AddTradeCommodity(0x452, qty, 5) -> trade app.
        g_->hudText.clearHelp();
        // qty = GetMoney > 24 ? 5 : 1 (0x00acf6c0: cmp w0,#0x18; csinc w20,#5,wzr,gt).
        const uint16_t qty = g_->money > 24 ? 5 : 1;
        g_->drugMarket().addTrade(kCoke, qty, kCokeOfferPrice);   // the dealer offers the Coke (type-1 BUY offer)
        g_->openPda((int)pda::kAppTrade);                         // ActivateTradeApp(0x3f9, eDealerStyle 1)
        // CheckWhetherTradingDone 0x00acf9f8: done when the dealer's Coke offer is bought out
        // (GetTradeCommodityInfo(0x452) qty == 0).
        when([this] { return g_->drugMarket().tradeQuantity(kCoke) == 0; }, [this] { secondDealDone(); });
    }

    void secondDealDone() {   // DoMidtro2 0x00acfe94: the Coke is bought -> the ambush beat + the safehouse run.
        g_->closePda();       // the deal ends: the trade closes (the original fades to the DoMidtro2 cutscene)
        g_->removeBlip(kDealerBlip);
        g_->gps.clearScripted(true);
        g_->drugMarket().clearTrades();
        if (dealerUid_) { g_->peds.removePuppet(*g_, dealerUid_); dealerUid_ = 0; }
        secondDealDone_ = true;
        driveToSafehouse();
    }

    void driveToSafehouse() {   // EndMidtro2 (0x00ad10a0) -> GotoSafehouse (0x00ad25b8).
        // EndMidtro2 forces wanted >= 2 (SetWantedLevel(2, false, true, true)); the port's wanted system then spawns
        // the pursuing cops. The scripted cMissionCop cutscene ambush (DoMidtro2) is a boundary, but its gameplay
        // outcome IS this: 2 stars and a run to the safehouse. GotoSafehouse plots the GPS + blips the safehouse.
        g_->wanted.scriptSetLevel(kForcedWanted, false, true, true);
        g_->showObjective(text(kObjSafehouse), kObjFrames);          // GotoSafehouse DisplayObjective (0x542)
        g_->addBlip(kSafehouse, 0xFFE000FFu, kSafehouseBlip, 1);     // SetNearestSafehouseBlipped
        g_->gps.plot(*g_, kSafehouseGps, false);                     // PlotGPSRoute dest @0x47a040
        when([this] { return nearPt(kSafehouse, kSafehouseRadius); }, [this] { enterSafehouse(); });
    }

    void enterSafehouse() {   // NearSafehouseAtEnd -> EnterSafehouse -> PlayerExitingSafehouseAtEnd -> CheckStashed.
        g_->removeBlip(kSafehouseBlip);
        g_->gps.clearScripted(true);
        g_->wanted.scriptSetLevel(0, false, true, true);   // PlayerExitingSafehouseAtEnd: SetWantedLevel(0)
        // CheckPlayerHasStashedTheDrugs (0x00ad2ba0, verified: GetPlayerInventoryCommodityInfo(0x452) == 0): the pass
        // needs the Coke out of the held bag. The stash UI app (0x36) is not ported, so reaching the safehouse runs
        // the deposit for the player: the held Coke moves INTO the persistent stash (RemoveCommodityFromPlayer +
        // AddCommodityToStash), rather than vanishing -- it can be withdrawn again (dev menu). The held Coke hits 0,
        // which is what the completion gate reads.
        g_->drugMarket().depositToStash(kCoke);
        passed();
    }

    void passed() {   // Passed (0x00ad2c2c) -> WorldImpl::MissionFinished(true, 0, 0).
        cleanup();
        g_->saveGame.setMissionPassed(kKenA03Slot, SaveGame::kPassed);   // slot 39 (inferred)
        g_->showWinLose(g_->mainText(0x5D), 0x5A);   // "MISSION PASSED"
        pass();
    }

    void cleanup() {
        g_->removeBlip(kDealerBlip);
        g_->gps.clearScripted(true);
        g_->drugMarket().freezeMarket(false);   // restore normal price fluctuation on leaving the mission
        g_->drugMarket().clearTrades();          // drop any lingering dealer offer
        if (dealerUid_) { g_->peds.removePuppet(*g_, dealerUid_); dealerUid_ = 0; }
    }

    Game* g_ = nullptr;
    uint32_t dealerUid_ = 0;
    bool dealDone_ = false;
    bool secondDealDone_ = false;

public:
    bool firstDealComplete() const { return dealDone_; }   // for the headless test
};

std::unique_ptr<Mission> KenA03_Create() { return std::make_unique<KenA03>(); }
