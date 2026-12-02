// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class Game;

// The street drug dealers' map presence. cAmbDealerHandler::Init (0x924034) seeds 81 static dealers from the position
// table at 0x488504 (extracted to dealer_tables.bin: 81 x {x,y,z} Q20.12 int32, z = 0). This loads those positions and
// shows one radar blip per dealer. The dealers' stock and the buy-from-dealer interaction (GetStockForDealer 0x922cf0,
// cTradeManager) are a separate, larger subsystem and are not ported here -- this is the map presence only.
class DealerMap {
public:
    bool load(const std::string& dataDir);          // reads dataDir/dealer_tables.bin
    bool load(const std::vector<uint8_t>& bytes);   // for tests (synthetic bytes)
    int count() const { return static_cast<int>(dealers_.size()); }
    const int32_t* position(int i) const { return dealers_[i].pos; }

    // Add (on) or remove (off) a radar blip for every dealer. Idempotent. Blip ids are a private range so they never
    // collide with mission or plugin blips. This is a DEV "reveal all" of all 81 dealers. The faithful gating in
    // cDealerInfo::Blip (0x923b5c) shows a dealer only when it has been discovered (SaveGameImpl::DealerFound, a
    // per-dealer found byte at save+0x7e6+id) OR a PDA dealer-tip matches it, and hides all of them while a mission is
    // active. Not ported: the per-dealer found-flag save array and the dealer-tip system are absent, so there is no
    // discovery state to gate on yet -- hence the dev reveal.
    void showBlips(Game& game, bool on);
    bool blipped() const { return blipped_; }

    // Base id for dealer blips (id = kBlipBase + dealer index); above mission blip ids, below Game::kPluginBlips.
    static constexpr int kBlipBase = 0x5D000;
    // The dealer blip colour (ARGB, 0xRRGGBBAA): a drug-trade purple so dealers read as their own category.
    static constexpr uint32_t kBlipColour = 0xB040E0FFu;

private:
    struct Dealer { int32_t pos[3]; };
    std::vector<Dealer> dealers_;
    bool blipped_ = false;
};
