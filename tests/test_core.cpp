#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include "../src/core.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; ++failures; } } while (0)

static const FoodRecord* byName(const char* name) { return Tracker::findFood(name); }

int main() {
    // --- Data sanity ---
    CHECK(kFoodCount > 500);
    std::set<std::string> names;
    int bowlFoods = 0, estimates = 0;
    for (std::size_t i = 0; i < kFoodCount; ++i) {
        const FoodRecord& f = kFoods[i];
        CHECK(names.insert(f.name).second);                 // names are unique
        CHECK(f.per100g[0] >= 0 && f.per100g[0] < 950);     // kcal per 100 g is plausible
        if (f.gramsPerMl > 0) { ++bowlFoods; CHECK(f.gramsPerMl >= 0.03f && f.gramsPerMl <= 2.5f); }
        if (f.estimate) ++estimates;
        for (std::size_t n = 0; n < kNutrientCount; ++n) CHECK(f.per100g[n] >= -1.0f);
    }
    CHECK(bowlFoods > 100);
    CHECK(estimates > 30);

    // --- Search ---
    auto r = Tracker::search("apple");
    CHECK(!r.empty());
    CHECK(std::string(kFoods[r[0]].name).rfind("Apple", 0) == 0);
    CHECK(Tracker::search("zzzqqq").empty());
    CHECK(Tracker::search("dal").size() > 5);
    CHECK(!Tracker::search("bhindi").empty());          // Hindi names are searchable
    CHECK(!Tracker::search("toor").empty());
    CHECK(!Tracker::search("chapati").empty());
    CHECK(!Tracker::search("masala dosa").empty());
    auto empty = Tracker::search("");
    CHECK(empty.size() == 40);
    CHECK(std::string(kFoods[empty[0]].name) == "Roti / chapati");   // popular foods come first
    CHECK(Tracker::search("  ").size() == 40);

    // Every "popular" food exists (the list lives in core.cpp)
    for (std::size_t i = 0; i < 30; ++i) CHECK(std::strlen(kFoods[empty[i]].name) > 0);
    CHECK(byName("Masala chai (with milk and sugar)") != nullptr);
    CHECK(byName("Paneer (approximate)") != nullptr);
    CHECK(byName("Dal tadka (toor dal)") != nullptr);

    // --- Regions ---
    CHECK(kRegionCount >= 8 && std::string(kRegions[0]).empty());
    for (int reg = 1; reg < kRegionCount; ++reg) {
        auto inRegion = Tracker::search("", reg, 300);
        CHECK(inRegion.size() >= 5);                                  // every chip has dishes
        for (std::size_t i : inRegion) CHECK(kFoods[i].region == reg);
    }
    CHECK(!Tracker::search("sindhi").empty());                        // region name is searchable
    CHECK(!Tracker::search("gujarati").empty());
    CHECK(!Tracker::search("dal", 4, 50).empty());                   // Rajasthani dal
    for (std::size_t i : Tracker::search("dal", 4, 50)) CHECK(kFoods[i].region == 4);
    CHECK(byName("Dal pakwan (1 pakwan with chana dal)") != nullptr);
    CHECK(byName("Laal maas (mutton in red chilli gravy)") != nullptr);
    CHECK(byName("Vada pav (1 piece)") != nullptr);
    CHECK(byName("Big Mac (McDonald's)") != nullptr);
    CHECK(byName("Veg momos (6 pieces, steamed)") != nullptr);
    CHECK(!Tracker::search("pizza", 10, 50).empty());

    // --- Bowls ---
    const FoodRecord* rice = byName("White rice (chawal), cooked");
    CHECK(rice != nullptr);
    // About 0.67 g/ml, so a 200 ml bowl is roughly 130-140 g of cooked rice
    CHECK(bowlGrams(*rice, 200.0f) > 120.0f && bowlGrams(*rice, 200.0f) < 150.0f);
    CHECK(bowlGrams(*rice, 155.0f) < bowlGrams(*rice, 200.0f));
    CHECK(bowlGrams(*rice, 360.0f) > bowlGrams(*rice, 200.0f));
    const FoodRecord* dal = byName("Dal tadka (toor dal)");
    CHECK(dal != nullptr && bowlGrams(*dal, 200.0f) > 190.0f && bowlGrams(*dal, 200.0f) < 215.0f);
    const FoodRecord* roti = byName("Roti / chapati");
    CHECK(roti != nullptr && bowlGrams(*roti, 200.0f) < 0);   // not measured in bowls
    const FoodRecord* egg = Tracker::findFood("Egg (anda), boiled");
    CHECK(egg != nullptr && gramsPerUnit(*egg, kServingUnit) == 50.0f && std::string(egg->servingName) == "egg");
    CHECK(gramsPerUnit(*rice, kServingUnit) < 0);
    CHECK(Tracker::findFood("Chicken shawarma wrap (1 wrap)") != nullptr);
    CHECK(Tracker::findFood("Avvatar Absolute Whey powder") != nullptr);
    CHECK(!Tracker::search("shawarma").empty() && !Tracker::search("omelette").empty());
    CHECK(kUnitCount == 11 && gramsPerUnit(*rice, 0) == 1.0f);
    CHECK(gramsPerUnit(*rice, 1) > 28.0f && gramsPerUnit(*rice, 1) < 29.0f);        // ounce
    CHECK(gramsPerUnit(*rice, 4) > gramsPerUnit(*rice, 3) * 10.0f);                 // cup > tbsp
    CHECK(gramsPerUnit(*rice, 6) == bowlGrams(*rice, 200.0f));                      // medium bowl
    CHECK(gramsPerUnit(*roti, 4) < 0 && gramsPerUnit(*roti, 1) > 0);                // roti: weight only
    CHECK(kBowlCount == 3 && kBowls[0].ml == 155.0f && kBowls[1].ml == 200.0f && kBowls[2].ml == 360.0f);

    // --- Diary totals scale by grams / 100 ---
    Tracker t;
    const FoodRecord* apple = byName(kFoods[r[0]].name);
    t.addEntry({"2026-12-11", apple->name, 200.0f});
    t.addEntry({"2026-12-11", apple->name, 100.0f});
    t.addEntry({"2026-12-10", apple->name, 500.0f});
    CHECK(t.entriesForDate("2026-12-11").size() == 2);
    DayTotals d = t.totalsForDate("2026-12-11");
    CHECK(std::fabs(d.amount[0] - apple->per100g[0] * 3.0f) < 0.01f);
    CHECK(d.known[0] == 2);

    // Unknown values are not added as zero
    std::size_t vitD = 0;
    for (std::size_t i = 0; i < kNutrientCount; ++i) if (std::string(kNutrients[i].key) == "VIT_D") vitD = i;
    if (apple->per100g[vitD] < 0) CHECK(d.known[vitD] == 0);

    // Invalid entries are rejected
    t.addEntry({"2026-12-11", "Not a real food", 50});
    t.addEntry({"2026-12-11", apple->name, 0});
    CHECK(t.entriesForDate("2026-12-11").size() == 2);

    // Save and load round trip
    t.calorieGoal = 1800;
    const char* path = "test_diary.txt";
    CHECK(t.save(path));
    Tracker u;
    CHECK(u.load(path));
    CHECK(u.calorieGoal == 1800.0f);
    CHECK(u.entries().size() == 3);
    CHECK(u.entries()[0].food == apple->name);
    CHECK(std::fabs(u.entries()[0].grams - 200.0f) < 0.001f);
    std::remove(path);

    Tracker v;
    CHECK(!v.load("does_not_exist.txt"));
    CHECK(v.entries().empty());

    // Dates
    CHECK(shiftDate("2026-12-31", 1) == "2027-01-01");
    CHECK(shiftDate("2026-03-01", -1) == "2026-02-28");
    CHECK(todayString().size() == 10);

    if (failures == 0) std::cout << "All core tests passed (" << kFoodCount << " foods, "
                                 << bowlFoods << " with bowl sizes, " << estimates << " estimates)\n";
    return failures;
}
