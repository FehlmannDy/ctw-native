// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The street dealers' map presence. See dealermap.h. Loads the extracted dealer position table
// (dealer_tables.bin: magic "CTWDLR01" + 81 x {x,y,z} Q20.12 int32) and adds one radar blip per dealer.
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

void DealerMap::showBlips(Game& game, bool on) {
    if (on == blipped_)
        return;
    blipped_ = on;
    for (int i = 0; i < count(); ++i) {
        const int id = kBlipBase + i;
        if (on) {
            // cDealerInfo::Blip (0x923b5c) found-generic path: HUDImpl::AddBlip(pos, eMarkerRepresentation 4) +
            // SetBlipSprite 0x17 (23) + SetSpritePalette 5, ChangeBlipStyle(style 9, eBlipStyle 1, scale 1.0).
            game.addBlip(dealers_[i].pos, kBlipColour, id, 4);   // representation 4: radar only
            for (RadarBlip& b : game.blips)
                if (b.id == id) { b.sprite = 23; b.palette = 5; b.longRange = false; break; }
        } else {
            game.removeBlip(id);
        }
    }
}
