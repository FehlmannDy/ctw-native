// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The street dealers' map presence + discovery. See dealermap.h. Loads the extracted dealer position table
// (dealer_tables.bin: magic "CTWDLR01" + 81 x {x,y,z} Q20.12 int32) and, per frame, shows a blue proximity dot for a
// nearby undiscovered dealer and the drug-bag icon for a discovered (dealt-with) one.
#include "dealermap.h"
#include "game.h"
#include "os/datafile.h"
#include <cstring>

bool DealerMap::load(const std::string& dataDir) {
    std::vector<uint8_t> bytes;
    return Data_ReadAll(dataDir + "/dealer_tables.bin", bytes) && load(bytes);
}

bool DealerMap::load(const std::vector<uint8_t>& bytes) {
    dealers_.clear();
    if (bytes.size() < 8 || std::memcmp(bytes.data(), "CTWDLR01", 8) != 0)
        return false;
    const size_t body = bytes.size() - 8;
    if (body % 12 != 0)
        return false;                       // each record is three int32 {x, y, z}
    const int n = static_cast<int>(body / 12);
    dealers_.reserve(n);
    for (int i = 0; i < n; ++i) {
        Dealer d{};
        std::memcpy(d.pos, bytes.data() + 8 + i * 12, 12);   // little-endian int32 triple, as stored
        dealers_.push_back(d);
    }
    return true;
}

int DealerMap::discoveredCount() const {
    int c = 0;
    for (const Dealer& d : dealers_) c += d.found ? 1 : 0;
    return c;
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
}

void DealerMap::discover(int i) {
    if (i >= 0 && i < count())
        dealers_[i].found = true;   // tick() swaps its proximity dot for the bag icon next frame
}

void DealerMap::revealAll(bool on) {
    for (Dealer& d : dealers_)
        d.found = on;               // tick() applies the blip change; dev reveal/clear of all bag icons
}
