#include "core.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

namespace {

// Shown first when the search box is empty. Names must match kFoods exactly.
const char* const kPopular[] = {
    "Roti / chapati", "White rice (chawal), cooked", "Dal tadka (toor dal)", "Idli",
    "Masala dosa (with filling)", "Paratha, plain", "Chicken curry", "Paneer (approximate)",
    "Egg (anda), boiled", "Curd / yogurt (dahi), whole milk", "Milk, whole (cow)",
    "Masala chai (with milk and sugar)", "Samosa", "Rajma masala (kidney bean curry)",
    "Chole (chickpea curry)", "Sambar", "Poha (flattened rice)", "Upma",
    "Khichdi (rice and moong dal)", "Chicken biryani", "Naan", "Banana (kela), raw",
    "Apple (seb), raw", "Potato (aloo), boiled", "Ghee (clarified butter)",
    "Aloo gobi (potato and cauliflower)", "Palak paneer", "Paneer butter masala",
    "Butter chicken", "Raita (yogurt with cucumber)",
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> splitWords(const std::string& s) {
    std::vector<std::string> words;
    std::istringstream in(s);
    std::string w;
    while (in >> w) words.push_back(lower(w));
    return words;
}

}  // namespace

// ---------- Disk ----------
// File format, one record per line, fields separated by tabs:
//   G<TAB>2000                      calorie goal
//   E<TAB>2025-01-31<TAB>150<TAB>Food name

bool Tracker::load(const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;  // first run: no file yet, not an error for the user

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (true) {
            std::size_t tab = line.find('\t', start);
            if (tab == std::string::npos) {
                parts.push_back(line.substr(start));
                break;
            }
            parts.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        if (parts.empty()) continue;

        if (parts[0] == "G" && parts.size() >= 2) {
            calorieGoal = std::strtof(parts[1].c_str(), nullptr);
        } else if (parts[0] == "E" && parts.size() >= 4) {
            DiaryEntry e;
            e.date = parts[1];
            e.grams = std::strtof(parts[2].c_str(), nullptr);
            e.food = parts[3];
            if (findFood(e.food) && e.grams > 0) entries_.push_back(e);
        }
    }
    return true;
}

bool Tracker::save(const std::string& path) const {
    // Write to a temp file first, then rename, so a crash cannot wipe the diary.
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << "G\t" << calorieGoal << "\n";
        for (const DiaryEntry& e : entries_) {
            out << "E\t" << e.date << "\t" << e.grams << "\t" << e.food << "\n";
        }
        if (!out) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

// ---------- Search ----------

std::vector<std::size_t> Tracker::search(const std::string& query, int region, std::size_t maxResults) {
    std::vector<std::size_t> starts, contains;
    std::vector<std::string> words = splitWords(query);

    if (words.empty() && region > 0) {
        // Whole region, alphabetical (kFoods is sorted by name)
        std::vector<std::size_t> result;
        for (std::size_t i = 0; i < kFoodCount && result.size() < maxResults; ++i) {
            if (kFoods[i].region == region) result.push_back(i);
        }
        return result;
    }

    if (words.empty()) {
        // Empty search: popular foods first, then the rest alphabetically
        std::vector<bool> used(kFoodCount, false);
        std::vector<std::size_t> result;
        for (const char* name : kPopular) {
            for (std::size_t i = 0; i < kFoodCount; ++i) {
                if (!used[i] && std::string(kFoods[i].name) == name) {
                    used[i] = true;
                    result.push_back(i);
                    break;
                }
            }
        }
        for (std::size_t i = 0; i < kFoodCount && result.size() < maxResults; ++i) {
            if (!used[i]) result.push_back(i);
        }
        if (result.size() > maxResults) result.resize(maxResults);
        return result;
    }

    for (std::size_t i = 0; i < kFoodCount; ++i) {
        if (region > 0 && kFoods[i].region != region) continue;
        std::string name = lower(kFoods[i].name);
        const std::string haystack = name + " " + lower(kRegions[kFoods[i].region]);
        bool allWords = true;
        for (const std::string& w : words) {
            if (haystack.find(w) == std::string::npos) { allWords = false; break; }
        }
        if (!allWords) continue;
        // Foods whose name starts with the first word rank higher
        if (name.rfind(words[0], 0) == 0) starts.push_back(i);
        else contains.push_back(i);
    }

    // Shorter names first (simpler, more generic foods), then alphabetical
    auto byLength = [](std::size_t a, std::size_t b) {
        const std::size_t la = std::string(kFoods[a].name).size();
        const std::size_t lb = std::string(kFoods[b].name).size();
        return la != lb ? la < lb : a < b;
    };
    std::stable_sort(starts.begin(), starts.end(), byLength);
    std::stable_sort(contains.begin(), contains.end(), byLength);

    std::vector<std::size_t> result;
    result.reserve(std::min(maxResults, starts.size() + contains.size()));
    for (std::size_t i : starts) {
        if (result.size() >= maxResults) return result;
        result.push_back(i);
    }
    for (std::size_t i : contains) {
        if (result.size() >= maxResults) return result;
        result.push_back(i);
    }
    return result;
}

float gramsPerUnit(const FoodRecord& food, int unit) {
    if (unit < 0 || unit >= kUnitCount) return -1.0f;
    if (unit == kServingUnit) return food.servingG > 0 ? food.servingG : -1.0f;
    const MeasureUnit& u = kUnits[unit];
    if (u.grams > 0) return u.grams;
    return food.gramsPerMl > 0 ? food.gramsPerMl * u.ml : -1.0f;
}

float bowlGrams(const FoodRecord& food, float bowlMl) {
    return food.gramsPerMl > 0.0f ? food.gramsPerMl * bowlMl : -1.0f;
}

const FoodRecord* Tracker::findFood(const std::string& name) {
    for (std::size_t i = 0; i < kFoodCount; ++i) {
        if (name == kFoods[i].name) return &kFoods[i];
    }
    return nullptr;
}

// ---------- Diary ----------

void Tracker::addEntry(const DiaryEntry& e) {
    if (e.grams > 0 && findFood(e.food)) entries_.push_back(e);
}

void Tracker::removeEntry(std::size_t index) {
    if (index < entries_.size()) entries_.erase(entries_.begin() + static_cast<long>(index));
}

std::vector<std::size_t> Tracker::entriesForDate(const std::string& date) const {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].date == date) out.push_back(i);
    }
    return out;
}

DayTotals Tracker::totalsForDate(const std::string& date) const {
    DayTotals t;
    for (const DiaryEntry& e : entries_) {
        if (e.date != date) continue;
        const FoodRecord* food = findFood(e.food);
        if (!food) continue;
        const float factor = e.grams / 100.0f;   // data is per 100 g
        for (std::size_t n = 0; n < kNutrientCount; ++n) {
            if (food->per100g[n] < 0) continue;  // no data for this food
            t.amount[n] += food->per100g[n] * factor;
            t.known[n] += 1;
        }
    }
    return t;
}

// ---------- Dates ----------

std::string todayString() {
    std::time_t now = std::time(nullptr);
    std::tm* local = std::localtime(&now);
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", local);
    return buf;
}

std::string shiftDate(const std::string& date, int days) {
    std::tm tm{};
    if (std::sscanf(date.c_str(), "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3) {
        return date;
    }
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_mday += days;
    tm.tm_hour = 12;  // midday avoids daylight-saving edge cases
    std::mktime(&tm);
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm);
    return buf;
}
