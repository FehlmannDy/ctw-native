// Tests for the drug-dealing economy (port/game/dealer.*): buy/sell money and
// inventory, the per-tier price bands and random-walk fluctuation, the global
// stash cap, standard-price reset and the buy-in bust odds. Synthetic data only;
// it exercises DrugMarket in isolation through a dedicated friend-access struct.

#include "dealer.h"

#include <cassert>
#include <cstdint>
#include <cstdio>

namespace ctw {

// Friend access to DrugMarket internals so the test can read the cost basis and
// drive the fluctuating standard price without going through game systems.
struct DrugMarketTestAccess {
    static void setStandardPrice(DrugMarket& m, int idx, int price) {
        m.market_[idx].standardPrice = price;
    }
    static uint32_t totalPaid(const DrugMarket& m, int idx) {
        return m.inventory_[idx].totalPaid;
    }
};

} // namespace ctw

using namespace ctw;

namespace {

// A fake wallet mirroring cPlayer money clamps: take floors at 0, give caps at
// 99,999,999. The economy under test guards affordability before any debit.
struct FakeWallet : IWallet {
    int32_t cash;
    explicit FakeWallet(int32_t c) : cash(c) {}
    int32_t money() const override { return cash; }
    void giveMoney(uint32_t amount) override {
        int64_t v = static_cast<int64_t>(cash) + amount;
        if (v > 99999999) v = 99999999;
        cash = static_cast<int32_t>(v);
    }
    void takeMoney(uint32_t amount) override {
        int64_t v = static_cast<int64_t>(cash) - static_cast<int64_t>(amount);
        cash = v < 0 ? 0 : static_cast<int32_t>(v);
    }
};

// Scripted RandomInt: the market tick gate is RandomInt(0,10); everything else
// is a price delta. gate controls whether a commodity ticks, delta the amount.
struct Rng {
    int gate;
    int delta;
    RandomIntFn fn() {
        return [this](int lo, int hi) {
            if (lo == 0 && hi == 10) return gate;
            return delta;
        };
    }
};

int failures = 0;
void check(bool cond, const char* what) {
    if (!cond) { std::printf("FAIL: %s\n", what); ++failures; }
}

void testBuyDeductsMoneyAndAddsInventory() {
    DrugMarket m;
    int idx = m.addCommodity(0x448, DrugTier::Cheap, 50);
    check(idx == 0, "first commodity index 0");
    FakeWallet w(1000);
    bool ok = m.buy(w, idx, 5, 50);           // cost 5 * 50 = 250
    check(ok, "buy succeeds with funds");
    check(w.cash == 750, "money debited by cost (1000-250)");
    check(m.quantityOf(idx) == 5, "inventory holds 5 units");
    check(m.heldTotal() == 5, "held total is 5");
    check(DrugMarketTestAccess::totalPaid(m, idx) == 250, "cost basis is 250");
}

void testBuyRejectedWhenBroke() {
    DrugMarket m;
    int idx = m.addCommodity(0x448, DrugTier::Cheap, 50);
    FakeWallet w(100);
    bool ok = m.buy(w, idx, 5, 50);           // cost 250 > 100
    check(!ok, "buy fails without funds");
    check(w.cash == 100, "money untouched on failed buy");
    check(m.quantityOf(idx) == 0, "no inventory on failed buy");
}

void testStashCapEnforced() {
    DrugMarket m;
    int idx = m.addCommodity(0x448, DrugTier::Cheap, 1);
    FakeWallet w(1000000);
    check(m.buy(w, idx, 198, 1), "buy 198 units ok");
    check(m.heldTotal() == 198, "held total 198");
    check(!m.buy(w, idx, 5, 1), "buy that overflows 200 cap fails");
    check(m.heldTotal() == 198, "held total unchanged after failed buy");
    check(m.buy(w, idx, 2, 1), "buy exactly to 200 ok");
    check(m.heldTotal() == 200, "held total at cap 200");
    check(!m.buy(w, idx, 1, 1), "buy past cap fails");
}

void testKenA03InitSeedsAcidAndPinsPrice() {
    // cKEN_A03::Init (verified @0x00acbc70): clear the deal drugs, AddCommodityToStashInventory(Acid, 5, 20),
    // SetStandardPrice(Acid, 25), FreezeStockMarket(1). The first deal then sells the 5 Acid at the pinned 25.
    DrugMarket m;
    int weed  = m.addCommodity(0x448, DrugTier::Cheap, 50);
    int acid  = m.addCommodity(0x44e, DrugTier::Mid, 190);
    FakeWallet w(500);
    // The player might arrive with drugs from free-roam; Init clears the deal slots first.
    m.buy(w, weed, 3, 50);
    m.clearHeld(weed);
    check(m.quantityOf(weed) == 0 && m.heldTotal() == 0, "clearHeld empties a slot and the held total");
    // Seed the Acid stash with no wallet debit.
    int before = w.cash;
    check(m.addStock(acid, 5, 20), "addStock seeds 5 Acid");
    check(w.cash == before, "addStock does not touch the wallet");
    check(m.quantityOf(acid) == 5 && m.heldTotal() == 5, "5 Acid held");
    check(m.averagePaid(acid) == 20, "cost basis is the seed price 20");
    // Pin the price to 25 (outside the Mid band 150..500: the setter does not clamp) and freeze the market.
    m.setStandardPrice(acid, 25);
    check(m.commodity(acid).standardPrice == 25, "SetStandardPrice pins Acid to 25 (no band clamp)");
    m.freezeMarket(true);
    check(m.marketFrozen(), "market is frozen");
    m.updatePrices([](int, int) { return 0; });   // a frozen pass must not move the price
    check(m.commodity(acid).standardPrice == 25, "frozen market keeps the pinned price");
    // Sell the 5 Acid at the pinned 25 -> +125, slot empties (cKEN_A03's completion gate).
    int cashBefore = w.cash;
    uint16_t sold = m.sell(w, acid, 5, 25);
    check(sold == 5 && m.quantityOf(acid) == 0, "selling the stash empties the slot (deal complete)");
    check(w.cash == cashBefore + 125, "the deal pays 5 * 25 = 125");
    // Caps still apply (no overflow past 200) and bad ids are rejected.
    check(!m.addStock(acid, 201, 1), "addStock respects the 200-unit cap");
    check(!m.addStock(-1, 1, 1) && !m.addStock(99, 1, 1), "addStock rejects out-of-range ids");
}

void testDealerBuyOffersKenA03SecondDeal() {
    // cKEN_A03's second deal: the dealer OFFERS Coke at $5 (AddTradeCommodity(0x452, 5, 5) -> AddTrade -> AddOffer
    // type 1). The player buys it; the deal completes when the offer quantity (GetTradeCommodityInfo) hits 0.
    DrugMarket m;
    m.addCommodity(0x448, DrugTier::Cheap, 15);
    m.addCommodity(0x44a, DrugTier::Cheap, 20);
    m.addCommodity(0x44c, DrugTier::Mid, 175);
    m.addCommodity(0x44e, DrugTier::Mid, 190);
    m.addCommodity(0x450, DrugTier::Expensive, 650);
    int coke = m.addCommodity(0x452, DrugTier::Expensive, 725);   // index 5
    check(coke == 5, "Coke is commodity index 5");
    check(!m.hasActiveOffers(), "no offers before the deal opens");

    FakeWallet w(1000);
    check(m.addTrade(coke, 5, 5), "AddTrade offers 5 Coke at 5");
    check(m.hasActiveOffers(), "the offer is active");
    uint16_t q = 0; int p = 0;
    check(m.getTrade(coke, &q, &p) && q == 5 && p == 5, "GetTrade reports qty 5, price 5");
    check(m.getTrade(0, nullptr, nullptr) == false, "a commodity with no offer returns false");

    // A repeat AddTrade accumulates the quantity and updates the price (cDealer::AddOffer: qty +=, price =).
    check(m.addTrade(coke, 2, 6) && m.tradeQuantity(coke) == 7, "a second AddTrade accumulates to 7");
    m.clearTrades();
    check(!m.hasActiveOffers() && m.tradeQuantity(coke) == 0, "ClearTrades drops the offer");

    // Re-open with the real deal and buy it out one tap at a time.
    m.addTrade(coke, 5, 5);
    int cash = w.cash;
    for (int i = 5; i > 0; --i) {
        check(m.buyOffer(w, coke), "buyOffer succeeds while stock remains");
        check(m.tradeQuantity(coke) == (uint16_t)(i - 1), "the offer quantity decrements by one");
    }
    check(w.cash == cash - 25, "buying 5 Coke at 5 debits 25");
    check(m.quantityOf(coke) == 5, "the 5 bought Coke are in inventory");
    check(m.tradeQuantity(coke) == 0, "the offer is exhausted -> the deal completes");
    check(!m.buyOffer(w, coke), "a buy past the offer fails (offer empty)");
    check(!m.buyOffer(w, 0), "buyOffer on a commodity with no offer fails");

    // A buy the player cannot afford leaves the offer untouched (DoTrade only decrements on a completed buy).
    DrugMarket m2;
    int c2 = m2.addCommodity(0x452, DrugTier::Expensive, 725);
    FakeWallet broke(3);
    m2.addTrade(c2, 2, 5);
    check(!m2.buyOffer(broke, c2), "a buy with no money fails");
    check(m2.tradeQuantity(c2) == 2 && broke.cash == 3, "the offer and the wallet are untouched on a failed buy");
}

void testSellCreditsMoneyAndReducesInventory() {
    DrugMarket m;
    int idx = m.addCommodity(0x448, DrugTier::Cheap, 50);
    FakeWallet w(1000);
    m.buy(w, idx, 5, 50);                      // money 750, basis 250
    uint16_t sold = m.sell(w, idx, 3, 80);     // credit 3 * 80 = 240
    check(sold == 3, "sold 3 units");
    check(w.cash == 990, "money credited by proceeds (750+240)");
    check(m.quantityOf(idx) == 2, "2 units remain");
    check(m.heldTotal() == 2, "held total 2");
    // Cost basis reduced in proportion: 250 * 3/5 = 150 removed, 100 remains.
    check(DrugMarketTestAccess::totalPaid(m, idx) == 100, "cost basis prorated to 100");
    // Average paid per held unit = totalPaid / quantity (the profit/loss compare basis). 100 / 2 = 50.
    check(m.averagePaid(idx) == 50, "average paid 50 per unit after partial sell");
}

void testAveragePaidTracksCostBasis() {
    DrugMarket m;
    int idx = m.addCommodity(0x448, DrugTier::Cheap, 50);
    check(m.averagePaid(idx) == 0, "average paid 0 when nothing held");
    FakeWallet w(1000000);
    m.buy(w, idx, 2, 40);                 // 2 @ 40
    m.buy(w, idx, 2, 60);                 // 2 @ 60 -> total 200 paid for 4 units
    check(m.averagePaid(idx) == 50, "weighted average paid (80+120)/4 = 50");
}

void testSellClampsToHeld() {
    DrugMarket m;
    int idx = m.addCommodity(0x448, DrugTier::Cheap, 50);
    FakeWallet w(1000);
    m.buy(w, idx, 2, 50);                       // money 900, 2 held
    uint16_t sold = m.sell(w, idx, 5, 100);     // only 2 to sell -> credit 200
    check(sold == 2, "sell clamps to held quantity");
    check(w.cash == 1100, "credited for the 2 sold (900+200)");
    check(m.quantityOf(idx) == 0, "inventory emptied");
    check(m.heldTotal() == 0, "held total 0");
    check(DrugMarketTestAccess::totalPaid(m, idx) == 0, "cost basis cleared");
}

void testPriceFluctuationWithinBand() {
    // In-band move accepted.
    {
        DrugMarket m;
        m.addCommodity(0x448, DrugTier::Cheap, 50);
        Rng rng{0, 2};                          // tick, delta +2
        m.updatePrices(rng.fn());
        check(m.commodity(0).standardPrice == 52, "cheap price +2 -> 52 (in band)");
    }
    // Move that would exceed the band is rejected (price kept).
    {
        DrugMarket m;
        m.addCommodity(0x448, DrugTier::Cheap, 100);   // at the 100 ceiling
        Rng rng{0, 2};                          // tick, delta +2 -> 102 > 100
        m.updatePrices(rng.fn());
        check(m.commodity(0).standardPrice == 100, "cheap price capped at 100 (reject)");
    }
    // No tick when the gate roll is nonzero.
    {
        DrugMarket m;
        m.addCommodity(0x448, DrugTier::Cheap, 50);
        Rng rng{1, 2};                          // gate != 0 -> skip
        m.updatePrices(rng.fn());
        check(m.commodity(0).standardPrice == 50, "no tick when gate nonzero");
    }
    // Mid-tier lower-band reject and accept.
    {
        DrugMarket m;
        m.addCommodity(0x44a, DrugTier::Mid, 152);
        Rng rng{0, -5};                         // 152-5 = 147 < 150 -> reject
        m.updatePrices(rng.fn());
        check(m.commodity(0).standardPrice == 152, "mid price floor at 150 (reject)");
        DrugMarketTestAccess::setStandardPrice(m, 0, 160);
        m.updatePrices(rng.fn());               // 160-5 = 155 in [150,500] -> accept
        check(m.commodity(0).standardPrice == 155, "mid price -5 -> 155 (in band)");
    }
    // The 1-in-101 global small walk (RandomInt(0,100)==0): every commodity nudged by RandomInt(-5,5), in-band only.
    {
        DrugMarket m;
        m.addCommodity(0x448, DrugTier::Cheap, 50);       // cheap, far from band edges
        m.addCommodity(0x450, DrugTier::Expensive, 650);  // expensive
        // rnd: the (0,100) roll hits 0 (take the global branch); the (-5,5) nudge returns +3.
        auto rnd = [](int lo, int hi) { return (lo == 0 && hi == 100) ? 0 : (lo == -5 && hi == 5 ? 3 : 0); };
        m.updatePrices(rnd);
        check(m.commodity(0).standardPrice == 53, "global walk: cheap 50 -> 53");
        check(m.commodity(1).standardPrice == 653, "global walk: expensive 650 -> 653");
    }
    // The global walk still rejects an out-of-band result (expensive ceiling 1000).
    {
        DrugMarket m;
        m.addCommodity(0x450, DrugTier::Expensive, 999);
        auto rnd = [](int lo, int hi) { return (lo == 0 && hi == 100) ? 0 : (lo == -5 && hi == 5 ? 5 : 0); };
        m.updatePrices(rnd);                              // 999+5 = 1004 > 1000 -> reject
        check(m.commodity(0).standardPrice == 999, "global walk capped at 1000 (reject)");
    }
}

void testResetStandardPrices() {
    DrugMarket m;
    int a = m.addCommodity(0x448, DrugTier::Cheap, 50);   // base 50 (in band)
    int b = m.addCommodity(0x44a, DrugTier::Cheap, 5);    // base 5 (below the 8 floor)
    DrugMarketTestAccess::setStandardPrice(m, a, 80);
    DrugMarketTestAccess::setStandardPrice(m, b, 50);
    m.resetStandardPrices();
    check(m.commodity(a).standardPrice == 50, "reset restores in-band base");
    check(m.commodity(b).standardPrice == 50, "reset keeps price when base out of band");
}

// Seed the 6 trade commodities (the stash has one slot per commodity, index == drug order).
void seedSixDrugs(DrugMarket& m) {
    m.addCommodity(0x448, DrugTier::Cheap, 15);     // 0 Weed
    m.addCommodity(0x44a, DrugTier::Cheap, 20);     // 1 Downers
    m.addCommodity(0x44c, DrugTier::Mid, 175);      // 2 Ecstasy
    m.addCommodity(0x44e, DrugTier::Mid, 190);      // 3 Acid
    m.addCommodity(0x450, DrugTier::Expensive, 650);// 4 Heroin
    m.addCommodity(0x452, DrugTier::Expensive, 725);// 5 Coke
}

void testStashAddAveragePriceWeighting() {
    // cTradeManager::AddStashInventory (0x008c50a0): avg = (oldQty*oldAvg + price*qty)/(oldQty+qty), truncated.
    DrugMarket m;
    seedSixDrugs(m);
    const int coke = 5;
    check(m.addStash(coke, 2, 10), "addStash 2 @ 10");
    check(m.stashQuantityOf(coke) == 2, "stash holds 2");
    check(m.stashAveragePaid(coke) == 10, "stash average 10");
    check(m.addStash(coke, 3, 20), "addStash 3 @ 20");
    check(m.stashQuantityOf(coke) == 5, "stash accumulates to 5");
    check(m.stashAveragePaid(coke) == 16, "weighted average (2*10 + 3*20)/5 = 16 (truncated)");
    // qty 0 is a no-op; an out-of-range idx is rejected.
    check(m.addStash(coke, 0, 999) && m.stashQuantityOf(coke) == 5, "addStash qty 0 is a no-op");
    check(!m.addStash(6, 1, 1) && !m.addStash(-1, 1, 1), "addStash rejects out-of-range slots");
    check(m.stashTotal() == 5, "stash total units 5");
}

void testStashRemoveClamped() {
    // cTradeManager::RemoveStashInventory (0x008c52e0): clamped decrement; a partial remove keeps the average.
    DrugMarket m;
    seedSixDrugs(m);
    const int coke = 5;
    m.addStash(coke, 5, 16);
    check(m.removeStash(coke, 3) == 3, "removeStash 3 of 5 returns 3");
    check(m.stashQuantityOf(coke) == 2, "2 remain");
    check(m.stashAveragePaid(coke) == 16, "average unchanged on a partial remove");
    check(m.removeStash(coke, 5) == 2, "removeStash past held returns the held amount (2)");
    check(m.stashQuantityOf(coke) == 0, "slot emptied");
    check(m.stashAveragePaid(coke) == 0, "average cleared when the slot empties");
    check(m.removeStash(coke, 1) == 0, "removeStash from an empty slot returns 0");
}

void testStashInfoGetterPreservesPriceBug() {
    // GetStashInventoryCommodityInfo (0x008c554c): the original reads [slot+8] (quantity) for BOTH out-params.
    DrugMarket m;
    seedSixDrugs(m);
    const int coke = 5;
    m.addStash(coke, 4, 17);
    uint16_t q = 0, p = 0;
    check(m.getStashInfo(coke, &q, &p), "getStashInfo finds the slot");
    check(q == 4, "out quantity is 4");
    check(p == 4, "out 'price' is ALSO the quantity (original copy-paste bug preserved, not the average 17)");
    check(!m.getStashInfo(6, &q, &p) && q == 0 && p == 0, "an out-of-range slot returns false and zeroes");
}

void testStashDepositWithdrawMovesHeldDrugs() {
    // The safehouse deposit/withdraw: the state effect is the player bag down N / stash up N, and withdraw reverses
    // it. This is cKEN_A03's end-of-mission "stash the Coke" beat and the dev-menu stash entries.
    DrugMarket m;
    seedSixDrugs(m);
    const int coke = 5;
    FakeWallet w(1000);
    m.buy(w, coke, 7, 30);                     // player holds 7 Coke, cost basis 30/unit
    check(m.quantityOf(coke) == 7 && m.heldTotal() == 7, "player holds 7 Coke");
    check(m.stashQuantityOf(coke) == 0, "stash starts empty");

    uint16_t dep = m.depositToStash(coke);     // RemovePlayer + AddStash
    check(dep == 7, "deposited all 7");
    check(m.quantityOf(coke) == 0 && m.heldTotal() == 0, "player bag down by 7 (now empty)");
    check(m.stashQuantityOf(coke) == 7, "stash up by 7");
    check(m.stashAveragePaid(coke) == 30, "stash carries the 30/unit average");
    check(m.depositToStash(coke) == 0, "depositing an empty slot moves nothing");

    uint16_t wd = m.withdrawFromStash(coke);   // RemoveStash + AddPlayer (through the held-bag add)
    check(wd == 7, "withdrew all 7");
    check(m.stashQuantityOf(coke) == 0, "stash back to empty");
    check(m.quantityOf(coke) == 7 && m.heldTotal() == 7, "player bag restored to 7 (withdraw reverses deposit)");
    check(m.withdrawFromStash(coke) == 0, "withdrawing an empty stash slot moves nothing");
}

void testStashWithdrawRefusedWhenBagFull() {
    // The held side goes through the cInventory add (200-unit cap). A withdraw that would overflow the bag is
    // refused and nothing moves -- the stash is left intact.
    DrugMarket m;
    seedSixDrugs(m);
    const int weed = 0, coke = 5;
    FakeWallet w(1000000);
    m.buy(w, weed, 198, 1);                    // bag nearly full (198 of 200)
    m.addStash(coke, 5, 40);                   // 5 Coke waiting in the stash
    check(m.withdrawFromStash(coke) == 0, "withdraw of 5 into a bag with room for 2 is refused");
    check(m.stashQuantityOf(coke) == 5, "the stash is untouched by the refused withdraw");
    check(m.quantityOf(coke) == 0 && m.heldTotal() == 198, "the held bag is untouched");
}

void testBustUpperBound() {
    check(DrugMarket::bustUpperBound(0) == -1, "no bust roll for zero value");
    check(DrugMarket::bustUpperBound(50) == 50, "value<100 -> 50");
    check(DrugMarket::bustUpperBound(99) == 50, "value 99 -> 50");
    check(DrugMarket::bustUpperBound(100) == 25, "value 100 -> 25");
    check(DrugMarket::bustUpperBound(499) == 25, "value 499 -> 25");
    check(DrugMarket::bustUpperBound(500) == 3, "value 500 -> 3");
    check(DrugMarket::bustUpperBound(5000) == 3, "high value -> 3");
}

void testMarketCapacity() {
    DrugMarket m;
    for (int i = 0; i < DrugMarket::kMaxCommodities; ++i)
        check(m.addCommodity(0x448, DrugTier::Cheap, 50) == i, "commodity added");
    check(m.addCommodity(0x448, DrugTier::Cheap, 50) == -1, "market full at 11");
}

} // namespace

int main() {
    testBuyDeductsMoneyAndAddsInventory();
    testBuyRejectedWhenBroke();
    testStashCapEnforced();
    testKenA03InitSeedsAcidAndPinsPrice();
    testDealerBuyOffersKenA03SecondDeal();
    testSellCreditsMoneyAndReducesInventory();
    testAveragePaidTracksCostBasis();
    testSellClampsToHeld();
    testStashAddAveragePriceWeighting();
    testStashRemoveClamped();
    testStashInfoGetterPreservesPriceBug();
    testStashDepositWithdrawMovesHeldDrugs();
    testStashWithdrawRefusedWhenBagFull();
    testPriceFluctuationWithinBand();
    testResetStandardPrices();
    testBustUpperBound();
    testMarketCapacity();
    if (failures == 0)
        std::printf("dealer_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
