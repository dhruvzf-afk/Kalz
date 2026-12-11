#include <cassert>
#include <cmath>
#include <cstdio>
#include <iostream>
#include "../src/core.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::cerr << "FAIL line " << __LINE__ << ": " #cond "\n"; ++failures; } } while (0)

int main() {
    // Search finds foods and ranks prefix matches first
    auto r = Tracker::search("apple");
    CHECK(!r.empty());
    CHECK(kFoods[r[0]].name[0] == 'A');
    CHECK(Tracker::search("zzzqqq").empty());
    CHECK(Tracker::search("").size() == 40);
    CHECK(Tracker::search("  ").size() == 40);

    // Diary totals scale by grams / 100
    Tracker t;
    const FoodRecord* apple = Tracker::findFood(kFoods[r[0]].name);
    CHECK(apple != nullptr);
    t.addEntry({"2026-12-11", apple->name, 200.0f});
    t.addEntry({"2026-12-11", apple->name, 100.0f});
    t.addEntry({"2026-12-10", apple->name, 500.0f});
    CHECK(t.entriesForDate("2026-12-11").size() == 2);
    DayTotals d = t.totalsForDate("2026-12-11");
    // KCAL is index 0
    CHECK(std::fabs(d.amount[0] - apple->per100g[0] * 3.0f) < 0.01f);
    CHECK(d.known[0] == 2);

    // Unknown values are not added as zero
    std::size_t vitA = 0;
    for (std::size_t i = 0; i < kNutrientCount; ++i) if (std::string(kNutrients[i].key) == "VIT_A") vitA = i;
    if (apple->per100g[vitA] < 0) CHECK(d.known[vitA] == 0);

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

    // Missing file loads as an empty diary without error
    Tracker v;
    CHECK(!v.load("does_not_exist.txt"));
    CHECK(v.entries().empty());

    // Date helpers
    CHECK(shiftDate("2026-12-31", 1) == "2027-01-01");
    CHECK(shiftDate("2026-03-01", -1) == "2026-02-28");
    CHECK(todayString().size() == 10);

    if (failures == 0) std::cout << "All core tests passed\n";
    return failures;
}
