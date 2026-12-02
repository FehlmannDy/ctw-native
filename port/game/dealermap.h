// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class Game;

// The street drug dealers' map presence. cAmbDealerHandler seeds 81 static dealers from the position table at
// 0x488504 (extracted to dealer_tables.bin: 81 x {x,y,z} Q20.12 int32, z = 0). The game does NOT show them all: a
// dealer you have not met stays hidden until you come near it (a proximity dot on the minimap), and once you have
// dealt with it (discovered) it becomes a permanent contact drawn with the drug-bag icon on the full map. This
// mirrors cDealerInfo::Blip (0x923b5c): shown when SaveGameImpl::DealerFound(id) is set, and hidden during missions.
// The per-dealer stock and the buy-from-dealer trade (GetStockForDealer 0x922cf0, cTradeManager) are a separate,
// larger subsystem and are not ported here -- this is the map presence + discovery only.
class DealerMap {
public:
    bool load(const std::string& dataDir);          // reads dataDir/dealer_tables.bin
    bool load(const std::vector<uint8_t>& bytes);   // for tests (synthetic bytes)
    int count() const { return static_cast<int>(dealers_.size()); }
    const int32_t* position(int i) const { return dealers_[i].pos; }

    // Per-frame update: a proximity dot for each nearby undiscovered dealer, the bag icon for each discovered one,
    // and no blip for the rest. All dealer blips are suppressed while a mission is active (cDealerInfo::Blip's
    // WorldImpl::IsMissionActive gate). Idempotent per dealer (only re-blips on a state change).
    void tick(Game& game);

    // Mark dealer i discovered (SaveGameImpl::DealerFound(i, true)): it becomes the permanent bag-icon contact. The
    // port keeps the found flags here because the save-script found-byte array is not ported.
    void discover(int i);
    bool found(int i) const { return i >= 0 && i < count() && dealers_[i].found; }
    int discoveredCount() const;

    // Dev: mark every dealer discovered (reveal all bag icons) / clear. Idempotent.
    void revealAll(bool on);

    static constexpr int kBlipBase = 0x5D000;      // blip id = kBlipBase + dealer index
    static constexpr uint32_t kBlipColour = 0xFFFFFFFFu;   // rgba unused: the radar colours blips by sprite/palette
    // Sprites (both AddBlip representation 4, ChangeBlipStyle style 9, default palette):
    //   nearby undiscovered  -> cAmbDealer::SetBlip, Marker sprite 0x13 = 19 (the "dot" the player sees when close)
    //   discovered contact   -> cDealerInfo::Blip found-no-tip path, SetBlipSprite 0x17 = 23 (the drug-bag icon)
    static constexpr int kDotSprite = 0x13;   // 19
    static constexpr int kBagSprite = 0x17;   // 23
    static constexpr int kBlipPalette = 9;    // ChangeBlipStyle(9,...): palette 9 -> marker colour 4 = blue (16,144,208)

private:
    struct Dealer {
        int32_t pos[3] = {0, 0, 0};
        bool found = false;          // discovered -> permanent bag contact
        int8_t blipState = 0;        // 0 none, 1 proximity dot, 2 bag icon (to avoid re-blipping every frame)
    };
    void setBlip(Game& game, int i, int8_t state);   // apply blipState transition

    std::vector<Dealer> dealers_;
    // The reveal box: cAmbDealerHandler's cPositionList radius 0x3EFEE Q12 = 62.9956 world units, tested as a
    // per-axis (Chebyshev) box on x/y (|dx| < R AND |dy| < R). Within it the game spawns the dealer ped and shows
    // its blip (the "dot"). Not ported: the ambient dealer PED itself (cAmbDealer::Create) and its 20.0u anti-pop-in
    // defer -- we show the dot directly from the position table instead, which is the visible effect.
    static constexpr float kProximityRadius = 62.9956f;
};
