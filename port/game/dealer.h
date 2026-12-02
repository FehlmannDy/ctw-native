#ifndef CTW_GAME_DEALER_H
#define CTW_GAME_DEALER_H

// The drug-dealing economy: the fluctuating drug market (cStockMarket) and the
// buy/sell transaction core of the dealer trade (cTradeManager::DoTrade) that
// moves the player's money and the commodity inventory (cInventory).
//
// Ported routine-by-routine against the original Android ARM64 libGame.so.
// Addresses and numeric constants are cited from that binary; no price table or
// drug name is baked in. A drug's name is a GXT text id (cCommodity text tag),
// injected by the caller at run time -- never transcribed here. The per-tier
// price bands and random-walk deltas below are the market *algorithm* constants
// read from the binary (cStockMarket::Update 0x00cf009c and the delta table at
// 0x004ae1f0); the standard/base prices themselves are injected per commodity.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace ctw {

// RandomInt(lo, hi) as the game provides it (_Z9RandomIntii): a value in the
// inclusive range [lo, hi]. Injected so price moves are deterministic in tests.
using RandomIntFn = std::function<int(int lo, int hi)>;

// The player's wallet. The port binds this to Game::money / Game::giveMoney /
// Game::takeMoney (cPlayer::GiveMoney 0x..395d0 / cPlayer::TakeMoney 0x..38b70);
// tests supply a fake. The economy never duplicates the money storage.
struct IWallet {
    virtual ~IWallet() = default;
    virtual int32_t money() const = 0;
    virtual void giveMoney(uint32_t amount) = 0;   // sale proceeds (credit)
    virtual void takeMoney(uint32_t amount) = 0;    // purchase cost (debit)
};

// A commodity's price tier. cStockMarket stores a per-commodity "type" (0,1,2)
// that selects the price band the fluctuating standard price is kept within and
// the random-walk delta range applied each market tick.
enum class DrugTier : uint8_t { Cheap = 0, Mid = 1, Expensive = 2 };

// Verified band + per-tick delta for each tier.
//   Cheap     price [8,100],   delta [-2, 2]
//   Mid       price [150,500], delta [-5,15]
//   Expensive price [600,1000],delta [-1,25]
// Bands from cStockMarket::Update's accept test (e.g. tier 0: sub p,#0x65 /
// cmn #0x5d -> [101-93,101-1]); deltas from the table at 0x004ae1f0
// (hi = {2,15,25} @+0, lo = {-2,-5,-1} @+0xc), applied as RandomInt(lo,hi).
struct TierRule {
    int priceMin;
    int priceMax;
    int deltaMin;
    int deltaMax;
};

// One tradable drug on the market. textTagId is the GXT id of the drug's name,
// injected (never baked). standardPrice is the current fluctuating market price;
// basePrice is the value restored by cStockMarket::FinishedDeal's reset.
struct Commodity {
    uint16_t textTagId = 0;
    DrugTier tier = DrugTier::Cheap;
    int standardPrice = 0;
    int basePrice = 0;
};

// The player's held drugs. cInventory keeps, per commodity slot, the quantity
// held and the accumulated price paid (cost basis). AddCommodity (0x00877f30)
// caps a single slot id at 10 and the global unit count at 200 (0xc8).
struct InventorySlot {
    uint16_t quantity = 0;
    uint32_t totalPaid = 0;
};

// A dealer's BUY offer (cOffer, eOfferType==1: the dealer offers to sell this commodity to the player at a fixed
// price, with a limited quantity). cTradeManager::AddTrade (0x008c4508) only ever creates type-1 offers; the port
// models just that side (the mission dealer's stock), since the SELL side -- the player selling their own inventory
// -- already runs through DrugMarket::sell at the market price. Mirrors cOffer's price(+0)/qty(+2)/itemIndex(+0x10).
struct TradeOffer {
    int idx = 0;          // commodity index (cOffer itemIndex): which drug the dealer is offering
    uint16_t quantity = 0;// units still on offer; each buy decrements this (the mission completion gate hits 0)
    int price = 0;        // the fixed unit price the player pays (cOffer +0)
};

class DrugMarket {
public:
    // cInventory::AddCommodity limits: ids 0..10, and the total units held
    // across all slots may not exceed 200.
    static constexpr int kMaxCommodities = 11;      // id <= 10 (0x00877f34)
    static constexpr int kInventoryUnitCap = 200;   // 0xc8 (0x00877f4c)

    DrugMarket();

    const TierRule& rule(DrugTier t) const { return rules_[static_cast<int>(t)]; }

    // cStockMarket::AddCommodityItems (0x00cefe64): register a drug with its GXT
    // name id, tier and current standard price (from PDAImpl::GetStandardPrice at
    // run time). basePrice is seeded to the standard price (the reset target).
    // Returns the slot index, or -1 if the market is full.
    int addCommodity(uint16_t textTagId, DrugTier tier, int standardPrice);

    int commodityCount() const { return static_cast<int>(market_.size()); }
    const Commodity& commodity(int idx) const { return market_[idx]; }

    // cStockMarket::Update (0x00cf009c) price fluctuation: run one market pass.
    // A 1-in-101 roll (RandomInt(0,100)==0) instead nudges EVERY commodity by a
    // small RandomInt(-5,5); otherwise each commodity has a 1-in-11 chance to tick
    // (RandomInt(0,10)==0) with a tier-sized delta RandomInt(deltaMin,deltaMax).
    // Either way a new price is kept only if it stays within the tier band.
    // The scheduling of this pass is a self-rearming script-process timer: 60 ticks
    // once WorldImpl::AreDealersUnlocked, 90 while locked (Game drives it every 60
    // frames; the unlock gate / 90-tick locked period are NOT ported -- see header).
    void updatePrices(const RandomIntFn& rnd);

    // cStockMarket::FinishedDeal (0x00923854) price reset: after a deal, restore
    // each commodity's standard price to its basePrice if that base is within the
    // tier band (else leave it). Returns nothing; stats/trophy side effects and
    // the buy-in bust event are separate (see bustUpperBound / header).
    void resetStandardPrices();

    // cTradeManager::DoTrade buy branch (0x008c3888 TakeMoney) + cInventory::
    // AddCommodity. Cost = unitPrice * quantity. Fails (no money moved, no
    // inventory change) if idx invalid, quantity 0, the slot id is out of range,
    // the global unit cap would be exceeded, or the wallet can't afford the cost.
    bool buy(IWallet& wallet, int idx, uint16_t quantity, int unitPrice);

    // cTradeManager::DoTrade sell branch (0x008c3908 GiveMoney). Sells up to the
    // quantity held (the surplus is ignored, mirroring the clamped decrement at
    // 0x008c3860). Credits unitPrice * soldQuantity. Returns the quantity sold.
    uint16_t sell(IWallet& wallet, int idx, uint16_t quantity, int unitPrice);

    // cInventory::AddCommodity (0x00877f30) with no wallet debit: the script's AddCommodityToStash, used to seed a
    // mission's starting drugs (e.g. cKEN_A03::Init stocks the player with Acid to deal). Same id/unit caps as buy;
    // adds quantity to the slot with a unitPrice cost basis. Returns false (nothing added) if the caps would break.
    bool addStock(int idx, uint16_t quantity, int unitPrice);

    // WorldImpl::FreezeStockMarket (0x00d4a3d0): while frozen, updatePrices is a no-op so a mission can pin prices
    // (cKEN_A03::Init freezes the market after setting the Acid price). Unfreeze (false) restores normal fluctuation.
    void freezeMarket(bool frozen) { frozen_ = frozen; }
    bool marketFrozen() const { return frozen_; }

    // PDAImpl::SetStandardPrice (0x00d46f80): pin a commodity's current price. The setter does not band-clamp (the
    // mission can push a price outside the tier band, e.g. cKEN_A03 sets Acid to 25, below the Mid band); the trade
    // screen reads this standardPrice directly.
    void setStandardPrice(int idx, int price);

    // PDAImpl::RemoveCommodityFrom{Player,Stash}Inventory: empty a held slot (cKEN_A03::Init clears the deal drugs
    // before seeding the Acid stash). No wallet effect; adjusts the held total.
    void clearHeld(int idx);

    // --- Dealer BUY offers (cDealer type-1 list; the mission dealer's stock the player buys from) ---------------
    // PDAImpl::AddTradeCommodity -> cTradeManager::AddTrade (0x008c4508) -> cDealer::AddOffer(type 1): offer the
    // commodity at `price`; a repeat call for the same commodity ACCUMULATES the quantity and updates the price
    // (AddOffer: qty += , price = ). Returns false only for an out-of-range idx.
    bool addTrade(int idx, uint16_t quantity, int price);

    // PDAImpl::GetTradeCommodityInfo -> cTradeManager::GetTrade (0x008c4648): the dealer's current offer for the
    // commodity. Writes the remaining quantity / unit price (0 when there is no offer) and returns whether one
    // exists. The mission gate compares the quantity against 0.
    bool getTrade(int idx, uint16_t* quantity, int* price) const;
    uint16_t tradeQuantity(int idx) const;   // just the remaining offered quantity (GetTrade outA)

    // PDAImpl::ClearAllTrades -> cTradeManager::ClearTrades (0x008c347c): drop every offer (zeroes the qtys).
    void clearTrades();

    // Any offer still has stock -> the trade screen is in dealer-offer (buy-from-dealer) mode rather than the free
    // market. Drives the trade app's render/input mode.
    bool hasActiveOffers() const;
    const std::vector<TradeOffer>& tradeOffers() const { return offers_; }

    // Buy ONE unit of the dealer's offer for the commodity (cTradeManager::DoTrade type-1 buy path, qty 1 per tap):
    // TakeMoney(price) + inventory += 1 (DrugMarket::buy), then clamped-decrement the offer quantity. Returns false
    // (nothing bought, offer unchanged) if there is no offer/stock or the buy fails (no money / unit cap).
    bool buyOffer(IWallet& wallet, int idx);

    // Held quantity / total units, for the trade UI and tests.
    uint16_t quantityOf(int idx) const;
    uint16_t heldTotal() const { return heldTotal_; }

    // The player's average purchase price per held unit (cost basis / quantity), as cTradeApp::SetProfitLoss reads
    // from ccTradeInventory slot +0xa. 0 when nothing is held. The trade screen compares this against the current
    // sell price to mark a commodity as a profit or a loss to sell.
    int averagePaid(int idx) const;

    // --- The safehouse drug stash ("les planques": cTradeManager's SEPARATE stash ccTradeInventory) --------------
    // cTradeManager keeps two inventories: the player's held bag (modelled by inventory_ above) and a persistent
    // stash the player deposits drugs into at a safehouse and withdraws later (GetStashInventory @0x008c3500 returns
    // the stash object; GetPlayerInventory @0x008c26fc the held one). A stash slot stores a quantity (+8) and a
    // running weighted-AVERAGE unit price (+0xa) -- not a cost-basis sum like the held bag -- exactly as
    // cTradeManager::AddStashInventory (0x008c50a0) and RemoveStashInventory (0x008c52e0) maintain them. The stash
    // has one slot per trade commodity (the cTradeItem table @0x010803dc is 6 entries, stride 0xc).
    static constexpr int kStashSlots = 6;   // the 6 cTradeItem commodity slots

    // Not ported: the stash's weighted storage CAPACITY (ccTradeInventory GetCurrStorage +0x60 / GetMaxStorage +0x62;
    // PDAImpl::Get/SetStashCommodityCapacity 0x008b0f7c/0x008b0f50 -> ccTradeInventory::Get/SetMaxStorage). Each
    // add/remove adjusts currStorage by the commodity's per-unit storage weight (cTradeItem +6), but that weight
    // table is runtime .bss data (0x010803dc is not file-backed; cTradeManager::Init 0x008c3188 does not fill it), so
    // it cannot be sourced faithfully -- and no ported caller reads currStorage/maxStorage (the stash UI app 0x36 and
    // cTradeManager::Save/LoadInventory are absent). The quantity/average-price slot arithmetic below is independent
    // of the capacity and is ported in full; a stand-in weight is not invented.

    // PDAImpl::AddCommodityToStashInventory (0x008b1190) -> cTradeManager::AddStashInventory (0x008c50a0): add
    // `quantity` units of commodity `idx` to the stash at unit price `price`. The slot's average becomes
    // (oldQty*oldAvg + price*quantity) / (oldQty+quantity), unsigned-truncated (udiv @0x8c51cc), and the quantity
    // accumulates. quantity 0 is a no-op (0x8c5118 cbz). Returns false only for an out-of-range idx.
    bool addStash(int idx, uint16_t quantity, int price);

    // PDAImpl::RemoveCommodityFromStashInventory (0x008b119c) -> cTradeManager::RemoveStashInventory (0x008c52e0):
    // remove up to `quantity` units from stash slot `idx`. Clamped (0x8c5428 subs/b.ls, unsigned <=): if
    // quantity >= held, the slot is emptied (both quantity and average set to 0); otherwise the quantity is
    // decremented and the average price is left unchanged. Returns the quantity actually removed.
    uint16_t removeStash(int idx, uint16_t quantity);

    // PDAImpl::GetStashInventoryCommodityInfo (0x008b11a8) -> cTradeManager::GetStashInventory(id,q,p) (0x008c554c):
    // the stash's held quantity / unit price for commodity `idx`. NOTE the original stash getter is buggy: it loads
    // the slot's +8 (quantity) for BOTH out-params (0x8c567c and 0x8c5688 both read [slot+8]), whereas the player
    // getter correctly reads +8 then +0xa (0x8c505c/0x8c5068). The copy-paste bug is preserved: *price returns the
    // quantity, not the average. Returns whether the slot matched. Either out-param may be null.
    bool getStashInfo(int idx, uint16_t* quantity, uint16_t* price) const;

    uint16_t stashQuantityOf(int idx) const;    // just the stashed quantity (GetStashInventory outA)
    uint16_t stashAveragePaid(int idx) const;   // the stash slot's stored average unit price (+0xa)
    uint16_t stashTotal() const;                 // total units across all stash slots

    // Deposit the player's ENTIRE held slot `idx` into the stash (the safehouse "stash the drugs" action; the stash
    // UI app 0x36 is unported, so a deposit moves the whole slot at once). This is the pair the stash screen runs:
    // RemoveCommodityFromPlayerInventory(idx) (clearHeld) + AddCommodityToStashInventory(idx, held, averagePaid).
    // Returns the quantity deposited (0 if the slot was empty). No money moves.
    uint16_t depositToStash(int idx);

    // Withdraw the player's ENTIRE stashed slot `idx` back into the held bag:
    // RemoveCommodityFromStashInventory(idx) + AddCommodityToPlayerInventory(idx, stashed, avg). The held side goes
    // through the cInventory add (addStock), so the bag's 200-unit cap applies: if the bag cannot take the units the
    // withdraw is refused and nothing moves (no partial transfer, the stash is left intact). Returns the quantity
    // withdrawn (0 if the stash slot is empty or the bag is full). No money moves.
    uint16_t withdrawFromStash(int idx);

    // cStockMarket::FinishedDeal buy-in ("bust") odds (0x009239b0): given the
    // total standard value of the drugs sold in a deal, the inclusive upper bound
    // N for RandomInt(0,N); the bust fires when the roll is 0. Higher value drugs
    // raise the chance: value<100 -> 50, 100..499 -> 25, >=500 -> 3. The actual
    // wanted-level / HUD objective it triggers is a cross-file hook (not ported).
    static int bustUpperBound(int dealValue);

private:
    friend struct DrugMarketTestAccess;

    bool inBand(DrugTier t, int price) const {
        const TierRule& r = rule(t);
        return price >= r.priceMin && price <= r.priceMax;
    }

    TierRule rules_[3];
    std::vector<Commodity> market_;
    InventorySlot inventory_[kMaxCommodities];
    uint16_t heldTotal_ = 0;
    bool frozen_ = false;             // WorldImpl::FreezeStockMarket: updatePrices skips while set
    std::vector<TradeOffer> offers_;  // the dealer's type-1 BUY offers (cDealer type-1 list)

    // ccTradeInventory stash slot: quantity (+8) and the running weighted-average unit price (+0xa).
    struct StashSlot { uint16_t quantity = 0; uint16_t avgPrice = 0; };
    StashSlot stash_[kStashSlots];    // cTradeManager's stash inventory (one slot per trade commodity)
};

} // namespace ctw

#endif // CTW_GAME_DEALER_H
