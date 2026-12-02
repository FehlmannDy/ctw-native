// The drug-dealing economy. See dealer.h for the data model and the binary
// addresses each routine is matched against. Constants are cited inline; no
// drug name (a GXT text id) and no price table are baked in.

#include "dealer.h"

namespace ctw {

DrugMarket::DrugMarket() {
    // Verified tier bands and random-walk deltas (cStockMarket::Update 0x00cf009c
    // accept tests + delta table 0x004ae1f0). {priceMin, priceMax, deltaMin, deltaMax}
    rules_[static_cast<int>(DrugTier::Cheap)]     = {   8,  100, -2,  2 };
    rules_[static_cast<int>(DrugTier::Mid)]       = { 150,  500, -5, 15 };
    rules_[static_cast<int>(DrugTier::Expensive)] = { 600, 1000, -1, 25 };
}

// cStockMarket::AddCommodityItems (0x00cefe64)
int DrugMarket::addCommodity(uint16_t textTagId, DrugTier tier, int standardPrice) {
    if (static_cast<int>(market_.size()) >= kMaxCommodities)
        return -1;
    Commodity c;
    c.textTagId = textTagId;
    c.tier = tier;
    c.standardPrice = standardPrice;
    c.basePrice = standardPrice;   // the reset target backed up at +0x160
    market_.push_back(c);
    return static_cast<int>(market_.size()) - 1;
}

// cStockMarket::Update (0x00cf009c) -- one price-fluctuation pass.
// PDAImpl::SetStandardPrice (0x00d46f80): pin a commodity's current price. No band clamp -- the script may set a
// price outside the tier band (cKEN_A03 sets Acid to 25, below the Mid 150..500 band).
void DrugMarket::setStandardPrice(int idx, int price) {
    if (idx < 0 || idx >= static_cast<int>(market_.size()))
        return;
    market_[idx].standardPrice = price;
}

// PDAImpl::RemoveCommodityFrom{Player,Stash}Inventory: empty a held slot; no money moves.
void DrugMarket::clearHeld(int idx) {
    if (idx < 0 || idx >= kMaxCommodities)
        return;
    heldTotal_ = static_cast<uint16_t>(heldTotal_ - inventory_[idx].quantity);
    inventory_[idx].quantity = 0;
    inventory_[idx].totalPaid = 0;
}

void DrugMarket::updatePrices(const RandomIntFn& rnd) {
    if (frozen_)                 // WorldImpl::FreezeStockMarket(1): prices are pinned; skip the fluctuation pass.
        return;
    // cStockMarket::Update price walk. Once per market tick a 1-in-101 roll (0xcf02c4: RandomInt(0,100)==0) does a
    // GLOBAL small walk -- every commodity is nudged by RandomInt(-5,5) (0xcf043c); otherwise (the common case) each
    // commodity independently has a 1-in-11 chance (0xcf0328: RandomInt(0,10)==0) of a tier-sized step
    // RandomInt(deltaMin,deltaMax) (0xcf0350). Either branch keeps a new price only if it stays within the tier band.
    if (rnd(0, 100) == 0) {                             // 0xcf02c4: the global small-walk tick
        for (Commodity& c : market_) {
            int candidate = c.standardPrice + rnd(-5, 5);   // 0xcf043c: RandomInt(-5,5) on every commodity
            if (inBand(c.tier, candidate))
                c.standardPrice = candidate;
        }
        return;
    }
    for (Commodity& c : market_) {
        if (rnd(0, 10) != 0)                            // 0xcf0328: per-commodity 1-in-11 gate
            continue;
        const TierRule& r = rule(c.tier);
        int delta = rnd(r.deltaMin, r.deltaMax);        // 0xcf0350: RandomInt(lo,hi)
        int candidate = c.standardPrice + delta;        // 0xcf0368: add w2, price, delta
        if (inBand(c.tier, candidate))                  // accept only if within the band
            c.standardPrice = candidate;
        // else: reject, keep the old price (0xcf0314 path)
    }
}

// cStockMarket::FinishedDeal (0x00923854) standard-price reset loop (0x92391c).
void DrugMarket::resetStandardPrices() {
    for (Commodity& c : market_) {
        if (inBand(c.tier, c.basePrice))
            c.standardPrice = c.basePrice;
        // else: leave the current standard price unchanged
    }
}

// cTradeManager::DoTrade buy branch (0x008c3888) + cInventory::AddCommodity (0x00877f30)
bool DrugMarket::buy(IWallet& wallet, int idx, uint16_t quantity, int unitPrice) {
    if (idx < 0 || idx >= static_cast<int>(market_.size()))
        return false;
    if (quantity == 0 || unitPrice < 0)
        return false;
    if (idx >= kMaxCommodities)            // slot id cap (0x00877f34: id <= 10)
        return false;
    // Global unit cap (0x00877f4c: held + qty <= 200).
    if (static_cast<int>(heldTotal_) + static_cast<int>(quantity) > kInventoryUnitCap)
        return false;
    uint32_t cost = static_cast<uint32_t>(unitPrice) * static_cast<uint32_t>(quantity);
    if (static_cast<int64_t>(cost) > static_cast<int64_t>(wallet.money()))
        return false;                       // can't afford it: nothing moves

    wallet.takeMoney(cost);
    inventory_[idx].quantity = static_cast<uint16_t>(inventory_[idx].quantity + quantity);
    inventory_[idx].totalPaid += cost;      // accumulated cost basis (+4 in the slot)
    heldTotal_ = static_cast<uint16_t>(heldTotal_ + quantity);
    return true;
}

// cInventory::AddCommodity (0x00877f30) without the wallet debit (AddCommodityToStash): same caps as buy, seeds the
// slot with a cost basis of unitPrice * quantity. No money moves.
bool DrugMarket::addStock(int idx, uint16_t quantity, int unitPrice) {
    if (idx < 0 || idx >= static_cast<int>(market_.size()))
        return false;
    if (quantity == 0 || unitPrice < 0)
        return false;
    if (idx >= kMaxCommodities)             // slot id cap (0x00877f34: id <= 10)
        return false;
    if (static_cast<int>(heldTotal_) + static_cast<int>(quantity) > kInventoryUnitCap)
        return false;                        // global unit cap (0x00877f4c: held + qty <= 200)
    inventory_[idx].quantity = static_cast<uint16_t>(inventory_[idx].quantity + quantity);
    inventory_[idx].totalPaid += static_cast<uint32_t>(unitPrice) * static_cast<uint32_t>(quantity);
    heldTotal_ = static_cast<uint16_t>(heldTotal_ + quantity);
    return true;
}

// cTradeManager::DoTrade sell branch (0x008c3908)
uint16_t DrugMarket::sell(IWallet& wallet, int idx, uint16_t quantity, int unitPrice) {
    if (idx < 0 || idx >= static_cast<int>(market_.size()) || idx >= kMaxCommodities)
        return 0;
    if (quantity == 0 || unitPrice < 0)
        return 0;
    // 0x008c3860: subs qty, held, amount; csel ...,wzr,hi -> sell at most what is held.
    uint16_t held = inventory_[idx].quantity;
    uint16_t sold = quantity <= held ? quantity : held;
    if (sold == 0)
        return 0;

    uint32_t credit = static_cast<uint32_t>(unitPrice) * static_cast<uint32_t>(sold);
    // Reduce the cost basis in proportion to the fraction of the slot sold.
    uint32_t paidBack = inventory_[idx].totalPaid;
    if (held > 0 && sold < held)
        paidBack = static_cast<uint32_t>(
            (static_cast<uint64_t>(inventory_[idx].totalPaid) * sold) / held);

    inventory_[idx].quantity = static_cast<uint16_t>(held - sold);
    inventory_[idx].totalPaid -= paidBack;
    heldTotal_ = static_cast<uint16_t>(heldTotal_ - sold);
    wallet.giveMoney(credit);
    return sold;
}

uint16_t DrugMarket::quantityOf(int idx) const {
    if (idx < 0 || idx >= kMaxCommodities)
        return 0;
    return inventory_[idx].quantity;
}

// ccTradeInventory slot +0xa (the running weighted-average cost basis): totalPaid / quantity, truncated.
int DrugMarket::averagePaid(int idx) const {
    if (idx < 0 || idx >= kMaxCommodities)
        return 0;
    const uint16_t q = inventory_[idx].quantity;
    return q ? (int)(inventory_[idx].totalPaid / q) : 0;
}

// cStockMarket::FinishedDeal buy-in odds (0x009239b0).
int DrugMarket::bustUpperBound(int dealValue) {
    if (dealValue < 1)
        return -1;                 // no deal value -> no bust roll
    if (dealValue < 100)           // 0x64
        return 50;                 // 0x32  -> 1-in-51
    if (dealValue < 500)           // 0x1f4
        return 25;                 // 0x19  -> 1-in-26
    return 3;                      //        -> 1-in-4
}

// --- Dealer BUY offers (cDealer type-1 list) ------------------------------------------------------------------

// cTradeManager::AddTrade (0x008c4508) -> cDealer::AddOffer(type 1) (0x008c2328): add the dealer's offer for a
// commodity. AddOffer writes the price (+0x00) and ACCUMULATES the quantity (+0x02 += qty); a fresh commodity starts
// a new slot. The binary gates on the cTradeItem allowTradeFlag (+0x0b); the port does not model the cTradeItem
// allow table -- a mission that calls AddTradeCommodity always intends the offer, so the offer is added directly.
bool DrugMarket::addTrade(int idx, uint16_t quantity, int price) {
    if (idx < 0 || idx >= static_cast<int>(market_.size()))
        return false;
    for (TradeOffer& o : offers_)
        if (o.idx == idx) {
            o.quantity = static_cast<uint16_t>(o.quantity + quantity);   // AddOffer: qty +=
            o.price = price;                                             // AddOffer: price =
            return true;
        }
    offers_.push_back(TradeOffer{idx, quantity, price});
    return true;
}

// cTradeManager::GetTrade (0x008c4648): outA = offer quantity (+0x02), outB = offer price (+0x00); both 0 and the
// return false when the commodity has no offer.
bool DrugMarket::getTrade(int idx, uint16_t* quantity, int* price) const {
    if (quantity) *quantity = 0;
    if (price) *price = 0;
    for (const TradeOffer& o : offers_)
        if (o.idx == idx) {
            if (quantity) *quantity = o.quantity;
            if (price) *price = o.price;
            return true;
        }
    return false;
}

uint16_t DrugMarket::tradeQuantity(int idx) const {
    uint16_t q = 0;
    getTrade(idx, &q, nullptr);
    return q;
}

// cTradeManager::ClearTrades (0x008c347c): zeroes every offer's quantity. The port drops the list.
void DrugMarket::clearTrades() { offers_.clear(); }

bool DrugMarket::hasActiveOffers() const {
    for (const TradeOffer& o : offers_)
        if (o.quantity > 0)
            return true;
    return false;
}

// --- The safehouse drug stash (cTradeManager's stash ccTradeInventory) -----------------------------------------
// The port keys each stash slot by the same commodity index the held bag uses (the original matches the incoming
// GXT id against the 6-entry cTradeItem table @0x010803dc and the stash slot that holds that item; the port's drug
// order IS that 6-commodity order, so slot index == commodity index). The currStorage/maxStorage capacity update
// each routine performs (currStorage +/-= cTradeItem+6 * qty) is a documented boundary -- see dealer.h.

// PDAImpl::AddCommodityToStashInventory (0x008b1190) -> cTradeManager::AddStashInventory (0x008c50a0).
bool DrugMarket::addStash(int idx, uint16_t quantity, int price) {
    if (idx < 0 || idx >= kStashSlots)
        return false;
    if (quantity == 0)                       // 0x8c5118: cbz w2 -> no slot change (the original still rebuilds its
        return true;                         // display mirror; the port keeps no mirror).
    StashSlot& s = stash_[idx];
    // 0x8c51b4..0x8c51d0 (all 32-bit, unsigned): numer = oldQty*oldAvg + price*qty; newQty = oldQty + qty;
    // slot.qty = newQty (strh, 16-bit); slot.avg = numer / newQty (udiv on the untruncated 32-bit newQty, strh).
    uint32_t numer = static_cast<uint32_t>(s.quantity) * static_cast<uint32_t>(s.avgPrice)
                   + static_cast<uint32_t>(price) * static_cast<uint32_t>(quantity);
    uint32_t newQty = static_cast<uint32_t>(s.quantity) + static_cast<uint32_t>(quantity);
    s.quantity = static_cast<uint16_t>(newQty);
    s.avgPrice = static_cast<uint16_t>(numer / newQty);
    return true;
}

// PDAImpl::RemoveCommodityFromStashInventory (0x008b119c) -> cTradeManager::RemoveStashInventory (0x008c52e0).
uint16_t DrugMarket::removeStash(int idx, uint16_t quantity) {
    if (idx < 0 || idx >= kStashSlots)
        return 0;
    StashSlot& s = stash_[idx];
    uint16_t oldQty = s.quantity;            // 0x8c5424: ldrh w9,[slot+8]
    if (oldQty <= quantity) {                // 0x8c5428 subs/b.ls (unsigned <=): empty the slot
        s.quantity = 0;                      // 0x8c5444: strh wzr,[slot+8]
        s.avgPrice = 0;                      // 0x8c5448: strh wzr,[slot+0xa]
        return oldQty;                        // (currStorage -= cTradeItem+6 * oldQty: boundary)
    }
    s.quantity = static_cast<uint16_t>(oldQty - quantity);   // 0x8c5430: strh w13; avgPrice unchanged
    return quantity;                          // (currStorage -= cTradeItem+6 * qty: boundary)
}

// PDAImpl::GetStashInventoryCommodityInfo (0x008b11a8) -> cTradeManager::GetStashInventory(id,q,p) (0x008c554c).
bool DrugMarket::getStashInfo(int idx, uint16_t* quantity, uint16_t* price) const {
    if (idx < 0 || idx >= kStashSlots) {      // 0x8c5694: no matching slot
        if (quantity) *quantity = 0;
        if (price) *price = 0;
        return false;
    }
    const StashSlot& s = stash_[idx];
    if (quantity) *quantity = s.quantity;     // 0x8c567c: *qty = [slot+8]
    if (price) *price = s.quantity;           // 0x8c5688: *price ALSO = [slot+8] (original copy-paste bug, preserved)
    return true;
}

uint16_t DrugMarket::stashQuantityOf(int idx) const {
    if (idx < 0 || idx >= kStashSlots)
        return 0;
    return stash_[idx].quantity;
}

uint16_t DrugMarket::stashAveragePaid(int idx) const {
    if (idx < 0 || idx >= kStashSlots)
        return 0;
    return stash_[idx].avgPrice;
}

uint16_t DrugMarket::stashTotal() const {
    uint32_t t = 0;
    for (const StashSlot& s : stash_)
        t += s.quantity;
    return static_cast<uint16_t>(t);
}

// Safehouse deposit: RemoveCommodityFromPlayerInventory(idx) + AddCommodityToStashInventory(idx, held, avg).
uint16_t DrugMarket::depositToStash(int idx) {
    if (idx < 0 || idx >= kStashSlots)
        return 0;
    uint16_t q = inventory_[idx].quantity;
    if (q == 0)
        return 0;
    int avg = averagePaid(idx);               // the held slot's per-unit cost basis -> the stash price arg
    addStash(idx, q, avg);                    // AddCommodityToStashInventory
    clearHeld(idx);                           // RemoveCommodityFromPlayerInventory (empties the held slot)
    return q;
}

// Safehouse withdraw: RemoveCommodityFromStashInventory(idx) + AddCommodityToPlayerInventory(idx, stashed, avg).
uint16_t DrugMarket::withdrawFromStash(int idx) {
    if (idx < 0 || idx >= kStashSlots)
        return 0;
    uint16_t q = stash_[idx].quantity;
    if (q == 0)
        return 0;
    int avg = stash_[idx].avgPrice;
    if (!addStock(idx, q, avg))               // the held side is the cInventory add (200-unit cap); refuse if full
        return 0;                             // -> nothing moves, the stash is left intact
    removeStash(idx, q);                      // drop the withdrawn units from the stash
    return q;
}

// cTradeManager::DoTrade type-1 BUY path (0x008c3534), one unit per tap: buy() does the TakeMoney(price) + inventory
// += 1 (and the affordability / unit-cap checks); on success, clamped-decrement the offer quantity (@0x8c385c:
// qty = qty>1 ? qty-1 : 0) -- the mission completion gate driver. A failed buy leaves the offer untouched.
bool DrugMarket::buyOffer(IWallet& wallet, int idx) {
    for (TradeOffer& o : offers_)
        if (o.idx == idx) {
            if (o.quantity == 0)
                return false;
            if (!buy(wallet, idx, 1, o.price))
                return false;
            o.quantity = static_cast<uint16_t>(o.quantity - 1);
            return true;
        }
    return false;
}

} // namespace ctw
