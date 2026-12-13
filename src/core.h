// Core logic for the food tracker: food search, daily diary, nutrient totals,
// and saving to disk. No SDL in this file, so it can be tested on any PC.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "food_data.h"

// One logged item: which food, and how many grams were eaten.
struct DiaryEntry {
    std::string date;   // "YYYY-MM-DD"
    std::string food;   // food name, matches FoodRecord::name
    float grams = 0.0f;
};

// Totals for one day. Nutrients with no data for any logged food stay "unknown".
struct DayTotals {
    std::array<float, kNutrientCount> amount{};   // summed amounts
    std::array<int, kNutrientCount> known{};      // how many entries had a value
};

class Tracker {
public:
    float calorieGoal = 2000.0f;

    // Load and save the diary to a plain text file. Returns false on failure.
    bool load(const std::string& path);
    bool save(const std::string& path) const;

    // Food search: case-insensitive, every word must appear in the name.
    // Returns indexes into kFoods, best matches first (names starting with the first
    // word, shorter names first), at most maxResults. An empty query lists popular
    // Indian foods first. region > 0 limits results to that region (kRegions); the
    // region name also counts as part of the searchable text.
    static std::vector<std::size_t> search(const std::string& query, int region = 0,
                                           std::size_t maxResults = 40);

    // Diary changes
    void addEntry(const DiaryEntry& e);
    void removeEntry(std::size_t index);   // index into the full list
    const std::vector<DiaryEntry>& entries() const { return entries_; }

    // Entries for one day, as indexes into entries()
    std::vector<std::size_t> entriesForDate(const std::string& date) const;

    // Totals for one day
    DayTotals totalsForDate(const std::string& date) const;

    // Find a food record by name (nullptr if not found)
    static const FoodRecord* findFood(const std::string& name);

private:
    std::vector<DiaryEntry> entries_;
};

// Household bowl sizes, from the ICMR-NIN Dietary Guidelines for Indians (2024):
// small katori 155 ml, medium katori 200 ml, large katori 360 ml.
struct BowlSize {
    const char* label;
    float ml;
};
constexpr BowlSize kBowls[] = {{"Small", 155.0f}, {"Medium", 200.0f}, {"Large", 360.0f}};
constexpr int kBowlCount = 3;

// Grams in one bowl of this food (density x bowl volume), or -1 if the density is unknown.
float bowlGrams(const FoodRecord& food, float bowlMl);

// Today's date as "YYYY-MM-DD" in the device's local time
std::string todayString();

// Shift a "YYYY-MM-DD" date by a number of days
std::string shiftDate(const std::string& date, int days);
