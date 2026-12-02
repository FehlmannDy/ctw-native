// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The street dealers' map presence + discovery. See dealermap.h. Loads the extracted dealer position table
// (dealer_tables.bin: magic "CTWDLR01" + 81 x {x,y,z} Q20.12 int32) and, per frame, shows a blue proximity dot for a
// nearby undiscovered dealer and the drug-bag icon for a discovered (dealt-with) one.
#include "dealermap.h"
#include "game.h"
#include "pda.h"
#include "os/datafile.h"
#include <cstring>

bool DealerMap::load(const std::string& dataDir) {
    std::vector<uint8_t> bytes;
    return Data_ReadAll(dataDir + "/dealer_tables.bin", bytes) && load(bytes);
}

void DealerMap::setBlip(Game& game, int i, int8_t state) {
    const int id = kBlipBase + i;
    game.removeBlip(id);
    Dealer& d = dealers_[i];
    // Both the nearby dot and the discovered bag are AddBlip representation 4, then ChangeBlipStyle(palette 9, ...)
    // -- palette 9 maps (marker_tables.bin) to colour 4 = (16,144,208), the blue the player sees. They differ only
    // in the sprite: 19 (nearby, undiscovered) vs 23 (the discovered drug-bag contact). (cAmbDealer::SetBlip /
    // cDealerInfo::Blip found-no-tip; the first ChangeBlipStyle arg is the palette, as in kena01/cutscene.)
    if (state != 0) {
        game.addBlip(d.pos, kBlipColour, id, 4);   // representation 4: radar + top screen
        const int sprite = (state == 1) ? kDotSprite : kBagSprite;
        for (RadarBlip& b : game.blips)
            if (b.id == id) {
                b.sprite = (int16_t)sprite;
                b.palette = (uint8_t)kBlipPalette;         // 9 -> blue
                b.markerColour = (uint8_t)(kBlipPalette - 5);
                b.longRange = (state == 2);                // discovered contact kept at the radar edge when far
                break;
            }
    }
    d.blipState = state;
}

void DealerMap::tick(Game& game) {
    if (dealers_.empty())
        return;
    // cDealerInfo::Blip hides every dealer while a mission is active.
    const bool missionActive = game.mission != nullptr;
    const int32_t* p = game.player.pos;
    for (int i = 0; i < count(); ++i) {
        Dealer& d = dealers_[i];
        int8_t want = 0;
        if (!missionActive) {
            if (d.found) {
                want = 2;                               // discovered -> permanent bag icon
            } else {
                // cPositionList box test: nearby when |dx| and |dy| are both under the radius (Chebyshev, x/y only).
                const float dx = (d.pos[0] - p[0]) / 4096.f, dy = (d.pos[1] - p[1]) / 4096.f;
                if (dx > -kProximityRadius && dx < kProximityRadius &&
                    dy > -kProximityRadius && dy < kProximityRadius)
                    want = 1;                           // nearby -> proximity dot
            }
        }
        if (want != d.blipState)
            setBlip(game, i, want);
    }
    updateDealerPeds(game, missionActive);
    updateTalkPrompt(game, missionActive);
}

// cAmbDealer::Create: the game spawns a standing dealer ped for each dealer whose position is inside the 62.9956u
// reveal box (the same box that shows the proximity dot). The port mirrors the visible effect -- a person stands at
// the dealer's spot as you approach -- by spawning one puppet per in-range dealer and removing it when the dealer
// leaves the box (or a mission starts, which suppresses ambient dealers exactly like their blips). Spawning happens
// at up to 63u, far enough that the ped is already in place before the player reaches it. The exact per-dealer model
// (cAmbDealer ethnicity/style, not statically recoverable) is a boundary: a generic male puppet stands in, the same
// stand-in the mission dealers use.
void DealerMap::updateDealerPeds(Game& game, bool missionActive) {
    const int32_t* p = game.player.pos;
    for (Dealer& d : dealers_) {
        bool inRange = false;
        if (!missionActive) {
            const float dx = (d.pos[0] - p[0]) / 4096.f, dy = (d.pos[1] - p[1]) / 4096.f;
            inRange = dx > -kProximityRadius && dx < kProximityRadius &&
                      dy > -kProximityRadius && dy < kProximityRadius;
        }
        if (inRange && d.pedUid == 0) {
            d.pedUid = game.peds.spawnPuppet(game, d.pos, 0, 0, 4, 4);   // generic male stand-in (model is a boundary)
        } else if (!inRange && d.pedUid != 0) {
            game.peds.removePuppet(game, d.pedUid);
            d.pedUid = 0;
        }
    }
}

// cAmbDealer::PrintTrade / DoTrade: when the player is near an undiscovered dealer ON FOOT, show the trade prompt
// (DisplayHelp 0x164). Tapping it fires the help callback = DoTrade: the dealer is marked found (its blue dot turns
// into the permanent bag contact) and the trade screen opens. The dealer must be approached on foot (PrintTrade
// bails when Ped::GetVehicle(player) is valid) and no mission / PDA may be up. Hysteresis: prompt at 5.0u, drop at
// 6.0u. Not ported: cStockMarket::GetStockForDealer (this dealer's own buy stock) -- the trade opens on the shared
// standard market, the same screen the dev "Open drug trade" uses.
void DealerMap::updateTalkPrompt(Game& game, bool missionActive) {
    const bool canTalk = !missionActive && game.playerCar == -1 && !game.pdaOpen_;
    const int32_t* p = game.player.pos;
    int near = -1;
    if (canTalk) {
        // keep the current target until the player leaves its 6.0u ring; otherwise pick the nearest within 5.0u
        float best = (talkTarget_ >= 0 ? kTalkLeave : kTalkEnter);
        best *= best;
        for (int i = 0; i < count(); ++i) {
            if (dealers_[i].found) continue;
            const float dx = (dealers_[i].pos[0] - p[0]) / 4096.f, dy = (dealers_[i].pos[1] - p[1]) / 4096.f;
            const float d2 = dx * dx + dy * dy;
            const float gate = (i == talkTarget_) ? kTalkLeave * kTalkLeave : kTalkEnter * kTalkEnter;
            if (d2 < gate && d2 < best) { best = d2; near = i; }
        }
    }
    if (near >= 0) {
        talkTarget_ = near;
        // DisplayHelp(0x164) with the DoTrade callback; re-issued each frame keeps it on screen (it just refreshes).
        game.hudText.displayHelp(game.mainText(kTalkHelpText), 0, true, false, [this, &game, near] {
            discover(near);                           // WorldImpl::DealerFound(id, true): dot -> permanent bag
            game.openPda((int)pda::kAppTrade);        // PDAImpl::ActivateTradeApp (the 0x37 trade screen)
        });
    } else if (talkTarget_ >= 0) {
        talkTarget_ = -1;
        game.hudText.clearHelp();                     // left the dealer: drop the prompt
    }
}

