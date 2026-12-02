// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena03::cKEN_A03, the Kenny Lee first drug-deal mission. Ground truth from the Android ARM64 libGame.so
// (cKEN_A03::Init 0x00acbc70, InitMissionText "KEN_A03" @0x477897). The mission is a multi-deal loop keyed on
// dealIndex (object +0x13cc, 0 at the first deal). This port implements the FIRST deal (dealIndex 0) end-to-end:
//   Init (0x00acbc70): InitMissionText; SetWantedMultiplier(10); SetMaxWantedLevel(1);
//     SetAmbientCopPercentageMultiplier(0); seed the stash (AddCommodityToStash commodity 0x44e = Acid).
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
//
// NOT PORTED (boundaries, documented -- not faked):
//   - DoMidtro1 (0x00acfc7c) and the midtro-1 cutscene chain, the COP AMBUSH it spawns, MidtroFinished (0x00ad0b18,
//     sets dealIndex=1 + SetMaxWantedLevel(6)), the SECOND deal (Coke 0x452 via AddTradeCommodity), Kenny's email,
//     and the mission PASS + its save slot -- a larger chain (the cMidtro states + the ambush spawn) not yet traced.
//     The first deal stops at the DoMidtro1 boundary.
//   - The exact dealer model behind WorldImpl::CreatePed(7,0) (chosen inside CreatePed; not traced) -- a generic male
//     puppet stands in at the right spot.
//   - SetAmbientCopPercentageMultiplier(0) (no port API). The SetPrimaryObjective/DisplayObjective text for "go to the
//     dealer" (its GXT id is not yet confirmed; the GPS route + bag blip + the 0x164 prompt guide the player).
//   - The exact Init stash quantity (AddCommodityToStash); seeded at a plausible 5 until traced.
#include "mission.h"
#include "game.h"
#include "dealer.h"   // DrugMarket::addStock / quantityOf: the stash seed + the sell-off completion check
#include "pda.h"      // pda::kAppTrade (the 0x37 trade screen)
#include <cstdint>
#include <memory>

namespace {
constexpr int32_t fx(float v) { return (int32_t)(v * 4096.f); }

enum { kDealerBlip = 1 };   // our blip id (distinct), not a game value

// eMission id 0x3B3 (inferred, cKEN_A03). The save slot is pending (the mission pass is not ported yet).
constexpr int kKenA03Id = 0x3B3;

// Deal-location table @0x004963c0 (4 x {x,y,z} Q20.12, z=0); the first deal uses entry [0].
const int32_t kDeal0[3] = {fx(211.0f), fx(466.0f), 0};

constexpr int kAcid          = 3;     // commodity 0x44e = Acid = drug index 3 (game.cpp market order)
constexpr int kStashQty      = 5;     // AddCommodityToStash seed (exact qty pending)
constexpr int kAcidSeedPrice = 190;   // Acid standard price (game.cpp): the stash cost basis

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
        g_->drugMarket().addStock(kAcid, kStashQty, kAcidSeedPrice);   // AddCommodityToStash commodity 0x44e (Acid)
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

    void firstDealDone() {   // DoMidtro1 0x00acfc7c boundary (see header): the first deal is sold off.
        g_->removeBlip(kDealerBlip);
        g_->gps.clearScripted(true);
        dealDone_ = true;
        // The mission stops here rather than fake the midtro cutscene + cop ambush + the second deal + the pass.
    }

    void cleanup() {
        g_->removeBlip(kDealerBlip);
        g_->gps.clearScripted(true);
        if (dealerUid_) { g_->peds.removePuppet(*g_, dealerUid_); dealerUid_ = 0; }
    }

    Game* g_ = nullptr;
    uint32_t dealerUid_ = 0;
    bool dealDone_ = false;

public:
    bool firstDealComplete() const { return dealDone_; }   // for the headless test
};

std::unique_ptr<Mission> KenA03_Create() { return std::make_unique<KenA03>(); }
